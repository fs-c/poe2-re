# The game: a map

What we know about `PathOfExileSteam.exe`, by subsystem: how the pieces fit together, what was confirmed live, what is open. Names are the database's (`re/symbols.json`), types and fields `re/types.h`'s (`Struct.field`); neither addresses nor offsets are repeated here, since every patch moves them and the names are carried over (docs/reversing.md "What goes where"). Facts checked in the running game say so: **confirmed live [build]**.

| File | Subsystem |
|---|---|
| [control-flow.md](control-flow.md) | WinMain, the main loop, threads, the game state machine, the per-frame area update |
| [entities.md](entities.md) | GameObject, the component registry and lookup, the entity lists, the local player |
| [world.md](world.md) | Terrain and the walkable grid, coordinates, Positioned/Render/Pathfinding, the camera |
| [data.md](data.md) | Resources, `.dat` tables, the file system, stats |
| [actions.md](actions.md) | Input to action to packet, Actor, skills in use, the network session |
| [ui.md](ui.md) | UI controls, the UI root, panels, UI to screen coordinates |
| [rendering.md](rendering.md) | The UI's 2D draw list, how a frame's UI is drawn, the map's draw, what is left of debug drawing |
| [character.md](character.md) | Life pools, buffs, items and inventories, skills, the Player component |
| [monsters.md](monsters.md) | Monsters' actions (the action classes, when and where they hit), what a monster is (varieties, reach, skills, hostility), ground effects and projectiles |

## The binary

- MSVC x64, not packed, with a full `.pdata`. IDA finds 255,070 functions; 18,377 of them match FLIRT library signatures.
- Third-party code linked in:
  - Oodle (bundle decompression)
  - exprtk (2,713 strings; expression evaluation, probably for stat/description formulas)
  - FreeType
  - libcurl
  - zlib 1.2.8
  - FidelityFX (FSR), Intel XeSS, NVIDIA Streamline (DLSS, Reflex)
  - a SPIR-V reader
- Imported:
  - Rendering: d3d11, d3d12, dxgi, vulkan-1
  - Audio and video: fmod and fmodstudio for audio, bink2w64 for video
  - Platforms: steam_api64, EOSSDK (Epic Online Services), the Xbox GDK thunks (gamepad/XUser)
- In the guest the game renders with D3D12. Vulkan is the other backend (`Device::LoadD3D12`/`Device::LoadVulkan`).
- Source paths leak only for Oodle and for two engine files: `F:\buildslave\build\poe2_production\source\shared\Engine\Resource\FontResource*.cpp`. There are no `__FILE__`/`__FUNCTION__` strings to name game functions mechanically.

## What RTTI gives (and does not)

The game is built so that its own classes carry no RTTI.

- RTTI exists only where the compiler forces it: exception types, `std::function` targets, lambdas, and the template arguments of those.
  - That covers 6,336 type descriptors and 5,591 vtables named by IDA; 2,684 of those vtables are exprtk's.
  - Game classes like the entity, its components or UI controls have vtables without names.
- The template arguments still leak a vocabulary of about 700 game type names, a guide to what exists and what it is called. Examples:
  - Entities: `Game::GameObject`, `Game::GameObjectType`, `Game::GameWorld`
  - Components: `Game::Components::{Life, Positioned, Render, Player, NPC, ...}`
  - Data and sessions: `Loaders::<Table>` (.dat loaders), `Sessions::ClientInstanceGameSession`
  - Network and actions: `Network::SimulationEventPacket`, `Actions::{Action, StandardAction}`
  - Character: `Skills::ActiveSkillInstance`, `Stats::StatContainer`, `Buffs::BuffInstance`, `Items::{Item, Inventory, InventorySet}`
  - World and input: `Terrain::ClientTileMap`, `Game::Input::ActionQueue`
  - Engine: `Job2::{Job, Graph}` (job system), `Renderer::RenderGraph::*`
- There are no `.map`/PDB leftovers.

## Strings that name things

Strings are what name code mechanically in this binary.

