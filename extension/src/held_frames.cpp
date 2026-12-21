// Copyright 2026 ETF2L Contributors, davenonymous

#include "held_frames.h"

#include <bitbuf.h>
#include <dt_common.h>
#include <dt_send.h>
#include <iservernetworkable.h>
#include <iserverunknown.h>
#include <server_class.h>
#include <utlmemory.h>

#include <algorithm>
#include <cstring>
#include <vector>

namespace stvcameras {

namespace {

// The engine's change list of a pack (changeframelist.h), by its virtual
// functions in their order.
class IChangeFrameList {
public:
	virtual void Release() = 0;
	virtual int GetNumProps() = 0;
	virtual void SetChangeTick(const int *propIndices, int propCount, int tick) = 0;
	virtual int GetPropsChangedAfterTick(int tick, int *outProps, int maxOutProps) = 0;
	virtual IChangeFrameList *Copy() = 0;
	virtual ~IChangeFrameList() {}
};

constexpr unsigned int kCompressedBit = 1u << 31;

template <typename T>
T &At(void *base, int offset)
{
	return *reinterpret_cast<T *>(static_cast<char *>(base) + offset);
}

// An entity encoded for a frame.
struct EncodedEntity {
	alignas(4) char data[MAX_PACKEDENTITY_DATA];
	int bits = 0;
	std::vector<unsigned char> recipients; // CSendProxyRecipients, one per data table proxy
	int recipientCount = 0;
};

// The entity's networked pose and the server's tick, set for the time an
// encode takes and put back afterwards: the encode reads them, nothing else
// may see them.
class TemporaryEncodeState {
public:
	TemporaryEncodeState(Vector *origin, QAngle *angles, float *simulationTime, int *tickCount,
	                     const Vector &newOrigin, const QAngle &newAngles, float newSimulationTime, int newTick)
		: origin_(origin), angles_(angles), simulationTime_(simulationTime), tickCount_(tickCount),
		  savedOrigin_(*origin), savedAngles_(*angles), savedSimulationTime_(*simulationTime), savedTick_(*tickCount)
	{
		*origin_ = newOrigin;
		*angles_ = newAngles;
		*simulationTime_ = newSimulationTime;
		*tickCount_ = newTick;
	}

	~TemporaryEncodeState()
	{
		*origin_ = savedOrigin_;
		*angles_ = savedAngles_;
		*simulationTime_ = savedSimulationTime_;
		*tickCount_ = savedTick_;
	}

