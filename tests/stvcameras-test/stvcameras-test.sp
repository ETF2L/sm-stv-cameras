// Copyright 2026 ETF2L Contributors, Dave
//
// The test plugin of the stvcameras extension: an entity stands still on the
// server, and every frame SourceTV holds of it is rewritten shortly before
// the broadcast reaches it with a point on a circle above the middle of the
// map, turned along the circle. With SourceTV Manager the SourceTV camera is
// forced onto it, at distance 0 looking at a second still entity in the
// circle's middle (stvcameras_test_view chase), or a fixed camera looks at the
// circle (fixed); without it, spectators look around themselves. Any motion a
// spectator sees comes from the rewrite. stvcameras_test_live 1 moves the
// entity on the server instead, every tick, as stv-director's rigs are, for
// comparison; stvcameras_test_stop ends the rewrites, after which spectators
// must see the entity back where it stands. stvcameras_test_hide puts the
// still entity somewhere else, out of sight of the circle, for the PVS check
// without tv_transmitall.

#include <sourcemod>
#include <sdktools>
#include <sdkhooks>
#undef REQUIRE_EXTENSIONS
#include <sourcetvmanager>
#define REQUIRE_EXTENSIONS
#include <stvcameras>

#pragma semicolon 1
#pragma newdecls required

#define CAMERA_MODEL "models/items/ammopack_small.mdl"
// The HLTV client adds the view height to both chase targets.
#define VIEW_HEIGHT 72.0
// A frame is rewritten this many seconds before the broadcast reaches it.
#define REWRITE_LEAD_SECONDS 2.0
#define FORCE_SECONDS 3.0

ConVar g_CvarCenter;
ConVar g_CvarRadius;
ConVar g_CvarHeight;
ConVar g_CvarPeriod;
ConVar g_CvarLive;
ConVar g_CvarView;
ConVar g_CvarVisible;
ConVar g_CvarHide;
Handle g_SetAbsOrigin;

bool g_Started;
bool g_Rewriting;
int g_Camera = INVALID_ENT_REFERENCE;
int g_Look = INVALID_ENT_REFERENCE;
int g_LastRewrittenTick;
int g_Rewritten;
int g_Refused;
int g_Rounds;
float g_NextForce;

public Plugin myinfo = {
	name = "stvcameras test",
	author = "ETF2L Contributors, Dave",
	description = "Moves a still entity on a circle in SourceTV's held frames",
	version = "0.2.0",
	url = ""
};

public void OnPluginStart() {
	g_CvarCenter = CreateConVar("stvcameras_test_center", "0 0 0",
	                            "Middle of the circle, x y z of the ground below it");
	g_CvarRadius = CreateConVar("stvcameras_test_radius", "600", "Radius of the circle in units");
	g_CvarHeight = CreateConVar("stvcameras_test_height", "400", "Height of the circle above its middle");
	g_CvarPeriod = CreateConVar("stvcameras_test_period", "20", "Seconds per round on the circle");
	g_CvarLive = CreateConVar("stvcameras_test_live", "0",
	                          "1 moves the entity on the server every tick instead of rewriting SourceTV's frames");
	g_CvarView = CreateConVar("stvcameras_test_view", "chase",
	                          "chase: the camera rides on the entity; fixed: a fixed camera looks at the circle");
	g_CvarVisible = CreateConVar("stvcameras_test_visible", "0", "1 draws the moving entity (takes effect at start)");
	g_CvarHide = CreateConVar("stvcameras_test_hide", "",
	                          "x y z where the entity stands on the server (takes effect at start); empty: the circle's start");
	AutoExecConfig(true, "stvcameras-test");
	g_SetAbsOrigin = PrepareSetAbsOrigin();
	RegServerCmd("stvcameras_test_start", Command_Start, "Spawns the entities and starts the circle");
	RegServerCmd("stvcameras_test_stop", Command_Stop, "Ends the rewrites; the entity stays where it stands");
	RegServerCmd("stvcameras_test_status", Command_Status,
	             "Rewritten and refused frames so far, the held ticks, the rounds started");
	HookEvent("teamplay_round_start", Event_RoundStart, EventHookMode_PostNoCopy);
}

