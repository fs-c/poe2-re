# Rendering: the UI's 2D draw list, the map, debug drawing

Build `0x6b1d2c23`. All addresses are RVAs (image base `0x140000000`).
"confirmed" = unambiguous from the code or an RTTI name; "guess" = inferred;
**live [0x6b1d2c23]** = read in the running game (by a UI probe since
removed, or by `game/game_map.hpp`'s events), at 2560x1440.

What this is for: drawing the overlay's things with the game's own renderer
(in its frame, in its UI pass, under or over its windows as it orders them)
rather than with ImGui at Present: the game's map does (game/game_map.hpp,
drawing through game/ui_pen.hpp).

## How a frame's UI gets drawn

```
GameApp::on_frame (window thread) queues, among others,
  UIRender stage (key 0xA6AAC92D = murmur2("UIRender")):
    GameApp::ui_render_task 0x18bb8f0
      list 0 (render-to-texture UI), when any: select_list(0), its controls' scope
      select_list(1)                          the UI pass's list
      for each in g_app_listeners (0x4a4c3e8): vslot 4 (render), then vslot 5
          TheGame vslot 4 = maybe_TheGame::render_states 0x17c3dd0
            states from the first opaque one up, each state's vslot 4
              InGameState vslot 4 = maybe_InGameState::render_ui 0x11d0fe0
                maybe_UI::Controls::ControlManager::render 0x2bd97b0 (+0x2E8):
                  the scope, below; every control draws itself in vslot 47
      list index = -1                         recording outside this window writes nowhere sane
render graph (Job2):
  RenderGraph::BuildUIRenderToTexturePass::lambda_2 0x1468910: Flush(list 0)
  RenderGraph::BuildUIPass::lambda_2 0x1468760: a callback, Flush(list 1),
      then the debug quad/line batches (below)
```

- The UI renderer is a singleton, `maybe_UI::Draw2D::get` 0x13db0c0 (impl at
  `+8`, 0xEC8 bytes): command lists at impl `+0xEB0` (0) and `+0xEB8` (1),
  the current index (i32) at `+0xEC0`, the vertex buffers at `+0x1C8`, the
  current one at `+0xE90`, vertices used in it at `+0xE98`.
- `g_app_listeners` (0x4a4c3e8, a `vector<Listener*>`) is copy-on-write:
  `maybe_app_listeners_add` 0x1814980 copies it to the pending vector
  (0x4a4c408) and sets the dirty byte (0x4a4c400); the UIRender task (and
  0x18bb550, the device-init pass, slot 6) adopt the pending vector. Members:
  TheGame and two objects of `GameApp::create`. Slots: 4 render, 5 after
  render, 6 device created, and window messages (0x145b20).

### The scope

All UI drawing happens inside a scope that `ControlManager::render` opens
and closes (confirmed by code; **live [0x6b1d2c23]**: the probe's lines and
quad recorded after its command 11 did not show; inside a scope of their own,
opened the same way, they do):

1. command 10 (`maybe_UI::Draw2DCommandList::begin_scope` 0x13da980 pushes
   a 144-byte target/viewport entry; command 11 pops it);
2. `context->begin(&g_ui_brush, float2 scale)`: the draw context is at
   `g_ui_brush +0xF0` (`maybe_UI::DrawContext::vftable` 0x3b4e998, live;
   vslot 1 begin 0x2f77460, vslot 2 end 0x2f77470); the game passes the UI
   scale of mode 3, the probe 1.0 (pixels);
3. command 7, the target rect: the game records the device's rect and the
   letterbox bars, then a zero rect with byte 0 (the default); the probe only
   the latter;
4. the drawing; then `context->end()`, command 11.

`g_ui_brush` (0x4c0bc50, `maybe_ui_draw_state_init` 0x2be10f0) is the head of
that draw state: colours at +0, +4, +0xC (ARGB); `maybe_UI::Brush::update_colour_a`
0x2bcf740 / `_b` 0x2bcf800 compute +0x10 / +0x14 = gamma(+0 x +4 / +0 x +0xC,
per channel). Draws take +0x14 and +0x18 (a float, 1.0).

