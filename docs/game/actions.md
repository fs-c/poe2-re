# Player actions, input and network

Names are the database's (re/symbols.json), types and fields re/types.h's; neither the
addresses nor the offsets are repeated here. "confirmed" = unambiguous from the code;
"guess" = inferred; **confirmed live [build]** = read in the running game.

## Overview

```
the input manager's key/mouse handlers
  -> maybe_InputActionQueueBase::press_skill          held-skill bookkeeping
  -> maybe_InputActionQueueBase::process_held_skill   switch on the target kind
       -> use_in_place / use_at_location / use_on_entity (queue vtable slots), on self, interact_with_entity
          -> Sessions::ClientInstanceSession::use_skill / use_skill_on_entity
             -> Sessions::ClientInstanceGameSession::send_packet   (packet Write into the Tcpstream)
             -> Network::Tcpstream::flush

server -> Sessions::ClientInstanceGameSession::OnFrame
  -> PacketDispatcher::receive_one        pid, then each handler in turn
     -> PacketHandler::handle             create the packet (handler's factory) + pass it on
        session's handler -> Sessions::ClientInstanceGameSession::ProcessPacket    session-level switch
                               -> Sessions::ClientInstanceSession::ProcessPacket   per local player
                                  -> Sessions::ClientInstanceAccountSession::ProcessPacket first
        world's handler   -> Game::ClientGameWorld::queue_packet
                               ... maybe_Game::GameWorld::simulate -> Game::ClientGameWorld::on_world_packet
```

PoE 2 supports local co-op: one `ClientInstanceGameSession` (the connection)
holds one `ClientInstanceSession` per local player and one
`ClientInstanceAccountSession` per account. A packet names its local player in
`Packet.player_index`.

## Reaching the objects

The chain `g_session_holder` -> game session -> instance sessions -> the
player's `ClientActor` / `ClientPlayer` is in [README.md "How to reach
things"](README.md#how-to-reach-things). What this subsystem adds:

- In an area the game session is `SessionHolder.game_session`, not
  `SessionHolder.new_game_session` where `session_holder_create_game_session`
  stores a new one (that one is null) (**confirmed live [0x6b1c55aa]**). Where
  it moves from one to the other is not found.
- `session_from_handle` turns a local player's handle
  (`InGameInputManager.session_handle`) into its `ClientInstanceSession`; the
  first instance session also gets packets whose player index matches none.
- Input side: the `InGameInputManager` (guess:
  `InGameInputManagerKeyboardMouse`, built by its ctor) owns the
  `InputActionQueueBase`, the key bindings and the hover target selector; the
  queue points back at it (`InputActionQueueBase.input_manager`). How to
  reach the input manager from a global is open (the in-game state owns it).

## Sending: the use-skill function an auto-player calls

`Sessions::ClientInstanceSession::use_skill` builds packet 0x1B7
(`UseSkillPacket`, payload `UseSkillPayload`) and sends it at once
(confirmed: its packet build and `UseSkillPacket::Write` /
`UseSkillPayload::write`). Its comment has the arguments and when it sends
nothing. What matters to a caller:

- **Ground targets are sent relative to the local player's grid position**
  (target id 0); callers pass absolute grid coordinates and use_skill
  subtracts. (PoE 1's `Session_UseSkillAtTarget` sent them absolute, with a
  16-bit key.)
- **Move** = skill key `0x20002909` (`maybe_InputActionQueueBase::move_to`).
  `0x2909` is the Move action type key (monsters.md "Actions": a hash of the
  name "Move"), as in PoE 1.
- **On an entity**: `Sessions::ClientInstanceSession::use_skill_on_entity`
  takes the id and the absolute grid from the entity; the queue's "on self"
  case passes the player entity.
- **Interaction** (pick up, open, talk):
  `maybe_InputActionQueueBase::interact_with_entity` sends
  `use_skill_on_entity` with key `id | 0x20000000`, a 16-bit interaction id
  from its caller.

Skill key (u32, `ActiveSkillInstance.skill_key`): the top 3 bits are a kind
(guess); `0x2xxxxxxx` are built-in actions (Move, interactions), whose low 16
bits are the action type key (`ActiveSkillInstance.skill_id`, monsters.md);
the queue also tests kinds `0x6` / `0x8`.

Other client packets, same pattern (stack packet, `send_packet`, flush), all
guesses from their callers:

- 0x1B9 `maybe_Sessions::ClientInstanceSession::retarget_channel`: sent
  instead of `use_skill_on_entity` while the current action is skill id 0xB59A.
- 0x1BA / 0x1BB / 0x1BC `maybe_Sessions::ClientInstanceSession::update_held_skill_target`:
  a held (channelled) skill's new target as relative grid / absolute grid /
  entity id.
- 0x1BE `maybe_Sessions::ClientInstanceSession::send_stop_action`: no
  payload; held skills released.
- 0x97 `Sessions::ClientInstanceSession::send_use_flask`: the flask
  inventory's slot (confirmed: decompiled; character.md "Using a flask").

Thread: these run on the game's main/input thread. Calling from another
thread would at least have to respect the Tcpstream's SRW lock
(`Tcpstream.locked`) that `send_packet` takes (open).

## Receiving

