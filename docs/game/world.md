# World geometry: terrain, positions, pathing, camera

Build `0x6b1badc3`. All addresses are RVAs (image base `0x140000000`).
"confirmed" = unambiguous from the decompiled code (not yet read live);
"guess" = inferred.

## How to reach things

```
g_TheGame (qword 0x4c12098, created by 0x133fe0, 0x148 bytes; state slots at +0x50, 16 bytes each)
  +0x90 (slot 4)  in-game state object (vtable 0x3662840; same slot as PoE 1's GameStateController)
       +0x290  ClientGameWorld*   (current area; +0x4F8 holds the next one while loading and is moved here)
       +0x328  CameraController*
                 +0x98  ClientGameWorld*
                 +0xA0  Camera (embedded)          -> world->screen
  ClientGameWorld (vtable 0x3920708, 0x1548 bytes)
       +0x940  ClientTileMap (embedded)          == vcall slot 58 (+0x1D0) get_tile_map
       +0xA8   WorldAreas row (u32 at row+0x1B4 is compared against 35/41 by the tile map / pathfinder)
       +0x670  not the local player entity (**confirmed live [0x6b1c55aa]**; GEAL camera code reads it, falling back to **(+0x5D0))
Entity (Game::GameObject)
       +0x78   ClientGameWorld*  (Positioned code calls (*(e+0x78))->vtable[58] to get the tile map)
       +0x98   Positioned*       (cached; pathfinding/camera/render code read e+0x98 then +0x44C/+0x4B4)
```

- The in-game state is the object at `TheGame+0x90`: GEAL `SkipCameraInterpolation`
  (do_call 0x1bc1bd0) calls vtable slot 28 on it, which is 0x11c97b0 in vtable
  0x3662840: it reads `this+0x328` (camera controller) and snaps the camera. The
  area loader 0x11d1590 (logs "Got Instance Details from login server") allocates
  ClientGameWorld (`0x1548`, ctor 0x18c1ab0) into `+0x4F8`; 0x11d4010 moves it to
  `+0x290` and resets the camera (`camera_controller_update(this+0x328, 0)`).
  The state machine itself is out of scope here (naming of TheGame and this state
  class left to that agent).
- In GEAL code the world comes from TLS (0x1b50610, "GEAL::GetGameWorld()").

## Coordinates

