# Rendering: the UI's 2D draw list, the map, debug drawing

Names are the database's (re/symbols.json), types and fields re/types.h's;
neither the addresses nor the offsets are repeated here. "confirmed" =
unambiguous from the code; "guess" = inferred; **confirmed live [build]** =
read in the running game (here by a UI probe since removed, or by
`game/game_map.hpp`'s events, at 2560x1440).

What this is for: drawing the overlay's things with the game's own renderer
(in its frame, in its UI pass, under or over its windows as it orders them)
rather than with ImGui at Present: the game's map does (game/game_map.hpp,
drawing through game/ui_pen.hpp).

## How a frame's UI gets drawn

```
GameApp::on_frame (window thread) queues, among others, the UIRender stage:
  GameApp::ui_render_task
    list 0 (render-to-texture UI), when any: Draw2D::select_list(0), its controls' scope
    select_list(1)                              the UI pass's list
    for each in g_app_listeners: vslot 4 (render), then vslot 5
      TheGame: maybe_TheGame::render_states
        each state from the first opaque one up, its vslot 4
          InGameState: maybe_InGameState::render_ui
            maybe_UI::Controls::ControlManager::render
              the scope (below); every control draws itself in its vslot 47
    Draw2DImpl.list_index = -1                  recording outside this window writes nowhere sane
render graph (Job2):
  RenderGraph::BuildUIRenderToTexturePass::lambda_2: Flush(list 0)
  RenderGraph::BuildUIPass::lambda_2: a callback, Flush(list 1), then the debug batches (below)
```

- The UI renderer is the singleton `maybe_UI::Draw2D::get` returns
  (`Draw2D`, `Draw2DImpl`): two command lists (`Draw2DImpl.lists`), the
  current one `Draw2DImpl.list_index`, and the vertex stream.
- `g_app_listeners` is copy-on-write (its comment says how); its members are
  TheGame and two objects of `GameApp::create`.
- **confirmed live [0x6b1d2c23]**: the UIRender task (TheGame's render in it)
  runs on Job2 workers, a different one from frame to frame, never the window
  thread. Whether other stages (Simulation) run alongside it, and so whether
  reading entities there is safe, is open.

### The scope

All UI drawing happens inside a scope that `ControlManager::render` opens
and closes (confirmed by code; **confirmed live [0x6b1d2c23]**: the probe's
lines and quad recorded after its command 11 did not show; inside a scope of
their own, opened the same way, they do):

1. command 10 (`maybe_UI::Draw2DCommandList::begin_scope` pushes a
   target/viewport entry; command 11 pops it);
2. `UiDrawState.context->begin(&g_ui_brush, float2 scale)`
   (`maybe_UI::DrawContext::begin`); the game passes the UI scale of mode 3,
   the probe 1.0 (pixels);
3. command 7, the target rect: the game records the device's rect and the
   letterbox bars, then a zero rect with `Draw2DCmdRect.set` 0 (the
   default); the probe only the latter;
4. the drawing; then `context->end()`, command 11.

`g_ui_brush` is a `UiDrawState`: the brush most UI code draws with
(`colour`, `tint_a`, `tint_b`; `maybe_UI::Brush::update_colour_a`/`_b`
compute the gamma-corrected `vertex_colour_a`/`vertex_colour` from them) and
the draw context.

**confirmed live [0x6b1d2c23]**: a dashed frame (`draw2d_line`) and a square
(`draw2d_quad`) recorded after TheGame's render, in their own scope, showed
over the inventory and the Esc menu (recorded after the whole UI). Under the
windows means drawing within `ControlManager::render`, between its layers,
or after a given control's vslot 47, as the map's marks do.

## The command list (UI::Draw2DCommandList)

Commands are bump-allocated by `command_arena_alloc`, which also records the
lower layer's `Device::CommandBuffer` commands. `UI::Draw2DCommandList::Flush`
runs each through `UI::Draw2DCommandList::execute_command`; every type, with
its size and who records it, is in re/types.h's `Draw2DCommandType`. The ones
that matter here:

- 3, draw (`Draw2DCmdDraw`): `count` vertices from the vertex stream;
- 6, the clip rect and 7, the target rect (`Draw2DCmdRect`, pixels; live:
  the corner minimap clips before its command 9);
- 9, a custom callback (`Draw2DCmdCallback`): a `std::function` called with
  the pass's `Device::CommandBuffer*` and target: the map's GPU draw;
- 10, 11: push / pop the target scope (above);
- 0 (bind a texture, the most common) and 1, 2 (push / pop a state:
  `maybe_UI::Controls::Control::push_draw_state`, `maybe_UI::draw2d_pop_state`).

Geometry does not live in the commands: a helper takes `UiVertex`es from the
vertex stream (`maybe_UI::Draw2D::alloc_vertices`), writes them, then records
command 3 with the count, so commands keep order with state changes. What a
vertex's fields hold was read live (`UiVertex`): `pos` is in the target's
pixels.

Helpers (confirmed by code): `maybe_UI::draw2d_triangle`,
`maybe_UI::draw2d_quad` (6 vertices drawn), `maybe_UI::draw2d_line` (a thick
line as quads, with a 32-bit stipple mask: dashed lines exist natively).
Text goes through `UI::Draw2DTextRendererBase::Draw` (named by its RTTI
lambdas) with the game's fonts; not traced.

## The map (MapView)

`UI::Controls::InGame::MapView::draw` is MapView's vslot 47 (the control
"draw yourself" slot; a nullsub in Control):

