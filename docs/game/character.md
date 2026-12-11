# The character: life, buffs, items, inventories, skills

Build `0x6b1badc3`. All addresses are RVAs (image base `0x140000000`).
"confirmed" = unambiguous from the code (a debug dump names the field, a
string names the function); "guess" = inferred from code shape. Nothing
here has been read live yet (see the end).

## Reaching things

- **Components.** `Game::GameObject::get_component_<Name>(entity)` (the
  registry agent's naming; same shape as PoE 1): `entity+8` -> type,
  type `+0x28` name->index map, component = `(entity+0x10)[index]`. The
  ones this doc uses: Life `0x1c2630`, Buffs `0x1c3280`, Player `0x1c28b0`,
  PlayerClass `0x109a030`, Actor `0x1c20c0`, Stats `0x1c26b0`, Inventories
  `0xa8d2a0`, WorldItem `0x202e20`, Chest `0x1c4440`, and on item entities
  Base `0x1c46d0`, Mods `0x1c33d0`, Charges `0x383800`, Flask `0x383780`,
  Usable `0x4f3fa0`, Stack `0x206df0`, SkillGem `0x1c3980`, Sockets
  `0x1c4650`, Quality `0x525660`, LocalStats `0x383880`.
- Every component starts with `{vtable, +0x08 owner entity*}`. Their
  vtables have slot `0x70` = `type_name()` (returns the ASCII name) and
  slot `0x68` = a debug `dump_info(this, stream)` that prints the fields
  by name. Those dumps are how most offsets below were confirmed.
- **The player's session data.** `session_from_handle` (`0x1343c0`, named
  by the session agent) returns the `ClientInstanceSession` of a local
  player. Its `+0x1B8` is the player's **InventorySet** (about 30 sites do
  `lea rcx,[rax+1B8h]` on its result before `Items::InventorySet::get_inventory`)
  and `+0x188` holds the local player's **Player component** (its `+8` is the
  player entity; code tests its level at `+0x20C`). Another InventorySet is at
  `+0x358`; what it holds is unknown.

## Life (component "Life")

`Game::Components::Life::Life` `0x21ddc90`, `Game::Components::Life::vftable` `0x3a84478`, `Game::Components::Life::dump_info`
`0x21e4be0` (prints "Life: cur/max", ES, Mana, Ward, Divinity, "Spirit {}:
{} ({} reserved)"), `Game::Components::Life::update` `0x21e0d50` (per-frame regen tick, skipped
when life current <= 0).

Pools are embedded `VitalPool` objects (base vtable `0x3a83af0`, 0x58 bytes
for the simple ones):

| Life + | pool | vtable | max / current (confirmed via dump_info) |
|---|---|---|---|
| 0x1A8 | life | `LifePool` 0x3a82e50 | +0x1DC / +0x1E0 |
| 0x200 | mana | `ManaPool` 0x3a83398 | +0x234 / +0x238 |
| 0x240 | energy shield | `EnergyShieldPool` 0x3a832a0 | +0x274 / +0x278 |
| 0x298 | ? (stat 10951); live max 30, current 0 | 0x3a83460 | not dumped |
| 0x2E0 | ? (stat 28505); live max 3000, current 0 | 0x3a84390 | not dumped |
| 0x330 | ward | 0x3a83e58 | +0x364 / +0x368 |
| 0x380 | divinity | 0x3a83fa0 | +0x3B4 / +0x3B8 |

- `Life+0x198`: the owner's Stats component (stat lookup:
  `(*(stats+0x160))->vfunc0(stat_id)`); `+0x1A0`: another component.
- **Spirit** (PoE 2) is not a pool: `Life+0x3D0/+0x3D8` is a vector of
  40-byte entries; the dump prints `+0x24` (u8, index/kind), `+0x20` (u32,
  value) and `+0x18` (u32, reserved). Which is total and which is free is
  unconfirmed.
- VitalPool (offsets relative to the pool):
  `+0x10` owner Life*, `+0x18` reserved flat (i32), `+0x1C` reserved
  fraction in 1/10000 of max (i32), `+0x20/+0x24/+0x28` stat ids (max stat;
  `+0x24` is a regen stat: the regen path checks it > 0), `+0x2C` u8 (when
  set, raises above the current value are refused), `+0x30` float (regen
  remainder, guess), `+0x34` max (i32), `+0x38` current (i32).
- `VitalPool::get_reserved` `0x280920`: `flat + ceil(pct * max / 10000)`
  (PoE 1 used the same formula). `get_unreserved_max` `0x21d5200`,
  `set_current` `0x21e0080` (clamps to unreserved max, notifies Life),
  `reserve`/`unreserve` `0x21e37a0`/`0x21e3910`. `get_max` `0x50ae80`,
  `get_current` `0x21d51f0` (both shared by identical-code folding).
- vs PoE 1: PoE 1 had life/mana/ES at `+0x178/+0x1C8/+0x210` with
  max/current at pool `+0x2C/+0x30` and reservation at `+0x10/+0x14`. In
  PoE 2 everything moves down by 8 within the pool and the pools moved.

