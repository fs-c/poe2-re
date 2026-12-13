# Control flow and game states

Names are the database's (re/symbols.json), types and fields re/types.h's; neither the
addresses nor the offsets are repeated here. "confirmed" = unambiguous from the code;
"guess" = inferred; **confirmed live [build]** = read in the running game.

How to reach TheGame, the in-game state and the world from the globals is in
[README.md "How to reach things"](README.md#how-to-reach-things). `Engine` (named
by its `[ENGINE]` logs) and `GameApp` are our names (no RTTI), `TheGame` is PoE
1's community name.

## Startup and exit

`WinMain` -> `app_main`, which builds the app object on its stack and runs:

1. `app_init_game`: `Engine::init` (`Engine::Engine` sets `g_engine` and builds the
   two stage graphs), `GameApp::create` (`g_game_app`), `GameApp::create_states`
   (the 13 states, registered in `TheGame.slots`), then pushes the startup
   `GameApp.loading` state with `TheGame::push_state`.
2. `app_run_main_loop`: `Engine::main_loop(*g_engine)` inside
   `try { } catch (ExitMainLoopException) {}`.
3. `app_shutdown`.

The loop ends when `Engine.quit` is set (WM_QUIT seen by the message pump) or
when something throws `ExitMainLoopException` (its throw sites were not traced).

## The main loop and one frame

Each pass of `Engine::main_loop` (window thread) queues the message pump
(`Engine::pump_messages_task`) into the `MsgProc` stage and runs `Engine::frame`
(without `Engine.device` it pumps messages itself). `Engine::frame`:

1. Puts dt where `Engine.device` keeps it.
2. Calls the frame listener `Engine.frame_listener`, the app object, whose
   vslot0 `app_on_frame` runs `GameApp::on_frame(g_game_app, graph, dt)`:
   - `tick_frame_callbacks`: frame limiter and dt, then `frame_callbacks_run`
     calls every callback in `g_frame_callbacks`. `TheGame::on_frame` is
     reached through this list (**guess**: signature match, no other caller
     found);
   - queues `UIRender`, `PrePresent` and `MsgProc` tasks.
3. Queues `PreRender`, then `render_queue_stages` (most render stages:
   `BeginRender`, `Entity2::*`, `Physics::*`, `Particle*`, `Doodad*`, `Trail*`,
   `TextureUpdate`, ...), then `Present`.
4. Runs the graph (`maybe_Job2::Graph::run_stage`, `maybe_Job2::Graph::wait_stage`),
   sleeps 50 ms when not visible, and flips `Engine.active_graph` between
   `graph_a` and `graph_b`.

There is no single "update everything" call: the window thread only *queues*
work, and each subsystem queues its tasks into named stages every frame.

### Job2 stage graph

A stage is added by name with its dependencies (`Job2::Graph::add_stage`); code
queues `std::function` tasks into a stage by the stage name's hash
(`Job2::Graph::queue_task`, key = `murmur2_hash32(name, len, 0xC58F1A7B)`;
matches 84 of the keys passed to `queue_task`).

Stage order (from the dependencies in `Engine::Engine`; partial):
`START -> MsgProc -> GamepadUpdate / BeginInterpolate -> ... ->
PlayerInputUpdate -> TutorialsUpdate -> UIUpdate -> PreUIRender -> UIRender
-> PostUIRender`, `PreRender -> Simulation -> PostSimulation ->
DoodadLayerUpdate`, ..., `PrePresent -> Present`.

Who queues into which stage (by `queue_task` call sites):

| Stage | Queued by |
|---|---|
| MsgProc | `Engine::main_loop`, `GameApp::on_frame` |
| Simulation | `Game::ClientGameWorld::FrameMoveSimulation` |
| BeginInterpolate, PreCameraUpdate, ShipMotionSnapshot, OtherFrameMove, PostSimulation, DoodadLayerUpdate, PostInterpolate, PostPlayerInterpolate | `Game::ClientGameWorld::FrameMoveInterpolate` |
| CameraUpdate, PlayerInputUpdate, PostPlayerInterpolate, TutorialsUpdate, UIUpdate, Upload | `States::InGameState::OnFrameNormal` |
| PostInterpolate | `Sessions::ClientInstanceGameSession::OnFrame` |
| UIRender, PrePresent | `GameApp::on_frame` |
| PreRender, Present | `Engine::frame` |