## The command list (UI::Draw2DCommandList)

Commands are bump-allocated by `command_arena_alloc` 0x2d370f0 (chunks of
0x40000 bytes, each entry prefixed by its size). The same arena records
`Device::CommandBuffer` commands (at `+0x138`), a lower layer.
`UI::Draw2DCommandList::Flush` 0x13d7460 (RTTI) runs each through
`UI::Draw2DCommandList::execute_command` 0x13d75e0:

| Type | Size | What | Recorded by |
|---|---|---|---|
| 0 | 24 | bind a texture (`shared_ptr` at +8); the most common command (live: 469 of 1077 in a frame) | |
| 1 | 16 | push a state (`ptr` at +8), e.g. a blend/effect | 0x2bf0a80 (1280 callers) |
| 2 | 4 | pop the state | 0x2124b0 |
| 3 | 8 | draw `+4` vertices from the vertex stream | the draw helpers below |
| 5 | 5208 | a batch (vector of 25-byte entries, inline 10) | 0x2be30b0, 0x2be31b0 |
| 6 | 24 | clip rect (i32 l, t, r, b; enabled byte), in pixels (live: the corner minimap's 0x88e, 9, 0x9f8, 0x173 before its command 9) | `maybe_UI::draw2d_pop_clip` 0x2be29b0, ... |
| 7 | 24 | a target rect (i32 x, y, w, h; byte): live 0, 0, 2560, 1440 at the start of TheGame's UI; zero with byte 0 = the default | ControlManager::render |
| 8 | 8 | a mode at renderer +0x58 (`+4`) | 82 sites |
| 9 | 72 | **custom callback**: a `std::function` at `+8`, called with the pass's `Device::CommandBuffer*` and target | `MapView::draw` |
| 10, 11 | 4 | push / pop the target scope (above) | ControlManager::render, MapView::draw |
| 13, 14 | 4 | end a scope (14: with the state stack) | |
| 15 | 24 | a rect, set by select_list | `maybe_UI::Draw2D::select_list` 0x2be1570 |

Geometry does not live in the commands: a helper takes vertices from the
vertex stream (`maybe_UI::Draw2D::alloc_vertices` 0x13db370, 40-byte
vertices, 0x3333 per buffer), writes them, then records command 3 with the
count, so commands keep order with state changes.

Vertex (40 bytes; `maybe_UI::make_vertex` 0x195ec20): `float2 pos` +0,
`float2 uv` +8, `u32` colour +0x10 (ARGB), then floats +0x14, +0x18,
+0x1C, +0x20 and a u32 +0x24. Live [0x6b1d2c23], in a frame's 3054 vertices:

- `pos` is in the target's pixels (0..2560, 0..1440 at 2560x1440; the
  camera's viewport is the same size). That the UI's BaseResolution is also
  2560 wide leaves pixels and UI units apart only at another resolution.
- Untextured fills: +0x14 = 1.0, +0x18 = 0, uv 0 (a full-screen fade at
  colour 0xff000000).
- Textured (text glyphs, sprites): +0x14 = 1.0, +0x18 = 1.0, +0x1C/+0x20 0
  or 1 by corner, +0x24 a second colour (text's: 0xff8a8a8a, 0xffc39c4f).
- `draw2d_line` fills +0x10 from the brush's +0x14 and +0x14 from its
  +0x18, the rest 0: an untextured vertex.

Helpers (confirmed by code):

- `maybe_UI::draw2d_triangle` 0x2be2b50 (3 vertices), `maybe_UI::draw2d_quad`
  0x2be2c10 (4 vertices, 6 drawn).
- `maybe_UI::draw2d_line` 0x2be1b20: a thick line as quads, with a 32-bit
  stipple mask (-1 solid): dashed lines exist natively.
- Text: `UI::Draw2DTextRendererBase::Draw` (RTTI lambdas, 0x4b1f490..) with
  the game's fonts; not traced.

## The map (MapView)

`UI::Controls::InGame::MapView::draw` 0x1a1bd70 is MapView's vslot 47 (the
control "draw yourself" slot; nullsub in Control):

1. collects the icons of the frame with `maybe_..::MapView::add_icon`
   0x1a1eb60 into the vector at **MapView+0x308**, 28 bytes each:
   `{u32 MinimapIcons row, float3 world pos, float size, u8, u8, i32}`.
   Live [0x6b1d2c23]: the position is the world's (the corner map's row-0
   icon sat at the player's Positioned world x, y); other icons size 2,
   bytes 1, 0, i32 0; the player's row 0, size 1, bytes 0, 1, i32 1. The
   vector holds the frame's icons after the draw (both maps' at UI root
   +0x808 -> +0x368 large, +0x370 corner; a hidden map keeps those of its
   last frame). The large map's are the same (live, 12 dumps over three
   areas): world positions, the player's row 0 among them; few (3 to 15:
   waypoints, transitions, NPCs, portals, i.e. points of interest, no
   monsters); most size 2, bytes 1, 0; row 3 size 1; i32 1 on the player and
   on row 836 (in Vastiri Outskirts);