| Strings | Count | What they lead to |
|---|---|---|
| `Data/Balance/<Table>.dat` (UTF-16) | 874 | Each table's accessor; see data.md |
| `Metadata/...` | ~1000 | Entity types (`Metadata/Monsters/...`), UI layouts (`Metadata/UI/InGameState/EscapeMenu.ui`) |
| Component names as plain strings (`"Positioned"`, `"Life"`, `"Render"`, `"Actor"`, `"WorldItem"`, ...) | | The component registry; see entities.md |
| `UI::Controls::InGame::<Class>` | | UI classes; see ui.md |
| ``GEAL::`anonymous-namespace'::<Builtin>`` | 244 | Builtins of GEAL, the area/cutscene script language: each builtin's argument check throws `GEAL::ParseError` naming it |

## How to reach things

Everything an auto-player reads hangs off two globals. The fields named here
are `re/types.h`'s; `include/game/offsets.hpp` has what the overlay reads of
them.

```
g_the_game (TheGame::get)                                  control-flow.md
  TheGame.stack_*: the state stack (as PoE 1); TheGame.slots: 13 states by id
  TheGame.slots[4]: InGameState (States::InGameState::vftable)
     .world: ClientGameWorld (Game::ClientGameWorld::vftable); .world_loading while an area loads
        .local_players_*: the local players (local co-op: one each)       entities.md
        the EntityManager in it (world_get_entity_manager): map_a, map_b, id -> GameObject*
        .tile_map: ClientTileMap, 4 nibble layers of the walk/line-of-sight grid   world.md
     .ui_root: the UI root (UserInterface_MouseAndKeyboard on PC, UiRoot)         ui.md
     .camera_controller: CameraController, .camera (world -> screen)              world.md
g_session_holder (session_holder_get)                      actions.md
  SessionHolder.game_session: Sessions::ClientInstanceGameSession (.new_game_session: null in an area)
     .instance_sessions_*: a Sessions::ClientInstanceSession per local player
        Sessions::ClientInstanceSession::use_skill: move, skill, interaction -> packet 0x1B7
        .local_player_component, .local_actor: the player entity's ClientPlayer, ClientActor
        .inventories: Items::InventorySet, the player's inventories       character.md
     .world: the world the per-frame tick runs, the InGameState's

GameObject (Game::GameObject::vftable)                      entities.md
  .type_res: Resource (.path the metadata path, .data the GameObjectType: component name -> index)
  .components_*    .world    .id    .positioned
  components: Life (pools), Buffs, Stats (stat id = Stats.dat row + 1), Actor
  (current action, skills), Player, Positioned, Render, ...
```

**Confirmed live [0x6b1c55aa]**, every link above (`tools/deploy.sh capture`,
in an area, paused and moving, and in town; 17 of 17 checks). The readings
are in the fields' comments in `re/types.h` and in the docs named above;
what they settled:

- The world the game session ticks is the in-game state's.
- The game session is `SessionHolder.game_session`, not `.new_game_session`
  as the code that creates it suggested.
- The player's components are client subclasses where one exists
  (`ClientPlayer`, `ClientActor`, `ClientInternalStats`); its 13 components:
  Positioned, Stats, Pathfinding, Buffs, Life, Animated, Player, PlayerClass,
  Inventories, Actor, Render, Targetable, BuffOrbs. Life, mana and ES matched
  the game; stats are three containers deep (data.md).
- `EntityManager.map_a` is everything active (the player, its effects, other
  players, the town's portal), `map_b` the area's doodads, as PoE 1's
  awake/sleeping.
- At rest the player's world position is its grid cell's centre (world.md).
- The camera projects the player to x centred, y 52 px above centre on
  2560x1440; with a side panel open the view shifts (x = 836 with the
  inventory open), with both open it is centred again. `Render.z` goes into
  the projection as stored (world.md).
- The UI root's open side panels and named panels (inventory, stash,
  character panel, passive tree, the vendor's window) were found live
  (`UiRoot`, ui.md).

`tools/deploy.sh capture` (`src/game/capture.cpp`) checks this map against
the running game: the overlay walks the chains above and writes one
`capture` event per check (globals, the_game, in_game_state, sessions,
local_player, components, life, positioned, player, actor, buffs, stats,
camera, tile_map, entities, ui, inventories), each with what it read and
`ok`. Run it after a patch (once `include/game/offsets.hpp` is of the new
build) and whenever a doc's claim is in doubt. Still to capture: buffs (none
were on). Actions are too short to capture: the overlay logs an `action`
event whenever the player's action changes (`src/game/scene.cpp`), so
playing normally records them.

## What is not looked at yet

- quests, and areas beyond WorldAreas
- trade, stash tabs, crafting
- the passive tree (beyond its panel)
- the client's pathfinder internals (its entry point is found, world.md)
- audio
- whether `use_skill` may be called from the overlay's thread or must run on
  the game's (actions.md)
