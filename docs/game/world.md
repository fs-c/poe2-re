# World geometry: terrain, positions, pathing, camera

Names are the database's (re/symbols.json), types and fields re/types.h's; neither the
addresses nor the offsets are repeated here. "confirmed" = unambiguous from the code;
"guess" = inferred; **confirmed live [build]** = read in the running game.

How to reach the in-game state, its world, the camera controller and an
entity's Positioned from the globals is in README.md "How to reach things".
What this doc adds:

- The world's tile map is embedded in it, `ClientGameWorld.tile_map`
  (`Game::ClientGameWorld::get_tile_map`, vtable slot 58, is how the game's
  own code gets it); an entity's world is `GameObject.world`, so Positioned
  code reaches the terrain as `entity->world->get_tile_map()`.
- The world's area is `ClientGameWorld.area`, a WorldAreas row; a u32 of it,
  the area type, is compared with 35/41 by the tile map and the pathfinder.
- `ClientGameWorld.camera_focus` is not the local player (**confirmed live
  [0x6b1c55aa]**); GEAL camera code reads it, falling back to the world's
  first local player.
- Area change: `States::InGameState::ConnectToInstance` (logs "Got Instance
  Details from login server") builds the next world
  (`Game::ClientGameWorld::ClientGameWorld`) into `InGameState.world_loading`;
  `maybe_States::InGameState::on_world_loaded` moves it into
  `InGameState.world` and resets the camera
  (`camera_controller_update(controller, 0)`). The state machine is
  control-flow.md's.
- GEAL builtins get their world from TLS (`GEAL::GetGameWorld`).

## Coordinates

- **grid** ("location", int x, y): world = grid * 250/23 (10.869565);
  grid = world * 0.092. confirmed: `Terrain::TileMap::get_height_at_world`.
  **confirmed live [0x6b1c55aa]**: a player at rest has world =
  (grid + 0.5) * 250/23, the cell's centre; moving, world was up to 1.5 cells
  off grid (interpolated? open).
- **tile**: tile = grid / 23 (23 cells per tile, both axes). confirmed:
  `Positioned::Dump` "Tile Index", `get_tile_height_at_grid`.
- **world** (float x, y): horizontal; z is height.
- **height** (int units at a grid cell): world z = -units * 7.8125; z grows
  downward (`Positioned::get_world_z` negates). confirmed:
  `get_height_at_world`, `get_world_z`.

## Terrain: ClientTileMap

`Terrain::ClientTileMap` (RTTI lambdas name its methods) derives from a tile
map base, `TileMap` (called so in the game's "Invalid TileMap: ..." strings;
`maybe_Terrain::TileMap::TileMap`). Its tiles (`TileMap.tiles`, `TileMapTile`)
carry a height step and an orientation; the per-cell data lives in four
nibble layers, `TileMap.walk`.

**Walkability** (`Terrain::TileMap::get_walk_value(tm, grid, layer)`): the
cell's nibble in `TileMap.walk[layer]` (rows of `TileMap.bytes_per_row`, even x
in the low nibble); 0 out of bounds, value 5 returned as 0xFF. Values 0..4 are
a distance-to-wall class: an entity passes where the value >=
`Positioned.object_size` + 1 ("Terrain Size" in `Positioned::Dump`). Layer 0 is
walking, 1 projectiles / line of sight, 2 GEAL's hull "none"
(`GEAL::IsWalkable::parse` maps the hulls; `GEAL::IsWalkable::call` compares).
**confirmed live [0x6b1c55aa]**: the layers are `cols*23/2` bytes by `rows*23`
rows (README.md).

**Line of sight** (`Terrain::TileMap::is_line_blocked(tm, from, to,
min_value, layer)`): Bresenham over cells, blocked where a cell's value <
min_value. `GEAL::HasWalkLineOfSightTo::call` = not blocked on layer 0;
`GEAL::HasLineOfSightTo::check` = not blocked on layer 1, or, in its
height-aware form, a walk of the line against the terrain's height from eye
heights.

