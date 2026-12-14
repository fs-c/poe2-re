# Data files, resources and stats

Names are the database's (re/symbols.json), types and fields re/types.h's; neither the
addresses nor the offsets are repeated here. "confirmed" = unambiguous from the code;
"guess" = inferred; **confirmed live [build]** = read in the running game.

Everything here is reached from the resource manager or from an entity's `Stats` component,
not from `g_the_game`; for the entity itself see [README "How to reach things"](README.md#how-to-reach-things).

## Resources

Every game file the code uses is a **resource** (`Resource`): the path, an intrusive refcount
and a load state, made once per path by the **resource manager**.

- `resource_manager` returns `g_resource_manager` (`ResourceManager`), made on first call by
  `resource_manager_create`: 16 shards, each a flat hash map path hash -> `Resource*` under
  its own critical section. The key is `murmur_hash64a` (MurmurHash64A, confirmed by
  decompiling) of the UTF-16 path as the code writes it (`Data/Balance/Stats.dat`, no
  lower-casing); the seed and shard rule are with `ResourceManager`.
- Each resource type has its own `resource_get_or_create_<T>` (C++ templates): lock the shard,
  find the hash; if absent `resource_new_<T>` makes it and `resource_manager_start_load`
  either queues a load job or loads it at once through vtable slot 1 (`Resource::wait_loaded`).
  Found or made, it is refcounted and stamped with `g_resource_epoch`, which only
  `States::InGameState::ConnectToInstance` advances (guess: so that unused resources can
  be unloaded). It returns the `Resource*`, maybe still loading.
- `Resource::load` allocates `Resource.data`, calls `Resource.fn_create` (for a table: the
  loader), then the upload callback, then `Resource::set_state` to loaded or failed (logging
  `Failed to create resource "<path>"`). The game calls `Resource::wait_loaded` before every
  read of `Resource.data`: loaded returns, new loads on the calling thread, loading waits.
  **A reader outside the game checks `Resource.state == 2` before following `Resource.data`.**
- Code keeps a plain `Resource*` and increments / decrements `Resource.refcount` around use.
  A row reference is a `Resource::ChildHandle<Loaders::<T>, Loaders::<T>_Row>` (`DatRowRef`):
  the row and its table, the table refcounted.

## .dat tables (Loaders)

874 UTF-16 `Data/Balance/<T>.dat` paths (plus `Data/mat_table.dat`) and 873
`Utility::TypeIDImpl::PrettyName<class Loaders::<T>>(void)` strings. A table is a resource
whose data is a `Loaders::<T>` object (`DatTable`). Each table has its own instantiated code,
which `tools/ida/mechanical.py` (`dat_tables`) names on every build:

- `resource_new_<T>`: allocates the resource with `maybe_LoaderResource::vftable` and the
  table's callbacks and data size. Found as the only function loading the `.rdata` pointer to
  the middle of the PrettyName string (at `Loaders::`; IDA shows no xref to the string itself).
- `resource_get_or_create_<T>`: the only caller of `resource_new_<T>`.
- `Loaders::<T>::<T>`: the loader, the only function referencing `L"<T>_Row"`. It reads the
  file (`file_open_read_all`), checks the row size (the constant `N` in `count * N`; the sizes
  we know are in re/types.h) and throws `Data file too small` / `The format of a game data file
  cannot be read, is it out of date?`.
- `dat_get_<T>` and `dat_get_<T>_loaded` (which also waits for the load): small getters that
  reference the path, call `resource_manager` and `resource_get_or_create_<T>`. They exist for
  some tables only; elsewhere the lookup is inlined (`Stats.dat` is referenced by 40 functions,
  `WorldAreas.dat` by 61).

### The loaded table

File format: u32 row count, the rows, then the variable section (starting with eight `0xBB`
bytes). The loader copies rows and section as they are and fixes each row **in place**, field
offsets unchanged (`Loaders::Mods::resolve_rows` is the model; confirmed):

- string: offset into the section -> `wchar_t*`. Field 0 is the row's Id in Mods, Stats, ...
- row reference to another table: row index (`0xFEFEFEFEFEFEFEFE` = none) -> `DatRowRef`,
  null when none or out of range; the referenced table is loaded first
  (`Loaders::Stats::row_handle` does this for Stats).
- list: count and offset -> `DatList`, a pointer into the section.

The Mods row in re/types.h is a worked example (offsets from the fixups, names from the
community schema).

Reading a row in game code: `dat_get_<T>_loaded`, then `DatTable.rows_begin` + row size × i;
by Id: `dat_id_index_find` on `DatTable.id_index`, where the returned iterator equals
`DatIdIndex.end` when absent.

### Finding a table from outside (overlay)

1. `g_resource_manager`: `resource_manager`'s database comment has a unique `.text` AOB
   (checked on two builds) and where the global's displacement sits in it.
2. Hash the path with MurmurHash64A, pick the shard, scan its `ResourceShardEntry`s for the
   hash (or compare `Resource` paths).
3. `Resource.state == 2`, then `Resource.data` is the `DatTable`.

The overlay does not read tables yet; this walk has not been run live (see the end).

## File system (overview)

Where a loader's bytes come from: an istream over `file_open_read_all`, which hashes the path
the same way and asks the **file storage** singleton (`file_storage_instance` /
`g_file_storage`, `maybe_file_storage_read`); a missing file throws `File::FileNotFound`.

- The storage reads Steam's **bundles**: `file_storage_init` (`[STORAGE] Init bundle cache`,
  `[BUNDLE] Index not found, bundles will be disabled`), `bundle_index_load` (`_.index.bin`,
  `[BUNDLE] Bundle index:`); blocks are `.bundle.bin`. `Content.ggpk` (standalone client) is
  still referenced.