2. records command 9 with the `std::function` at MapView+0x300 (the ctor's
   lambda -> `maybe_..::MapView::render_gpu` 0x1a1b940): terrain and those
   icons drawn on the GPU (`Minimap_*` shaders, POIs through 0x13efa20);
3. scope 10..14: labels and names (`show_ally_names_on_map`) as 2D quads.

### What the GPU draw does with them (live: the shader sources)

The game compiles its shaders at run time from `.hlsl` sources in its bundles;
the probe read the minimap's with `file_open_read_all` (0x261a1c0) into the
event dir's `game_files/` (not in the repo: the game's files).

- The Minimap object the draw gets (MapView+0x338) is the `MinimapVisibility`
  of world.md (InGameState+0x5A0): tile counts +0x8/+0xC, opacities +0x30
  (geometry) / +0x34 (walkability), x/y/z bases +0x48.., the visibility
  texture +0x258 ("Visibility", ping-pong copy +0x268), the CPU grid +0x2A8.
- `maybe_Minimap::render_tiles` 0x13ecdd0 renders two screen targets:
  "Projected Walkability" (Minimap_Pixel `RenderWalkability`: r walkable
  distance, **g the visibility texture's value**, b/a decay and cracks) and
  "Projected Geometry" (`RenderTiles`, the tile art). `maybe_Minimap::render`
  0x13efa20 blends them (Minimap_Blending_Pixel `BlendMinimap`):
  `visibility = saturate(g * 2)`; walkability and geometry alpha are
  multiplied by it, and `visibility * (1 - visibility) * 4` (to the 25th
  power) draws the blue "unexplored edge" where it is near 0.5.
- Then one draw per icon (Minimap_Pixel `RenderIcons`, the icon atlas):
  `alpha *= lerp(saturate(visibility_at_icon * 2), 1, ignore_visibility) *
  alpha_override`. No per-icon colour: an icon looks as its MinimapIcons row.
- Per icon entry: i32 +0x18 == 2 hidden; == 1 always drawn, unclipped,
  ignoring visibility (the player); otherwise u8 +0x14 clips it to the map
  (circle or rect) and the walkability subgraph must match; u8 +0x15
  ignores visibility. Size +0x10 is the row's pixel size (+8 on the large
  map, +0xC on the corner map). MapView::draw picks rows by Id (`MyPlayer`,
  `NPC`, `QuestObject`, `PartyMember`, `MissionTarget`, ...).