public void OnMapStart() {
	PrecacheModel(CAMERA_MODEL, true);
	g_Started = false;
	g_Camera = INVALID_ENT_REFERENCE;
	g_Look = INVALID_ENT_REFERENCE;
}

Action Command_Start(int args) {
	Start();
	return Plugin_Handled;
}

Action Command_Stop(int args) {
	g_Rewriting = false;
	PrintToServer("[stvcameras-test] stopped after tick %d", g_LastRewrittenTick);
	return Plugin_Handled;
}

Action Command_Status(int args) {
	int firstUnsent = -1;
	int lastCaptured = -1;
	StvCameras_GetHeldTicks(firstUnsent, lastCaptured);
	PrintToServer("[stvcameras-test] rewritten %d, refused %d, last tick %d, held %d to %d, server tick %d, rounds %d",
	              g_Rewritten, g_Refused, g_LastRewrittenTick, firstUnsent, lastCaptured, GetGameTickCount(), g_Rounds);
	return Plugin_Handled;
}

// A round restart removes the entities; a started test comes back with the
// round. The rounds started so far tell the end-to-end test when a restart
// has happened.
public void Event_RoundStart(Event event, const char[] name, bool dontBroadcast) {
	g_Rounds++;
	if (g_Started) {
		Start();
	}
}

void Start() {
	char hide[64];
	g_CvarHide.GetString(hide, sizeof(hide));
	float start[3];
	if (hide[0] == '\0') {
		CirclePoint(0, start);
	} else {
		ReadPosition(hide, start);
	}
	float look[3];
	ReadCenter(look);
	RemoveEntityIfAny(g_Camera);
	RemoveEntityIfAny(g_Look);
	g_Camera = SpawnStill(start, g_CvarVisible.BoolValue);
	g_Look = SpawnStill(look, false);
	g_Started = true;
	g_Rewriting = true;
	g_LastRewrittenTick = GetGameTickCount();
	g_Rewritten = 0;
	g_Refused = 0;
	g_NextForce = 0.0;
	PrintToServer("[stvcameras-test] camera %d, look %d, from tick %d", EntRefToEntIndex(g_Camera),
	              EntRefToEntIndex(g_Look), g_LastRewrittenTick);
}

public void OnGameFrame() {
	int camera = EntRefToEntIndex(g_Camera);
	int look = EntRefToEntIndex(g_Look);
	if (camera == INVALID_ENT_REFERENCE || look == INVALID_ENT_REFERENCE) {
		return;
	}

	if (g_CvarLive.BoolValue) {
		MoveLive(camera);
	} else if (g_Rewriting) {
		RewriteHeldFrames(camera);
	}

	if (CanForceCamera() && GetGameTime() >= g_NextForce) {
		ForceCamera(camera, look);
		g_NextForce = GetGameTime() + FORCE_SECONDS - 1.0;
	}
}

void RewriteHeldFrames(int camera) {
	int firstUnsent;
	int lastCaptured;
	if (!StvCameras_GetHeldTicks(firstUnsent, lastCaptured)) {
		return;
	}
	int until = firstUnsent + RoundToCeil(REWRITE_LEAD_SECONDS / GetTickInterval());
	if (until > lastCaptured) {
		until = lastCaptured;
	}
	for (int tick = g_LastRewrittenTick + 1; tick <= until; tick++) {
		float origin[3];
		CirclePoint(tick, origin);
		float angles[3];
		CircleAngles(tick, angles);
		if (StvCameras_SetPose(camera, tick, origin, angles)) {
			g_Rewritten++;
		} else {
			g_Refused++;
		}
	}
	if (until > g_LastRewrittenTick) {
		g_LastRewrittenTick = until;
	}
}

bool CanForceCamera() {
	return GetFeatureStatus(FeatureType_Native, "SourceTV_ForceChaseCameraShot") == FeatureStatus_Available;
}

void ForceCamera(int camera, int look) {
	char view[16];
	g_CvarView.GetString(view, sizeof(view));
	if (!StrEqual(view, "fixed")) {
		SourceTV_ForceChaseCameraShot(camera, look, 0, 0, 0, false, FORCE_SECONDS);
		return;
	}

	// From one side of the circle, far enough out to see all of it.
	float center[3];
	ReadCenter(center);
	float position[3];
	position = center;
	position[0] -= g_CvarRadius.FloatValue * 2.5;
	position[2] += g_CvarHeight.FloatValue + 500.0;
	float angles[3];
	angles[0] = 25.0;
	SourceTV_ForceFixedCameraShot(position, angles, 0, 90.0, FORCE_SECONDS);
}