1. collects the frame's icons (`maybe_..::MapView::add_icon`) into
   `MapView.icons` (`MapViewIcon`). **Confirmed live [0x6b1d2c23]** on both
   maps (`UiMaps.large`, `UiMaps.corner`; 12 dumps of the large one over
   three areas): world positions, the player's (row 0) among them; on the
   large map few (3 to 15: waypoints, transitions, NPCs, portals, i.e.
   points of interest, no monsters);
2. records command 9 with the callable at `MapView.gpu_draw_impl`
   (`maybe_..::MapView::render_gpu`): terrain and those icons drawn on the GPU
   (`Minimap_*` shaders, through `maybe_Minimap::render`);
3. scope 10..14: labels and names (`show_ally_names_on_map`) as 2D quads.

`maybe_InGameState::render_minimap` (InGameState vslot 2) prepares whichever
map is visible.

### What the GPU draw does with them (live: the shader sources)

The game compiles its shaders at run time from `.hlsl` sources in its bundles;
the probe read the minimap's with `file_open_read_all` into the event dir's
`game_files/` (not in the repo: the game's files).

- The Minimap object the draw gets (`MapView.minimap`) is world.md's
  `MinimapVisibility` (re/types.h has the fields the draw uses).
- `maybe_Minimap::render_tiles` renders two screen targets: "Projected
  Walkability" (Minimap_Pixel `RenderWalkability`: r walkable distance, **g
  the visibility texture's value**, b/a decay and cracks) and "Projected
  Geometry" (`RenderTiles`, the tile art). `maybe_Minimap::render` blends
  them (Minimap_Blending_Pixel `BlendMinimap`): `visibility = saturate(g *
  2)`; walkability and geometry alpha are multiplied by it, and `visibility *
  (1 - visibility) * 4` (to the 25th power) draws the blue "unexplored edge"
  where it is near 0.5.
- Then one draw per icon (Minimap_Pixel `RenderIcons`, the icon atlas):
  `alpha *= lerp(saturate(visibility_at_icon * 2), 1, ignore_visibility) *
  alpha_override`. No per-icon colour: an icon looks as its MinimapIcons row.
  What each `MapViewIcon` field does to it is in re/types.h.
- Visibility texture writes (`minimap_visibility_render_reveal`,
  `RenderVisibility`): `max(prev, saturate(2 * (1 - d / radius)))`; 1 when
  fully revealed, 0 on reset. The CPU grid is written beside it, not from it.

### Our marks on the game's map (game/game_map.hpp)

What the overlay does with the above, each **confirmed live [0x6b1d2c23]**:

- **Uncovered, still unexplored**: after `minimap_visibility_flush_reveals`
  (from `render_minimap`), one more `render_reveal` with its centre far west
  of the map and a huge radius, so that the texture is ~0.15 everywhere:
  unexplored ground shows at `saturate(0.15 * 2)` opacity, what the player
  explored as the game draws it, and the CPU grid (what the game counts as
  explored) is untouched. Only into the texture: turning it off shows from
  the next area. Skipped while a reset, a full or a bounded reveal is pending
  (it would apply it).
- **Where a world point is on the map**: the labels' projection, from what
  `MapView::draw` leaves (`MapView.centre`, `matrix`, `zoom`, `origin`; the
  formula is at `MapView.matrix`). World z is negative up as
  `Positioned::get_world_z`, i.e. minus `Terrain::TileMap::get_height_at_world`
  of the world's tile map; not the Render component's height (world.md):
  live, a monster's reads 0 where the terrain is not. On screen: plus
  `Control::get_absolute_position` (UI units) through
  `Control::ui_rect_to_screen`; `g_ui_viewport_rect` gives the viewport.
- **Our shapes**: after `MapView::draw` returns, in a scope of our own
  (above) inside ControlManager's: the draw context's `state` and `scale`
  are saved before our begin and put back after our end, else the game's next
  draw in its scope faults (`maybe_UI::DrawContext::vftable`'s comment).
  Shapes go straight into the vertex stream: `alloc_vertices` then command 3
  with the count, a non-indexed triangle list (the helpers do the same).
  Colours through the brush (`tint_b`, then `update_colour_b`, then
  `vertex_colour`), so that they get the game's gamma and its other brush
  colours.
- **The game's icons ahead of time**: after `MapView::draw` returns,
  `MapView.icons` holds the frame's icons and the GPU draw reads it when
  command 9 runs: an entry appended then is drawn (`see_all` set shows it
  over the unexplored, unset dims it as the game's, `mode` 1 always); a full
  vector grows with the game's own `maybe_vector_MapIcon_emplace_reallocate`
  (as `add_icon` does). Of an entity the game draws already (same row, near),
  its entry gets `see_all` set instead (live: the 4 of an area's icons were
  all the game's). The table: `dat_get_MinimapIcons_loaded` (a reference
  kept; its rows: re/types.h "MinimapIcons.dat row"). The area's points of
  interest are `MapView.pois`, added with `see_all` set.
- **Danger** (docs/game/monsters.md, game/danger.hpp; the panel's "danger"
  tab turns each on or off and says where, saved in the ini as
  `[poe2-re][danger]`), on the large map, its shapes laid on the ground (each
  point through the projection above at the terrain's height there, so
  circles show as the map's ellipses), the same as "In the world" below:
  - hostile ground effects that are a circle or a ring (the shapes seen
    live; another is logged as `ground_effect` ok false and not drawn), at
    `GroundEffect::scaled_size` of their radius, coloured by their type Id
    (cold, fire, chaos, lightning; another kind logged and drawn in red),
    fading out over their last second;
  - hostile monsters' attacks under way, read every frame within 120 cells:
    a melee swing's first damage pattern (cone, rectangle, circle or sector;
    hourglass and crescent not drawn) from the monster towards its aim,
    filling outwards until the hit; a delayed geometry hit's circle, cone or
    rectangle where it lands (monsters.md "Geometry attacks"), filling
    outwards over its wait, whole and red while it hits; any other attack a
    line to its aim and a marker there filling up until the hit; amber as it
    starts, red as it lands, fading out over 0.3 s once past its hit or
    no longer read (an attack read again, or a newer one of the same
    monster and skill, as a cast's delayed clone, takes over at once). A geometry spell being cast has its shape drawn
    where it will land from its start (monsters.md "Geometry attacks": the
    row's kinds of point; one not read keeps the line). What is under way but not drawn is logged once
    an area per monster, action and reason (`attack_skipped`), each
    geometry skill once with its shape, sizes and kinds of point
    (`geometry`); and for each skill whose hit could reach the player what
    it took (`hit_taken`, monsters.md "Damage");
  - hostile projectiles in flight (monsters.md "Projectiles"): a corridor
    their width (`Positioned.object_size`) from where each is to where it
    will be in a second, flying on as it moves now, fading out ahead;
  - the monsters' reach (off by default): a faint ring of their variety's
    maximum attack distance plus their size, flat at the terrain's height
    under the monster (each point at the terrain's height there, a ring
    that wide zig-zagged across the screen at every ledge).
  Not validated on screen yet: the melee patterns' size and orientation
  (their width, length and angle read as world units and radians, laid out
  without their offsets and rotation).
- **Zoom**: only `maybe_..::MapView::set_zoom` writes `MapView.zoom`, and
  `render_gpu` reads it as command 9 runs, after the draw returned. So our
  zoom is the game's times a factor, written before each draw and left there;
  the game's value goes back on unload (taken as the game's again whenever
  the field is not what we left).

## In the world (game/world_view.hpp)

The danger above is also drawn on the ground where it is, in the game's own
frame:

- **Where a world point is on screen**: as the game's world-anchored UI
  takes it (`entity_world_to_ui_pixels`, confirmed by code): world.md's
  `camera_world_to_screen` on the camera embedded in the in-game state's
  camera controller (`CameraController.camera`, what the UI's callers of
  `camera_world_to_screen` pass), minus `g_ui_viewport_rect`'s left and top.
  A ground point's z is minus the terrain's height there.
- **When**: before `maybe_InGameState::render_ui` (InGameState vslot 4, the
  UIRender task, list 1 current), in a scope of our own as the map's shapes
  are: under all of the game's UI (life bars, labels, panels, the map).
  Not depth-tested: walls and objects do not hide it.

## Debug drawing (what is left in the retail build)

- GEAL `DebugDrawLine/Circle/Box/Cone`, `SetDebugDrawColour/Duration`: their
  callables are `nullsub_1`: compiled out. So is
  `RenderGraph::BuildDebugUIPass`'s lambda.
- `DebugLine_Vertex/Pixel` survive in `maybe_debug_quads_render` and
  `maybe_debug_lines_render`, drawn by the UI pass from two batches of the UI
  renderer (`Draw2DImpl.debug_batch_a`/`_b`), fed by the performance overlay
  through `maybe_debug_draw_polyline`: screen-space only. There is no
  world-space (depth-tested) debug drawing left.
- The device layer (`Device::CommandBufferD3D12`) records its own commands
  and replays them into D3D12; it has no command that calls back into native
  code.

## What it means for the overlay

| Goal | Way in | Gains | Open |
|---|---|---|---|
| Marks on the game's own map | entries appended to `MapView.icons` after `MapView::draw` (above) | the game's icons (MinimapIcons atlas), its fog, clipping, on both maps | no colour of our own |
| Our own shapes on the map | a scope of our own after `MapView::draw` (in use, above) | any shape and colour, with the game's map and under the game's windows | not clipped to the corner map |
| Shapes "in the world" (paths, highlights) | the camera's projection, a scope of our own before `render_ui` (in use, "In the world") | drawn in the game's frame, in the UI pass, under the game's UI | no depth: over walls and objects |
| Depth-tested world drawing | none in the game; would mean our own D3D12 draw in the game's frame with its depth buffer | true occlusion | large: find the pass, the depth target, the command list |
| The panel (ImGui) | stays at Present | text, input, textures work | a native look would mean the game's controls (factory, .ui files) |