- Visibility texture writes (`minimap_visibility_render_reveal` 0x13f2eb0,
  `RenderVisibility`): `max(prev, saturate(2 * (1 - d / radius)))`; 1 when
  fully revealed, 0 on reset. The CPU grid is written beside it, not from it.

`maybe_InGameState::render_minimap` (InGameState vslot 2) prepares whichever
map is visible: UI root vslot 159 -> `+0x368` large map, `+0x370` corner
minimap (flag 0x800).

### Our marks on the game's map (game/game_map.hpp)

What the overlay does with the above, each **live [0x6b1d2c23]**:

- **Uncovered, still unexplored**: after `minimap_visibility_flush_reveals`
  0x13f2d10 (from `render_minimap`), one more `render_reveal` with its centre
  far west of the map and a huge radius, so that the texture is ~0.15
  everywhere: unexplored ground shows at `saturate(0.15 * 2)` opacity, what
  the player explored as the game draws it, and the CPU grid (what the game
  counts as explored) is untouched. Only into the texture: turning it off
  shows from the next area. Skipped while a reset, a full or a bounded reveal
  is pending (it would apply it).
- **Where a world point is on the map**: the labels' projection, from what
  `MapView::draw` leaves: `rel = world - (cx, cy, -cz)` with the centre at
  +0x328 (the players' icon positions averaged: cz is the terrain height
  there, positive up; live: 460.938 both, in town) and world z negative up as `Positioned::get_world_z`,
  i.e. minus `Terrain::TileMap::get_height_at_world` 0x2180650 of the
  world's tile map (+0x940). Not Render+0x1B0: live, a monster's reads 0
  where the terrain is not. `p = rel * M` (the 4x4 at +0x3C8, row vector)
  `* zoom (+0x394) * viewport_h * 0.0003 * 0.25`; the control's pixel =
  `origin (+0x350 + +0x358) + (p.x * viewport_w, p.y * viewport_h)`; on
  screen plus `Control::get_absolute_position` 0x2bec260 (UI units) through
  `Control::ui_rect_to_screen` 0x18d630. `g_ui_viewport_rect` 0x4bbef88
  (i32 l, t, r, b).
- **Our shapes**: after `MapView::draw` returns, in a scope of our own
  (above) inside ControlManager's: the draw context's +0xF8/+0x100 (draw
  state, scale) are saved before our begin and put back after our end,
  else the game's next draw in its scope faults (0x2f78920, reading 0x40).
  Shapes go straight into the vertex stream: `alloc_vertices` then command
  3 with the count, a non-indexed triangle list (the helpers do the same).
  Colours through the brush (+0xC, then `update_colour_b`, then +0x14), so
  that they get the game's gamma and its other brush colours.
- **The game's icons ahead of time**: after `MapView::draw` returns, the
  vector at MapView+0x308 holds the frame's icons and the GPU draw reads it
  when command 9 runs: an entry appended then is drawn (u8 +0x15 set shows
  it over the unexplored, unset dims it as the game's, i32 1 always); a
  full vector grows with the game's own `_Emplace_reallocate` 0xe80770 (as
  `add_icon` does). Of an entity the game draws already (same row, near),
  its entry gets +0x15 set instead (live: the 4 of an area's icons were all
  the game's). Icon z is the terrain height (positive up). The table:
  `dat_get_MinimapIcons_loaded(resource**)` 0x13ecd30 (a reference kept),
  resource +0x28 -> {begin, end} of 42-byte rows, the Id (wchar*) at +0;
  1244 rows. The area's points of interest are at MapView+0x428 (24-byte
  entries, +8 an object: world +0x30, icon {row, resource} +0x40), added
  with ignore-visibility set.
