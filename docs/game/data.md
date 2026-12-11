# Data files, resources and stats

Build 0x6b1badc3. All addresses are RVAs (image base 0x140000000). "confirmed"
means read from the code (decompiled, or a string names it); nothing here has
been read live yet (see the end).

## Summary

- Every game file the code uses is a **resource**: an object with the file
  path, a refcount and a load state, made once per path by the **resource
  manager** (`g_resource_manager`, 16 shards of path-hash -> `Resource*`). Its
  loaded contents hang off `resource+0x28`.
- A `.dat` table is a resource whose contents are a `Loaders::<Table>`
  object: the rows (the raw file rows, fixed up in place: offsets turned into
  pointers, row indices into `{Row*, Resource*}` handles) at `+0x00/+0x08`,
  the variable-data section at `+0x18`, an Id index at `+0x20`.
- Each table has its own instantiated code (C++ templates): `resource_new_<T>`,
  `resource_get_or_create_<T>`, `Loaders::<T>::<T>` (the loader), and small
  `dat_get_<T>` getters. They all follow one pattern and can be named by a
  script (below).
- **Stats**: a stat id is `Stats.dat row index + 1` (enum
  `Loaders::StatsValues::Stats`, 1..30149 in this build). An entity's
  `Stats` component holds a stat container pointer at `+0x160`; its vtable
  slot 0 is `int get(stat id)`. The main container class looks a stat up in
  a sorted array of 40-byte entries and falls back to a parent container.

## The resource manager

`resource_manager` (0x2621ec0) returns `g_resource_manager` (0x4d54ba0, a
pointer; made on first call by sub_142621F90). Layout (confirmed from
`resource_get_or_create_*`):

| Offset | What |
|---|---|
| +0x000 + shard*0x40 | shard `shard = hash & 0xF`: flat hash map u64 path hash -> `Resource*` (entries vector `{u64 hash, Resource*}` begin +0x00 / end +0x08; control words +0x18; shift byte +0x3E) |
| +0x400 + shard*0x28 | the shard's `CRITICAL_SECTION` |
| +0x688 | u8: load asynchronously (with global `byte_144BBD4DE`) |

Path hash: `murmur_hash64a(path_utf16, 2*len, 0xDE59DBF86F8BD67C)`. `murmur_hash64a`
(0x2579360) is **MurmurHash64A** (m = 0xC6A4A7935BD1E995, r = 47), confirmed
by decompiling. The path is the game's UTF-16 path as written in the code,
e.g. `Data/Balance/Stats.dat` (no lower-casing at this level).

`resource_get_or_create_<T>(manager, &wstring_view path, &path)` (one
instantiation per resource type, e.g. `resource_get_or_create_Mods` at 0x1705d0): locks the shard, finds the hash;
if absent calls `resource_new_<T>` and then `resource_manager_start_load`
(0x26217e0), which either queues a load job (async) or loads right away
through vtable slot 1. Found or made, it does `refcount(+0x3C)++` and
`+0x38 = epoch (dword_144024EC8)` and returns the `Resource*` (maybe still
loading).

### Resource object (base `Resource`, 0x130 bytes for table resources)

Constructor `Resource::Resource` (0x26233c0), confirmed:

| Offset | Type | What |
|---|---|---|
| +0x00 | vtable | `Resource::vftable` (0x3ad1f70) in the base; every table resource uses `maybe_LoaderResource::vftable` (0x3434630, ~930 xrefs). Slot 1 = `Resource::wait_loaded` |
| +0x08 | std::wstring | path (MSVC: +0x08 inline buffer or pointer, +0x18 length, +0x20 capacity; pointer when capacity > 7) |
| +0x28 | void* | the loaded data (`Loaders::<T>*` for a table); holds the exception_ptr when the load failed |
| +0x38 | u32 | epoch of last use (dword_144024EC8) |
| +0x3C | i32 | refcount (interlocked) |
| +0x40 | i32 | state: 0 new, 1 loading, 2 loaded, 3 failed |
| +0x48 | std::mutex (0x50) | guards state |
| +0x98 | std::condition_variable | waited on by `wait_loaded` |
| +0xE0 | u64 | type id: `maybe_type_id_hash` (0x132640, MurmurHash2-like) of the `PrettyName<class Loaders::<T>>` string |
| +0xE8 | fn | create(data, ctx): constructs the data in place (for a table: calls `Loaders::<T>::<T>(data, path)`) |
| +0xF0 | fn | destroy(data) |
| +0xF8 | fn | free ctx |
| +0x100 | fn | upload (DummyUploader for tables) |
| +0x108 | fn | ? |
| +0x110 | void* | ctx (a 0x20-byte copy of the path) |
| +0x118 | u64 | data size (`sizeof(Loaders::<T>)`, e.g. 0x128 for Mods) |
| +0x120 | u64 | data alignment (8) |
| +0x128 | u8 | skip upload |