## Buffs (component "Buffs")

`Game::Components::Buffs::create` `0x20c1000` (0x180 bytes), `Game::Components::Buffs::vftable` `0x3a71c70`,
`Game::Components::Buffs::dump_info` `0x20c4210`, `Game::Components::Buffs::update` `0x20c25e0` -> `Game::Components::Buffs::tick_buff`
`0x20c2500` -> `Buffs::BuffInstance::tick` `0x20b05b0`; `Game::Components::Buffs::remove_charges`
`0x20c28b0`; `maybe_Game::Components::Buffs::apply_update` `0x20c3500`; `Buffs::BuffInstance::dump`
`0x20c4310`.

- `Buffs+0x160/+0x168/+0x170`: `std::vector<BuffInstance*>` (confirmed:
  dump), same offset as PoE 1.
- BuffInstance:
  - `+0x08` BuffDefinitions row* (row `+0x00` = Id wchar_t*) (confirmed:
    dump prints `**(buff+8)`)
  - `+0x18` float total duration (guess: the refresh path copies it to `+0x1C`)
  - `+0x1C` float time remaining (confirmed: the tick subtracts `dt * rate`
    from it)
  - `+0x20` float timer rate (ignored when definition byte `+0x73` is set)
  - `+0x40` i16 charges/stacks (dump prints it; `remove_charges` lowers it)
  - `+0xF0` u16 buff instance id (server key, matched by `apply_update`)
  - `+0xF3` u8 flags; bit `0x10` = hidden (skipped by dump and tick)
  - `+0x138` u8 state (4 = timer frozen)
  - `+0x150/+0x158` shared_ptr (source?), `+0x178` listener object*
  - `+0x160/+0x168` `std::vector<i32>` effect values, named by the
    definition's `m_AllMagnitudeStats` (row `+0xDC` count, `+0xE4` array of
    16-byte {Stats row*, ?}) then `m_NonEffect1ValueStats` (row `+0xCC/+0xD4`)
    (confirmed: exception strings)
- Flask effects, charm effects and frenzy/power/endurance charges are buffs
  in this list (as in PoE 1); not checked in this build.

## Player and PlayerClass

`Game::Components::Player::dump_info` `0x20e0640`, `Game::Components::Player::vftable` `0x3a77b68`.

- Player `+0x1B0` character name `std::wstring` (size `+0x1C0`, cap `+0x1C8`),
  `+0x1E0` u32 experience, `+0x20C` u8 level (confirmed: dump).
- PlayerClass component `+0x158` u8: class = low 5 bits (index into the
  class name table at g `0x4D364E0`), ascendancy = high 3 bits (table at
  `0x4D360A8`) (confirmed: dump).

## Items and inventories

An item is an entity (GameObject) with item components. Inventories:

- **InventorySet** (`ClientInstanceSession+0x1B8` for the local player):
  `+0x150/+0x158` `vector<u32>` slot -> inventory id;
  `+0x168/+0x170` sorted `vector<{u32 id; shared_ptr<Inventory>}>` (24 bytes).
  `Items::InventorySet::get_inventory` `0x21302e0` (binary search by id; 555
  callers), `get_inventory_by_slot` `0x18c870`. Confirmed: decompiled, and
  `Items::UsableItemActionManagerCommon::CanApplyItem` `0x2143990` (RTTI)
  passes it as `const InventorySet&`. The ids are Inventories.dat ids.
- **Inventory** (guess from use sites; matches PoE 1):
  `+0x140` i32 (compared with 19/37/40), `+0x144` i32 inventory type,
  `+0x149` u8, `+0x150` u32 columns, `+0x154` u32 rows, `+0x160/+0x161` u8 flags,
  `+0x170` cell array `Holder*[cols*rows]` (index `x + y*cols`; a cell holder's
  `+0x18` u32 is non-zero when occupied), `+0x188` `std::map` head, `+0x190` count.
  Map node: key u32 at `+0x20`, `+0x28` Holder*. Holder `+0x00` = item entity*,
  `+0x18` u32 item key. Holder x/y not found yet (PoE 1: slot at holder `+8`).
