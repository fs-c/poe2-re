# Entities and the component system

Build `0x6b1badc3`. All addresses are RVAs (image base `0x140000000`).
Names in backticks are the database's.

## Summary

The PoE 1 design is still there, and most offsets have not moved:

- An entity is a `Game::GameObject` (0x280 bytes, vtable `0x3a7f338`). It holds a
  pointer to its `.ot` type **resource** (`+0x08`), a vector of component
  pointers (`+0x10`), its owner world (`+0x78`), its id (`+0x88`) and flags
  (`+0x8C`).
- The resource's loaded object (`*(res+0x28)`) is the `GameObjectType`. It has
  a vector of per-type **component descriptors** (`+0x10`) and a flat hash map
  from component **name literal pointer** to index (`+0x28`). The index is the
  same in the type's descriptor vector and the entity's component vector.
- A component is created by its descriptor's vfunc `+0x08(desc, owner)`. That
  allocates the component from a per-component memory pool (a global named
  after the component) and runs its constructor. Component base: `+0x00`
  vtable, `+0x08` owner `GameObject*`.
- Lookup by name: `Game::GameObject::get_component_<Name>` (shape 0x74 bytes,
  one per component, 85 named here) does
  `type = *(*(go+8)+0x28); i = map_find(type+0x28, "<Name>"); return i==-1 ? 0 : go->components[i]`.
  The key is the address of the name string in `.rdata` (hashed as 8 bytes),
  **not** its text. Read the map yourself: calling the thunk is fine, but
  `Resource::wait_loaded` (`0x26237d0`) blocks on the resource if it is not
  loaded yet.
- The entities of the current area are in the client world's embedded **entity
  manager** (`world+0x740`). It has two `std::map<u32 id, GameObject*>`, at
  `+0x10` and `+0x20`, as in PoE 1. `entity_manager_find_by_id` (`0x21998e0`)
  searches both.
- Local player(s): `world+0x5D0` is a `std::vector<GameObject*>` (world vfunc
  `+0x150`, used by GEAL `GetLocalPlayer`). The world itself is at
  `InGameState+0x290` (world.md): the in-game state's "Got Instance Details
  from login server" handler (`0x11d1590`, vtable `0x3662840` slot 35)
  allocates the 0x1548-byte world into `+0x4F8` while the area loads, and
  0x11d4010 moves it to `+0x290`.
- Entities are created from world packets: opcode `0x31B` → `GameObject_from_stream`,
  `0x31C` → `GameObject_from_stream_with_source` (dispatcher
  `Game::ClientGameWorld::on_world_packet`, `0x2513fb0`). They are destroyed by
  `Game::GameObject::Delete` (`0x2199330`, which marks them) and then
  `entity_manager_destroy_object` (`0x219ac60`).

## How to reach things

```
InGameState (*(g_the_game)+0x90, vtable 0x3662840; control-flow.md)
  +0x290 -> ClientGameWorld (0x1548 bytes, vtable 0x3920708; +0x4F8 while loading)
              +0x5D0/+0x5D8 vector<GameObject*> local players
              +0x740        EntityManager (embedded; vfunc +0x1E0 returns it)
                              +0x10 std::map<u32, GameObject*>  (map A)
                              +0x20 std::map<u32, GameObject*>  (map B; new objects inserted here)
GameObject
  +0x08 -> type Resource  (+0x08 std::wstring metadata path, +0x28 -> GameObjectType)
  +0x10/+0x18 vector<Component*>  (index = GameObjectType name map value)
  +0x88 u32 id ; +0x8C u8 flags ; +0x98 -> Positioned
```

MSVC `std::map` node (confirmed in `entity_manager_find_by_id`): `+0x00` left,
`+0x08` parent, `+0x10` right, `+0x19` u8 is-nil, `+0x20` u32 key (id), `+0x28`
`GameObject*`. The map object is `{head*, size}`: head at `+0x00`, size at
`+0x08`. Walk the tree from `head->parent` (root). The world destructor iterates
map A in order (`head->left` = first).

## GameObject (`Game::GameObject`)

