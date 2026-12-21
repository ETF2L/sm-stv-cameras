# sm-stv-cameras

The `stvcameras` SourceMod extension rewrites entities in the frames SourceTV holds back for `tv_delay`, before
spectators get them. A plugin that knows the next `tv_delay` seconds (a director deciding at the broadcast tick) can
so move an entity along a path planned after the frame was captured: a normal TF2 client connected to SourceTV sees it
there, interpolated like any other entity, without anything on the client.

## Platforms and installation

Team Fortress 2 servers on Linux and Windows, 32-bit and 64-bit, with SourceMod 1.12. Each release has an archive
per system, laid out like the game folder: unpack it into `tf/`.

| Archive | For |
|---|---|
| `sm-stv-cameras-v<version>-linux.tar.gz` | Linux servers |
| `sm-stv-cameras-v<version>-windows.zip` | Windows servers |

Both hold the extension for 32-bit servers in `addons/sourcemod/extensions/` and for 64-bit servers in
`addons/sourcemod/extensions/x64/`, the gamedata `stvcameras.games.txt`, the include `stvcameras.inc` and the licenses.

## Interface

```
native bool StvCameras_SetOrigin(int entity, int tick, const float origin[3]);
native bool StvCameras_SetPose(int entity, int tick, const float origin[3], const float angles[3]);
native bool StvCameras_GetHeldTicks(int &firstUnsent, int &lastCaptured);
```

`StvCameras_SetPose` puts the entity at `origin` with `angles` in the frame SourceTV holds for the server tick `tick`,
with the tick's simulation time; `StvCameras_SetOrigin` keeps its live angles. Only the most recent rewrite of a frame
counts. Both return false when the frame has been sent already, SourceTV holds no frame of that tick (it keeps one
per snapshot, `tv_snapshotrate` a second, the current tick's only after the frame), the frame has no state of the
entity, or SourceTV is not running. `StvCameras_GetHeldTicks` tells the ticks of the oldest frame not sent yet and of
the newest frame: every tick a director plans at the broadcast tick lies between them. The server command
`stvcameras_stats` counts the results by reason.

A plugin that runs without the extension includes `stvcameras.inc` with `REQUIRE_EXTENSIONS` undefined: the natives
are then optional, and it checks `GetFeatureStatus(FeatureType_Native, "StvCameras_SetPose")` before calling them.

When SourceTV's frames do not look like the gamedata says (frames out of tick order, a pack of another entity than
its slot, an impossible recipient count), the natives throw an error, the extension logs it once, and rewrites stay
off until it is reloaded.