### Threads

- The window thread runs `Engine::main_loop`, the message pump task, the frame
  listener, TheGame and the states' `OnFrame` (which only queue work).
- Stage tasks run on the Job2 workers when the graph runs. The engine settings
  `Test Synchronous Simulation` / `Test Synchronous UI` (logged by
  `Engine::init`) suggest that Simulation and UI run off the main thread by
  default (**guess**, not traced into the scheduler).

## TheGame: the state machine

`TheGame::get` creates `g_the_game` on first use; the overlay finds the global
by `kTheGameAob` at that load (include/game/offsets.hpp). The state stack is a
`vector<shared_ptr<GameState>>` (`TheGame.stack_begin`, top = last), iterated
through a copy (`iter_begin`) that is re-synced when `dirty` was set during an
iteration (`iterating` counts nesting); same scheme as PoE 1. Every state also
has a fixed slot, `TheGame.slots[GameState.id]`.

Dispatch, through `TheGame::vftable`: `TheGame::on_frame` first applies the
deferred push/pop requests (`TheGame.pending`), then calls the states' `OnFrame`
(GameState vslot1) from the top down, stopping below a state with
`GameState.opaque_frame`; input goes top-down too
(`maybe_TheGame::handle_input`), stopping at a state that handles it or
`blocks_input`.

State changes: `TheGame::push_state` replaces the top (Deactivated, push,
Activated); `TheGame::push_overlay_state` pushes over the top without closing it
(the "append + Open" PoE 1 lacked); `TheGame::pop_states(count, deferred)`.
`TheGame::is_on_stack` tells whether a state is stacked.

The states (id = slot; classes as the vtables are named, `maybe_` from the UI
files they load):

| id | State |
|---|---|
| 0 | `maybe_States::AreaLoadingState`: the loading screen between areas |
| 1 | `maybe_States::ChangePasswordState` |
| 2 | `maybe_States::UnknownState2` (open) |
| 3 | `States::EscapeState`: the Esc menu |
| 4 | `States::InGameState` |
| 5 | `maybe_States::LoadingState`: startup, the first state pushed |
| 6 | `States::LoginState` |
| 7 | `States::PreGameState` |
| 8 | `States::CreateCharacterState` |
| 9 | `States::SelectCharacterState` |
| 10 | `maybe_States::DeleteCharacterState` |
| 11 | `States::WaitingState` |
| 12 | `maybe_States::UnknownState12` (open): `maybe_States::InGameState::open_unknown_state12` pushes it as an overlay |

Reading the current state: the top of the stack and its `GameState.id`. In
game iff the InGameState (`TheGame.slots[4]`) is on the stack: on top, or under
the AreaLoadingState. Unlike PoE 1 (slot 4 a GameStateController holding the
InGameState), slot 4 is the InGameState itself. The code pops an EscapeState
from over the InGameState, but with the Esc menu open the stack held only the
InGameState (**confirmed live [0x6b1c55aa]**, one capture; ui.md says how to
tell the menu is open).

## InGameState

`TheGame::on_frame` -> `States::InGameState::OnFrame` ->
`States::InGameState::frame_update`, which advances the in-game clock
(`InGameState.clock_s`), polls the async world creation
(`InGameState.pending_tasks`), then runs `States::InGameState::OnFrameNormal`
when connected (else `maybe_States::InGameState::frame_not_connected`) and
`States::InGameState::end_area_loading`.

`OnFrameNormal` gets the local player's `ClientInstanceSession` with
`session_from_handle(0)` and calls `Sessions::ClientInstanceGameSession::OnFrame`
on its game session, then queues the camera, input and UI stages. The world
the game session ticks (`ClientInstanceGameSession.world`) is the InGameState's
(`InGameState.world`): **confirmed live [0x6b1c55aa]**, vtable
`Game::ClientGameWorld::vftable`.

