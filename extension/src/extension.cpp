// Copyright 2026 ETF2L Contributors, Dave

#include "extension.h"

#include <convar.h>
#include <icvar.h>

namespace stvcameras {

StvCameras g_StvCameras;

namespace {

edict_t *NetworkedEdict(IPluginContext *context, cell_t entity)
{
	int index = gamehelpers->ReferenceToIndex(entity);
	edict_t *edict = index > 0 ? gamehelpers->EdictOfIndex(index) : nullptr;
	if (!edict || edict->IsFree()) {
		context->ReportError("Entity %d is not a networked entity", entity);
		return nullptr;
	}
	return edict;
}

Vector ReadVector(IPluginContext *context, cell_t address)
{
	cell_t *cells;
	context->LocalToPhysAddr(address, &cells);
	return Vector(sp_ctof(cells[0]), sp_ctof(cells[1]), sp_ctof(cells[2]));
}

// A rewrite's result for the plugin; a broken layout is an error, logged
// once.
cell_t Report(IPluginContext *context, RewriteResult result)
{
	g_StvCameras.Count(result);
	if (result != RewriteResult::LayoutBroken)
		return result == RewriteResult::Rewritten;
	if (g_StvCameras.CountOf(RewriteResult::LayoutBroken) == 1)
		smutils->LogError(myself, "%s", g_StvCameras.Frames().LayoutError().c_str());
	return context->ThrowNativeError("%s", g_StvCameras.Frames().LayoutError().c_str());
}

// native bool StvCameras_SetOrigin(int entity, int tick, const float origin[3]);
cell_t Native_SetOrigin(IPluginContext *context, const cell_t *params)
{
	edict_t *edict = NetworkedEdict(context, params[1]);
	if (!edict)
		return 0;
	Vector origin = ReadVector(context, params[3]);
	return Report(context, g_StvCameras.Frames().SetPose(edict, params[2], origin, nullptr));
}

// native bool StvCameras_SetPose(int entity, int tick, const float origin[3], const float angles[3]);
cell_t Native_SetPose(IPluginContext *context, const cell_t *params)
{
	edict_t *edict = NetworkedEdict(context, params[1]);
	if (!edict)
		return 0;
	Vector origin = ReadVector(context, params[3]);
	Vector angleValues = ReadVector(context, params[4]);
	QAngle angles(angleValues.x, angleValues.y, angleValues.z);
	return Report(context, g_StvCameras.Frames().SetPose(edict, params[2], origin, &angles));
}

// native bool StvCameras_GetHeldTicks(int &firstUnsent, int &lastCaptured);
cell_t Native_GetHeldTicks(IPluginContext *context, const cell_t *params)
{
	HeldTicks ticks;
	bool held = g_StvCameras.Frames().GetHeldTicks(ticks);
	if (!g_StvCameras.Frames().LayoutError().empty())
		return Report(context, RewriteResult::LayoutBroken);
	if (!held)
		return 0;
	cell_t *firstUnsent;
	cell_t *lastCaptured;
	context->LocalToPhysAddr(params[1], &firstUnsent);
	context->LocalToPhysAddr(params[2], &lastCaptured);
	*firstUnsent = ticks.firstUnsent;
	*lastCaptured = ticks.lastCaptured;
	return 1;
}

const sp_nativeinfo_t kNatives[] = {
	{"StvCameras_SetOrigin", Native_SetOrigin},
	{"StvCameras_SetPose", Native_SetPose},
	{"StvCameras_GetHeldTicks", Native_GetHeldTicks},
	{nullptr, nullptr},
};

void PrintStats(const CCommand &args)
{
	for (int result = 0; result <= static_cast<int>(RewriteResult::LayoutBroken); result++) {
		RewriteResult kind = static_cast<RewriteResult>(result);
		META_CONPRINTF("%8d  %s\n", g_StvCameras.CountOf(kind), DescribeRewriteResult(kind));
	}
}

ConCommand g_StatsCommand("stvcameras_stats", PrintStats,
                           "Counts of the held frame rewrites since the extension loaded, by result");

} // namespace

bool StvCameras::RegisterConCommandBase(ConCommandBase *command)
{
	return META_REGCVAR(command);
}

bool StvCameras::SDK_OnMetamodLoad(ISmmAPI *ismm, char *error, size_t maxlen, bool late)
{
	globals_ = ismm->GetCGlobals();
	GET_V_IFACE_CURRENT(GetEngineFactory, g_pCVar, ICvar, CVAR_INTERFACE_VERSION);
	GET_V_IFACE_CURRENT(GetEngineFactory, engine_, IVEngineServer, INTERFACEVERSION_VENGINESERVER);
	return true;
}

bool StvCameras::SDK_OnLoad(char *error, size_t maxlength, bool late)
{
	char gameConfigError[256] = "";
	if (!gameconfs->LoadGameConfigFile("stvcameras.games", &gameConfig_, gameConfigError,
	                                   sizeof(gameConfigError))) {
		smutils->Format(error, maxlength, "gamedata stvcameras.games: %s", gameConfigError);
		return false;
	}

	std::string missing = frames_.Install(gameConfig_, globals_, gamehelpers, engine_);
	if (!missing.empty()) {
		smutils->Format(error, maxlength, "gamedata stvcameras.games lacks %s", missing.c_str());
		gameconfs->CloseGameConfigFile(gameConfig_);
		gameConfig_ = nullptr;
		return false;
	}

	sharesys->AddNatives(myself, kNatives);
	sharesys->RegisterLibrary(myself, "stvcameras");
	ConVar_Register(0, this);
	// After "sm exts reload" the library keeps its statics, and
	// ConVar_Register (once per library) registers nothing.
	if (!g_StatsCommand.IsRegistered())
		META_REGCVAR(&g_StatsCommand);
	return true;
}

void StvCameras::SDK_OnUnload()
{
	META_UNREGCVAR(&g_StatsCommand);
	if (gameConfig_)
		gameconfs->CloseGameConfigFile(gameConfig_);
	gameConfig_ = nullptr;
}

} // namespace stvcameras

SMEXT_LINK(&stvcameras::g_StvCameras);