- Bundle blocks are Oodle-compressed: `OodleLZ_Decompress` (statically linked Oodle 2).

The overlay reads tables already loaded in memory; it hooks `file_open_read_all` only to
serve its own .ui files (ui.md "Our own controls").

## Stats

### Stat ids

A **stat id is the `Stats.dat` row index + 1** (0 = none): the compiled enum
`Loaders::StatsValues::Stats`, 1..30149 in 0x6b1badc3 and 0x6b1d2c23. `stats_static_init`
(once, through `stats_ensure_static_init`) builds per-stat tables for those ids and warns
`Stats enum is out of sync with the table` when `Stats.dat` has another row count;
`maybe_stats_set_by_name` turns a row into an id as `(row - rows_begin) / row size + 1`. Ids shift
with patches: resolve them at runtime through the table's Id strings rather than hard-coding.

### Containers

RTTI names `Stats::StatContainerBase`, `Stats::TrackedStatContainerBase`,
`Stats::StatContainer`, and `OnStatChanged(const TrackedStatContainerBase&,
Loaders::StatsValues::Stats)` listeners. The interface is `maybe_StatContainerBase::vftable`:
slot 0 `int get(Stats id)`, slot 1 `for_each(std::function<void(const Stats&)>)`, slot 2 the
destructor. Three classes implement it, all sorted by id and all answering 0 for an absent stat:

1. **Main container** (`StatContainer`, `maybe_StatContainer::vftable`), built on
   `maybe_Stats::TrackedStatContainerBase::TrackedStatContainerBase` by `stats_container_ctor`
   (root) or `stats_container_ctor_child` (with a parent). `stats_container_get` (~20000 direct
   calls): ids outside 1..30149 are 0; if the stat's bit in `StatContainer.present_bits` is set,
   binary search of the entries; otherwise, or when not found, the parent's value. Each entry
   keeps its modifier sources (`maybe_stats_container_remove_source`).
2. **Overlay** (`StatOverlay`, `maybe_StatOverlay::vftable`, `maybe_stats_overlay_get`): its
   own `{id, value}` pairs, else the parent's get.
3. **Plain vector** (`StatVector`, `stats_vector::vftable`, `stats_vector_get`,
   `stats_vector_has`): item and mod stat lists.

Some hot code reads stats through a per-stat value cache (`StatCache`, guess).

### An entity's stats

`Game::GameObject::get_component_Stats` returns the `Stats` component
(`Game::Components::Stats::Stats`, pooled in `g_stats_component_pool`); `StatsComponent.container`
is its `StatContainerBase*`, and game code reads a stat as `container->vtable[0](container, id)`.

**Confirmed live [0x6b1c55aa]**: the player's `Stats` component is a `ClientInternalStats`; its
container is a `StatOverlay`, whose parent is another `StatOverlay`, whose parent is a
`StatContainer` (65, 181 and 299 stats); ids 240/241 held max life/mana (112/124). The overlay
walks this chain by vtable (`src/game/capture.cpp`).

### Calculated stats

Many stats are calculated from others (a monster's `main_hand_minimum_physical_damage`
from its level and DefaultMonsterStats, the player's final resistances, the
character sheet's `display_*` and `estimate_*` stats). Each such stat has a
calculator: static initialisers register ~5000 with
`maybe_stats_register_calculator` (stat id, function, the stats it depends
on) into `g_stat_calculators`, and `maybe_stats_container_recalculate` runs one
and stores its value in the container's entries. So **a container holds its
calculated stats' current values**: reading them is reading the game's
result. A skill's stats are a StatOverlay over its owner's (a monster's
skills hold only what differs). Names: a StatContainer's `stats_dat`
(`src/game/stats.cpp` builds the name → id map from it once).

## Open questions / to confirm live

- The resource manager walk: find `Data/Balance/Stats.dat` by hash in its shard, check
  `Resource.state == 2`, the row count (30149, at the row size in re/types.h) and row 0's Id string. Confirms the
  hash, the shard layout and `DatTable`.
- Whether every loader keeps the Id index at `DatTable.id_index` (seen in the nine tables named
  in re/types.h; GrantedEffectsPerLevel has no Id column, so its map may key something else).
- What `StatsComponent.context` is (some per-entity stats owner), and `StatsComponent._168`.
- `StatEntry._0c`, and what a `StatSource.key` is (mod/buff/skill handle?).