- **Danger** (docs/game/monsters.md; the panel's "map" tab turns each on or
  off, saved in the ini as `[poe2-re][map]`), on the large map, its shapes
  laid on the ground (each point through the projection above at the
  height of where the shape stands, so circles show as the map's ellipses):
  - hostile ground effects that are a circle or a ring (the shapes seen
    live; another is logged as `ground_effect` ok false and not drawn), at
    `GroundEffect::scaled_size` of their radius, coloured by their type Id
    (cold, fire, chaos, lightning; another kind logged and drawn in red),
    fading out over their last second;
  - hostile monsters' attacks under way, read every frame within 120 cells:
    a melee swing's first damage pattern (cone, rectangle, circle or sector;
    hourglass and crescent not drawn) from the monster towards its aim,
    filling outwards until the hit; any other attack a line to its aim and
    a marker there filling up until the hit; amber as it starts, red as it
    lands;
  - the monsters' reach (off by default): a faint ring of their variety's
    maximum attack distance plus their size.
  Not validated on screen yet: the melee patterns' size and orientation
  (their width, length and angle read as world units and radians, laid out
  without their offsets and rotation).
- **Zoom**: only `maybe_..::MapView::set_zoom` 0x1a199c0 writes +0x394, at
  creation (0.5) and from the layout's `map_properties` (`set_property`,
  vslot 10); `MapView::draw` and `render_gpu` read it, the latter as command
  9 runs, after the draw returned. So our zoom is the game's times a factor,
  written before each draw and left there; the game's value goes back on
  unload (taken as the game's again whenever the field is not what we left).

## Debug drawing (what is left in the retail build)

- GEAL `DebugDrawLine/Circle/Box/Cone`, `SetDebugDrawColour/Duration`: their
  callables are `nullsub_1`: compiled out. So is
  `RenderGraph::BuildDebugUIPass`'s lambda.
- `DebugLine_Vertex/Pixel` survive in `maybe_debug_quads_render` 0x2f14fb0 and
  `maybe_debug_lines_render` 0x2f15730, drawn by the UI pass from two batches
  of the UI renderer (+0x8, +0x10). They are fed by the performance overlay
  (0x2f13050 through `maybe_debug_draw_polyline` 0x2f16270): screen-space
  only. There is no world-space (depth-tested) debug drawing left.
- `Device::CommandBufferD3D12::CommandBufferD3D12` 0x1288a50: the device
  layer records its own commands and replays them into D3D12; it has no
  command that calls back into native code.

## What it means for the overlay

| Goal | Way in | Gains | Open |
|---|---|---|---|
| Marks on the game's own map | entries appended to MapView+0x308 after `MapView::draw` (above) | the game's icons (MinimapIcons atlas), its fog, clipping, on both maps | no colour of our own |
| Our own shapes on the map | a scope of our own after `MapView::draw` (in use, above) | any shape and colour, with the game's map and under the game's windows | not clipped to the corner map |
| Shapes "in the world" (paths, highlights) | camera-project (as now), record draw2d_* in a scope of our own from the UIRender task (live: works from a hook on TheGame's render, after it) | drawn in the game's frame (no lag against the world), in the UI pass | no depth: under walls/objects only by drawing order |
| Depth-tested world drawing | none in the game; would mean our own D3D12 draw in the game's frame with its depth buffer | true occlusion | large: find the pass, the depth target, the command list |
| The panel (ImGui) | stays at Present | text, input, textures work | a native look would mean the game's controls (factory, .ui files) |

## To check live

1. Thread: **live [0x6b1d2c23]**: the UIRender task (TheGame's render in
   it) runs on Job2 workers, a different one from frame to frame, never the
   window thread. Whether other stages (Simulation) run alongside it, and so
   whether reading entities there is safe, is open.
2. Vertices and commands of a frame: done (above).
3. Drawing after TheGame's render (a dashed frame with `draw2d_line`, a
   square with `draw2d_quad`): **live [0x6b1d2c23]**, both showed, in their
   own scope (see "The scope"), over the inventory and the Esc menu
   (recorded after the whole UI). Under the windows means drawing within
   ControlManager::render, between its layers, or after a given control's
   vslot 47, as the map's marks do.
4. MapView: done for both maps (above).
