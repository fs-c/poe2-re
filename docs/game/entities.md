# Entities and the component system

Names are the database's (re/symbols.json), types and fields re/types.h's; neither the
addresses nor the offsets are repeated here. "confirmed" = unambiguous from the code;
"guess" = inferred; **confirmed live [build]** = read in the running game.

How to reach the world, the entity manager and the local player from the
globals is in README.md "How to reach things"; this doc covers what hangs off
them. The PoE 1 design is still there, mostly with the same layout; what
moved: the entity manager is embedded in the world, and the local player is
a vector on the world (`Game::ClientGameWorld::get_local_players`, local
co-op), not a session field.

## An entity and its type

An entity is a `GameObject`. `GameObject.type_res` is its `.ot` type
resource: `Resource.path` is the metadata path (`Metadata/Monsters/...`),
`Resource.data` the `GameObjectType`. The type holds one component
**descriptor** per component (`GameObjectType.descriptors_begin`) and
`GameObjectType.component_index`, a flat hash map from the component's
**name literal pointer** to its index; the same index selects the
descriptor and the entity's component (`GameObject.components_begin`).

**Creation.** Server objects come from world packets, dispatched by
`Game::ClientGameWorld::on_world_packet`: `0x31B` →
`Game::GameObject::GameObject_from_stream`, `0x31C` →
`Game::GameObject::GameObject_from_stream_with_source` (an existing object,
looked up by id, is the source; components are shared through
`CreateComponents`' lambda). Objects the client makes itself (effects, UI
previews) come from `Game::GameObject::GameObject`, sub-objects of an entity
from `Game::GameObject::create_sub_object`. Every constructor runs
`component_holder_ctor`, asks the world's entity manager for an id, then
`Game::GameObject::CreateComponents` makes one component per descriptor and
each component's after-creation vfunc runs; the stream constructors then
register the object with `entity_manager_add`.

**Destruction.** `Game::GameObject::Delete` only marks the object (and its
sub-objects) in `GameObject.flags`; `entity_manager_flush_pending` destroys
the marked ones later through `entity_manager_destroy_object`, which runs
each component's on-removal vfunc and notifies the manager's listeners.
`entity_manager_delete_all` empties the manager when the world is torn down.

## Components

**Registration.** `startup_registration` builds the game-side registry
(`maybe_component_registry_ctor`; client side
`maybe_client_component_registry_ctor`): one *creator* per component name.
While a `.ot` is parsed, the creator of each component it lists makes the
type's descriptor; the descriptor's CreateComponent allocates the component
from its pool `g_pool_<Name>` (static objects built by `object_pool_ctor`
with the name) and runs the constructor. The Positioned chain, as an
example: `PositionedCreator::vftable` → `PositionedDescriptor::vftable` →
`maybe_PositionedDescriptor::create_component` (allocates from
`g_pool_Positioned`) → `Game::Components::Positioned::Positioned`, which
keeps the descriptor in `Positioned.type`.