| Space | Type | Conversion | How known |
|---|---|---|---|
| grid ("location") | int x, y | world = grid * 250/23 (10.869565, float at 0x3bcac84); grid = world * 0.092 (0x3bca214) | confirmed: get_height_at_world 0x217ffc0. **confirmed live [0x6b1c55aa]**: a player at rest has world = (grid + 0.5) * 250/23 (the cell's centre); moving, world was up to 1.5 cells off grid (interpolated? open) |
| tile | int | tile = grid / 23 (23 cells per tile, both axes) | confirmed: Positioned::Dump "Tile Index", get_tile_height 0x217fee0 |
| world | float x, y | horizontal; z is height | confirmed |
| height | int units at a grid cell | world z = -units * 7.8125 (z grows downward: `Positioned::get_world_z` negates) | confirmed: 0x217ffc0, 0x20f4eb0 |

## Terrain: ClientTileMap

`Terrain::ClientTileMap` (RTTI lambdas name its methods) derives from a tile
map base (ctor 0x217dbf0, vtable 0x3a7ddd0; called TileMap in the game's error
strings "Invalid TileMap: ..."). ClientTileMap ctor 0x17cd630: primary vtable
0x390bc78 at +0, further vtables at +0x1F0 (0x390be90), +0x1F8 (0x390bbb8, slot 7
= BuildWalkabilityData), +0x200 (0x390bdb8). It lives embedded at
ClientGameWorld+0x940.

Base layout (offsets from the tile map, same as PoE 1's up to +0x100):

| Off | Type | Meaning | How |
|---|---|---|---|
| +0x08 | ptr | owning world | confirmed: ctor arg |
| +0x18 | i64 (read as i32) | tiles in x (cols) | confirmed: bounds `x < 23*cols` |
| +0x20 | i64 (read as i32) | tiles in y (rows) | confirmed |
| +0x28 | Tile* | tiles, 0x38 bytes each, index `tx + cols*ty` | confirmed: 0x217fee0 |
| +0xD0 | vector<u8>[4] | walkability layers, 0x18 apart: +0xD0 layer 0 (walk), +0xE8 layer 1 (projectile / line of sight), +0x100, +0x118 | confirmed: get_walk_value 0x2180970, ctor builds 4 vectors |
| +0x130 | i32 | bytes per row of every layer | confirmed |
| +0x134 | i16 | tile height multiplier | confirmed: 0x217fee0 |
| +0x138 | i32 | init 3 | ctor |
| +0x140 | CRITICAL_SECTION | | ctor |
| +0x168 | vector<HeightOverlay> | 0x30-byte entries: u16 x0 +4, y0 +6, w +8, h +0xA, i32 base +0xC, i8* heights +0x18 (-128 = none); height = max(base+h) over overlays covering the cell, else tile height | confirmed: 0x217fdf0 |

Tile (0x38): +0x00 tile data ptr (null = no tile), +0x30 i16 height step,
+0x36 u8 (orientation, passed to the per-cell height lookup 0x2178250).

**Walkability** (`Terrain::TileMap::get_walk_value` 0x2180970, `u8 (tm, int grid[2], u8 layer)`):
byte = `layer.data[y * bpr + x/2]`; even x low nibble, odd x high nibble.
Out of bounds or empty layer: 0. Nibble value 5 is returned as 0xFF. Values
0..4 are a distance-to-wall class; an entity passes where value >= its size + 1
("Terrain Size" in Positioned::Dump = object size (+0x1F8) + 1). GEAL
`IsWalkable(loc, hull)` maps hull "walk" -> layer 0, "projectile" -> 1, "none" -> 2
(builder 0x2354630, do_call 0x2395830 compares `required <= get_walk_value`).
The function accepts layer <= 4 though only 4 vectors exist (layer 4 would read +0x130):
callers use 0..2.

**Line of sight** (`Terrain::TileMap::is_line_blocked` 0x2182af0,
`bool (tm, int from[2], int to[2], u32 min_value, u8 layer)`): Bresenham over
cells, blocked when a cell's value < min_value. GEAL `HasWalkLineOfSightTo`
(0x23981a0) = `!is_line_blocked(tm, a, b, 1, 0)`; `HasLineOfSightTo`
(0x235a710) = `!is_line_blocked(tm, a, b, 1, 1)` plus a height check
(0x2182e90 when heights differ by more than 15 units).

**Heights**: `get_height_at_grid` 0x217fdf0 (overlays, else
`get_tile_height_at_grid` 0x217fee0 = `tile.h * tm.mult + cell height`),
`get_height_at_world` 0x217ffc0 (bilinear of the 4 cells, * 7.8125).

Other ClientTileMap methods named from RTTI lambdas: BuildWalkabilityData
0x17d8f70 (virtual), UpdateActiveTiles 0x17d7cb0, UpdateActiveTilesAsync
0x17d7b60, SetupSceneObjects 0x17d1650, CalculateRoofFadeRanges 0x17e1cb0,
CalculateDisabledRoofFade 0x17dfbb0, CalculateEdgePoints 0x17e3300,
CalculateMapMarkup 0x17e5430, AddRenderFrameMoveTasks_ExtraDoodads 0x17ddfb0,
SetExtraTileExternal 0x17d28c0. `terrain_get_free_movement_bounds_around`
0x21a39b0 (asserts on an unwalkable start).

## Positioned component (vtable 0x3a77f60, ctor 0x20e64a0)

From `Positioned::Dump` 0x20ed7a0 (prints every field below), ctor, and readers.

| Off | Type | Meaning | How |
|---|---|---|---|
| +0x08 | GameObject* | owner | confirmed |
| +0x158 | PositionedType* | static data from the object type (+0x21 static position, +0x2B, +0x78 scale base) | confirmed |
| +0x1E0 | u16 | team in low 15 bits, bit 15 = is minion (Dump "Team"/"Is Minion"; same offset as PoE 1's alliance) | confirmed |
| +0x1E4 | u32 flags | bit 5 of +0x1E4 = flipped, +0x1E5 bit 2 locked orientation, bit 3 locked scale | confirmed: Dump |
| +0x1F8 | i8 | object size (terrain size = this + 1) | confirmed |
| +0x1F9 | i8 | movement size | confirmed |
| +0x1FA | i8 | targetting size | confirmed |
| +0x248 | i32 x2 | movement destination (when moving) | confirmed: Dump |
| +0x294 | float | non-zero while moving | confirmed: Dump "Is Moving" |
| +0x448 | i32 | cached terrain height, 0x7FFFFFFF = unset | confirmed: get_terrain_height 0x20f4f70 |
| +0x44C | i32 | grid x | confirmed: Dump "Location" |
| +0x450 | i32 | grid y | confirmed |
| +0x454 | float | orientation (radians) | confirmed: SetOrientation 0x20eb330 |
| +0x474..+0x47C | float x3 | scale xyz | confirmed: Render update 0x19a0f90 |
| +0x4B4 | float | world x | confirmed: Dump "Position" |
| +0x4B8 | float | world y | confirmed |
| +0x481 | u8 | pushiness | confirmed: Dump |

World z of an entity: `Positioned::get_world_z` 0x20f4eb0 (from the terrain at
+0x4B4), or Render+0x1B0 (below).

Named methods (RTTI lambdas): Stop 0x20f45e0, StopFull 0x20f4790,
CheckConstraintCollision 0x20ee340, GetMovementPushDirectionFunction 0x20eff90,
PushObjectsOutOfMovement 0x20f0750, CanPushObjectsOutOfMovement 0x20f0a20,
PushObjectsOutOfLine 0x20f0d80, PushObjectsOutOfObject 0x20f1060.

## Render component (vtable 0x3933cb0, ctor 0x19a1e50)

No dump function. From the transform update 0x19a0f90: the model's world
position is `(Positioned.x +0x4B4, Positioned.y +0x4B8, Render+0x1B0)` plus
offsets `RenderType+0x130` and `Render+0x1A0` (vec3).

| Off | Type | Meaning | How |
|---|---|---|---|
| +0x130 | RenderType* | static data | confirmed: ctor |
| +0x1A0 | float x3 | position offset | confirmed: added in 0x19a0f90 |
| +0x1B0 | float | world z (height) used for the model | confirmed read; writer not found; 0 on monsters (live) |
| +0x1C0 | float x3 | (bounds/size, guess) | ctor zero vec3 |

PoE 1 had world xy at Render+0x120: not so here (use Positioned).

## Pathfinding component (vtable 0x3a84040, ctor 0x21f6d80)

Dump 0x21f6820: Speed, Base Speed, Phase Through Objects (+0x539), Is Moving
(+0x560 bit 0), Is Immobile (bit 1).

| Off | Type | Meaning | How |
|---|---|---|---|
| +0xC0 | Pathfinder (embedded, vtable 0x3a836c8) | +0xC8 = owner entity; the search works on it | confirmed: ctor, 0x21f6360 |
| +0x520 | | path state passed to 0x21f5450 | guess |
| +0x540 | int* | target grid (x, y) | confirmed: 0x21f6360 |
| +0x548 | PathfindingType* | static data (+0x5A u16 base speed) | confirmed |
| +0x550 | float | base speed | confirmed |
| +0x560 | u8 flags | bit 0 moving, bit 1 immobile, bit 3 direct | confirmed |
| +0x568 | i32 x2 | last target grid it pathed to | guess |
| +0x574 | float | time since last repath | guess |

The client has its own pathfinder: `maybe_pathfinder_find_path` 0x21b9060
(`(Pathfinder*, int target[2], out, flags)`; reads the area row and runs one of two
large searches, 0x21b3680 or 0x21b5ac0, area type 41 vs others). It is called by
`maybe_Pathfinding::repath` 0x21f6360 and by many skill/action routines with a grid
target. Not decompiled in depth (5.8-6.7 KB each): an auto-player can more simply
plan on the walk layer itself (A* over cells with value >= size + 1).

## Camera

`camera_controller_update` 0x19df00 (`(CameraController*, float dt)`, called from
the in-game state) follows the player, adds shake/pan offsets and zoom
(`maybe_camera_controller_update_zoom` 0x19dc80), then
`camera_set_look_at` 0x13c7340 on the embedded Camera at controller+0xA0.
Zoom/pan/look-at nodes created by GEAL live in the world (ClientGameWorld+0x1350,
custom speed +0x1400, vtable slots 92-105).

Camera (offsets from controller+0xA0; matrices are row-major, row vectors:
`clip = (x, y, z, 1) * M`; product helper 0x2800a0 is `A*B`):

| Off | Type | Meaning | How |
|---|---|---|---|
| +0x0C | | frustum planes (from 0x13c49b0) | confirmed |
| +0xF0 | float[16] | **world -> clip** = view * proj * post (+0x1B0) | confirmed: camera_world_to_screen |
| +0x130 | float[16] | view * proj | confirmed |
| +0x170 | float[16] | projection (current) | confirmed: m00/m11 used to unproject |
| +0x1B0 | float[16] | post-projection matrix | confirmed (content unknown; identity?) |
| +0x1F0 | float[16] | view (current) | confirmed |
| +0x230 | float x3 | eye (current) | confirmed |
| +0x248 | float | screen scale (unproject) | guess |
| +0x24C | float | zoom factor (unproject) | guess |
| +0x250, +0x254 | float | projection params (fov or near/far; setter 0x13c7780 rebuilds) | guess |
| +0x260 | i32 | viewport width (px) | confirmed |
| +0x264 | i32 | viewport height (px) | confirmed |
| +0x268, +0x26C | i32 | viewport offset x, y | guess |
| +0x290 | float[16] | view (target, while interpolating) | confirmed |
| +0x2D0 | float[16] | projection (target) | confirmed |
| +0x360, +0x36C | float x3 | eye, look-at target | confirmed |
| +0x384 | float | interpolation time left | confirmed |
| +0x3A8 | float | fov (radians, ctor arg) | guess |

**World -> screen** (`camera_world_to_screen` 0x13c5910):
```
(x', y', z', w) = (x, y, z, 1) * M(+0xF0)
sx = (x'/w + 1) * width/2      sy = (1 - y'/w) * height/2
```
z is the world z (negative up; `Positioned::get_world_z`, or Render+0x1B0).
confirmed live [0x6b1c55aa]: Render+0x1B0 goes in as stored. With it the player projected to the same
screen height (y = 667.6 of 1440) in all five captures, Render's z 0 in four of
them and 15.6 in one; with -15.6 or 0 that one moved (641.4, 654.6). One
non-zero sample: the sign is likely but worth another capture on a slope.
Screen -> world ray: `maybe_camera_screen_to_world_ray` 0x13c4f30. Other camera
functions: `camera_set_matrices` 0x13c4bc0, `camera_set_viewport` 0x13c71b0
(stores size, rebuilds projection with atanf, or orthographic when vfunc +0x18 is
true), `maybe_camera_construct` 0x13c6fa0 (vtable 0x36850c0).

PoE 1 (poe-re): camera at GameStateController+0x270, view +0x2A8, proj +0x390.
PoE 2: controller at InGameState+0x328, matrices at controller+0xA0+(0x1F0/0x170/0xF0).

## Minimap

- `MinimapIcon` component (vtable 0x3a855b0, named `maybe_` by another agent;
  created by `MinimapIcon::create` 0x21ea340, 0x58 bytes; layout in
  re/types.h): +0x08 owner, +0x18 type data, +0x20 MinimapIcons.dat row (from
  type+0x48; same offset as PoE 1), +0x28 ref-counted object (type+0x50),
  **+0x38 u8 hidden** (type+0x40 bit 0 at creation; **confirmed from code**:
  GEAL `HideMinimapIcon` 0x1bc8700 sets it, `ShowMinimapIcon` 0x1bc8640
  clears it; `maybe_set_entity_hidden` 0x1905050 sets it with the
  StateMachine's `hidden`), +0x40/+0x48/+0x50 the owner's Chest, Shrine and
  Transitionable. **Live [0x6b1d2c23]**: set on the NPCs' selves not in
  town now (`RenlyIntro`, `UnaVisitedAct2`, ...), on some area transitions
  and on a strongbox once its encounter is done (entities.md "Strongboxes").
  Type parser 0x21e9fa0 ("Invalid minimap icon index").
- The minimap is drawn from the walkability data by the renderer (shaders
  `Minimap_Walkability_Pixel`; `Terrain::MinimapGenerator` builds tile
  textures).
- **What it has revealed** (build 0x6b1d2c23) is kept twice: a GPU visibility
  texture and, on the CPU, a grid of a float per tile. Both live in a
  `MinimapVisibility` at **InGameState+0x5A0** (ctor
  `minimap_visibility_construct` 0x13ea180; layout in re/types.h):
  `InGameState::queue_minimap_reveal` (vslot 31, 0x11dc5b0) queues
  `{x, y, radius}` in tiles (world * 0.004) at `+0x68`;
  `minimap_visibility_flush_reveals` (0x13f2d10, from the in-game state's
  vslot 2) renders each into the texture (`minimap_visibility_render_reveal`,
  shader `Minimap_Visibility_Pixel`, param `visibility_radius`) and max-blends
  it into the grid (`minimap_visibility_grid_reveal` 0x13e9ef0:
  `max(cell, clamp(2 * (1 - d / r), 0, 1))`, so 1 out to half the radius, 0 at
  it). The grid, `VisibilityGrid*` at `+0x2A8`: `i32 width, height` (tiles),
  the same as floats at `+0x08`, `vector<float>` at `+0x10`, `x + width * y`.
  Flags: `+0x60` all walkable ground revealed (set for towns and hideouts by
  `maybe_InGameState::update_minimap_reveal_mode`), `+0x61` everything
  revealed, `+0x62` reset. **confirmed live [0x6b1d2c23]** (capture
  `explored`, G1_9): 69 x 69, the tile map's size; values in 0..1 (4062 zero,
  377 one, 322 between); 1 at the player's tile. Who queues the player's
  reveals, and with what radius, was not found (vslot 31 is called
  virtually); the overlay reads the grid, so it does not need it.

## Open questions / to confirm live

1. Chain: `*(TheGame+0x90)+0x290` == player entity `+0x78` (same ClientGameWorld)
   and `world+0x940` is the tile map: read +0x18/+0x20 (tile counts, small ints)
   and check `layer0.size == bpr(+0x130) * rows*23` and `bpr == ceil(cols*23/2)`.
2. Player Positioned (`entity+0x98`): grid +0x44C/+0x450 == world +0x4B4/+0x4B8 * 0.092
   (within 1); walk value at the player's cell >= 2.
3. Camera: `M = *(*(TheGame+0x90)+0x328)+0xA0+0xF0`; project the player's
   (x, y, Positioned::get_world_z) and expect the screen centre-ish;
   check +0x260/+0x264 equal the client size. Check the sign of z (try both if off).
4. Which walk layers are filled (layer 2/3 at +0x100/+0x118?) and what values a
   door's blockage writes (PoE 1 TriggerableBlockage).
5. Render+0x1B0 equals `Positioned::get_world_z` for a standing monster:
   no (live [0x6b1d2c23]: monsters' read 0 where the terrain is not; the
   player's matches). For an entity's height use the terrain's
   (`TileMap::get_height_at_world`, as get_world_z and the map's icons do).

The layouts are in [re/types.h](../../re/types.h), the source of truth for types.