Loading: `Resource::load` (0x26238f0) allocates the data, calls create, then
upload, then `Resource::set_state` (0x2623740) 2 (or 3 + logs `Failed to
create resource "<path>"`). `Resource::wait_loaded` (0x26237d0) is called
before any read of `+0x28`: state 2 returns; 0 loads on the calling thread;
1 waits. **For a reader outside the game: read `+0x40 == 2` before
following `+0x28`.**

Handles: code keeps a plain `Resource*` and does `+0x3C++` / `--` around use
(intrusive refcount). A row reference is a
`Resource::ChildHandle<Loaders::<T>, Loaders::<T>_Row>` (name from RTTI
strings): 16 bytes `{Row* row, Resource* table}`, the table refcounted.

## .dat tables (Loaders)

874 UTF-16 `Data/Balance/<T>.dat` paths (plus `Data/mat_table.dat`), 873
`Utility::TypeIDImpl::PrettyName<class Loaders::<T>>(void)` strings. Per
table the code has (all confirmed for the tables below):

| Piece | Shape | How to find it by script |
|---|---|---|
| `resource_new_<T>` | allocates 0x130, `Resource::Resource(..., create, destroy, free, ..., size, 8, ...)`, vtable 0x3434630 | the only function loading the qword pointer (in .rdata) to the middle of the PrettyName string, i.e. to `Loaders::<T>>(void)` (IDA shows no xref to the string itself: search .rdata for qwords equal to `string_ea + offset("Loaders::")`) |
| `resource_get_or_create_<T>` | see above | the only caller of `resource_new_<T>` |
| `dat_get_<T>(Resource** out)` | ~97-106 bytes: path literal, `resource_manager()`, `resource_get_or_create_<T>` into `*out` | small function referencing the path string and calling the get_or_create |
| `dat_get_<T>_loaded(out)` | ~158 bytes: same, then `Resource::wait_loaded` | idem |
| `Loaders::<T>::<T>(this, path)` | the loader: reads the file, checks the row size, throws `Data file too small` / `The format of a game data file cannot be read, is it out of date?` with `L"<T>_Row"` | called by the create callback (first function-pointer `lea` in `resource_new_<T>` whose callee references `L"<T>_Row"`); row size = the constant `N` in `count * N` |

Many tables are only reached inlined (e.g. `Stats.dat` is referenced by 40
functions, `WorldAreas.dat` by 61), so the getters exist for some tables only.

Named (RVA: resource_new / get_or_create / loader / dat_get / dat_get_loaded, row size):

| Table | new | get_or_create | loader | get | get_loaded | row |
|---|---|---|---|---|---|---|
| Mods | 0x174970 | 0x1705d0 | 0x28bce90 | 0x14f840 | 0xd93010 | 693 |
| BaseItemTypes | 0x174b50 | 0x170790 | 0x28800c0 | 0x14f8b0 | | 365 |
| Stats | 0x174790 | 0x170410 | 0x28578e0 | 0x1330b0 | 0x9acf60 | 106 |
| WorldAreas | 0x2bd050 | 0x2bab30 | 0x29dd710 | 0x2803f0 | 0x777930 | 736 |
| GrantedEffects | 0x1d2d60 | 0x1cd070 | 0x2a149d0 | 0x18c640 | 0x1979c60 | 298 |
| ActiveSkills | 0x396090 | 0x390390 | 0x2891340 | 0x37b5f0 | | 348 |
| BuffDefinitions | 0x2bcab0 | 0x2ba5f0 | 0x2aea430 | 0x280890 | 0x2850d40 | 367 |
| GrantedEffectsPerLevel | 0x1c5e4b0 | 0x1c5dd70 | 0x2949770 | | 0x2593ee0 | 120 |
| BuffTemplates | 0x1e45a70 | 0x1e44ab0 | 0x2999dd0 | | 0x2882130 | 155 |