**Classes.** A component's shared class `X` (`Game::Components::X::vftable`)
has client subclasses `ClientX` / `ClientInternalX` where one exists. Their
GetName (`Component.vtable` slot 14) returns the same `X`, so a lookup by
name returns whichever class the type instantiated (the live player's are
client subclasses: README.md's live list). A component vtable is named
without `maybe_` when its constructor is reached from a creator allocating
from the pool `X`. Item components (Mods, Sockets, Base, ...) have no GetName
at slot 14 and are not mapped.

**Lookup.** `Game::GameObject::get_component_<Name>` (and
`has_component_<Name>`) find the name literal's address in
`GameObjectType.component_index` (`ptr_hashmap_find`) and return the
component or null. The key is the literal's address, not its text. A reader
should not call them: they call `Resource::wait_loaded` on the type, which
blocks while it loads. The overlay scans the index's entries and compares
the names by text (`src/game/access.cpp`); the thunks' AOB, should one be
needed, is in `get_component_Stats`' comment.

### ObjectMagicProperties

Its debug dump (`Game::Components::ObjectMagicProperties::debug_dump`)
prints `Rarity: ` and `rarity_name` of `ObjectMagicProperties.rarity`
(0 normal, 1 magic, 2 rare, 3 unique; names from `Rarity.dat` rows 1..4).
**confirmed live [0x6b1d2c23]**: in Tomb of the Consort the act boss
`Metadata/Monsters/WifeMonster/WifeMonster` is 3, its summoned spirits and
`SkeletalKnightBossMinion` are 0. Every hostile monster read so far has one;
the capture's `monsters` check lists the nearest with their rarity. Bosses
are unique monsters; not every unique monster is a boss.

## The entity lists

The world's `EntityManager` (`world_get_entity_manager`) holds the area's
entities in two `std::map<u32 id, GameObject*>`: `entity_manager_find_by_id`
searches `EntityManager.map_a`, then `map_b`; `entity_manager_add` inserts
into `map_b`. **confirmed live [0x6b1c55aa]**: `map_a` holds what is active
(the player, its effects, nearby chests; in town the other players), `map_b`
the area's doodads, as PoE 1's awake/sleeping maps (counts in re/types.h and
README.md). Walk a map from its head's parent (the root); the node layout is
`StdMapNode`.

When an area changes, `States::InGameState::ConnectToInstance` builds the
next world while the area loads, and
`maybe_States::InGameState::on_world_loaded` swaps it in as the in-game
state's world (world.md), with its own, new entity manager.

### How far the game holds entities

The client holds only what is near the player: walking away, monsters, chests
and POIs leave both maps, and come back (same id) on return. **confirmed live
[0x6b1d2c23]** (capture `map_entities` `farthest`, G1_9 Tomb of the Consort):
held monsters up to 174 cells from the player, chests 184, minimap icons 215;
a few icons were held from anywhere in the area (947 cells: exits, the boss
room's icon). That is well beyond what the minimap reveals about the player
(world.md "Minimap"). The map's reader (`src/game/scene.cpp`) remembers marks
once they leave, and takes a remembered mark within 150 cells of the player
that the game does not hold for gone. Open: the exact radius, and whether it
is a circle; the reader logs a `marks_left` event on each area change (how far
marks were when they left: min, p10, median, max) to settle it.

### Chest

Component `Chest` (`Game::Components::Chest::Chest`, made by
`maybe_ClientChestDescriptor::create_component`). `Chest.descriptor` is the
type's `.ot` Chest section (`ChestDescriptor`, its keys stored by name by
`ChestDescriptor::parse_bool` and its siblings). `Chest.opened` starts 0 and
is the gate on opening for 62 callers (as PoE 1's); `Chest.locked` starts as
`ChestDescriptor.locked`. Both then come from the server: `Chest::read_state`
reads them from a flags byte, and `on_world_packet` sets them from a packet.
**confirmed from code [0x6b1d2c23]**.

`ChestDescriptor._48` set means opening waits on the StateMachine's `started`
(guess: strongboxes and other encounters). **Live [0x6b1d2c23]** (capture
`nearby`, G1_12 Freythorn): every chest around (`Metadata/Chests/...`:
Ezomyte chests, wicker baskets, forest caches, a MossyChest14MagicAndRare)
had `ChestDescriptor.opening_destroys` set and an `ObjectMagicProperties`, so a chest has a
rarity as a monster does; `ChestDescriptor.open_on_damage` was set on the Ezomyte chests and
baskets but not the caches, so it does not tell small containers apart from
caches. The map (`src/game/scene.cpp`) marks every Chest without a
MinimapIcon that is not opened, by its metadata name and rarity (normal
without an ObjectMagicProperties).

### Strongboxes

A strongbox is a Chest with a MinimapIcon, `Metadata/Chests/StrongBoxes/...`
(`ArmourerStrongboxLow`, `ResearchStrongboxLow`; its components: Positioned,
BaseEvents, Animated, Chest, Stats, ObjectMagicProperties, InteractionAction,
Functions, StateMachine, MinimapIcon, TriggerableBlockage, Render,
Targetable, Preload). Its encounter's three states, **confirmed live
[0x6b1d2c23]** (a probe logging its components' bytes as they changed, one
ArmourerStrongboxLow clicked and fought to the end):

| State | `Chest.opened` / `locked` | `MinimapIcon.hidden` |
|---|---|---|
| ready (not clicked) | 0 / 0 | 0 |
| running (clicked, its daemons alive; ~20 s here) | 0 / 1 | 0 |
| done (they are dead; the box opens) | 1 / 0 | 1 (the game hides its icon) |

Also seen: on the click `Targetable.targetable` went 0 and the StateMachine's
`Component.flag10` went 1 (back to 0 when the box went to the inactive entity
map). The reader (`src/game/scene.cpp`) tells a strongbox by its path and
reads its state from the Chest; the map keeps the game's icon while the game
shows it, rings it while the encounter runs and leaves a greyed box when it
is done. Open: whether other encounter chests with an icon (the Conquerors'
`SuppliesChestCampaign`, a `QuestChestBase`) lock the same way.

### Targetable

The targeting check (`maybe_can_target_entity`) rejects an entity when
`Targetable.targetable` is 0, or `Targetable._73` / `_74` are set. **Live
[0x6b1d2c23]** (capture `nearby`): `targetable` is 1 on monsters, an area
transition and a checkpoint. The map marks an entity with an
`InteractionAction` while `targetable` is set (an *interactable*, by its
metadata name). Open: whether it clears once the thing is used (a lever
pulled, a shrine taken), as PoE 1's equivalent did for doors and opened
chests.

## Open questions

1. Read `get_component_Positioned` live on the player: it must equal
   `GameObject.positioned`, and its `Component.owner` the player.
2. Whether objects marked deleted (`GameObject.flags` bit 0) stay in the maps
   until the flush; a reader should skip them.
3. Whether client-local objects (`GameObject.id >= 0x40000000`) are in the
   maps at all.
4. `GameObjectWeakPtr` (in RTTI'd signatures such as
   `TargetSelectorBase::SetHighlightedCorpse`) was not traced; likely
   `{GameObject*, generation/id}`. Not needed to reach entities.