The constructors are `0x2197c10` (57 callers: objects the client makes itself,
e.g. effects and UI previews), `0x2198140` (from a server stream) and
`0x2198560` (from a stream plus a source object). `0x2197e50` is a fourth,
unnamed one. Each one calls `component_holder_ctor` (`0x2a99630`; base vtable
`0x3b3d2d0`), sets the vtables, then reads `+0x78` = world and asks it for an
id: `world->vfunc(+0x1E0)` (entity manager) then `->vfunc(+0x18)(type+0x2D4 byte, kind)`.
It then calls `Game::GameObject::CreateComponents` (`0x2198300`, named by the
RTTI of its lambda), then vfunc `+0x10` of every component, and the stream
constructors call `entity_manager_add`. The packet handler allocates 0x280
bytes for `0x31B`.

| Off | Type | Meaning | How known |
|---|---|---|---|
| 0x00 | vtable | `0x3a7f338` | confirmed (ctors) |
| 0x08 | Resource* | the `.ot` type resource. Its `+0x08` is a `std::wstring` (MSVC: buf/ptr +0x08, size +0x18, cap +0x20), the metadata path, printed by `GameObject::Delete`'s "CannotBeDeleted" message. `+0x28` is the `GameObjectType*`, `+0x3C` the refcount, `+0x40` the load state (2 = loaded) | confirmed |
| 0x10 | Component** | components begin | confirmed (thunks, CreateComponents) |
| 0x18 | Component** | components end | confirmed |
| 0x28 | vtable | secondary vtable `0x3a7f350` | confirmed |
| 0x50 | ptr | `type+0x298` when the type's vector `+0x2A0` is non-empty | confirmed, meaning unknown |
| 0x58 | exception_ptr | | from the ctor's unwind |
| 0x78 | World* | owner world (the ctor's `a3`) | confirmed |
| 0x80 | ? | zeroed in the ctor | |
| 0x88 | u32 | id. Ids `>= 0x40000000` are client-local (`entity_manager_add` and the world destructor treat them apart) | confirmed |
| 0x8C | u8 | flags: bit0 deleted / marked for deletion (`Delete` sets it, the world skips such objects), bit1 being destroyed, bit2 in the manager's pending list (+0x30), bit4 CannotBeDeleted | confirmed (code) |
| 0x8D | u8 | flags: bit2 tested by the world destructor | unknown |
| 0x8E | u8 | flags: bit0 = the `+0xE8` vector contains 53, bit1 tested by the world | unknown |
| 0x98 | Positioned* | set by the Positioned ctor (`owner+0x98 = this`) | confirmed |
| 0xA0 | ptr | non-null takes another removal path in the manager | unknown |
| 0xC8 | GameObject* | source object for `_with_source` creation (components shared through a lambda filter) | confirmed (CreateComponents) |
| 0xD0/0xD8 | vector<GameObject*> | sub-objects. Deletion recurses into them, and destroy throws if non-empty | confirmed |
| 0xE8/0xF0 | vector<u32> | some ids/flags (53 tested) | unknown |
| 0x100 | ? | `+0x100`, `+0x180`, `+0x200`: three small-buffer containers (ptr at +8 points to inline storage) | ctor |
| 0x280 | | size | confirmed (allocation for 0x31B) |

## GameObjectType

`*(*(go+8)+0x28)`. That the class is `Game::GameObjectType` is a guess, from the
RTTI vocabulary.

| Off | Meaning | How known |
|---|---|---|
| 0x10/0x18 | vector of component descriptors (`component_descriptor_at` `0x15b2250`) | confirmed |
| 0x28 | flat hash map name→index: entries begin (`+0x28`), end (`+0x30`). Entry `{const char* name_literal, i32 index}` (16 bytes). Control words `+0x40`, shift byte `+0x66` | confirmed (`ptr_hashmap_find` `0x1d3c60`) |
| 0x90/0x98 | type name (passed to the "Invalid static component index {} on type {}" log) | guess |
| 0x298..0x2A8 | something copied to `go+0x50` | |
| 0x2D4 | u8 passed to the id allocator | confirmed |

Hash used by the map (if you look up keys yourself): FNV-1a 64 over the 8 bytes
of the key pointer, then `hi64(h * 0x9E3779B97F4A7C15) ^ lo64(...)`. The bucket
is `h >> shift`, the tag `(h & 0xFF) | 0x100`. Simpler for a reader: scan the
entries linearly (begin..end, 16 bytes each) and compare the key with the name
literal's address. Get that address from a `get_component_<Name>` thunk's
`lea rax, <name>` at `+0x2D`, as PoE 1 did. Thunk AOB (from `get_component_Stats` `0x1c26b0`):
`48 89 5C 24 18 57 48 83 EC 20 48 8B F9 48 8B 49 08 48 85 C9 74 05 E8 ?? ?? ?? ?? 48 8B 47 08 4C 8D 44 24 30 48 8D 54 24 38 48 8B 58 28 48 8D 05 ?? ?? ?? ?? 48 89 44 24 30 48 8D 4B 28 E8`.
This is byte for byte PoE 1's `kGetComponentThunkAob` (checked against `0x1c26b0`). Keep PoE 1's tail `?? ?? ?? ?? 48 8B 00 48 3B 43 30`, which leaves out the has_/helper functions that share the lookup.

## Components

Base: `+0x00` vtable, `+0x08` owner `GameObject*`, `+0x10` u8. GetName (returns
the registered name) is at vtable `+0x70` (slot 14) for the in-world component
classes. Removal calls vfunc `+0x78`, and vfunc `+0x10` runs after creation.

Registration (`maybe_component_registry_ctor` `0x20c71e0`, a 0x3D0-byte object
built in `0x140bd0`; client side `maybe_client_component_registry_ctor`
`0x190d100`): one embedded *creator* per component, `{vtable, owner}`, inserted
by name into a `map<string, creator*>` at `registry+0x10`. Creator vtable:
`+0x00` CreateDescriptor (makes the per-type descriptor while the `.ot` is
parsed), `+0x08` GetName. Descriptor vtable `+0x08` = CreateComponent(desc,
owner): it allocates from the pool `g_pool_<Name>` (static objects made by
`0x11e9050(obj, "<Name>")`, e.g. Positioned's at `0x4bfb9b0`) and runs the ctor.
Example: Positioned creator vtable `0x3a71fc8` → descriptor vtable `0x3a72748`
→ `maybe_PositionedDescriptor::create_component` `0x20e62f0` (0x568 bytes) →
`Game::Components::Positioned::Positioned` `0x20e64a0` → vtable `0x3a77f60`;
the descriptor is stored at `+0x158`.

Component vtables named (`Game::Components::X::vftable`; confirmed when the ctor
is reached from a creator allocating from pool `X`):

| Component | vtable | | Component | vtable |
|---|---|---|---|---|
| Actor | 0x3a889c0 | | ClientActor | 0x3928180 |
| ClientInternalActor | 0x3ab9d38 | | Animated | 0x3a823c8 |
| Beam / ClientBeam | 0x3a72560 / 0x3929950 | | BlightTower | 0x3a897f0 |
| Chest / ClientChest | 0x3a721c8 / 0x3927428 | | GlobalAudioParamEvents | 0x3932988 |
| GroundEffect / ClientInternalGroundEffect | 0x3a70000 / 0x3abc788 | | ItemDisplayCase / Client… | 0x3a83ba0 / 0x39293d8 |
| Life | 0x3a84478 (named `Game::Components::Life::vftable` by another agent) | | Movement | 0x3a830f0 |
| ObjectSpawner | 0x3a846c8 | | Pathfinding | 0x3a84040 |
| Player | 0x3a77b68 (`Game::Components::Player::vftable`, another agent) | | ClientPlayer | 0x3932d78 |
| Positioned | 0x3a77f60 | | Render | 0x3933cb0 |
| Sector / ClientSector | 0x3a76438 / 0x3933750 | | Shrine / ClientShrine | 0x3a76348 / 0x3932cb8 |
| SoundEmitter | 0x39339a0 | | Stats / ClientInternalStats | 0x3a76fd0 / 0x3abc570 |
| WorldItem / ClientWorldItem | 0x3a89620 / 0x39327c8 | | | |

Guessed (`maybe_`): Monster 0x3a83588, Targetable 0x39326a0,
Inventories 0x3a82c80, MinimapIcon 0x3a842b0,
AreaTransition 0x3a82810 / ClientAreaTransition 0x39272c0, NPC 0x3a83730 /
ClientNPC 0x3928ca8, Monolith 0x3a84100 / 0x3929ad0, HideoutDoodad 0x3a829f8 /
0x3928f20, Pointer 0x3a768e8 / 0x39323c0, Projectile 0x3a76cc8 / 0x3932fe8,
StateMachine 0x3a776e8 / ClientInternal 0x3aba3e0, Transitionable 0x3a89490 /
0x3abc170, TriggerableBlockage 0x3a898b0 / 0x3abbfe8, Portal 0x3a76120 /
ClientInternalPortal 0x3aba5a8, LimitedLifespan 0x3a82ac8, PetAi 0x3a77910,
PlayerClass 0x3a765c0, InteractionAction 0x3a838e0, Timer 0x3a89b50. Buffs is
0x3a71c70 (`Game::Components::Buffs::vftable`, another agent). Item components (Mods, Sockets, Base,
...) have no GetName at slot 14 and are not mapped. Their creators are at
0x3ad28c0..0x3ad3040.

The pattern: the shared class `X` sits at 0x3a6xxxx–0x3a9xxxx; `ClientX`
(0x392xxxx–0x393xxxx) and `ClientInternalX` (0x3ab/0x3abc) derive from it.
Their GetName returns the same `X`, so a lookup by name returns whichever
class the type instantiated.

### ObjectMagicProperties

Vtable `0x3a846c8` (build `0x6b1d2c23`; confirmed: slot 14, GetName, returns
`"ObjectMagicProperties"`). Slot 13, `ObjectMagicProperties::debug_dump`
(`0x21f30d0`), prints `Rarity: ` then `rarity_name` (`0x2aae940`) of the u32
at `+0x144`. `rarity_name` takes 0..3 and builds its names from `Rarity.dat`
rows 1..4.

| Off | Type | Meaning | How known |
|---|---|---|---|
| 0x144 | u32 | rarity: 0 normal, 1 magic, 2 rare, 3 unique | confirmed (debug_dump; live [0x6b1d2c23]: in Tomb of the Consort the act boss `Metadata/Monsters/WifeMonster/WifeMonster` is 3; its summoned spirits and `SkeletalKnightBossMinion` are 0) |

Every hostile monster read so far has one. The capture's `monsters` check
lists the nearest of them with their rarity. Bosses are unique monsters; not
every unique monster is a boss.

`get_component_<Name>` thunks (85, `Game::GameObject::get_component_*`) and
`has_component_<Name>` (`Game::GameObject::has_component_*`, bool, shape 0x4e).
Another agent named 18 of the same thunks `Entity::get_<Name>` first (Actor,
Player, Life, Stats, Buffs, Mods, SkillGem, Chest, Sockets, Base, WorldItem,
Stack, Flask, Charges, Usable, Quality, Inventories, PlayerClass): these are the
same function shape and should be renamed to `Game::GameObject::get_component_*`
so that there is one convention.

## Entity manager (world+0x740)

| Off | Meaning | How known |
|---|---|---|
| 0x00 | vtable (vfunc +0x18 allocates ids) | ctor call |
| 0x08 | u32 count/threshold of the +0xD0 vector | add |
| 0x10 | std::map<u32, GameObject*> A (checked first by find; "Replacing deleted object with id" when the id is still here) | confirmed |
| 0x20 | std::map<u32, GameObject*> B (new objects are inserted here, `0x21aaa60`) | confirmed |
| 0x30/0x38 | vector<GameObject*> pending (objects with flags bit2) | confirmed |
| 0x48/0x50 | vector | |
| 0x60/0x68 | vector of listeners (vfunc +0 (GameObject*) on removal) | confirmed |
| 0xA8 | map | add |
| 0xB8..0xC8 | vector<GameObject*> queued for destroy (`entity_manager_flush_pending`) | confirmed |
| 0xD0/0xD8 | vector<GameObject*> | add |
| 0xE8/0xF0 | vector<GameObject*> (objects not in map B) | destroy |

PoE 1 had the same two maps, awake at `+0x10` and sleeping at `+0x20` (Area+0xA48).
In PoE 2 new objects go into `+0x20` first, so which map holds the awake
(nearby) entities is not settled: see the open questions.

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

Component `Chest` (ctor `Game::Components::Chest::Chest` 0x20c61a0, made by
`maybe_ClientChestDescriptor::create_component` 0x1908e80; layout in
re/types.h). **confirmed from code [0x6b1d2c23]**:

| Off | What | How known |
|---|---|---|
| +0x160 | `ChestDescriptor*`: the type's `.ot` Chest section | ctor; its keys are stored by `ChestDescriptor::parse_bool` 0x20c5460 (and `_float`, `_int`, `_string`) by name |
| +0x168 | u8 opened | ctor sets 0; read as the gate on opening by 62 callers (as PoE 1's `kChestOpened` 0x168) |
| +0x169 | u8 locked | ctor copies the descriptor's `locked` (+0x25) |

Both then come from the server: `Chest::read_state` 0x20c6050 reads a flags
byte (bit 0 opened, bit 1 locked, bits 2..4 +0x16A, +0x16C, +0x16B, then u8
+0x16D, +0x16E), and `ClientGameWorld::on_world_packet` (at 0x2516623) sets
+0x168, +0x169, +0x16E, +0x16B from a packet.

The descriptor's flags: `+0x20 opening_destroys`, `+0x21 large`,
`+0x24 open_on_damage`, `+0x25 locked`, `+0x2A silent_lock`, `+0x2C rarity`;
`+0x48` set means opening waits on the StateMachine's `started` (guess:
strongboxes and other encounters). **Live [0x6b1d2c23]** (capture `nearby`,
G1_12 Freythorn): every chest around (`Metadata/Chests/...`: Ezomyte chests,
wicker baskets, forest caches, a MossyChest14MagicAndRare) had
`opening_destroys` set and an `ObjectMagicProperties`, so a chest has a rarity
as a monster does; `open_on_damage` was set on the Ezomyte chests and baskets
but not the caches, so it does not tell small containers apart from caches.
The map (`src/game/scene.cpp`) marks every Chest without a MinimapIcon that
is not opened, by its metadata name and rarity (normal without an
ObjectMagicProperties).

### Strongboxes

A strongbox is a Chest with a MinimapIcon, `Metadata/Chests/StrongBoxes/...`
(`ArmourerStrongboxLow`, `ResearchStrongboxLow`; its components: Positioned,
BaseEvents, Animated, Chest, Stats, ObjectMagicProperties, InteractionAction,
Functions, StateMachine, MinimapIcon, TriggerableBlockage, Render,
Targetable, Preload). Its encounter's three states, **confirmed live
[0x6b1d2c23]** (a probe logging its components' bytes as they changed, one
ArmourerStrongboxLow clicked and fought to the end):

| State | Chest opened / locked | MinimapIcon hidden |
|---|---|---|
| ready (not clicked) | 0 / 0 | 0 |
| running (clicked, its daemons alive; ~20 s here) | 0 / 1 | 0 |
| done (they are dead; the box opens) | 1 / 0 | 1 (the game hides its icon) |

Also seen: on the click Targetable `+0x69` went 0 (no longer targetable) and
StateMachine `+0x10` 1 (back to 0 when the box went to the inactive entity
map). The reader (`src/game/scene.cpp`) tells a strongbox by its path and
reads its state from the Chest; the map keeps the game's icon while the game
shows it, rings it while the encounter runs and leaves a greyed box when it
is done. Open: whether other encounter chests with an icon (the Conquerors'
`SuppliesChestCampaign`, a `QuestChestBase`) lock the same way.

### Targetable

Component `Targetable`: a block of u8 flags at `+0x68..+0x77` and a pointer
at `+0x48` to its type's data. The targeting check (0x1f22e0) rejects an entity
when `+0x69` is 0, or `+0x73`/`+0x74` are set. Live [0x6b1d2c23] (capture
`nearby`): `+0x69` is 1 on monsters, an area transition and a checkpoint.
The map marks an entity with an `InteractionAction` while `+0x69` is set
(an *interactable*, by its metadata name). Open: whether `+0x69` clears once
it is used (a lever pulled, a shrine taken), as PoE 1's `+0x50` did for doors
and opened chests.

## Key functions

| RVA | Name | What |
|---|---|---|
| 0x2197c10 | `Game::GameObject::GameObject` | ctor (client-made objects) |
| 0x2198140 | `Game::GameObject::GameObject_from_stream` | ctor for packet 0x31B; registers with the manager |
| 0x2198560 | `Game::GameObject::GameObject_from_stream_with_source` | ctor for packet 0x31C |
| 0x2198300 | `Game::GameObject::CreateComponents` | fills +0x10 from the type's descriptors |
| 0x2a997a0 | `component_holder_create_components` | same, generic (items etc., 35 callers) |
| 0x2a99630 | `component_holder_ctor` | base ctor (+0x08 resource, +0x10 vector) |
| 0x2199330 | `Game::GameObject::Delete` | mark for deletion (recursive) |
| 0x15b2250 | `Game::GameObjectType::component_descriptor_at` | descriptor i |
| 0x15b1a30 | `Game::GameObjectType::get_descriptor_AOSet` | example of a by-name descriptor getter |
| 0x1d3c60 | `ptr_hashmap_find` | the name→index map find |
| 0x26237d0 | `Resource::wait_loaded` (another agent's name) | called by every thunk on `go+8` |
| 0x21998e0 | `entity_manager_find_by_id` | id → GameObject* |
| 0x219a120 | `entity_manager_add` | register by id |
| 0x219ac60 | `entity_manager_destroy_object` | final destroy |
| 0x219a860 | `entity_manager_flush_pending` | deferred deletes |
| 0x219a930 | `entity_manager_delete_all` | world teardown |
| 0x5dc710 | `world_get_entity_manager` | `lea rax,[rcx+0x740]`, world vfunc +0x1E0 |
| 0x2513120 | `Game::ClientGameWorld::get_local_players` | world vfunc +0x150 |
| 0x2513fb0 | `Game::ClientGameWorld::on_world_packet` | object create/task packets (0x31B, 0x31C, 0x320, 0x323, 0x324, 0x326, 0x2DA, 0x208) |
| 0x20c71e0 | `maybe_component_registry_ctor` | registers game component creators |
| 0x190d100 | `maybe_client_component_registry_ctor` | client component creators |

World vtables: `0x3920708` (`Game::ClientGameWorld::vftable`, the one the
instance session creates) and `0x35da050` (derived from it, ctor `0xd32a80`.
Another world, e.g. a preview; it also creates GameObjects).

## Compared with PoE 1 (poe-re offsets.hpp)

Same: `go+0x08` details/type resource with the wstring path at `+0x08`,
`*(go+8)+0x28` type with the name map at `+0x28/+0x30` (entries 16 bytes,
key = literal pointer), components at `go+0x10`, area/world at `+0x78`, id at
`+0x88`, flags at `+0x8C`, Positioned/"location" at `+0x98`, two id→object maps
at manager `+0x10/+0x20`, and the thunk AOB shape. Different: the entity
manager is at world `+0x740` (PoE 1 Area+0xA48), the manager getter is world
vfunc `+0x1E0` (PoE 1 +0x188/+0x190), and the local player is a vector at world
`+0x5D0` (local co-op), not a session field.

## Open questions / to confirm live

1. **confirmed live [0x6b1c55aa]**: map A (`+0x10`) holds what is near and alive (18: the player, its
   effects, a checkpoint, a chest; 17 within 150 cells), map B (`+0x20`) the
   area's doodads (1089, across the area), as PoE 1's awake/sleeping. Every
   node's object was a GameObject with `+0x88 == key`. Was: which of the two maps holds the entities around the player: dump the sizes of
   `world+0x740+0x10` and `+0x20` (map `+0x08` = size) in town and in a busy area.
   Also check that every node's `+0x28` object has vtable `0x3a7f338` (RVA) and
   `+0x88 == key`.
2. The path from a global to the world (`InGameState+0x290`): from the game-state
   doc (InGameState → session). Then check that `world` has vtable RVA `0x3920708`
   and that `world+0x5D0` holds one GameObject whose type path (`*(*(go+8)+8)`,
   wstring) is `Metadata/Characters/...`.
3. Read `get_component_Positioned` live on the player: the result must equal
   `go+0x98`, and its `+0x08` must be `go`.
4. Whether `go+0x8C` bit0 objects stay in the maps until the flush. A reader
   should skip them.
5. The id ranges: are client-local objects (`id >= 0x40000000`) in the maps at
   all?
6. `GameObjectWeakPtr` was not traced. It is used in RTTI'd signatures
   (`TargetSelectorBase::SetHighlightedCorpse`, `BaseMeleeDashAttack`); its
   layout is likely `{GameObject*, generation/id}`. Not needed to reach entities.

The layouts are in [re/types.h](../../re/types.h), the source of truth for types.