### The loaded table (`Loaders::<T>`, at `resource+0x28`)

From `Loaders::Mods::Mods` (0x28bce90) and `Loaders::Mods::resolve_rows`
(0x28bdf60), confirmed; the first three fields and the map at +0x20 are set
up the same way in all nine loaders above:

| Offset | What |
|---|---|
| +0x00 | `Row*` rows begin (rows are packed, `row size` apart, not aligned) |
| +0x08 | rows end: count = (end - begin) / row size |
| +0x10 | rows capacity end |
| +0x18 | the variable-data section (the file's bytes after the rows, starting with the 8 bytes `BB BB BB BB BB BB BB BB`) |
| +0x20 | Id index: flat hash map (0x40 bytes) Id string -> row; `dat_id_index_find` (0x28608c0) finds in it: entries begin +0x20, end +0x28 (= not found), entry+0x10 = `Row*`; key hash FNV-1a over the UTF-16 bytes, folded with 0x9E3779B97F4A7C15; max load 0.8 at +0x58, shift at +0x5E |
| +0x60.. | further indices, table-specific |

File format: u32 row count, rows, then the variable section. The loader
copies rows and section as they are and fixes each row **in place** (same
offsets as in the file):

- string (8 bytes): offset into the section -> `wchar_t*` (null-terminated
  UTF-16). Field 0 of a row is its Id string in Mods/Stats/... (Mods: `*row
  += section`).
- row reference to another table (16 bytes): file `u64 index` (0xFEFEFEFEFEFEFEFE
  = none) -> `ChildHandle {Row* (= table rows + size*index), Resource* table}`;
  `{0, 0}` when none or out of range. The referenced table is loaded first.
  (`Loaders::Stats::row_handle`, 0x28577c0, is the Stats one.)
- list (16 bytes): `u64 count, u64 offset` -> `count, pointer` into the
  section.

Mods row as an example (offsets confirmed by the fixup code; names from the
community schema): +0x00 Id, +0x0A ModType handle (row size 41), +0x1E,
+0x2E, +0x3E, +0x4E four Stats handles (Stat1..4), +0x62 Name string, +0x6E
list (count) / +0x76 (pointer) ...

Reading a row from code: `dat_get_<T>_loaded(&res)`, then `((Loaders::<T>*)
res->data)->rows[i]`, or by Id: `dat_id_index_find(res->data + 0x20, &it,
&wstring_view)` then `it->row` (`it == data+0x28` = absent). Example
sub_1406313C0: Mods row `"UniqueDuplicatesRingStats1"`, then reads row+628.

### Finding a table from outside (overlay)

1. `g_resource_manager`: unique `.text` AOB of `resource_manager` (0x2621ec0):
   `48 83 EC 28 65 48 8B 04 25 58 00 00 00 B9 14 00 00 00 48 8B 00 8B 0C 01
   39 0D ?? ?? ?? ?? 7E ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 83 3D ?? ?? ??
   ?? FF 75 ?? E8 ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 8D 0D ??
   ?? ?? ?? E8 ?? ?? ?? ?? 48 8B 05 ?? ?? ?? ?? 48 83 C4 28 C3` (one hit in
   this build); `mov rax, [rip+disp]` at +0x52 (disp32 at +0x55).
2. `h = MurmurHash64A(utf16 path bytes, seed 0xDE59DBF86F8BD67C)`; shard
   `h & 0xF` at `manager + shard*0x40`; scan its entries `{hash, Resource*}`
   for `hash == h` (or, as PoE 1 did, compare `resource+0x08` path).
3. `resource+0x40 == 2`, then `resource+0x28` -> `Loaders::<T>`; rows at
   `+0x00/+0x08`.

### Compared with PoE 1 (poe-re)

Same design: PoE 1's `g_ResourceCache` with 16 shards of 0x40 and entries
`{u64 hash, file*}`, file name at +0x08 / length +0x18, table at +0x28, rows
begin/end at table+0x00/+0x08, row field 0 the Id: all the same here. New:
the per-type template code, state/mutex/condvar, the type-id hash. Stats row
0x69 -> 0x6A (106).

## File system (overview)

Where a loader's bytes come from (`Loaders::<T>::<T>` -> sub_1428FB9F0, an
istream over the file -> `file_open_read_all`, 0x2619850):

