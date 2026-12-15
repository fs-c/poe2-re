# The character: life, buffs, items, inventories, skills

Names are the database's (re/symbols.json), types and fields re/types.h's; neither the
addresses nor the offsets are repeated here. "confirmed" = unambiguous from the code;
"guess" = inferred; **confirmed live [build]** = read in the running game.

Most of the fields here were confirmed from the components' debug dumps
(`Game::Components::Life::dump_info`, `Game::Components::Buffs::dump_info`,
`Game::Components::Player::dump_info`, `Game::Components::Actor::dump_info`): each prints its fields by name.

## Reaching things

- The player entity, its `ClientInstanceSession` and how to get from the
  globals to them are in [README.md](README.md) "How to reach things".
  A component is looked up by name (`Game::GameObject::get_component_<Name>`,
  [entities.md](entities.md) "Components"). The ones used here: on the
  character Life, Buffs, Player, PlayerClass, Actor, Stats, Inventories; on an
  item Base, Mods, Charges, Flask, Usable, Stack, SkillGem, Sockets, Quality,
  LocalStats; on an item lying on the ground WorldItem.
- The session holds two things of the local player's:
  - its Player component, `ClientInstanceSession.local_player_component`;
    its owner is the player entity, the same as the session's actor's
    (**confirmed live [0x6b1c55aa]**);
  - its **InventorySet**, embedded in the session (see "Items and
    inventories").

## Life

`Life` embeds one `VitalPool` per resource: `Life.life`, `.mana`, `.es`,
`.ward`, `.divinity`, and two unnamed ones, `.unknown_a` and `.unknown_b`.
Each pool has its own subclass vtable (`LifePool::vftable`, `ManaPool::vftable`,
`EnergyShieldPool::vftable`, `WardPool::vftable`, `DivinityPool::vftable`; the
two unnamed pools' are unnamed). `Game::Components::Life::Life` builds them,
each with its stat ids and its max read from the owner's Stats component
(`Life.stats`).

- A pool's value is `VitalPool.current` out of `VitalPool.max`. Reservation
  is `VitalPool.reserved_flat` plus `reserved_pct` (1/10000 of max):
  `VitalPool::get_reserved` adds them (the same formula as PoE 1),
  `VitalPool::get_unreserved_max` subtracts that from max, and
  `VitalPool::set_current` clamps to it and notifies the Life.
  `VitalPool::reserve`/`unreserve` change the reservation.
- `Game::Components::Life::update` is the per-frame tick: nothing while
  life is 0, else each pool's regen.
- **Spirit** (new in PoE 2) is not a pool: it is a vector of `LifeSpiritEntry`
  (`Life.spirit_begin`), each printed by the dump as
  `Spirit {index}: {value} ({reserved} reserved)`. Which of the two numbers is the total and which the
  free amount is open.

**Confirmed live [0x6b1c55aa]** (`tools/deploy.sh capture`): life, mana and ES
current/max matched the game; `unknown_a` read max 30 and `unknown_b` max 3000,
both current 0. What they are is open; `unknown_a` might be Rage (guess:
re/types.h).

## Buffs

The Buffs component (`Buffs`) holds a `std::vector<BuffInstance*>` (`Buffs.begin`).
`Game::Components::Buffs::update` calls `Game::Components::Buffs::tick_buff`
for each, which (unless the buff is
hidden, `BuffInstance.flags`) calls `Buffs::BuffInstance::tick`: that lowers
`BuffInstance.remaining` by dt times `BuffInstance.rate`, unless the timer is
frozen (`BuffInstance.state`). The server's updates come through
`maybe_Game::Components::Buffs::apply_update`, keyed by `BuffInstance.id`,
which can refresh `remaining` to `BuffInstance.duration` (so `duration` is the
total: guess). `Game::Components::Buffs::remove_charges` lowers `BuffInstance.charges`.

- A buff's name is its definition's Id (`BuffInstance.definition`).
- Its numbers are `BuffInstance.values_begin`, named in order by the
  definition's stat lists (confirmed: `Buffs::BuffInstance::dump`).
- Flask and charm effects and frenzy/power/endurance charges are buffs in this
  list as in PoE 1 (guess: not checked in PoE 2).

## Player and PlayerClass

`Player.name`, `Player.experience` and `Player.level` (confirmed: the dump;
name and level **confirmed live [0x6b1c55aa]**, on the player's
`ClientPlayer`). The class and ascendancy are one byte,
`PlayerClass.class_and_ascendancy`: the dump prints the class from
`g_class_names` and the ascendancy from `g_ascendancy_names`, two name tables
`character_class_tables_init` fills on first use.

## Items and inventories

An item is an entity (GameObject) with item components.

- **InventorySet** (`Items::InventorySet`): the player's inventories by id,
  embedded in its `ClientInstanceSession` (about 30 sites hand that to
  `Items::InventorySet::get_inventory`). The ids are Inventories.dat ids.
  `get_inventory` binary-searches `InventorySet.begin` by id;
  `Items::InventorySet::get_inventory_by_slot` maps a slot index to an id
  first (`InventorySet.slot_ids_begin`). The class is confirmed by
  `Items::UsableItemActionManagerCommon::CanApplyItem`, which takes a
  `const InventorySet&` (RTTI). **Confirmed live [0x6b1c55aa]**: 122
  inventories, sorted by id; id 1 is the 12x5 main inventory. The session holds
  a second InventorySet; what it holds is open.
- **Inventory** (`Items::Inventory`; layout guessed from use sites, as PoE 1's,
  cols and rows confirmed live): a grid of cells (`Inventory.cells`, index
  `x + y * cols`) and a map from item key to holder (`Inventory.items_map_head`).
  A holder (`InventoryHolder`) points to the item entity. Where an item sits
  in the grid (its holder's x/y) was not found.
- **Item components**: `g_item_filter_properties` lists the item filter's 51
  properties (ItemLevel, Rarity, Identified, Corrupted, Width, Height,
  StackSize, GemLevel, Sockets, Quality, ...), each with a getter that reads
  it; ten getters are named `item_filter_prop_<Name>`. They give
  `BaseComponent` (size, influence, corrupted), `Mods` (rarity, identified,
  item level, ...; its display name is built once by
  `maybe_Mods::ensure_display_name`; the mod lists were not located),
  `StackComponent.size` and `SkillGem.level`.
- **Flasks and charms**: `maybe_Sessions::ClientInstanceSession::flask_has_charges`
  is how the client decides one can be used: it has no Charges component, or
  `Charges.current` is at least `maybe_Charges::get_per_use` (the template's
  per-use plus LocalStats). `Flask.row` is the Flasks.dat row; its kind (1,
  2 or 3) changes which stat scales the charges used; code that takes only
  charms tests for 3 (confirmed: decompiled), so guess: 1 life, 2 mana.
- **Using a flask** (confirmed: decompiled [0x6b1e2cdf]): the flask
  inventory is the InventorySet's slot 11 (`InventorySet.slot_ids_begin`).
  `Sessions::ClientInstanceSession::send_use_flask` sends packet 0x97 with
  the slot (nothing while the player is dead); the flask bar's click
  handlers call it. The game's "use life/mana flask" input action
  (`maybe_InGameInputManager::handle_input_action`) picks the slot with
  `Sessions::ClientInstanceSession::find_flask_of_class` (the first flask
  of an item class with charges for a use; `item_get_class_id`: LifeFlask
  1, ManaFlask 2, from the game's own table of item class names) and uses
  it with `Sessions::ClientInstanceSession::use_flask_slot` (the packet,
  then the item's use sound), and shows a message when none can be used.
  The overlay's flasks call those two on the window thread
  (`src/game/guard.cpp`).
- **Inventories component** (`Game::Components::Inventories::create`): not the
  player's bag. `Game::Components::Inventories::OnWeaponThrown` records a
  thrown weapon (inventory ids 2, 3, 14, 15, 79, 80) with its visual item, so
  guess: an actor's visible equipment.
- **WorldItem**: an item on the ground owns its item entity (`WorldItem.item`;
  `Game::Components::WorldItem::dtor` deletes it).
- Chests: [entities.md](entities.md) "Chest".

## Skills

The player's skills are in its `Skills::ActiveSkillManager`, embedded in its
ClientActor (`maybe_ClientActor::get_skill_manager` returns it):
`ActiveSkillManager.skills_begin` is the list
`Game::Components::Actor::dump_info` prints as
"Active Skills", `ActiveSkillManager.cooldowns_begin` the running cooldowns
(`ActiveSkillCooldown`, matched to a skill by
`maybe_Skills::ActiveSkillManager::for_each_cooldown_of`). The manager hears of
a new skill in `Skills::ActiveSkillManager::SkillInstanceAdded` and starts a
cooldown in `Skills::ActiveSkillManager::PutSkillOnCooldownInternal` (both named by their lambdas' RTTI).

What an `ActiveSkillInstance` holds (its key, its GrantedEffectsPerLevel row,
its stats, its cooldown group) is in [monsters.md](monsters.md) "The monster
itself" (a monster's skills at runtime are the player's too) and
[actions.md](actions.md). One more: the top 3 bits of
`ActiveSkillInstance.skill_key` look like a kind (guess).

## Open questions / to confirm live

1. Life: reserve mana with a persistent skill and read the pool's
   `reserved_flat`/`reserved_pct`; read the Spirit vector with and without a
   spirit-reserving skill; name `unknown_a`/`unknown_b` (their max stat ids are
   in re/types.h; the stat's name is its Stats.dat row's Id, data.md).
2. Buffs (`tools/deploy.sh capture` with a flask active; none were on at the
   last capture): `remaining` counts down and `duration` is the total.
3. Inventories: which ids are the flasks, charms and equipment; the holder's
   x/y; what the session's second InventorySet holds.
4. Flasks/charms: `Charges.current` and the template's per-use against the
   game's numbers; whether Flasks.dat kind 3 is the charms.
5. Skills: walk the player's skill list and print each skill's row Id; use a
   skill with a cooldown and read the cooldown list.
