# Control flow and game states

Build `0x6b1badc3`. Every address is an RVA (image base `0x140000000`).
Names are those in the database; `maybe_` marks a guess.

## Summary

- WinMain -> `app_main` (0x146200) -> `app_run_main_loop` (0x145560) ->
  `Engine::main_loop` (0x121d380) inside `try/catch(ExitMainLoopException)`.
- The engine (`g_engine`, 0x4c14498) runs each frame as a **Job2 stage graph**:
  named stages (`MsgProc`, `Simulation`, `UIUpdate`, `Present`, ...) with
  dependencies; code queues `std::function` tasks into a stage by the stage
  name's hash. There is no single "update everything" call: each subsystem
  queues its work into stages every frame.
- Game states live in **TheGame** (`g_the_game`, 0x4c12098; PoE 1's name): a
  stack of `shared_ptr<GameState>` and 13 slots indexed by state id. The
  in-game state is slot 4: `*(TheGame+0x90)`.
- The **area world** is a `Game::ClientGameWorld` at
  `ClientInstanceGameSession+0x2270`: the same object as `InGameState+0x290`,
  vtable `Game::ClientGameWorld::vftable` (**confirmed live [0x6b1c55aa]**; not the derived 0x35da050). Its per-tick
  simulation step (the PoE 1 `Area_Tick` equivalent) is
  `maybe_Game::GameWorld::simulate` (0x2510190), run as a task of the
  `Simulation` stage.

## Startup and exit

| RVA | Name | What |
|---|---|---|
| 0x146440 | WinMain | crash-upload / `--print-build-info-and-quit` handling, then 0x146410 -> `app_main` |
| 0x146200 | app_main | app object on the stack (ctor 0x143c20); `app_init_game` path, then `app_run_main_loop`; teardown |
| 0x143e90 | app_init_game | startup; creates states, pushes `g_game_app+0x10` (LoadingState, id 5) with `TheGame::push_state` |
| 0x13a8fe0 | Engine::init | logs `[ENGINE] Init`/`Ready`, settings (`Test Synchronous Simulation`, `Test Synchronous UI`, `Test Disable Frame Move Jobs`...), `new Engine` (0x2B0) |
| 0x1215fa0 | Engine::Engine | sets `g_engine`; builds the two stage graphs (+0x180, +0x208) |
| 0x13fd50 | GameApp::create | `new GameApp` (0x1489f0) into `g_game_app` (0x4c0e730) |
| 0x149620 | GameApp::create_states | creates the 13 states, registers them in TheGame slots |
| 0x145560 | app_run_main_loop | `if engine ready && g_engine: Engine::main_loop(g_engine)` in `try { } catch (ExitMainLoopException) {}` |
| 0x1452f0 | app_shutdown | after the loop: stops threads, deletes `g_game_app`, Steam shutdown, `CoUninitialize` |

Exit: `Engine::main_loop` ends when byte `engine+0xCA` is set (WM_QUIT seen by
the message pump) or when something throws `ExitMainLoopException` (RTTI
`.?AUExitMainLoopException@@`, TD 0x4a560a8; its throw sites were not
traced).

## The main loop and one frame

`Engine::main_loop` (0x121d380), `this = *g_engine`:

```
while (!engine->quit /* +0xCA */) {
  if (engine->device /* +0xA8 */) {
    queue_task(graph, "MsgProc", Engine::pump_messages_task)   // PeekMessage loop, 0x121ed40
    Engine::frame(engine, visible)                             // 0x121c0d0
  } else PeekMessage/Translate/Dispatch loop
}
```

`Engine::frame` (0x121c0d0):

1. dt from the clock; `engine+0xA8 -> +0x10 = dt` (double).
2. Frame listener: `engine+0xB0 -> vslot0(listener, active_graph)`; the
   listener is the app object (vtable 0x3434f30, slot0 = `app_on_frame`
   0x145590) -> `GameApp::on_frame(g_game_app, graph, dt)` (0x18bb440):
   - `tick_frame_callbacks` (0x25bf940): frame limiter + dt, then
     `g_frame_callbacks` (0x4a4b390, vslot0 = 0x1814850) calls every
     registered callback `vslot0(time, dt)` and `vslot1(time, dt)`. TheGame's
     vslot1 is `TheGame::on_frame(time, dt)`; that it is reached through
     this list is a **guess** (signature match; no other caller found).
   - queues `UIRender`, `PrePresent` and `MsgProc` tasks.
3. Queues `PreRender`, then the render setup (0x13aff00 queues most render
   stages: `BeginRender`, `Entity2::*`, `Physics::*`, `Particle*`,
   `Doodad*`, `Trail*`, `TextureUpdate`, ...), then `Present`.
4. Runs the graph (0x11f7a70 twice, wait 0x11f7b20), sleeps 50 ms when not
   visible, flips the active graph (`engine+0x298` = `+0x208` if byte
   `+0x290` else `+0x180`).

### Job2 stage graph

- `Job2::Graph::add_stage` (0x11f76d0): `(graph, string_view name, flag, flag, deps)`.
- `Job2::Graph::queue_task` (0x11f7990): `(graph, u32 stage_key, task)`;
  `task` = `{u16 kind, i32, std::function<void()>}` (0x48 bytes).
- `stage_key = murmur2_hash32(name, len, 0xC58F1A7B)` (0x25792d0; MurmurHash2,
  m = 0x5bd1e995). Matches 84 of the immediates passed to `queue_task`.

Stage order (from the dependencies in `Engine::Engine`; partial):
`START -> MsgProc -> GamepadUpdate / BeginInterpolate -> ... ->
PlayerInputUpdate -> TutorialsUpdate -> UIUpdate -> PreUIRender -> UIRender
-> PostUIRender`, `PreRender -> Simulation -> PostSimulation ->
DoodadLayerUpdate`, ..., `PrePresent -> Present`.

Who queues into which stage (by `queue_task` call sites):

| Stage | Queued by |
|---|---|
| MsgProc | Engine::main_loop, GameApp::on_frame |
| Simulation | Game::ClientGameWorld::FrameMoveSimulation (0x18c2f70) |
| BeginInterpolate, PreCameraUpdate, ShipMotionSnapshot, OtherFrameMove, PostSimulation, DoodadLayerUpdate, PostInterpolate, PostPlayerInterpolate | Game::ClientGameWorld::FrameMoveInterpolate (0x18c35b0) |
| CameraUpdate, PlayerInputUpdate, PostPlayerInterpolate, TutorialsUpdate, UIUpdate, Upload | States::InGameState::OnFrameNormal (0x11ce830) |
| PostInterpolate | Sessions::ClientInstanceGameSession::OnFrame (0x24fe770) |
| UIRender, PrePresent | GameApp::on_frame |
| PreRender, Present | Engine::frame |

### Threads

- The window thread runs `Engine::main_loop`, the message pump task, the
  frame listener, TheGame and the states' `OnFrame` (which only *queue* work).
- Stage tasks run on the Job2 workers when the graph runs. The engine settings
  `Test Synchronous Simulation` / `Test Synchronous UI` (logged by
  `Engine::init`) suggest that Simulation and UI run off the main thread by
  default (**guess**, not traced into the scheduler).
- `app_on_frame` signals a thread owned by the app object (`app+0xD8`,
  0x11f0ac0); not identified.

## TheGame: the state machine

`TheGame::get` (0x133fe0) returns `shared_ptr<TheGame>` and creates it on first
use (0x148 bytes, vtable `TheGame::vftable` 0x34347e8). Unique AOB at the
global load: `48 39 2D ?? ?? ?? ?? 0F 85 ?? ?? ?? ?? B9 48 01 00 00`
(RIP-relative at +3, instruction length 7 -> `g_the_game` 0x4c12098).

Layout: see the C block. The stack is a `vector<shared_ptr<GameState>>`
(+0x10, top = end - 0x10); `+0x28` is a copy used while iterating, re-synced
from +0x10 by `TheGame::end_iteration` when `+0x48` was set during an
iteration (`+0x40` counts nested iterations). Same scheme as PoE 1.

TheGame vtable: slot1 `TheGame::on_frame` (0x17c3710), slots 2-4 top-down
dispatch until a state blocks (state bytes +0x20B / +0x20C), 6/7 bottom-up
calls of state vslot6/7, slot8 `maybe_TheGame::handle_input` (0x17c4180,
state vslot8, stops at state vslot13 true).

State changes:

| RVA | Name | What |
|---|---|---|
| 0x17c33c0 | TheGame::push_state(tg, shared_ptr*, deferred) | replace the top: top vslot10 (Deactivated), push, new vslot9 (Activated). deferred: queued in the deque +0x120 |
| 0x17c2ea0 | TheGame::push_overlay_state(tg, shared_ptr*) | push over the top without closing it (top vslot11), new vslot9 |
| 0x17c2f80 | TheGame::pop_states(tg, count, deferred) | pop count states (top vslot10 ...) |
| 0x17c3710 | TheGame::on_frame(tg, time, dt) | apply deferred push/pop (deque +0x120, op 0 = pop, 1 = push), then states' vslot1 OnFrame from the top down, stopping after a state with byte +0x20A set |

A state's id byte is `state+0x209`; its slot is `TheGame+0x50+id*0x10`
(written by `GameApp::create_states`). `state+0x208` is a dword written by
each ctor (bytes: +0x208 ?, +0x209 id, +0x20A opaque for OnFrame, +0x20B
blocks input).

| id | TheGame+ | GameApp+ | State | vtable | ctor | how named |
|---|---|---|---|---|---|---|
| 0 | 0x50 | 0x58 | maybe AreaLoadingState (loading screen between areas) | 0x390d510 | 0x17c58c0 | `LoadingState/AreaLoadingScreen.ui` |
| 1 | 0x60 | 0xD8 | maybe ChangePasswordState | 0x364b730 | 0x1058820 | `ChangePasswordScreen.ui` |
| 2 | 0x70 | 0xB8 | ? | 0x390d6f0 | 0x17c46c0 | - |
| 3 | 0x80 | 0x48 | EscapeState (Esc menu) | 0x364b9c0 | 0x104d7f0 | `EscapeStateRoot`, RTTI |
| 4 | 0x90 | 0x30 | **InGameState** | 0x3662840 | 0x11c9910 | RTTI lambdas |
| 5 | 0xA0 | 0x10 | maybe LoadingState (startup, first pushed) | 0x390be20 | 0x17c7d00 | `LoadingScreen.ui`, `GGG.bk2` |
| 6 | 0xB0 | 0x78 | LoginState | 0x364aa38 | 0x1079550 | RTTI (Activated in slot9) |
| 7 | 0xC0 | 0x20 | PreGameState | 0x364c888 | 0x108d250 | RTTI (OnFrame in slot1) |
| 8 | 0xD0 | 0x98 | CreateCharacterState | 0x364b250 | 0x1059c90 | `CreateCharacterScreen.ui` |
| 9 | 0xE0 | 0x88 | SelectCharacterState | 0x3652988 | 0x10aec60 | `character_selection_panel_*` |
| 10 | 0xF0 | 0xA8 | maybe DeleteCharacterState | 0x364b490 | 0x1068b80 | `DeleteCharacterScreen.ui` |
| 11 | 0x100 | 0x68 | WaitingState | 0x390c020 | inline in create_states | `WaitingState.ui` |
| 12 | 0x110 | 0xC8 | ? (InGameState vslot52 0x11d9980 pushes it as an overlay) | 0x364b2d0 | 0x104c970 | - |

GameState vtable slots (from TheGame's calls and the RTTI-named ones):
0 dtor, 1 `OnFrame(int64 time, float dt)` (`OnFrameNormal@InGameState` has the
same `(_J, M)` signature), 6/7 called bottom-up by TheGame vslot6/7, 8
`HandleMessage`, 9 `Activated`, 10 `Deactivated`, 11 covered by an overlay,
13 blocks-input predicate.

Reading the current state live: `tg = *g_the_game`; top =
`*(*(tg+0x18) - 0x10)`; its id = `*(u8*)(top+0x209)`. In game iff the
InGameState (`*(tg+0x90)`) is on the stack (top is InGameState, or
EscapeState / AreaLoadingState over it).

## InGameState

`States::InGameState` (0xB40 bytes; ctor 0x11c9910, vtable 0x3662840).

| RVA | Name | What |
|---|---|---|
| 0x11cd660 | InGameState::OnFrame (vslot1) | -> frame_update |
| 0x11cdaf0 | InGameState::frame_update | time (+0x490 double s, +0x488 ms); polls async world-creation futures (deque +0x538); `OnFrameNormal` when connected, else 0x11ce2d0; `end_area_loading` |
| 0x11ce830 | InGameState::OnFrameNormal | `Sessions::ClientInstanceGameSession::OnFrame(*(session_from_handle(0)+0x1A8), *(g_engine+0x298), time)`; queues CameraUpdate, PlayerInputUpdate, UIUpdate, ...; abnormal disconnect -> pop states |
| 0x11d1590 | InGameState::ConnectToInstance (vslot35) | area change: -> begin_area_loading |
| 0x11d7fc0 | InGameState::get_ui (vslot17) | UI root `+0x308` when byte `+0x318` (named by the UI agent) |
| 0x11d7490 | maybe InGameState::create_world | `new` 0x1D30 world (ctor 0xd32a80) |

Fields found (offset: meaning, how known):
- +0x2F0, +0x2F8: two UI objects (looped over with vslot15); +0x300: UI
  object (vslot `get_x` 0x11d7fe0); +0x308: UI root; +0x318: UI-ready byte
  (getters 0x11d7fc0/0x11d7fe0; confirmed by code).
- +0x488 (i32 ms), +0x490 (double s): in-game clock (frame_update; confirmed).
- +0x4A8: object pointer (loading-related; `end_area_loading` runs while it is
  null, or when +0x4B0 and `*(+0x4A8)+0xE8` are set; meaning a guess).
- +0x538: deque of pending async tasks (world creation futures; confirmed
  shape, meaning a guess).

The session and the world: `OnFrameNormal` gets the session with
`session_from_handle(0)` (0x1343c0, named by the session agent) and passes
`session+0x1A8` (the `ClientInstanceGameSession`) to its `OnFrame`
(0x24fe770). That reads the area world at **`ClientInstanceGameSession+0x2270`**
and calls `maybe_Game::GameWorld::frame_move(world, graph, dt)` on it.

## The area tick (PoE 1 Area_Tick)

```
InGameState::OnFrameNormal (window thread)
  Sessions::ClientInstanceGameSession::OnFrame(session, graph, time)        0x24fe770
    maybe_Game::GameWorld::frame_move(world = session+0x2270, graph, dt) 0x250fdd0
      per due server tick: world->vslot129 = ClientGameWorld::FrameMoveSimulation(graph, dt)  0x18c2f70
                             queue_task(graph, "Simulation", lambda{world, dt})
      then                 world->vslot130 = ClientGameWorld::FrameMoveInterpolate(graph, ...) 0x18c35b0
Simulation stage (Job2 task, do_call 0x18eb0b0)
  maybe_Game::GameWorld::simulate(world, float dt)                       0x2510190
```

- `maybe_Game::GameWorld::frame_move` (0x250fdd0): when `world+0x68C` (byte) is 0,
  one simulate + interpolate per frame; else it plays queued server ticks
  (deque at +0x6F0: map +0x6F0, size +0x6F8, first +0x700, count +0x708;
  each element points to an i32 tick length in ms), accumulating dt in
  +0x6C0 with a catch-up speed +0x6C4 (1.01, 1.5, 2, 5 when 1, 2, 30, 60
  ticks behind), one `FrameMoveSimulation` per tick.
- `maybe_Game::GameWorld::simulate` (0x2510190) `(world, float dt in xmm1)`: sets
  byte +0x8A2, applies queued server events (0x2513fb0, ordered by their
  tick fields), calls 0x2517160 on +0x740; **dt is forced to 0 when byte
  `+0x8C0` is set (paused)**, as PoE 1's Area_Tick did. Unique AOB from its
  third instruction on: `C6 81 A2 08 00 00 01 48 8B F9 40 38 B1 8C 06 00 00`
  (at +0x22; entry = hit - 0x22).
- Hooking for an auto-player: `simulate` runs on a Job2 worker (guess, see
  Threads) once per server tick (possibly several per frame, or none);
  `InGameState::OnFrameNormal` (0x11ce830) and
  `Sessions::ClientInstanceGameSession::OnFrame` run once per frame on the window
  thread while in game and connected. A per-frame, main-thread tick that sees
  a consistent world is better placed at `OnFrameNormal` (before or after the
  session call); a per-simulation-tick hook at `simulate`. Do not change
  TheGame's stack from a Simulation task.

Classes: `Game::ClientGameWorld` (RTTI lambdas of `FrameMoveSimulation`,
`FrameMoveInterpolate`, `GenerateGameWorld` 0x18becb0, `FadeToBlack`,
`QueueObjectModification`, `ApplyTMOs`); its vtable 0x3920708 (ctor
0x18c1ab0, named by the world agent) is overwritten by the derived vtable
0x35da050 (ctor 0xd32a80, object 0x1D30 bytes). `frame_move` and
`simulate` live with other 0x25xxxxx code taking the same object; they are
probably `Game::GameWorld` methods (the base; **guess**).

## Area loading / area change

- Start: `InGameState::ConnectToInstance` (0x11d1590, on a new instance
  connection) -> `InGameState::begin_area_loading` (0x11da4d0): pops
  EscapeState if it is on top, pushes AreaLoadingState (TheGame slot 0) over
  InGameState with `push_overlay_state`. The world is then created (sync,
  0x11d7490, or async through a future, 0x11d7510, both `new` 0x1D30 +
  ctor 0xd32a80; from 0x11d6be0 which reads `Data/Balance/Acts.dat`).
- End: `InGameState::frame_update` -> `InGameState::end_area_loading`
  (0x11da980): when the top is AreaLoadingState and its +0xF58 object is not
  busy, `pop_states(1)`; logs `[LOADING SCREEN] (...) Duration = ... seconds`
  in AreaLoadingState's code.
- Live test: top state id 0 = loading screen; id 4 = in game.

## Compared with PoE 1 (poe-re)

| | PoE 1 | PoE 2 |
|---|---|---|
| TheGame | `GetOrCreateTheGame`, 0x138 bytes, AOB `48 39 2D .. 0F 85 .. B9 38 01 00 00` | `TheGame::get`, 0x148 bytes, same AOB with `B9 48 01 00 00` |
| state slots | +0x50, 12 x 0x10 | +0x50, 13 x 0x10 (id at state+0x209) |
| stack | +0x10 primary, +0x28 copy, +0x40 counter, +0x48 dirty | same |
| in-game state | slot 4 = GameStateController, `+0xBE8` -> InGameState | slot 4 (+0x90) is the InGameState itself |
| push/pop | PushGameState replaces top (vslot +0x50 then +0x48); PopGameState(tg, count, deferred) | same (`push_state`, `pop_states`); `push_overlay_state` is the "append + Open" the Esc menu needed |
| area tick | `Area_Tick(Area*, float dt)` from a worker queue, paused -> dt 0 | `maybe_Game::GameWorld::simulate(world, dt)` as a Simulation-stage Job2 task, paused (+0x8C0) -> dt 0 |
| area object | InGameState -> area instance | session (`+0x1A8` of the session object) -> world at `+0x2270` |

## Open questions / to confirm live

1. Read `*g_the_game` (via the AOB above): stack size `(+0x18 - +0x10)/0x10`,
   top id `*(u8*)(top+0x209)` at login, character select, loading, in game,
   with the Esc menu open. Check the id table (especially 0, 2, 5, 11, 12).
2. `*(TheGame+0x90)` vtable == `0x3662840 + image_base` (InGameState).
3. World: `w = *(ClientInstanceGameSession + 0x2270)` **confirmed live [0x6b1c55aa]**: `== *(InGameState+0x290)`,
   vtable `Game::ClientGameWorld::vftable`; byte `w+0x8C0` is 1 with the game paused.
4. Thread of `maybe_Game::GameWorld::simulate` and of `InGameState::OnFrameNormal`
   (log `GetCurrentThreadId()` from both hooks); how many `simulate` calls per
   frame.
5. Whether TheGame is in `g_frame_callbacks` (0x4a4b390): read its second
   vector (`+0x58..+0x60`) and look for `g_the_game`.
6. Names of states 2 and 12; what `ExitMainLoopException` is thrown by.
7. `GameApp` and `Engine` are our names (from `[ENGINE]` logs / no RTTI);
   `TheGame` is PoE 1's community name.

The layouts are in [re/types.h](../../re/types.h), the source of truth for types.