- the path is hashed the same way (MurmurHash64A, same seed) and looked up in
  the **file storage** singleton (`file_storage_instance` 0x1207a60 /
  `g_file_storage` 0x4d39500, 0xCEE8 bytes; `maybe_file_storage_read`
  0x1206f30); missing -> throws `File::FileNotFound`.
- the storage reads Steam's **bundles**: `file_storage_init` (0x12055d0,
  `[STORAGE] Init bundle cache`, `[BUNDLE] Index not found, bundles will be
  disabled`), `bundle_index_load` (0x11fbbc0, `_.index.bin`,
  `[BUNDLE] Bundle index:`); strings `_.index.bin`, `.bundle.bin`.
  `Content.ggpk` (standalone client) is still supported (sub_14013DFC0).
- bundle blocks are Oodle-compressed: `OodleLZ_Decompress` (0x3032fc0,
  statically linked Oodle 2, Kraken etc.).

Not needed for the auto-player: the overlay reads tables already loaded in
memory.

## Stats

### Stat ids

`stats_static_init` (0x28267b0, run once through `stats_ensure_static_init`
0x2827150) builds per-stat tables for ids 1..30149 and warns `Stats enum is
out of sync with the table (enum: {} rows, table: {} rows)` when
`Stats.dat` does not have 30149 rows; the stats console command
(sub_1421016A0) computes `id = (row - rows_begin) / 106 + 1`. So a **stat id
is the Stats.dat row index + 1** (0 = none), the compiled enum
`Loaders::StatsValues::Stats`. Resolve names at runtime through the Stats
table (Id string at row+0) rather than hard-coding ids: they shift with
patches.

### Containers

RTTI names: `Stats::StatContainerBase`, `Stats::TrackedStatContainerBase`,
`Stats::StatContainer` (and `OnStatChanged(const TrackedStatContainerBase&,
Loaders::StatsValues::Stats)` listeners). Interface (vtable
`maybe_StatContainerBase::vftable` 0x34416c0): **[0] `int get(Stats id)`**,
[1] `for_each(std::function<void(const Stats&)>)`, [2] dtor. Three classes
implement it:

1. **Main container** (`maybe_StatContainer::vftable` 0x3b48af8, +8 vtable
   0x3b48af0; 0x288 bytes, made by `make_shared` e.g. sub_1419E56B0):
   `stats_container_get` (0x2b6a910, ~20000 direct calls):
   - id outside 1..30149 -> 0
   - bit `id` of the bitset `*(u32**)(this+0x268)` set: binary search of
     the entries `+0x1F0/+0x1F8` (40 bytes each, sorted by id); found ->
     entry `+0x08` (i32 value)
   - else (bit clear or not found) -> parent `*(this+0xF8)`; 0 at the root.
   Constructors: `stats_container_ctor` (0x2b6a210, root),
   `stats_container_ctor_child` (0x2b6a430, parent `shared_ptr` at
   +0xF8/+0x100). Entry: `+0 i32 id, +8 i32 value, +0xC i32 ?, +0x10
   vector<{u64 source, i32 value}> (12-byte items)` (the modifier sources;
   `maybe_stats_container_remove_source` 0x2b6b220).
2. **Overlay** (vtable 0x3b482b0; `maybe_stats_overlay_get` 0x2b56da0):
   own sorted `{i32 id, i32 value}` pairs at +0xF8/+0x100, else parent
   (`shared_ptr` at +0xE8)'s get.
3. **Plain vector** (`stats_vector::vftable` 0x3442108, 0x20 bytes):
   sorted `{i32 id, i32 value}` pairs at +0x08/+0x10; `stats_vector_get`
   (0x291bac0), `stats_vector_has` (0x291bb70). Item/mod stat lists.

Base: `maybe_Stats::TrackedStatContainerBase::TrackedStatContainerBase` (0x2b56a50):
CRITICAL_SECTION +0x10, listener small-vector +0x38..+0x48, +0xD8 an int.
The main container also holds the Stats.dat resource at +0xF0.