// Moves the entity to its place on the circle at the current tick, with the
// tick's simulation time, so the clients interpolate it.
void MoveLive(int camera) {
	int tick = GetGameTickCount();
	float origin[3];
	CirclePoint(tick, origin);
	SDKCall(g_SetAbsOrigin, camera, origin);
	SetEntPropFloat(camera, Prop_Data, "m_flSimulationTime", float(tick) * GetTickInterval());
	ChangeEdictState(camera, GetEntSendPropOffs(camera, "m_flSimulationTime", true));
	g_LastRewrittenTick = tick;
}

Handle PrepareSetAbsOrigin() {
	GameData gamedata = new GameData("stvcameras-test.games");
	if (gamedata == null) {
		SetFailState("gamedata/stvcameras-test.games.txt is missing");
	}
	StartPrepSDKCall(SDKCall_Entity);
	if (!PrepSDKCall_SetFromConf(gamedata, SDKConf_Signature, "CBaseEntity::SetAbsOrigin")) {
		SetFailState("CBaseEntity::SetAbsOrigin not found");
	}
	delete gamedata;
	PrepSDKCall_AddParameter(SDKType_Vector, SDKPass_ByRef);
	return EndPrepSDKCall();
}

// The entity's origin on the circle at the tick, the view height below the
// camera the client puts there.
void CirclePoint(int tick, float origin[3]) {
	float center[3];
	ReadCenter(center);
	float angle = CircleRadians(tick);
	origin[0] = center[0] + Cosine(angle) * g_CvarRadius.FloatValue;
	origin[1] = center[1] + Sine(angle) * g_CvarRadius.FloatValue;
	origin[2] = center[2] + g_CvarHeight.FloatValue - VIEW_HEIGHT;
}

// The entity turned along the circle: its yaw follows the way it moves.
void CircleAngles(int tick, float angles[3]) {
	angles[0] = 0.0;
	angles[1] = RadToDeg(CircleRadians(tick)) + 90.0;
	angles[2] = 0.0;
}

float CircleRadians(int tick) {
	float seconds = float(tick) * GetTickInterval();
	return 2.0 * FLOAT_PI * seconds / g_CvarPeriod.FloatValue;
}

void ReadCenter(float center[3]) {
	char text[64];
	g_CvarCenter.GetString(text, sizeof(text));
	ReadPosition(text, center);
}

void ReadPosition(const char[] text, float position[3]) {
	char parts[3][16];
	ExplodeString(text, " ", parts, sizeof(parts), sizeof(parts[]));
	for (int axis = 0; axis < 3; axis++) {
		position[axis] = StringToFloat(parts[axis]);
	}
}

void RemoveEntityIfAny(int reference) {
	int entity = EntRefToEntIndex(reference);
	if (entity != INVALID_ENT_REFERENCE) {
		RemoveEntity(entity);
	}
}

// A non-solid model only SourceTV receives, invisible unless visible is
// set, never moved on the server.
int SpawnStill(const float position[3], bool visible) {
	int entity = CreateEntityByName("prop_dynamic_override");
	if (entity == -1) {
		SetFailState("Cannot create a prop_dynamic_override");
	}
	DispatchKeyValue(entity, "model", CAMERA_MODEL);
	DispatchKeyValue(entity, "solid", "0");
	DispatchKeyValue(entity, "disableshadows", "1");
	DispatchSpawn(entity);
	if (!visible) {
		SetEntityRenderMode(entity, RENDER_TRANSCOLOR);
		SetEntityRenderColor(entity, 255, 255, 255, 0);
	}
	TeleportEntity(entity, position, NULL_VECTOR, NULL_VECTOR);
	SDKHook(entity, SDKHook_SetTransmit, Hook_SourceTVOnly);
	return EntIndexToEntRef(entity);
}

public Action Hook_SourceTVOnly(int entity, int client) {
	return IsClientSourceTV(client) ? Plugin_Continue : Plugin_Handled;
}