`Sessions::ClientInstanceGameSession::OnFrame` loops
`PacketDispatcher::receive_one` on the session's dispatcher and Tcpstream
while the connection state says so. The dispatcher reads a pid and offers it
to each `PacketHandler` until one creates the packet (through its factory,
vtable slot 2) and hands it to its target. The game session's constructor
registers two handlers (confirmed: decompiled [0x6b1d2c23]):

- **The session's own** (`maybe_GameSessionPacketHandler::vftable`, factory
  `maybe_Sessions::ClientInstanceGameSession::create_packet`):
  `Sessions::ClientInstanceGameSession::ProcessPacket` switches on the id for
  session-level packets (e.g. 0x315, the change-area notification) and
  forwards the rest to `Sessions::ClientInstanceSession::ProcessPacket` of the
  player the packet names. That one first offers it to
  `Sessions::ClientInstanceAccountSession::ProcessPacket`, then ~125 cases;
  many copy fields into the session and fire listeners (`maybe_event_fire`,
  `maybe_event_fire_arg`), a pattern to name the rest by.
- **The world's** (`maybe_WorldPacketHandler::vftable`, embedded in the world
  the session ticks, factory `maybe_PacketFactory::create_instance_packet`,
  pids 107..849): `Game::ClientGameWorld::queue_packet` queues the packet, and
  the world's simulation step (`maybe_Game::GameWorld::simulate`) drains the
  queue into `Game::ClientGameWorld::on_world_packet`, which creates and
  updates entities (entities.md) and routes actor packets to
  `Game::Components::Actor::handle_packet` (monsters.md). Entity spawn/remove
  travel this way, not through the session.

Packet objects: `Packet` (re/types.h); the base vtable is
`Network::Packet::vftable` (guess). `Network::Tcpstream::write` / `read` /
`flush` move the bytes.

## Input action queue

`Game::Input::InputActionQueueBase` with `InputActionQueueKeyboardMouse` and
`InputActionQueueGamepad` (their vtables; slots 70/71 are
`GetRemoveHeldInstantsComparator` / `GetRemoveHeldSkillsComparator`,
confirmed by RTTI lambdas).

- `maybe_InputActionQueueBase::press_skill` (a skill input went down) pushes a
  `HeldSkillData` to the held skills or held instants, plays
  `InputActionQueueBase::PlayConditionalEffectsOnStartingSkill` (confirmed),
  and calls `process_held_skill`.
- `maybe_InputActionQueueBase::process_held_skill` asks a vtable slot for the
  target kind and dispatches: 1 in place (`maybe_InputActionQueueBase::use_in_place`
  -> `move_to`), 4 at a location (`maybe_InputActionQueueKeyboardMouse::use_at_location`
  -> `maybe_InputActionQueueBase::use_skill_at_location`), 5 on an entity
  (`maybe_InputActionQueueKeyboardMouse::use_on_entity`), 6 on self.
- Input action ids seen: 28, 69/70, 74 (interact/move button, guess), 75+n
  (skill bar slots?). `maybe_InGameInputManager::get_input_device_kind`
  reads the bindings.

## Actor and actions

`Game::Components::Actor` (client subclasses `ClientInternalActor`,
`ClientActor`); its fields are named by `Game::Components::Actor::dump_info`'s
log strings and `maybe_Game::Components::Actor::update_actions`:
`Actor.current_action` (null = idle), `Actor.pathing_action`,
`Actor.queued_action`, and the 25-bit `Actor.state_flags` named by
`g_actor_state_flag_names` (the list is in re/types.h). The skills in use are
the `ActiveSkillManager` (`maybe_ClientActor::get_skill_manager`; character.md).
`Action`'s layout is monsters.md's; `ActiveSkillInstance.skill_key` is what
`use_skill` sends.

"Is the player casting / moving / idle": `Actor.current_action` null = idle;
else `Action.skill_id == 0x2909` moving, else using `Action.skill`;
`Actor.state_flags` bits 7 (Moving) and 1 (ActionInProgress) corroborate. The
overlay logs an `action` event whenever the player's action changes
(README.md); the player's dodge read `Action.skill_id` 0xED4C
(**confirmed live [0x6b1d2c23]**, monsters.md).

## Skill bar

`UI::Controls::InGame::SkillsBar::SkillClickedHandler` (confirmed: RTTI
lambda) reads `SkillsBar.session` and finds the clicked slot among
`SkillsBar.slots_begin`; each `SkillsBarSlot` holds a weak pointer to its
`ActiveSkillInstance`. Where the slot -> skill binding is stored (a server
packet into the session?) was not found.

## Open questions / to confirm live

- Call `use_skill(session, 0x20002909, 0, &grid, 0, 0, 0xFF)` from the game
  thread (e.g. a hook on `Sessions::ClientInstanceGameSession::OnFrame`) with
  an absolute grid near the player: does the character walk there? Then a
  real skill with its `ActiveSkillInstance.skill_key`. Find the right
  `input_flags` from a hook on `use_skill` logging its arguments during normal
  play (the capture to write first).
- Which input action ids map to skill bar slots; where the slot -> skill
  binding lives.
- How to reach the input manager from a global.
- Where the game session moves from `SessionHolder.new_game_session` to
  `SessionHolder.game_session`.
- The pid name table (`PacketDispatcher.pid_names_begin`): if populated in
  this build, dumping it names every packet id.