	TemporaryEncodeState(const TemporaryEncodeState &) = delete;
	TemporaryEncodeState &operator=(const TemporaryEncodeState &) = delete;

private:
	Vector *origin_;
	QAngle *angles_;
	float *simulationTime_;
	int *tickCount_;
	Vector savedOrigin_;
	QAngle savedAngles_;
	float savedSimulationTime_;
	int savedTick_;
};

bool ReadMemSig(SourceMod::IGameConfig *gameConfig, const char *name, void *&address)
{
	return gameConfig->GetMemSig(name, &address) && address;
}

// The address of an engine global. On Linux it is a symbol, a signature. On
// Windows it is an address that ends at the operand of an instruction loading
// the global: on 32-bit SourceMod reads the operand, the global's address; on
// 64-bit the operand is the global's distance from the end of the
// instruction, which it ends.
bool ReadGlobal(SourceMod::IGameConfig *gameConfig, const char *name, void *&address)
{
#if defined(_WIN32)
	if (!gameConfig->GetAddress(name, &address) || !address)
		return false;
#if defined(_WIN64)
	std::int32_t distance;
	std::memcpy(&distance, address, sizeof(distance));
	address = static_cast<char *>(address) + sizeof(distance) + distance;
#endif
	return true;
#else
	return ReadMemSig(gameConfig, name, address);
#endif
}

} // namespace

const char *DescribeRewriteResult(RewriteResult result)
{
	switch (result) {
	case RewriteResult::Rewritten:
		return "rewritten";
	case RewriteResult::NoSourceTV:
		return "SourceTV is not running";
	case RewriteResult::FrameSent:
		return "the frame has been sent already";
	case RewriteResult::FrameMissing:
		return "SourceTV holds no frame of that tick";
	case RewriteResult::EntityNotInFrame:
		return "the frame has no state of the entity";
	case RewriteResult::Compressed:
		return "the entity's state in the frame is compressed";
	case RewriteResult::EncodeFailed:
		return "encoding the entity failed";
	case RewriteResult::LayoutBroken:
		return "the engine's frames do not match the gamedata";
	}
	return "unknown";
}

std::string HeldFrames::Install(SourceMod::IGameConfig *gameConfig, CGlobalVars *globals,
                                SourceMod::IGameHelpers *gameHelpers, IVEngineServer *engine)
{
	globals_ = globals;
	gameHelpers_ = gameHelpers;
	engineServer_ = engine;

	struct NamedOffset {
		const char *name;
		int *offset;
	};
	const NamedOffset offsets[] = {
		{"CHLTVServer::ClientFrameManager", &layout_.hltvClientFrameManager},
		{"CHLTVServer::m_CurrentFrame", &layout_.hltvCurrentFrame},
		{"CClientFrameManager::m_Frames", &layout_.frameManagerFrames},
		{"CClientFrame::tick_count", &layout_.frameTick},
		{"CClientFrame::m_pNext", &layout_.frameNext},
		{"CClientFrame::m_pSnapshot", &layout_.frameSnapshot},
		{"CFrameSnapshot::m_pEntities", &layout_.snapshotEntities},
		{"CFrameSnapshotEntry::size", &layout_.snapshotEntrySize},
		{"CFrameSnapshotEntry::m_nSerialNumber", &layout_.snapshotEntrySerial},
		{"CFrameSnapshotEntry::m_pPackedData", &layout_.snapshotEntryPack},
		{"CFrameSnapshotManager::m_pPackedData", &layout_.managerPackedData},
		{"CFrameSnapshotManager::m_pSerialNumber", &layout_.managerSerialNumber},
		{"PackedEntity::m_pServerClass", &layout_.packServerClass},
		{"PackedEntity::m_nEntityIndex", &layout_.packEntityIndex},
		{"PackedEntity::m_ReferenceCount", &layout_.packReferenceCount},
		{"PackedEntity::m_Recipients.Count", &layout_.packRecipientCount},
		{"PackedEntity::m_pData", &layout_.packData},
		{"PackedEntity::m_nBits", &layout_.packBits},
		{"PackedEntity::m_pChangeFrameList", &layout_.packChangeFrameList},
	};
	for (const NamedOffset &entry : offsets) {
		if (!gameConfig->GetOffset(entry.name, entry.offset))
			return entry.name;
	}

	struct NamedAddress {
		const char *name;
		void **address;
	};
	const NamedAddress globalAddresses[] = {
		{"hltv", reinterpret_cast<void **>(&engine_.hltv)},
		{"framesnapshotmanager", reinterpret_cast<void **>(&engine_.frameSnapshotManager)},
	};
	for (const NamedAddress &entry : globalAddresses) {
		if (!ReadGlobal(gameConfig, entry.name, *entry.address))
			return entry.name;
	}

	const NamedAddress addresses[] = {
		{"SendTable_Encode", reinterpret_cast<void **>(&engine_.sendTableEncode)},
		{"SendTable_CalcDelta", reinterpret_cast<void **>(&engine_.sendTableCalcDelta)},
		{"CFrameSnapshotManager::CreatePackedEntity", reinterpret_cast<void **>(&engine_.createPackedEntity)},
		{"CFrameSnapshotManager::AddEntityReference", reinterpret_cast<void **>(&engine_.addEntityReference)},
		{"CFrameSnapshotManager::RemoveEntityReference", reinterpret_cast<void **>(&engine_.removeEntityReference)},
		{"PackedEntity::SetServerAndClientClass", reinterpret_cast<void **>(&engine_.setServerAndClientClass)},
		{"PackedEntity::AllocAndCopyPadded", reinterpret_cast<void **>(&engine_.allocAndCopyPadded)},
		{"PackedEntity::SetRecipients", reinterpret_cast<void **>(&engine_.setRecipients)},
		{"FindHLTVDataInSnapshot", reinterpret_cast<void **>(&engine_.findHLTVData)},
	};
	for (const NamedAddress &entry : addresses) {
		if (!ReadMemSig(gameConfig, entry.name, *entry.address))
			return entry.name;
	}
	return "";
}

RewriteResult HeldFrames::Broken(const char *reason, int value)
{
	char text[256];
	snprintf(text, sizeof(text), "%s (%d); held frame rewrites are off until the extension is reloaded", reason,
	         value);
	layoutError_ = text;
	return RewriteResult::LayoutBroken;
}

bool HeldFrames::GetHeldTicks(HeldTicks &ticks)
{
	if (!layoutError_.empty())
		return false;
	void *hltv = *engine_.hltv;
	if (!hltv)
		return false;

	void *currentFrame = At<void *>(hltv, layout_.hltvCurrentFrame);
	const int sentTick = currentFrame ? At<int>(currentFrame, layout_.frameTick) : -1;
	void *frameManager = static_cast<char *>(hltv) + layout_.hltvClientFrameManager;
	ticks.firstUnsent = -1;
	ticks.lastCaptured = -1;
	int previousTick = -1;
	for (void *frame = At<void *>(frameManager, layout_.frameManagerFrames); frame;
	     frame = At<void *>(frame, layout_.frameNext)) {
		const int tick = At<int>(frame, layout_.frameTick);
		if (tick <= previousTick) {
			Broken("SourceTV's frames are not in ascending ticks at tick", tick);
			return false;
		}
		previousTick = tick;
		if (tick > sentTick && ticks.firstUnsent < 0)
			ticks.firstUnsent = tick;
		ticks.lastCaptured = tick;
	}
	return ticks.firstUnsent >= 0;
}

RewriteResult HeldFrames::SetPose(edict_t *edict, int tick, const Vector &origin, const QAngle *angles)
{
	if (!layoutError_.empty())
		return RewriteResult::LayoutBroken;
	void *hltv = *engine_.hltv;
	if (!hltv)
		return RewriteResult::NoSourceTV;

	void *currentFrame = At<void *>(hltv, layout_.hltvCurrentFrame);
	if (currentFrame && tick <= At<int>(currentFrame, layout_.frameTick))
		return RewriteResult::FrameSent;

	void *frameManager = static_cast<char *>(hltv) + layout_.hltvClientFrameManager;
	void *previousFrame = nullptr;
	void *frame = At<void *>(frameManager, layout_.frameManagerFrames);
	while (frame && At<int>(frame, layout_.frameTick) < tick) {
		void *next = At<void *>(frame, layout_.frameNext);
		if (next && At<int>(next, layout_.frameTick) <= At<int>(frame, layout_.frameTick))
			return Broken("SourceTV's frames are not in ascending ticks at tick", At<int>(next, layout_.frameTick));
		previousFrame = frame;
		frame = next;
	}
	if (!frame || At<int>(frame, layout_.frameTick) != tick)
		return RewriteResult::FrameMissing;

	const int entityIndex = gameHelpers_->IndexOfEdict(edict);
	const int serialNumber = edict->m_NetworkSerialNumber;
	auto entryOf = [&](void *someFrame) -> char * {
		void *snapshot = At<void *>(someFrame, layout_.frameSnapshot);
		if (!snapshot)
			return nullptr;
		return At<char *>(snapshot, layout_.snapshotEntities) + entityIndex * layout_.snapshotEntrySize;
	};
	// The entity's pack in a frame; null when the frame has none of this
	// entity, or when the pack is of another entity (a broken layout).
	bool packMismatch = false;
	auto packOf = [&](void *someFrame) -> void * {
		char *entry = someFrame ? entryOf(someFrame) : nullptr;
		if (!entry || At<int>(entry, layout_.snapshotEntrySerial) != serialNumber)
			return nullptr;
		void *pack = reinterpret_cast<void *>(At<intptr_t>(entry, layout_.snapshotEntryPack));
		if (pack && At<int>(pack, layout_.packEntityIndex) != entityIndex) {
			packMismatch = true;
			return nullptr;
		}
		return pack;
	};

	void *originalPack = packOf(frame);
	if (packMismatch)
		return Broken("a pack in SourceTV's frame is of another entity than its slot", entityIndex);
	if (!originalPack)
		return RewriteResult::EntityNotInFrame;
	if (At<unsigned int>(originalPack, layout_.packBits) & kCompressedBit)
		return RewriteResult::Compressed;

	// Encode the entity as it would have been at the tick, in the new pose.
	ServerClass *serverClass = At<ServerClass *>(originalPack, layout_.packServerClass);
	SendTable *sendTable = serverClass->m_pTable;
	IServerUnknown *unknown = edict->GetUnknown();
	CBaseEntity *entity = unknown ? unknown->GetBaseEntity() : nullptr;
	if (!entity)
		return RewriteResult::EntityNotInFrame;
	datamap_t *dataMap = gameHelpers_->GetDataMap(entity);
	SourceMod::sm_datatable_info_t originInfo;
	SourceMod::sm_datatable_info_t anglesInfo;
	SourceMod::sm_datatable_info_t simulationTimeInfo;
	if (!dataMap || !gameHelpers_->FindDataMapInfo(dataMap, "m_vecOrigin", &originInfo) ||
	    !gameHelpers_->FindDataMapInfo(dataMap, "m_angRotation", &anglesInfo) ||
	    !gameHelpers_->FindDataMapInfo(dataMap, "m_flSimulationTime", &simulationTimeInfo))
		return RewriteResult::EncodeFailed;
	Vector &liveOrigin = At<Vector>(entity, originInfo.actual_offset);
	QAngle &liveAngles = At<QAngle>(entity, anglesInfo.actual_offset);

	static EncodedEntity encoded;
	encoded.recipientCount = At<int>(originalPack, layout_.packRecipientCount);
	if (encoded.recipientCount < 0 || encoded.recipientCount > MAX_DATATABLE_PROXIES)
		return Broken("a pack in SourceTV's frame has an impossible recipient count", encoded.recipientCount);
	encoded.recipients.assign(sizeof(CSendProxyRecipients) * std::max(encoded.recipientCount, 1), 0);
	CUtlMemory<CSendProxyRecipients, int> recipients(
		reinterpret_cast<CSendProxyRecipients *>(encoded.recipients.data()), encoded.recipientCount);
	bf_write writer("stvcameras", encoded.data, sizeof(encoded.data));
	{
		TemporaryEncodeState state(&liveOrigin, &liveAngles, &At<float>(entity, simulationTimeInfo.actual_offset),
		                           &globals_->tickcount, origin, angles ? *angles : liveAngles,
		                           tick * globals_->interval_per_tick, tick);
		if (!engine_.sendTableEncode(sendTable, unknown, &writer, entityIndex, &recipients, false) ||
		    writer.IsOverflowed())
			return RewriteResult::EncodeFailed;
	}
	encoded.bits = writer.GetNumBitsWritten();

	// The props that differ from the original state of this frame and from
	// the frame before, which spectators may have as their delta base.
	std::vector<int> changed;
	static int deltaProps[MAX_DATATABLE_PROPS];
	auto collectDelta = [&](void *fromPack) {
		if (!fromPack || (At<unsigned int>(fromPack, layout_.packBits) & kCompressedBit))
			return;
		int count = engine_.sendTableCalcDelta(sendTable, At<void *>(fromPack, layout_.packData),
		                                       At<int>(fromPack, layout_.packBits), encoded.data, encoded.bits,
		                                       deltaProps, MAX_DATATABLE_PROPS, entityIndex);
		changed.insert(changed.end(), deltaProps, deltaProps + count);
	};
	collectDelta(originalPack);
	collectDelta(packOf(previousFrame));
	std::sort(changed.begin(), changed.end());
	changed.erase(std::unique(changed.begin(), changed.end()), changed.end());

	// A new pack in the frame's snapshot. CreatePackedEntity also makes it the
	// most recent pack of the entity, which the next live tick deltas
	// against: that stays the live one.
	void *manager = *engine_.frameSnapshotManager;
	intptr_t &mostRecent =
		At<intptr_t>(manager, layout_.managerPackedData + entityIndex * static_cast<int>(sizeof(intptr_t)));
	int &mostRecentSerial = At<int>(manager, layout_.managerSerialNumber + entityIndex * static_cast<int>(sizeof(int)));
	const intptr_t liveMostRecent = mostRecent;
	const int liveMostRecentSerial = mostRecentSerial;
	if (liveMostRecent)
		engine_.addEntityReference(manager, liveMostRecent);
	void *snapshot = At<void *>(frame, layout_.frameSnapshot);
	void *newPack = engine_.createPackedEntity(manager, snapshot, entityIndex);
	mostRecent = liveMostRecent;
	mostRecentSerial = liveMostRecentSerial;
	At<int>(newPack, layout_.packReferenceCount) = 1;

	engine_.setServerAndClientClass(newPack, serverClass, nullptr);
	engine_.allocAndCopyPadded(newPack, encoded.data, (encoded.bits + 7) / 8);
	engine_.setRecipients(newPack, recipients);
	IChangeFrameList *originalChanges = At<IChangeFrameList *>(originalPack, layout_.packChangeFrameList);
	if (originalChanges) {
		IChangeFrameList *changes = originalChanges->Copy();
		if (!changed.empty())
			changes->SetChangeTick(changed.data(), static_cast<int>(changed.size()), tick);
		At<IChangeFrameList *>(newPack, layout_.packChangeFrameList) = changes;
	}
	engine_.removeEntityReference(manager, reinterpret_cast<intptr_t>(originalPack));

	// SourceTV culls entities by the PVS data captured with the frame: it
	// moves with the entity, its center kept the same distance from the
	// origin as live.
	HLTVEntityData *pvsData = engine_.findHLTVData(snapshot, entityIndex);
	IServerNetworkable *networkable = edict->GetNetworkable();
	if (pvsData && networkable) {
		const float *liveCenter = networkable->GetPVSInfo()->m_vCenter;
		const Vector center = origin + (Vector(liveCenter[0], liveCenter[1], liveCenter[2]) - liveOrigin);
		pvsData->origin[0] = center.x;
		pvsData->origin[1] = center.y;
		pvsData->origin[2] = center.z;
		pvsData->nodeCluster = static_cast<unsigned int>(engineServer_->GetClusterForOrigin(center));
	}

	// The frame after has the original state's change list: props that
	// differ from the new pack count as changed at its tick.
	void *nextFrame = At<void *>(frame, layout_.frameNext);
	void *nextPack = packOf(nextFrame);
	if (nextPack && nextPack != newPack && !(At<unsigned int>(nextPack, layout_.packBits) & kCompressedBit)) {
		IChangeFrameList *nextChanges = At<IChangeFrameList *>(nextPack, layout_.packChangeFrameList);
		if (nextChanges) {
			int count = engine_.sendTableCalcDelta(sendTable, encoded.data, encoded.bits,
			                                       At<void *>(nextPack, layout_.packData),
			                                       At<int>(nextPack, layout_.packBits), deltaProps,
			                                       MAX_DATATABLE_PROPS, entityIndex);
			if (count > 0)
				nextChanges->SetChangeTick(deltaProps, count, At<int>(nextFrame, layout_.frameTick));
		}
	}
	return RewriteResult::Rewritten;
}

} // namespace stvcameras