- Item components (offsets from the item filter getters, confirmed):
  - Base: `+0x10` -> base info (`+0x10` u8 width, `+0x11` u8 height, `+0x50`
    -> row whose `+0xA0` is the base name wchar_t*); `+0xC6` influence bits,
    `+0xC7` bit 0 corrupted.
  - Mods: `+0x18` display name `std::wstring` (built lazily by
    `maybe_Mods::ensure_display_name` `0x28ff3b0`, flag `+0x267`), `+0x90` u8
    identified, `+0x94` u32 rarity, `+0x240` u32 item level, `+0x248` u32
    unidentified tier, `+0x264` u8 mirrored, `+0x26A` u8 synthesised.
    (PoE 1 rarity was at `+0xB4`.) The mod lists were not located.
  - Stack `+0x18` u32 stack size; SkillGem `+0x24` u32 gem level.
  - `g_item_filter_properties` `0x33c9000`: 51 entries {name, ?, getter, flag}
    (ItemLevel, Rarity, Identified, Corrupted, Width, Height, StackSize,
    GemLevel, Sockets, Quality...). Each getter shows how to read one
    property; ten are named `item_filter_prop_<Name>`.
  - Charges `+0x10` -> template (`+0x10`/`+0x14` per-use charges, used by
    `maybe_Charges::get_per_use` `0x2b347b0`), `+0x18` u32 current charges
    (confirmed: compared with per-use before a use).
  - Flask `+0x28` -> Flasks.dat row (`+0x20` i32 kind; 2 and 3 change which
    stat scales charges used; 3 might be charms, unconfirmed; `+0x10` compared too).
  - `maybe_Sessions::ClientInstanceSession::flask_has_charges` `0x366e60`
    (session, item): true when there is no Charges component or current >=
    per-use. This is how the client decides a flask or charm has enough charges.
- **Inventories component** (entity component, 0x138 bytes, ctor `0x21d9a20`,
  vtable `0x3a82c80`): an unordered_map at `+0xC8` and a vector of 12-byte
  {inventory id, ?, ?} at `+0x108` (`0x21dbcf0` handles weapon inventory ids
  2, 3, 14, 15, 79, 80 when a weapon is thrown). Probably the visible
  equipment of an actor, not the player's bag.
- **WorldItem** (vtable named by another agent): `+0x28` owned item entity
  (destroyed by the dtor `0x222e4c0` with a virtual delete; PoE 1 had the item
  at `+0x28` too).
- **Chest** (ctor `0x20c5c10`): `+0x160` template data (Chests row?),
  `+0x168` u8, `+0x169` = template `+0x25`, `+0x174` = template `+0x5C`.
  Which byte means "opened" is not confirmed.

## Skills

- The player's skills live in the **ActiveSkillManager** embedded in
  ClientActor at `+0x9E0` (ClientActor vtable slot `0x180`,
  `maybe_ClientActor::get_skill_manager` `0x18f79f0`, `lea rax,[rcx+9E0h]`).
  PoE 1 had it at Actor `+0x598`.
- `Skills::ActiveSkillManager::ActiveSkillManager` `0x256a240`, vtable
  `0x3abcf80`: `+0x140` owner entity, `+0x148/+0x150` vector of 16-byte
  {ActiveSkillInstance*, ctrl} (confirmed: `Game::Components::Actor::dump_info`
  `0x22266a0` lists "Active Skills" from it), `+0x160/+0x168` vector of
  ActiveSkillCooldown (0x50 bytes; `+0x44` = the skill key it belongs to)
  (guess: `maybe_..::for_each_cooldown_of` `0x2298180`).
  `SkillInstanceAdded` `0x22982f0`, `PutSkillOnCooldownInternal` `0x2297ce0`
  (named from their lambdas' RTTI).
- ActiveSkillInstance: `+0x58` -> dat row handle {row*, file*} of the skill's
  definition (row `+0` = Id; dump prints it; rows are 0x15C bytes per
  `0x2296980`, probably GrantedEffects or ActiveSkills), `+0x40` u32
  (top 3 bits a kind), `+0x44` u16 (an id), `+0xF0` u32 the key cooldowns
  match (66 = special), `+0x128/+0x130` vector of 16-byte entries. Skill stats:
  `sub_18d000(skill, stat_id, 0)`.

## Open questions / to confirm live

1. Life: read the player's Life component and check `+0x1E0/+0x1DC` against
   the HUD orb, mana `+0x238/+0x234`, ES `+0x278/+0x274`; reserve mana with an
   aura/persistent skill and check pool `+0x18/+0x1C`. Dump the Spirit vector
   (`+0x3D0`) with and without a spirit-reserving skill on.
2. Buffs: with a flask active, list `Buffs+0x160` and print each def Id,
   `+0x18`, `+0x1C`, `+0x40`; check `+0x1C` counts down and `+0x18` is the total.
3. Player: read name (`+0x1B0`), level (`+0x20C`), xp (`+0x1E0`) through
   `ClientInstanceSession+0x188` and through the player entity's Player component
   (they should be the same object).
4. Inventories: walk `session+0x1B8` (`+0x168` vector): log id, `+0x144`,
   cols/rows and item count of each; find which ids are main bag, flasks,
   charms, equipment; read holder fields to find x/y.
5. Flasks/charms: for each flask item read Charges `+0x18`, template
   `+0x10/+0x14`, Flask row `+0x20` (is 3 the charm kind?).
6. Skills: walk `ClientActor+0x9E0+0x148`, print each skill's `+0x58` row Id
   and `+0xF0`; cast a skill with a cooldown and look at the `+0x160` vector.
7. The other InventorySet at `session+0x358`, and the Life pools at
   `+0x298` and `+0x2E0`.

The layouts are in [re/types.h](../../re/types.h), the source of truth for types.
