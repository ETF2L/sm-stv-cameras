// Copyright 2026 ETF2L Contributors, Dave
//
// The stvcameras extension: rewrites entities in the frames SourceTV holds
// back for tv_delay, before spectators get them. Linux servers, 32-bit and
// 64-bit.

#if defined _stvcameras_included
#endinput
#endif
#define _stvcameras_included

/**
 * Puts the entity at origin in the frame SourceTV holds for the tick, as if it
 * had stood there at that tick (its simulation time becomes the tick's), with
 * its live angles. Spectators see it there when the broadcast reaches the
 * tick. Only the most recent rewrite of a frame counts.
 *
 * @param entity    Entity index or reference of a networked entity.
 * @param tick      Server tick of the frame.
 * @param origin    Origin the entity gets in that frame.
 * @return          True when the frame was rewritten; false when it was sent
 *                  already, SourceTV holds no frame of that tick (between its
 *                  snapshots, or not captured yet), the frame has no state of
 *                  the entity, or SourceTV is not running. stvcameras_stats
 *                  counts the reasons.
 * @error           Invalid entity, or SourceTV's frames do not match the
 *                  gamedata (rewrites are then off until the extension is
 *                  reloaded).
 */
native bool StvCameras_SetOrigin(int entity, int tick, const float origin[3]);

/**
 * Like StvCameras_SetOrigin, with angles as well.
 *
 * @param entity    Entity index or reference of a networked entity.
 * @param tick      Server tick of the frame.
 * @param origin    Origin the entity gets in that frame.
 * @param angles    Angles the entity gets in that frame.
 * @return          As StvCameras_SetOrigin.
 * @error           As StvCameras_SetOrigin.
 */
native bool StvCameras_SetPose(int entity, int tick, const float origin[3], const float angles[3]);

/**
 * The frames SourceTV holds that it has not sent yet: their ticks lie from
 * firstUnsent to lastCaptured, one frame per snapshot.
 *
 * @param firstUnsent   Receives the tick of the oldest frame not sent yet.
 * @param lastCaptured  Receives the tick of the newest frame.
 * @return              False while SourceTV holds no unsent frame (or does
 *                      not run); the values are then unchanged.
 * @error               SourceTV's frames do not match the gamedata.
 */
native bool StvCameras_GetHeldTicks(int &firstUnsent, int &lastCaptured);

public Extension __ext_stvcameras = {
	name = "stvcameras",
	file = "stvcameras.ext",
#if defined AUTOLOAD_EXTENSIONS
	autoload = 1,
#else
	autoload = 0,
#endif
#if defined REQUIRE_EXTENSIONS
	required = 1,
#else
	required = 0,
#endif
};

#if !defined REQUIRE_EXTENSIONS
public void __ext_stvcameras_SetNTVOptional() {
	MarkNativeAsOptional("StvCameras_SetOrigin");
	MarkNativeAsOptional("StvCameras_SetPose");
	MarkNativeAsOptional("StvCameras_GetHeldTicks");
}
#endif