**Heights**: `get_height_at_grid` (the highest `TileHeightOverlay` covering
the cell, else `get_tile_height_at_grid` = tile height * `TileMap.height_mult`
+ the cell's height in the tile, `maybe_terrain_tile_get_cell_height`);
`get_height_at_world` (bilinear over the 4 cells, * 7.8125).

## Positioned component

`Game::Components::Positioned`; `Positioned::Dump` prints nearly every field
(`Positioned` in re/types.h says which). The entity's position is
`Positioned.grid_x/grid_y` and `world_x/world_y` (**confirmed live
[0x6b1c55aa]**); its world z is `Positioned::get_world_z` (the terrain's
height at its world position), or `Render.z` (below). `Positioned.team` is
the team in 15 bits with the minion bit on top (as PoE 1's alliance).

## Render component

`Game::Components::Render`; no dump function. The model's world position
(`maybe_Game::Components::Render::update_transform`) is
`(Positioned.world_x, world_y, Render.z)` plus the type's offset and
`Render.position_offset`. Unlike PoE 1 (world xy on Render), the position is
Positioned's.

`Render.z` goes into the projection as stored (**confirmed live
[0x6b1c55aa]**, see "Camera"), but it is no height to rely on: monsters read 0
where the terrain is not (**confirmed live [0x6b1d2c23]**); the player's
matches `get_world_z`. For an entity's height use the terrain's
(`TileMap::get_height_at_world`, as `get_world_z` and the map's icons do).
Where `Render.z` is written was not found.

## Pathfinding component

`Game::Components::Pathfinding` (`Pathfinding::Dump`: speed, base speed,
phase through objects, moving, immobile) embeds the client's own pathfinder
(`Pathfinding.pathfinder_vtable`, `maybe_Pathfinder::vftable`).
`maybe_pathfinder_find_path` runs one of two large searches by the area's
type; it is called by `maybe_Game::Components::Pathfinding::repath` toward
`Pathfinding.target_grid`, and by many skill/action routines with a grid
target. The searches were not decompiled in depth: an auto-player can more
simply plan on the walk layer itself (A* over cells with value >= size + 1).

## Camera

`camera_controller_update(controller, dt)`, called from the in-game state,
follows the player, adds shake/pan offsets and zoom
(`maybe_camera_controller_update_zoom`), then `camera_set_look_at` on the
embedded `CameraController.camera`. `InGameState::skip_camera_interpolation`
(GEAL `SkipCameraInterpolation`) snaps it. The zoom/pan/look-at nodes GEAL
creates live in the world (`ClientGameWorld.camera_nodes`, custom speed
`ClientGameWorld.camera_custom_speed`; set through ClientGameWorld vtable
slots 92-105).

`camera_set_matrices` keeps `Camera.view`, `proj`, `view_proj` and
`world_to_clip` = view * proj * post (row vectors, `matrix4_multiply`);
`camera_set_viewport` stores the viewport size and rebuilds the projection
(perspective, or orthographic when a vfunc says so).

**World -> screen** (`camera_world_to_screen`):
```
(x', y', z', w) = (x, y, z, 1) * Camera.world_to_clip
sx = (x'/w + 1) * Camera.width/2      sy = (1 - y'/w) * Camera.height/2
```
z is the world z (negative up: `Positioned::get_world_z`, or `Render.z`).
**confirmed live [0x6b1c55aa]** (README.md): the chain, the viewport size, the
player projected near the centre; `Render.z` goes in as stored: with it the
player projected to the same screen height (y = 667.6 of 1440) in all five
captures, `Render.z` 0 in four of them and 15.6 in one; with -15.6 or 0 that
one moved (641.4, 654.6). One non-zero sample: the sign is likely but worth
another capture on a slope. Screen -> world: `maybe_camera_screen_to_world_ray`.

## Minimap

- The `MinimapIcon` component (`MinimapIcon::create`; the type's MinimapIcons
  row from `minimap_icon_type_parse`): `MinimapIcon.hidden` is set by GEAL
  `HideMinimapIcon` and cleared by `ShowMinimapIcon` (**confirmed from code**:
  `GEAL::HideMinimapIcon::call`, `GEAL::ShowMinimapIcon::call`), and set with
  the StateMachine's `hidden` by `maybe_set_entity_hidden`. **Live
  [0x6b1d2c23]**: set on the NPCs' selves not in town now (`RenlyIntro`,
  `UnaVisitedAct2`, ...), on some area transitions and on a strongbox once its
  encounter is done (entities.md "Strongboxes").
- The minimap is drawn from the walkability data by the renderer (shaders
  `Minimap_Walkability_Pixel`; `Terrain::MinimapGenerator` builds tile
  textures); the draw itself is rendering.md's.
- **What it has revealed** (build 0x6b1d2c23) is kept twice, a GPU visibility
  texture and, on the CPU, a grid of a float per tile, both in the
  `MinimapVisibility` at `InGameState.minimap_visibility`
  (`minimap_visibility_construct`):
  - `InGameState::queue_minimap_reveal` (in-game state vslot 31) queues
    `{x, y, radius}` in tiles (world * 0.004) on
    `MinimapVisibility.reveals_begin`.
  - `minimap_visibility_flush_reveals` (from
    `maybe_InGameState::render_minimap`) renders each into the texture
    (`minimap_visibility_render_reveal`) and max-blends it into the grid
    (`minimap_visibility_grid_reveal`: `max(cell, clamp(2 * (1 - d / r), 0,
    1))`, so 1 out to half the radius, 0 at it).
  - The grid, `MinimapVisibility.grid` (`VisibilityGrid`): width x height
    tiles, `x + width * y`.
  - Flags: `walkable_revealed` (all walkable ground; set for towns and
    hideouts by `maybe_InGameState::update_minimap_reveal_mode`),
    `fully_revealed`, `reset`.
  - **confirmed live [0x6b1d2c23]** (capture `explored`, G1_9): 69 x 69, the
    tile map's size; values in 0..1 (4062 zero, 377 one, 322 between); 1 at
    the player's tile.
  - Who queues the player's reveals, and with what radius, was not found
    (vslot 31 is called virtually); the overlay reads the grid, so it does not
    need it.

## Open

1. Which walk layers are filled: live, the player's cell read 5 in all four
   (README.md); what layer 3 is for, and what a door's blockage writes (PoE 1
   TriggerableBlockage). Capture the four layers' values around a closed door.
2. Moving, world and grid positions differ by up to 1.5 cells: is world
   interpolated toward grid, or grid toward the destination?
3. The sign of z in the projection (one non-zero sample; see "Camera").