Some hot code caches stat values: a struct with `int values[]` at +0x00, a
"cached" bitset at +0x08 and the container at +0xB0 (e.g. sub_142631CF0).

### An entity's stats

`Entity::get_Stats` (0x1c26b0, named by the entity agent) returns the `Stats`
component; `Game::Components::Stats::Stats` (0x2101cc0, 0x1B8 bytes, pooled
in `g_stats_component_pool` 0x4bfc0d0, factory registered under "Stats" at
0x74380): +0x08 owner entity, +0x158 the constructor's context, **+0x160
`StatContainerBase*` = `*(context+0x10)`**. Game code reads a stat as
`stats->+0x160->vtable[0](container, id)` (e.g. sub_141C0FDB0: stat 2460;
sub_141F26B70: stat 29444). +0x168 is an int copied by sub_141F26230 (PoE 1
had a "life stat source" there; unknown here).

PoE 1 comparison: PoE 1's container kept `{id, value}` pairs at +0xF0/+0xF8;
in PoE 2 that shape is the overlay class (+0xF8/+0x100); the main class keeps
40-byte entries with sources at +0x1F0 plus a presence bitset and a parent.
Stats.dat row 0x69 -> 0x6A, ids still row index + 1.

## Key functions

| RVA | Name | What |
|---|---|---|
| 0x2621ec0 | resource_manager | `g_resource_manager` (0x4d54ba0) |
| 0x2579360 | murmur_hash64a | MurmurHash64A (path hash, seed 0xDE59DBF86F8BD67C) |
| 0x26233c0 | Resource::Resource | base ctor, layout above |
| 0x26237d0 | Resource::wait_loaded | load or wait; vtable slot 1 |
| 0x26238f0 | Resource::load | allocate data, create, upload |
| 0x2623740 | Resource::set_state | state +0x40, wake waiters |
| 0x26217e0 | resource_manager_start_load | async job or load now |
| 0x28608c0 | dat_id_index_find | Id -> row in `Loaders::<T>+0x20` |
| 0x28bdf60 | Loaders::Mods::resolve_rows | the in-place row fixup (model for all) |
| 0x28577c0 | Loaders::Stats::row_handle | index -> ChildHandle<Stats> |
| 0x2b6a910 | stats_container_get | stat value by id |
| 0x291bac0 | stats_vector_get | stat value in a plain stat list |
| 0x2101cc0 | Game::Components::Stats::Stats | Stats component, container at +0x160 |
| 0x28267b0 | stats_static_init | stat enum (30149) vs Stats.dat check |
| 0x2619850 | file_open_read_all | game file bytes by path |
| 0x3032fc0 | OodleLZ_Decompress | bundle decompression |

## Open questions / to confirm live

- `g_resource_manager` walk: find `Data/Balance/Stats.dat` by hash in shard
  `h & 0xF`; check `+0x40 == 2`, `(rows_end - rows_begin) / 106 == 30149`,
  row 0's Id string. Confirms the hash, shard layout and loader layout.
- **confirmed live [0x6b1c55aa]**: the player's `Stats` component is a `ClientInternalStats`; its
  `+0x160` container is the second class (`maybe_stats_overlay_get`: own
  pairs at `+0xF8`, parent at `+0xE8`), whose parent is another of that class,
  whose parent is the main container (0x288 bytes). Live: 65, 181 and 299
  stats; ids 240/241 held max life/mana (112/124). Was: which class the player's `Stats+0x160` container is: read its vtable
  (expect RVA 0x3b48af8), then `stats_container_get` semantics by reading a
  known stat (e.g. `base_maximum_life`, id = row index + 1 of that Id) and
  comparing with the UI. Does the player's container have a parent (+0xF8)
  and what is it (a base/"global" container?).
- What the Stats component's constructor context (`+0x158`) is (some
  per-entity stats owner; the entity agent may know).
- Entry `+0x0C` of the main container's entries, and what the 64-bit source
  key is (mod/buff/skill handle?).
- Whether all loaders keep the Id index at +0x20 (seen for the nine above;
  GrantedEffectsPerLevel has no Id column, so its +0x20 map may key
  something else).
- Name the remaining 864 tables with a script following the table above.

The layouts are in [re/types.h](../../re/types.h), the source of truth for types.
