# Player actions, input and network

Build `0x6b1badc3`. All addresses are RVAs (image base `0x140000000`). "confirmed"
means unambiguous from the code (decompiled, or named by an RTTI lambda / a
string); "guess" means inferred. Nothing here has been read live yet.

## Overview

```
key/mouse handler (InGameInputManager*, 0x1ae390 / 0x1aef10 / 0x1afd30 / 0x1b0110 / 0x1b87e0)
  -> InputActionQueueBase::press_skill (0x1db160)            held-skill bookkeeping
  -> InputActionQueueBase::process_held_skill (0x1dce40)     target kind switch
       -> move_to (0x1e2630) / use_skill_at_location (0x1e2700) / on entity / on self / interact (0x1e28e0)
          -> Sessions::ClientInstanceSession::use_skill (0x24eae00) / use_skill_on_entity (0x24ead30)
             -> Sessions::ClientInstanceGameSession::send_packet (0x24fd340)  packet.Write(Tcpstream)
             -> Network::Tcpstream::flush (0x257b5b0)

server -> Sessions::ClientInstanceGameSession::OnFrame (0x24fe770)
  -> PacketDispatcher::receive_one (0x2608040)   pid, then handler list
     -> PacketHandler::handle (0x2607f00)        factory create + Read
        -> Sessions::ClientInstanceGameSession::ProcessPacket (0x24ffb00)  session-level switch
           -> Sessions::ClientInstanceSession::ProcessPacket (0x24e1c40)   per local player switch
              -> Sessions::ClientInstanceAccountSession::ProcessPacket (0x24c78e0) first
```

PoE 2 supports local co-op: one `ClientInstanceGameSession` (the connection)
holds one `ClientInstanceSession` per local player and one
`ClientInstanceAccountSession` per account. Packets carry the local player
index in `Packet+0x10`.

## Reaching the objects

