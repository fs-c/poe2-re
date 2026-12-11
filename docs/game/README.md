# The game: a map

What we know about `PathOfExileSteam.exe` (build `0x6b1badc3`), by subsystem. Each file says how its facts are known (`confirmed`/`guess`) and what to check live. RVAs are relative to image base `0x140000000`.

| File | Subsystem |
|---|---|
| [control-flow.md](control-flow.md) | WinMain, the main loop, threads, the game state machine, the per-frame area update |
| [entities.md](entities.md) | GameObject, the component registry and lookup, the entity lists, the local player |
| [world.md](world.md) | Terrain and the walkable grid, coordinates, Positioned/Render/Pathfinding, the camera |
| [data.md](data.md) | Resources, `.dat` tables, the file system, stats |
| [actions.md](actions.md) | Input to action to packet, Actor, skills in use, the network session |
| [ui.md](ui.md) | UI controls, the UI root, panels, UI to screen coordinates |
| [character.md](character.md) | Life pools, buffs, items and inventories, skills, the Player component |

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

Everything an auto-player reads hangs off two globals. All of it is from the
code; the live checks are listed in each file.

```
g_the_game (0x4c12098; TheGame::get 0x133fe0)            control-flow.md
  +0x10..0x20  state stack (as PoE 1)    +0x50  13 state slots, 16 bytes each
  +0x90        InGameState (slot 4, vtable 0x3662840)
     +0x290    ClientGameWorld (vtable 0x3920708; +0x4F8 while an area loads)   world.md, entities.md
        +0x5D0   vector<GameObject*> local players (local co-op: one per player)
        +0x740   EntityManager: two std::map<u32 id, GameObject*> at +0x10, +0x20
        +0x940   ClientTileMap: 4 nibble layers of the walk/line-of-sight grid
     +0x308    UI root (UserInterface_MouseAndKeyboard on PC)    ui.md
     +0x328    CameraController; Camera embedded at +0xA0 (world -> screen)
g_session_holder (0x4c120b0)                              actions.md
  +0x348       Sessions::ClientInstanceGameSession
     +0x48     vector of Sessions::ClientInstanceSession, one per local player
                 use_skill (0x24eae00): move, skill, interaction -> packet 0x1B7
                 +0x1B8 Items::InventorySet (the player's inventories)     character.md
     +0x2270   a world too (vtable 0x35da050), the one the per-frame tick runs

GameObject (0x280 bytes, vtable 0x3a7f338)                entities.md
  +0x08 type resource (+0x08 metadata path, +0x28 GameObjectType: component name -> index)
  +0x10 components    +0x78 world    +0x88 id    +0x98 Positioned
  components: Life (pools), Buffs, Stats (stat id = Stats.dat row + 1), Actor
  (current action; skills at +0x9E0), Player, Positioned, Render, ...
```

Not settled yet: the two worlds.
- The world the in-game state holds (`+0x290`, vtable `0x3920708`) and the one the game session ticks (`+0x2270`, vtable `0x35da050`) have vtables that share 77 of 80 slots.
- The `0x35da050` one is built by `0xd32a80`, which `maybe_States::InGameState::create_world` calls.
- Whether the two pointers are the same object, or a world and its derived counterpart, is one live read away: compare the two pointers.

## What this says about scope

The foundation an auto-player needs is in reach, and mostly in the same shape
as PoE 1. Measured against what poe-re does:

- **Seeing the world:**
  - entities with their components, life/mana/ES and buffs
  - the walkable grid and line of sight, positions, and the camera's world → screen
  
  These are all found. The component getter is byte-identical to PoE 1's AOB.
- **Acting:**
  - one game function sends every move, skill and interaction (`use_skill`), so input need not be simulated
  - the Actor component says whether the player is idle, moving or casting
  
  What isn't known yet: the meaning of its flag arguments, and whether it may be called from the overlay's thread, or must be called from the game's (the per-frame Simulation stage of the Job2 graph is the place to hook a tick).
- **Knowing the game's data:**
  - all 871 `.dat` tables are reachable by name, with a script that names their code on every build
  - stats are readable by id
- **UI:**
  - the control tree, the visible flag and UI → pixel coordinates are found
  - which panel is the inventory or the stash, and the hovered item, are not yet
- **Not looked at:**
  - quests and areas beyond WorldAreas
  - trade, stash tabs, crafting
  - the passive tree
  - the client's pathfinder internals (its entry point is found)
  - audio and rendering beyond the camera

The next step is live: one overlay build that reads the chains above and
logs them (the "to confirm live" lists), before code is built on them.

## Engine facts so far

- **Resources:** every file-backed resource goes through one manager.
  - `resource_manager` (`0x2621ec0`) returns the singleton `g_resource_manager` (`0x4d54ba0`).
  - Each resource type has its own get-or-create (`resource_get_or_create_Mods`, `0x1705d0`) over one 16-shard cache keyed by `murmur_hash64a` of the UTF-16 path. A resource is refcounted at `+0x3c` and stamped with an epoch at `+0x38`.
  - A `.dat` table's accessor is a small function: `resource_manager()`, then a typed get-or-create on the table's path (`dat_get_Mods`, `0x14f840`). data.md has the per-table pattern. `tools/ida/mechanical.py` names these pieces for every table (871 tables, 3061 functions) on every build.