## The area tick (PoE 1 Area_Tick)

```
States::InGameState::OnFrameNormal                         (window thread, once per frame)
  Sessions::ClientInstanceGameSession::OnFrame(session, graph, time)
    maybe_Game::GameWorld::frame_move(world, graph, dt)
      per due server tick: Game::ClientGameWorld::FrameMoveSimulation   (world vslot129)
                             queue_task(graph, "Simulation", {world, dt})
      then                 Game::ClientGameWorld::FrameMoveInterpolate  (world vslot130)
Simulation stage           (Job2 task: Game::ClientGameWorld::FrameMoveSimulation_task)
  maybe_Game::GameWorld::simulate(world, dt)
    Game::ClientGameWorld::on_world_packet  per queued server event
    maybe_EntityManager::simulate_entities
```

- `frame_move` either runs one simulate + interpolate per frame
  (`ClientGameWorld.server_ticked` clear) or plays the queued server ticks
  (`tick_map`..`tick_count`), accumulating dt and speeding up when behind
  (`catch_up_speed`): zero, one or several `FrameMoveSimulation`s per frame.
- `simulate` forces dt to 0 while `ClientGameWorld.paused` is set, as PoE 1's
  Area_Tick did (**confirmed live [0x6b1c55aa]**: 1 with the game paused).
- Where to hook an auto-player: `simulate` runs on a Job2 worker (guess, see
  Threads) once per server tick; `OnFrameNormal` and the session's `OnFrame`
  run once per frame on the window thread while in game and connected. A
  per-frame, main-thread tick that sees a consistent world belongs at
  `OnFrameNormal` (before or after the session call); a per-simulation-tick one
  at `simulate`. Do not change TheGame's stack from a Simulation task.

Classes: `Game::ClientGameWorld` is named by the RTTI lambdas of its methods
(`FrameMoveSimulation`, `FrameMoveInterpolate`, `GenerateGameWorld`,
`FadeToBlack`, `QueueObjectModification`, `ApplyTMOs`). `frame_move` and
`simulate` live with other code taking the same object; they are probably
methods of a base `Game::GameWorld` (**guess**). The InGameState also builds
worlds of a subclass, `maybe_Game::ClientGameWorld_derived` (its ctor calls the
`ClientGameWorld` one, then stores its own vtable); the world the session ticks
is not one of them (**confirmed live [0x6b1c55aa]**); what they are for is
open.

## Area loading / area change

- Start: `States::InGameState::ConnectToInstance` (a new instance connection)
  -> `States::InGameState::begin_area_loading`: pops the EscapeState if it is
  on top and pushes the AreaLoadingState over the InGameState with
  `push_overlay_state`. The world is then created by
  `maybe_States::InGameState::begin_world_creation` (reads
  `Data/Balance/Acts.dat`), synchronously (`create_world`) or through a future
  (`create_world_async`); both build a `ClientGameWorld_derived`. While the area
  loads, the next area's world is `InGameState.world_loading` (world.md).
- End: `frame_update` -> `end_area_loading` pops the AreaLoadingState once it
  is no longer busy; AreaLoadingState's code logs
  `[LOADING SCREEN] (...) Duration = ... seconds`.
- Live test: top state id 0 = loading screen; id 4 = in game.

## Open questions / to confirm live

1. The state table beyond ids 3 and 4: `tools/deploy.sh capture` logs the
   stack (`stack`) and every slot's vtable (`slot_vts`) in its `the_game`
   check; read them at login, character select, loading and in game and
   compare with the vtables' names (especially 0, 2, 5, 11, 12).
2. The thread of `simulate` and of `OnFrameNormal` (log
   `GetCurrentThreadId()` from both hooks); how many `simulate` calls per frame.
3. Whether TheGame is in `g_frame_callbacks` (look for `*g_the_game` in its
   second list).
4. What states 2 and 12 are; what throws `ExitMainLoopException`; what the
   `ClientGameWorld_derived` worlds are for.