- `g_session_holder` (`0x4c120b0`, object pointer of a `shared_ptr`; control
  block `0x4c120b8`), created by `session_holder_get` (`0x1345c0`, make_shared
  of 0x360 bytes, same shape as PoE 1's `GetOrCreateSessionHolder`).
  - `holder+0x348`: where `session_holder_create_game_session` 0x186b2b0
    stores a new `ClientInstanceGameSession*`; **null in an area** (**confirmed live [0x6b1c55aa]**).
  - `holder+0x350`: **the game session in an area** (**confirmed live [0x6b1c55aa]**: its vtable is
    `ClientInstanceGameSession`'s, one instance session at `+0x48`).
    `session_from_handle` (`0x1343c0`) looks a local-player handle up in it.
    Where the new session moves from `+0x348` to `+0x350` is not found yet.
- `ClientInstanceGameSession+0x48/+0x50`: `vector<ClientInstanceSession*>`
  (one per local player; confirmed). The first one is the default target of
  packets whose index matches none.
- Input side: the input manager object (owner of the action queue; guess:
  `InGameInputManagerKeyboardMouse`, ctor `0x1d79d0`) holds
  `+0x388` the local player's session handle (pass to `session_from_handle`),
  `+0x3E0` the key bindings, `+0x3E8` the `InputActionQueue*`, `+0x3F0` the
  target selector (hover; `+0xA8` hovered entity, as in PoE 1's hover).
  The action queue points back to it at `queue+0x1D8`. How to reach the
  input manager from a global is open (it is owned by the in-game state;
  state machine is another agent's scope).

## Sending: the use-skill function an auto-player calls

`Sessions::ClientInstanceSession::use_skill` (`0x24eae00`), confirmed from the packet
it builds and its Write method:

```c
void Sessions::ClientInstanceSession::use_skill(ClientInstanceSession *s,
    uint32_t skill_key,      // ActiveSkillInstance+0x40; 0 = default skill looked up via the actor
    uint32_t target_id,      // entity id (Entity+0x88), 0 = ground
    const IVec2 *grid,       // world grid position
    uint16_t input_flags,
    uint8_t flags,           // bit 2 is OR-ed in unless session->(+0x1A0)->+0x68C == 2
    uint8_t extra);          // 0xFF from the move/interaction paths
```

- Does nothing when `s+0x198 == 0` (no local actor), or the bytes at
  `s+0x7DF0` or `s+0x8F00` are set (blocked / disconnected, guess).
- With `target_id == 0` the grid is sent **relative to the local player's
  grid position** (`(*(s+0x198))+8` = player entity, `entity+0x98 -> +0x44C`
  = its grid IVec2). Callers pass absolute grid coordinates.
- Builds packet `0x1B7` (vtable `UseSkillPacket::vftable` 0x3a7d150), sets
  `Packet+0x10 = s+0x181` (local player index), calls
  `Sessions::ClientInstanceGameSession::send_packet(s+0x1A8, &packet)`, then
  `Network::Tcpstream::flush(game_session+0x2278, 0, 0)`.
- **Move** = `use_skill(s, 0x20002909, 0, &grid, flags, a, 0xFF)`
  (`maybe_InputActionQueueBase::move_to` 0x1e2630). `0x2909` is the Move action
  type key (monsters.md "Actions": a hash of the name "Move"), as in PoE 1.
- **On an entity**: `Sessions::ClientInstanceSession::use_skill_on_entity` (`0x24ead30`):
  `(s, skill_key, Entity* target, u16 flags, u8, u8)` takes the id from
  `target+0x88` and the grid from `target+0x98 -> +0x44C` (absolute). The
  "on self" case of the action queue passes the local player entity.
- **Interaction** (pick up, open, talk): `maybe_InputActionQueueBase::interact_with_entity`
  (`0x1e28e0`) calls `use_skill_on_entity(s, id | 0x20000000, target, ...)`
  with a 16-bit interaction id from its caller.

Skill key format (u32): the top 3 bits are a category; `0x2xxxxxxx` is used
for built-in actions (Move `0x20002909`, interactions), real skills use the
`ActiveSkillInstance+0x40` dword (the queue also tests categories
`0x6`/`0x8` there). The low 16 bits of built-ins equal the action
type key (`ActiveSkillInstance+0x44`; monsters.md).

Thread: these run on the game's main/input thread in the game; calling from
another thread must at least respect the Tcpstream SRW lock that
`send_packet` takes when `stream+0x242` is set (open question).

### Other client packets seen (same pattern: stack packet, send_packet, flush)

| id | sender | payload | what (guess) |
|---|---|---|---|
| 0x1B7 | `use_skill` 0x24eae00 | u32 skill, u32 target, i32 x, i32 y, u16 flags, u8, u8 | use skill / move (confirmed) |
| 0x1B9 | `maybe_..::retarget_channel` 0x24eb010 | u32 skill, u32 target | retarget while current action is skill id 0xB59A |
| 0x1BA/0x1BB/0x1BC | `maybe_..::update_held_skill_target` 0x24eb090 | relative grid / absolute grid / entity id, + skill | held (channelled) skill target update |
| 0x1BE | `maybe_..::send_stop_action` 0x24eb240 | none | release held skills / stop |

Wire format of 0x1B7 (Write `0x2156200` -> `0x21b32b0`, big-endian):
`u16 id, u8 player_index, u32 skill, u16 flags, u8 extra, [u8 flags|8, u32 target] or [u8 flags], i32 x, i32 y`.

## Receiving

- `Sessions::ClientInstanceGameSession::OnFrame` (`0x24fe770`) loops
  `PacketDispatcher::receive_one(session+0x22A0, session+0x2278)` while the
  connection state `session+0x23F0 > 1`.
- `PacketDispatcher` (embedded at game session +0x22A0): `+0` u8 "1-byte pids",
  `+8` vector of pid names (used in "Unable to deserialise packet with pid"),
  `+0x18` vector of handlers (`add_handler` 0x2607fb0 pushes to the front).
- `PacketHandler` (vtable: 0 dtor, 1 `handle(pid, stream)` 0x2607f00, 2
  `create(out, pid, stream)`; `+8` target). `handle` creates the packet via
  slot 2 and calls `target->vtbl[0](target, stream, unique_ptr<Packet>)`.
  Two handlers are registered by the game session constructor:
  - `session+0x2290` (vtable 0x3ab8350, factory `0x2550f80`) -> target
    `session` itself -> `Sessions::ClientInstanceGameSession::ProcessPacket`.
  - one inside the object at `session+0x2270` (ctor arg; vtable 0x3ab88b8,
    factory `0x2568320`, pids 107..849) -> that object's `+0x270`
    subobject, whose slot 0 (`0x2513dc0`) queues the packet (vector at
    `+0x4A0`) for later processing (guess: a per-instance world/area
    connection; who drains it is open).
- Packet objects: `+0` vtable (0 dtor, 1 `Write(Tcpstream&)`, 2
  `Read(Tcpstream&)`, 3 `Clone`), `+8` u16 id, `+0x10` u8 local player
  index, payload from `+0x18`. Base vtable `Network::Packet::vftable`
  (0x357b948, guess).
- `Sessions::ClientInstanceGameSession::ProcessPacket` (`0x24ffb00`): switch on the id
  for session-level packets (e.g. `0x315` "change area notification": a
  WorldAreas hash at `Packet+0x18`, else "Instance sent change area
  notification that does not exist"; `0x331` looks an entity up by id through
  `(*(session+0x2270))->vfunc 0x1E0` and `sub_1421998E0`); `default` forwards
  to `Sessions::ClientInstanceSession::ProcessPacket` of the matching local player.
- `Sessions::ClientInstanceSession::ProcessPacket` (`0x24e1c40`): first
  `Sessions::ClientInstanceAccountSession::ProcessPacket(s+0x1B0, packet)` (bool,
  handled), then ~125 cases; many just copy fields into the session and
  fire an event (`sub_14014F440/sub_14014F570(s+offset)`), a pattern to name
  the rest by. Entity spawn/remove do not appear here: they presumably travel
  in the queued instance packets above (open).
- `Network::Tcpstream::write` (`0x257b450`) / `read` (`0x257b320`) / `flush`
  (`0x257b5b0`): byte buffers (send: `+0x280` buffer, `+0x258` used).

## Input action queue

`Game::Input::InputActionQueueBase` with `InputActionQueueKeyboardMouse`
(vtable 0x3440fe0, 0x220 bytes) and `InputActionQueueGamepad` (vtable
0x3441950). Both vtables have 78-79 slots; slot 70/71 are
`GetRemoveHeldInstantsComparator` / `GetRemoveHeldSkillsComparator`
(confirmed by RTTI lambdas).

- `press_skill(queue, int input_action, shared_ptr<ActiveSkillInstance>*)`
  (0x1db160, guess) pushes a `HeldSkillData` to `+0xA0` (held skills) or
  `+0x118` (held instants, when vfunc 0xA0 says so), then calls
  `PlayConditionalEffectsOnStartingSkill` (0x1dbc80, confirmed) and
  `process_held_skill`.
- `process_held_skill` (0x1dce40, guess): vfunc 0x188 classifies the target:
  1 attack/move in place (vfunc 0x1A8, slot 53 -> `move_to`), 4 at location
  (vfunc 0x1B0, slot 54 -> `use_skill_at_location`), 5 on entity (vfunc
  0x1A0, slot 52), 6 on self.
- Input action ids seen: 28, 69/70, 74 (interact/move button, guess), 75+n
  (skill bar slots?). `maybe_InGameInputManager::get_input_device_kind`
  (0x1ae260) reads the bindings (`manager+0x3E0`).

## Actor and actions

`Game::Components::Actor` (vtable 0x3a889c0; derived `ClientInternalActor`
0x3ab9d38 and `ClientActor` 0x3928180, named by the component agent). From
`Actor::dump_info` (0x22266a0) and `maybe_Game::Components::Actor::update_actions` (0x2207740):

- `+0x250` current action (`Actions::Action*`, null = idle), `+0x258`
  pathing action, `+0x260` queued action (confirmed by the log strings
  "Current Action =" / "queued action has been deleted").
- `+0x2B0` state flags, 25 bits (`g_actor_state_flag_names` 0x3a88fd0):
  0 CurrentActionSent, 1 ActionInProgress, 2 EndActionAfterLock,
  3 DeleteActionAfterLock, 4 PathingActionStartConfirmed,
  5 QueuedActionStartConfirmed, 6 Dead, 7 Moving, 8 ActionBlock,
  9 Interrupted, 10 CannotQueueActions, 11 StartingAction, 12 HasBeenMoving,
  13 DodgeRolling, 14 ActiveBlocking, 15 PlayingInstantActionAnimation,
  16 InCheckActionQueue, 17 BlockedByConstraint, 18 ShouldRunOnSpot,
  19 Mounted, 20 Mount, 21 SprintHeld, 22 FullyConstructed, 23 Shattered,
  24 Sliced.
- `+0x398` animation id (Animation.dat row, 1376 = none), `+0x3B0` additive
  animation, `+0x4CB` u8 "actions created".
- vfunc `0x178`/`0x180`: `ActiveSkillManager*` (ClientActor returns
  `this+0x9E0`); manager `+0x148/+0x150` vector of
  `shared_ptr<ActiveSkillInstance>` (16 bytes each).
- `Action` (monsters.md has the full layout): `+0xF8` `ActiveSkillInstance*`,
  `+0x120` u16 action type key (0x2909 = Move), `+0x158` u16 flags (0x2000:
  `+0x180` holds the origin, the cast-from location), `+0x168` performer
  Actor*, `+0x170` target entity, `+0x178` target grid.
- `ActiveSkillInstance`: `+0x40` u32 skill key (what `use_skill` sends), `+0x44`
  u16 action type key, `+0x58` {GrantedEffectsPerLevel row*, ...} (its
  `+0x00`: the GrantedEffects row, the name), `+0x188` flags
  (bit 1 tested by the queue), `+0x192` u8 flags.

"Is the player casting/moving/idle": `actor+0x250 == 0` idle; else
`action+0x120 == 0x2909` moving, else using `action+0xF8`; flag bit 7
(Moving) and 1 (ActionInProgress) at `+0x2B0` corroborate.

## ClientInstanceSession (0x8FA8 bytes) fields used here

`+0x181` u8 local player index, `+0x188` local player component (guess:
ClientPlayer; `+8` entity), `+0x198` local player `ClientActor*`, `+0x1A0`
(byte `+0x68C`, mode; 2 = special), `+0x1A8` `ClientInstanceGameSession*`,
`+0x1B0` `ClientInstanceAccountSession*`, `+0x7922` u8 set after sending
an action, `+0x7DF0` u8 blocks input, `+0x8F00` u8 blocks sends.

## Skill bar

The UI `SkillsBar` (`SkillClickedHandler` 0xdfb400) holds
`+0x2E0` `ClientInstanceSession*` and `+0x318/+0x320` the slot controls;
each slot control has `weak_ptr<ActiveSkillInstance>` at `+0x2D8/+0x2E0`.
The server-side binding store (which skill key is in which slot) was not
found (open).

## Comparison with PoE 1

- PoE 1 `Session_UseSkillAtTarget(session, u16 skill_key, i32 entity_id,
  int grid[2], u16 flags, u8 extra)` -> PoE 2 `Sessions::ClientInstanceSession::use_skill`
  with a 32-bit key and an extra byte; ground targets now relative to the
  player. Move id 0x2909 is unchanged.
- Session holder: same 0x360 size, session at +0x348.
- Actor: PoE 1 current action at +0x1B0, queued at +0x1C0, flags at +0x218;
  PoE 2 +0x250 / +0x260 (+0x258 pathing) / bitset +0x2B0. Skill manager
  PoE 1 +0x598 -> PoE 2 ClientActor+0x9E0.

## Key functions

| RVA | name | what |
|---|---|---|
| 0x1345c0 | session_holder_get | holder singleton |
| 0x1343c0 | session_from_handle | local player handle -> ClientInstanceSession* |
| 0x186b2b0 | session_holder_create_game_session | builds game/account/instance sessions |
| 0x24fb2d0 | Sessions::ClientInstanceGameSession::ClientInstanceGameSession | ctor (0x2B08 bytes) |
| 0x24fe770 | Sessions::ClientInstanceGameSession::OnFrame | receive loop |
| 0x24ffb00 | Sessions::ClientInstanceGameSession::ProcessPacket | session-level dispatch |
| 0x24e1c40 | Sessions::ClientInstanceSession::ProcessPacket | per-player dispatch |
| 0x24c78e0 | Sessions::ClientInstanceAccountSession::ProcessPacket | account dispatch |
| 0x24fd340 | Sessions::ClientInstanceGameSession::send_packet | serialise a packet |
| 0x24eae00 | Sessions::ClientInstanceSession::use_skill | **use skill / move at grid or entity id** |
| 0x24ead30 | Sessions::ClientInstanceSession::use_skill_on_entity | **use skill on an entity** |
| 0x2608040 | PacketDispatcher::receive_one | read pid, dispatch |
| 0x2607f00 | PacketHandler::handle | create + ProcessPacket |
| 0x257b450 / 0x257b320 / 0x257b5b0 | Network::Tcpstream::write / read / flush | |
| 0x1db160 | maybe_InputActionQueueBase::press_skill | |
| 0x1dce40 | maybe_InputActionQueueBase::process_held_skill | |
| 0x1e2630 | maybe_InputActionQueueBase::move_to | |
| 0x2207740 | maybe_Game::Components::Actor::update_actions | action slots |
| 0x22266a0 | Game::Components::Actor::dump_info | debug dump |

## Open questions / to confirm live

- ~~Read `g_session_holder -> +0x348 -> +0x48[0]`~~ **confirmed live [0x6b1c55aa]**: `+0x350 -> +0x48[0]`;
  its `+0x198` is the player's `ClientActor` and `+0x188` its `ClientPlayer`,
  both owned by the player entity.
- Actor: with the player idle / moving / casting, read `actor+0x250`,
  `action+0x120`, `action+0xF8 -> +0x40/+0x44` and the bitset at `+0x2B0`.
- Call `use_skill(session, 0x20002909, 0, &grid, 0, 0, 0xFF)` from the game
  thread (e.g. a hook on `Sessions::ClientInstanceGameSession::OnFrame`) with an
  absolute grid near the player: does the character walk there? Then a real
  skill with its `+0x40` key. Find the right `input_flags` values from a
  hook on `use_skill` logging its arguments during normal play (the
  capture to write first).
- Which input action ids map to skill bar slots; where the slot -> skill
  binding lives (server packet into the session?).
- What the object at `ClientInstanceGameSession+0x2270` is (instance/world
  connection?) and where its queued packets (entity spawn/remove,
  positions) are processed.
- The packet name table at `PacketDispatcher+8`: if populated in this
  build, dumping it names every packet id.

The layouts are in [re/types.h](../../re/types.h), the source of truth for types.
