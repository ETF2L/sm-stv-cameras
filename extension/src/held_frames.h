// Copyright 2026 ETF2L Contributors, davenonymous
//
// The frames SourceTV holds back for tv_delay, and the rewrite of one entity
// in one of them.
//
// SourceTV keeps a frame per snapshot (CHLTVServer::AddNewFrame) with the
// packed state of every entity, a PackedEntity per entity in the frame's
// snapshot, and sends it when the director's tick reaches it. A frame that
// has not been sent can still change: the rewrite encodes the entity anew
// with another origin and angles, as of the frame's tick, and puts that pack
// into the frame's snapshot in place of the old one. Every spectator then
// gets the new state through ordinary deltas: in SourceTV mode each pack has
// its own change list, so the new pack gets a copy of the old one's with the
// props that differ from the frame before marked changed at the frame's
// tick, and the frame after it gets the props that differ from the new pack
// marked. The frame's PVS data of the entity, which SourceTV culls entities
// by without tv_transmitall, moves with it.
//
// Linux and Windows, 32-bit and 64-bit; the layouts come from the gamedata.

#ifndef STVCAMERAS_HELD_FRAMES_H
#define STVCAMERAS_HELD_FRAMES_H

#include <IGameConfigs.h>
#include <IGameHelpers.h>
#include <edict.h>
#include <eiface.h>
#include <mathlib/vector.h>

#include <cstdint>
#include <string>

class CGlobalVars;
class SendTable;
class ServerClass;
class bf_write;
class CSendProxyRecipients;
template <class T, class I> class CUtlMemory;

namespace stvcameras {

enum class RewriteResult {
	Rewritten,
	NoSourceTV,       // SourceTV is not running
	FrameSent,        // the frame of the tick has been sent already
	FrameMissing,     // SourceTV holds no frame of the tick (not captured, or between snapshots)
	EntityNotInFrame, // the frame has no state of this entity
	Compressed,       // the entity's state in the frame is compressed (relay proxies only)
	EncodeFailed,
	LayoutBroken,     // the engine's frames do not look like the gamedata says; rewrites are off
};

const char *DescribeRewriteResult(RewriteResult result);

// Byte offsets of engine members, from the gamedata.
struct EngineLayout {
	int hltvClientFrameManager;
	int hltvCurrentFrame;
	int frameManagerFrames;
	int frameTick;
	int frameNext;
	int frameSnapshot;
	int snapshotEntities;
	int snapshotEntrySize;
	int snapshotEntrySerial;
	int snapshotEntryPack;
	int managerPackedData;
	int managerSerialNumber;
	int packServerClass;
	int packEntityIndex;
	int packReferenceCount;
	int packRecipientCount;
	int packData;
	int packBits;
	int packChangeFrameList;
};

// SourceTV's PVS data of an entity in a frame (framesnapshot.h).
struct HLTVEntityData {
	float origin[3];
	unsigned int nodeCluster; // a cluster, or a head node with the top bit set
};

// The calling convention of the engine's member functions, called here with
// their object as the first argument: on 32-bit Windows the object goes in
// ecx (thiscall), elsewhere it is the first argument anyway.
#if defined(_WIN32) && !defined(_WIN64)
#define STVCAMERAS_THISCALL __thiscall
#else
#define STVCAMERAS_THISCALL
#endif

// The engine functions and globals, from the gamedata.
struct EngineFunctions {
	void **hltv;                 // CHLTVServer *hltv
	void **frameSnapshotManager; // CFrameSnapshotManager *framesnapshotmanager
	bool (*sendTableEncode)(const SendTable *, const void *, bf_write *, int,
	                        CUtlMemory<CSendProxyRecipients, int> *, bool);
	int (*sendTableCalcDelta)(const SendTable *, const void *, int, const void *, int, int *, int, int);
	void *(STVCAMERAS_THISCALL *createPackedEntity)(void *manager, void *snapshot, int entity);
	void(STVCAMERAS_THISCALL *addEntityReference)(void *manager, intptr_t pack);
	void(STVCAMERAS_THISCALL *removeEntityReference)(void *manager, intptr_t pack);
	void(STVCAMERAS_THISCALL *setServerAndClientClass)(void *pack, ServerClass *, void *clientClass);
	bool(STVCAMERAS_THISCALL *allocAndCopyPadded)(void *pack, const void *data, unsigned long bytes);
	void(STVCAMERAS_THISCALL *setRecipients)(void *pack, const CUtlMemory<CSendProxyRecipients, int> &);
	HLTVEntityData *(*findHLTVData)(void *snapshot, int entity);
};

// The frames SourceTV holds that are not sent yet.
struct HeldTicks {
	int firstUnsent;
	int lastCaptured;
};

class HeldFrames {
public:
	// Reads the layout and functions from the gamedata. Returns the name of
	// the first entry it misses, empty when all are there.
	std::string Install(SourceMod::IGameConfig *gameConfig, CGlobalVars *globals,
	                    SourceMod::IGameHelpers *gameHelpers, IVEngineServer *engine);

	// Rewrites the entity in the held frame of the tick, as if it had stood
	// there at that tick (its simulation time is the tick's): at origin, and
	// at angles when given, else with its live angles.
	RewriteResult SetPose(edict_t *edict, int tick, const Vector &origin, const QAngle *angles);

	// The ticks of the first frame not sent yet and of the newest frame;
	// false while SourceTV holds no unsent frame.
	bool GetHeldTicks(HeldTicks &ticks);

	// Why rewrites are off, empty while they work.
	const std::string &LayoutError() const { return layoutError_; }

private:
	RewriteResult Broken(const char *reason, int value);

	EngineLayout layout_{};
	EngineFunctions engine_{};
	CGlobalVars *globals_ = nullptr;
	SourceMod::IGameHelpers *gameHelpers_ = nullptr;
	IVEngineServer *engineServer_ = nullptr;
	std::string layoutError_;
};

} // namespace stvcameras

#endif // STVCAMERAS_HELD_FRAMES_H
