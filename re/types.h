// The game's types we know, as C (docs/reversing.md). The source of truth:
// tools/ida/symbols.py apply() parses this into the database's local types.
// Every field we name says how we know, as a function comment does
// ("confirmed: ..." / "guess: ...").
//
// Built from the C blocks of docs/game/*.md (build 0x6b1badc3); the docs say
// more about each field. The stdint types come from the database's own.

typedef struct IVec2 { int32_t x, y; } IVec2;

// Every struct is usable by its bare name.
typedef struct Action Action;
typedef struct ActiveSkillInstance ActiveSkillInstance;
typedef struct ActiveSkillManager ActiveSkillManager;
typedef struct Actor Actor;
typedef struct BuffInstance BuffInstance;
typedef struct Buffs Buffs;
typedef struct Camera Camera;
typedef struct CameraController CameraController;
typedef struct ClientInstanceGameSession ClientInstanceGameSession;
typedef struct ClientInstanceSession ClientInstanceSession;
typedef struct Component Component;
typedef struct DatIdIndex DatIdIndex;
typedef struct DatRowRef DatRowRef;
typedef struct DatTable DatTable;
typedef struct Engine Engine;
typedef struct EventHandlerSet EventHandlerSet;
typedef struct EntityManager EntityManager;
typedef struct GameObject GameObject;
typedef struct GameObjectType GameObjectType;
typedef struct GameState GameState;
typedef struct GameStateSlot GameStateSlot;
typedef struct HeldSkillData HeldSkillData;
typedef struct IVec2 IVec2;
typedef struct InputActionQueueBase InputActionQueueBase;
typedef struct Inventory Inventory;
typedef struct InventoryEntry InventoryEntry;
typedef struct InventoryHolder InventoryHolder;
typedef struct InventorySet InventorySet;
typedef struct Life Life;
typedef struct Chest Chest;
typedef struct ChestDescriptor ChestDescriptor;
typedef struct LifeSpiritEntry LifeSpiritEntry;
typedef struct MinimapIcon MinimapIcon;
typedef struct ObjectMagicProperties ObjectMagicProperties;
typedef struct Packet Packet;
typedef struct Pathfinding Pathfinding;
typedef struct Player Player;
typedef struct Positioned Positioned;
typedef struct PtrHashMap PtrHashMap;
typedef struct PtrHashMapEntry PtrHashMapEntry;
typedef struct Resource Resource;
typedef struct ResourceManager ResourceManager;
typedef struct ResourceShard ResourceShard;
typedef struct ResourceShardEntry ResourceShardEntry;
typedef struct SessionHolder SessionHolder;
typedef struct StatContainer StatContainer;
typedef struct StatEntry StatEntry;
typedef struct StatOverlay StatOverlay;
typedef struct StatPair StatPair;
typedef struct StatSource StatSource;
typedef struct StatVector StatVector;
typedef struct StatsComponent StatsComponent;
typedef struct StdMap StdMap;
typedef struct StdMapNode StdMapNode;
typedef struct StdVectorU8 StdVectorU8;
typedef struct TheGame TheGame;
typedef struct TileHeightOverlay TileHeightOverlay;
typedef struct TileMap TileMap;
typedef struct TileMapTile TileMapTile;
typedef struct UiControl UiControl;
typedef struct UiViewportRect UiViewportRect;
typedef struct UiWidget UiWidget;
typedef struct UseSkillPayload UseSkillPayload;
typedef struct VitalPool VitalPool;
typedef struct MinimapVisibility MinimapVisibility;
typedef struct VisibilityGrid VisibilityGrid;
typedef struct MinimapReveal MinimapReveal;

// ---- docs/game/control-flow.md ------------------------------------------------
typedef struct GameApp GameApp;
typedef struct InGameState InGameState;
typedef struct ClientGameWorld ClientGameWorld;

/* TheGame: the game-state machine (0x148 bytes), at g_the_game; TheGame::get
   creates it on first use (confirmed: decompiled [0x6b1badc3]). */
struct GameStateSlot { struct GameState *state; void *ctrl; };   /* shared_ptr */
struct TheGame {
  void *vtable;                      /* 0x000 TheGame::vftable (confirmed) */
  void *lock;                        /* 0x008 SRWLOCK (confirmed) */
  struct GameStateSlot *stack_begin; /* 0x010 vector<shared_ptr<GameState>>, top = end-1 (confirmed) */
  struct GameStateSlot *stack_end;   /* 0x018 */
  struct GameStateSlot *stack_cap;   /* 0x020 */
  struct GameStateSlot *iter_begin;  /* 0x028 copy iterated by on_frame/dispatch; re-synced from the stack when dirty (confirmed) */
  struct GameStateSlot *iter_end;    /* 0x030 */
  struct GameStateSlot *iter_cap;    /* 0x038 */
  int64_t iterating;                 /* 0x040 nesting counter (confirmed) */
  uint8_t dirty;                     /* 0x048 re-sync iter copy at end of iteration (confirmed) */
  uint8_t _pad49[7];
  struct GameStateSlot slots[13];    /* 0x050 by state id (GameState.id), written by GameApp::create_states; slots[4] = InGameState (+0x90) (confirmed) */
  uint8_t pending[0x28];             /* 0x120 deque<{shared_ptr state, int op}> deferred push/pop, op 0 = pop, 1 = push; applied by TheGame::on_frame (+0x140 = size) (confirmed shape) */
};

/* Common GameState header (only what TheGame reads). Vtable slots: 0 dtor,
   1 OnFrame(int64 time, float dt), 6/7 called bottom-up by TheGame's slots
   6/7, 8 HandleMessage, 9 Activated, 10 Deactivated, 11 covered by an
   overlay, 13 blocks-input predicate (confirmed: TheGame's calls and the
   RTTI-named slots of InGameState/LoginState/PreGameState [0x6b1badc3]). */
struct GameState {
  void *vtable;                      /* 0x000 */
  uint8_t _unk008[0x200];
  uint8_t flags208;                  /* 0x208 ? written by each ctor (1 for most in-game states) */
  uint8_t id;                        /* 0x209 slot index in TheGame (confirmed) */
  uint8_t opaque_frame;              /* 0x20A stop TheGame::on_frame below this state (confirmed) */
  uint8_t blocks_input;              /* 0x20B stop dispatch below this state (confirmed) */
  uint8_t blocks_input2;             /* 0x20C used by TheGame vslot4 (confirmed) */
};

/* The app's game object (g_game_app; GameApp is our name, no RTTI). Holds
   every game state as a shared_ptr (confirmed: GameApp::create_states writes
   them, then registers each in TheGame.slots[id] [0x6b1badc3]). */
struct GameApp {
  void *vtable;                      /* 0x000 */
  uint8_t _unk008[0x8];
  struct GameStateSlot loading;      /* 0x010 id 5, maybe_States::LoadingState; app_init_game pushes it first (confirmed) */
  struct GameStateSlot pre_game;     /* 0x020 id 7, States::PreGameState */
  struct GameStateSlot in_game;      /* 0x030 id 4, States::InGameState */
  uint8_t _unk040[0x8];
  struct GameStateSlot escape;       /* 0x048 id 3, States::EscapeState */
  struct GameStateSlot area_loading; /* 0x058 id 0, maybe_States::AreaLoadingState */
  struct GameStateSlot waiting;      /* 0x068 id 11, States::WaitingState */
  struct GameStateSlot login;        /* 0x078 id 6, States::LoginState */
  struct GameStateSlot select_character; /* 0x088 id 9, States::SelectCharacterState */
  struct GameStateSlot create_character; /* 0x098 id 8, States::CreateCharacterState */
  struct GameStateSlot delete_character; /* 0x0A8 id 10, maybe_States::DeleteCharacterState */
  struct GameStateSlot unknown2;     /* 0x0B8 id 2, maybe_States::UnknownState2 */
  struct GameStateSlot unknown12;    /* 0x0C8 id 12, maybe_States::UnknownState12 */
  struct GameStateSlot change_password; /* 0x0D8 id 1, maybe_States::ChangePasswordState */
};

/* States::InGameState (0xB40 bytes; TheGame.slots[4]). */
struct InGameState {
  struct GameState base;             /* 0x000 */
  uint8_t _unk210[0x290 - 0x210];
  struct ClientGameWorld *world;     /* 0x290 the area world; == ClientInstanceGameSession+0x2270, the world the per-frame tick runs (confirmed live [0x6b1c55aa]) */
  uint8_t _unk298[0x2F0 - 0x298];
  void *ui_objects[2];               /* 0x2F0 two UI objects, looped over with their vslot15 (confirmed: code [0x6b1badc3]) */
  void *ui_object;                   /* 0x300 UI object, returned by maybe_States::InGameState::get_ui_object while ui_root_valid (confirmed: code [0x6b1badc3]) */
  void *ui_root;                     /* 0x308 the in-game UI root (ui.md), returned by States::InGameState::get_ui while ui_root_valid (confirmed) */
  uint8_t _unk310[0x8];
  uint8_t ui_root_valid;             /* 0x318 (confirmed: get_ui) */
  uint8_t _unk319[0x328 - 0x319];
  struct CameraController *camera_controller; /* 0x328 (world.md) */
  uint8_t _unk330[0x488 - 0x330];
  int32_t clock_ms;                  /* 0x488 in-game clock in ms, (int)(clock_s * 1000) (confirmed: frame_update) */
  uint8_t _unk48c[0x4];
  double clock_s;                    /* 0x490 in-game clock in s, += dt each frame (confirmed: frame_update) */
  uint8_t _unk498[0x4A8 - 0x498];
  void *loading_object;              /* 0x4A8 frame_update calls end_area_loading while it is null, or while loading_flag and its +0xE8 byte are set (confirmed: code); guess: loading-related */
  uint8_t loading_flag;              /* 0x4B0 see loading_object (confirmed: code; meaning a guess) */
  uint8_t _unk4b1[0x4F8 - 0x4B1];
  struct ClientGameWorld *world_loading; /* 0x4F8 the next area's world while an area loads (world.md) */
  uint8_t _unk500[0x538 - 0x500];
  uint8_t pending_tasks[0x28];       /* 0x538 deque of async tasks polled by frame_update (world-creation futures; confirmed shape, meaning a guess) */
  uint8_t _unk560[0x5A0 - 0x560];
  struct MinimapVisibility *minimap_visibility; /* 0x5A0 what the minimap has revealed (world.md "Minimap"): maybe_InGameState::render_minimap passes this pointer to minimap_visibility_flush_reveals, InGameState::queue_minimap_reveal queues on it (confirmed: code [0x6b1d2c23]; read live by the overlay) */
};

/* Game::ClientGameWorld: the area world (Game::ClientGameWorld::vftable;
   constructed by Game::ClientGameWorld::ClientGameWorld). The fields the
   per-frame tick reads (maybe_Game::GameWorld::frame_move and ::simulate). */
struct ClientGameWorld {
  void *vtable;                      /* 0x000 Game::ClientGameWorld::vftable (confirmed live [0x6b1c55aa]) */
  uint8_t _unk008[0xA8 - 0x8];
  void *area;                        /* 0x0A8 the area's WorldAreas row (world.md) */
  uint8_t _unk0b0[0x5D0 - 0xB0];
  struct GameObject **local_players_begin, **local_players_end, **local_players_cap; /* 0x5D0 local players (entities.md) */
  uint8_t _unk5e8[0x670 - 0x5E8];
  struct GameObject *camera_focus;   /* 0x670 an entity GEAL camera code (GEAL::SkipCameraInterpolation::call) uses before the first local player; not the local player (confirmed live [0x6b1c55aa]); guess: what the camera follows when set */
  uint8_t _unk678[0x68C - 0x678];
  uint8_t server_ticked;             /* 0x68C 0: one simulate + interpolate per frame; else frame_move plays the queued server ticks (confirmed: frame_move) */
  uint8_t _unk68d[0x6C0 - 0x68D];
  float tick_accum;                  /* 0x6C0 dt accumulated against the next tick's length (confirmed: frame_move) */
  float catch_up_speed;              /* 0x6C4 1.01, 1.5, 2, 5 when 1, 2, 30, 60 ticks behind (confirmed: frame_move) */
  uint8_t _unk6c8[0x6F0 - 0x6C8];
  void **tick_map;                   /* 0x6F0 deque of queued server ticks: map; each element points to an i32 tick length in ms (confirmed: frame_move) */
  uint64_t tick_map_size;            /* 0x6F8 */
  uint64_t tick_first;               /* 0x700 */
  uint64_t tick_count;               /* 0x708 */
  uint8_t _unk710[0x740 - 0x710];
  /* 0x740: an EntityManager, embedded (entities.md; declared further down);
     simulate runs maybe_EntityManager::simulate_entities on it (confirmed: code) */
  uint8_t _unk740[0x8A2 - 0x740];
  uint8_t simulating;                /* 0x8A2 set by simulate (confirmed: code; meaning a guess) */
  uint8_t _unk8a3[0x8C0 - 0x8A3];
  uint8_t paused;                    /* 0x8C0 simulate forces dt to 0 when set (confirmed: code; confirmed live [0x6b1c55aa]: 1 with the game paused) */
  uint8_t _unk8c1[0x940 - 0x8C1];
  uint8_t tile_map[0x208];           /* 0x940 the ClientTileMap, embedded (world.md; a ClientTileMap, defined further down; its size is not known, 0x208 covers its known fields): Game::ClientGameWorld::get_tile_map (vslot 58) returns it, the ctor constructs it (confirmed: code) */
  uint8_t _unkb48[0x1368 - 0xB48];
  void *camera_nodes[12];            /* 0x1368 the GEAL camera nodes (zoom/pan/look-at): four containers of 3 pointers, used by vslots 92-103 (confirmed: code [0x6b1d2c23]; what each holds a guess) */
  float camera_zoom_scale;           /* 0x13C8 InGameState::skip_camera_interpolation scales the reset zoom by it when non-negative (confirmed: code [0x6b1d2c23]) */
  uint8_t _unk13cc[0x1418 - 0x13CC];
  float camera_custom_speed;         /* 0x1418 GEAL's custom camera speed: vslots 104/105 (confirmed: code [0x6b1d2c23]) */
  uint8_t _unk141c[0x1560 - 0x141C]; /* size 0x1560 (States::InGameState::ConnectToInstance's allocation) [0x6b236ff9] */
};

/* Engine (0x2B0 bytes, at g_engine; name from its [ENGINE] logs). */
struct Engine {
  uint8_t _unk000[0xA8];
  void *device;                      /* 0x0A8 frames run when non-null; +0x10 = frame dt (double) (confirmed) */
  void *frame_listener;              /* 0x0B0 vslot0(listener, graph) each frame: the app object, vslot0 = app_on_frame (confirmed) */
  void *unk0B8;                      /* 0x0B8 vslot4 called by main_loop when !+0x60 */
  uint8_t _unk0C0[0x0A];
  uint8_t quit;                      /* 0x0CA leave main_loop; set on WM_QUIT (confirmed) */
  uint8_t _unk0CB[0x180 - 0xCB];
  uint8_t graph_a[0x88];             /* 0x180 Job2::Graph (confirmed) */
  uint8_t graph_b[0x88];             /* 0x208 Job2::Graph (confirmed) */
  uint8_t use_graph_b;               /* 0x290 Engine::frame flips active_graph by it (confirmed) */
  uint8_t _pad291[7];
  void *active_graph;                /* 0x298 Job2::Graph* used for this frame (confirmed) */
};

// ---- docs/game/data.md --------------------------------------------------------
typedef struct DatList DatList;
typedef struct StatCache StatCache;

// Resource (base), 0x130 bytes for .dat table resources. confirmed: Resource::Resource [0x6b1badc3]
typedef struct Resource {
    void*    vtable;          // 0x000 Resource::vftable in the base; maybe_LoaderResource::vftable for every .dat table; [1] Resource::wait_loaded
    wchar_t* path_ptr;        // 0x008 std::wstring path: inline buffer (16 bytes) or pointer when path_cap > 7
    uint8_t  path_buf[8];     // 0x010 rest of the inline buffer
    uint64_t path_len;        // 0x018 in wchar_t
    uint64_t path_cap;        // 0x020
    void*    data;            // 0x028 loaded data (Loaders::<T>* for a .dat, a DatTable); exception_ptr if failed. Read only when state == 2 (the game calls Resource::wait_loaded first)
    uint8_t  _030[8];         // 0x030
    uint32_t last_use_epoch;  // 0x038 g_resource_epoch when last got (resource_get_or_create_<T>)
    int32_t  refcount;        // 0x03C intrusive, interlocked: users do ++/-- around use
    int32_t  state;           // 0x040 0 new, 1 loading, 2 loaded, 3 failed (Resource::set_state)
    uint8_t  _044[4];         // 0x044
    uint8_t  mutex[0x50];     // 0x048 std::mutex, guards state
    uint8_t  cond[0x48];      // 0x098 std::condition_variable, waited on by Resource::wait_loaded
    uint64_t type_id;         // 0x0E0 maybe_type_id_hash of the PrettyName<class Loaders::<T>> string
    void*    fn_create;       // 0x0E8 create(data, ctx): for a table calls Loaders::<T>::<T>(data, path)
    void*    fn_destroy;      // 0x0F0 destroy(data)
    void*    fn_free_ctx;     // 0x0F8
    void*    fn_upload;       // 0x100 DummyUploader for tables
    void*    fn_108;          // 0x108
    void*    ctx;             // 0x110 for a table: a 0x20-byte copy of the path
    uint64_t data_size;       // 0x118 sizeof(Loaders::<T>), e.g. 0x128 for Mods
    uint64_t data_align;      // 0x120 8
    uint8_t  no_upload;       // 0x128 skip fn_upload
    uint8_t  _129[7];
} Resource;                   // 0x130

// Resource manager (*g_resource_manager), 0x690. confirmed: resource_get_or_create_*, resource_manager_create
// A resource's shard and key: h = murmur_hash64a(UTF-16 path bytes, 2*len, seed 0xDE59DBF86F8BD67C),
// shard h & 0xF; the path as the code writes it (e.g. Data/Balance/Stats.dat), not lower-cased.
typedef struct ResourceShardEntry { uint64_t path_hash; Resource* resource; } ResourceShardEntry;
typedef struct ResourceShard {      // flat hash map path hash -> Resource*, 0x40
    ResourceShardEntry* begin;      // 0x00
    ResourceShardEntry* end;        // 0x08
    void*    _10;
    void*    ctrl;                  // 0x18
    uint8_t  _20[0x1E];
    uint8_t  shift;                 // 0x3E
    uint8_t  _3f;
} ResourceShard;
typedef struct ResourceManager {
    ResourceShard shards[16];       // 0x000, shard = hash & 0xF
    uint8_t  locks[16][0x28];       // 0x400 CRITICAL_SECTION per shard
    uint64_t _680;                  // 0x680 1 at creation (resource_manager_create)
    uint8_t  async_load;            // 0x688 with maybe_g_resource_manager_alive: resource_manager_start_load queues a load job
    uint8_t  _689[7];
} ResourceManager;                  // 0x690

// Resource::ChildHandle<Loaders::T, Loaders::T_Row> (name from RTTI strings): a resolved row
// reference in a row; file: u64 row index (0xFEFEFEFEFEFEFEFE = none). confirmed: Loaders::Mods::resolve_rows,
// Loaders::Stats::row_handle
typedef struct DatRowRef {
    void*     row;                  // 0x00 row in the other table (rows_begin + row size * index); NULL = none or out of range
    Resource* table;                // 0x08 the other table's resource (refcounted, loaded first); NULL with row
} DatRowRef;
// A list column in a row; file: u64 count, u64 offset into the variable section. confirmed: Loaders::Mods::resolve_rows,
// Loaders::MonsterVarieties::resolve_rows
typedef struct DatList {
    uint64_t count;                 // 0x00
    void*    items;                 // 0x08 into DatTable.var_data
} DatList;
// A string column is 8 bytes: file offset into the variable section, fixed to a wchar_t* (null-terminated UTF-16).

// Loaders::<T> (Resource.data of a .dat table); first fields common. confirmed: Loaders::Mods::Mods and
// Loaders::Mods::resolve_rows; the first four fields and id_index set up the same way in the loaders of
// Mods, BaseItemTypes, Stats, WorldAreas, GrantedEffects, ActiveSkills, BuffDefinitions,
// GrantedEffectsPerLevel, BuffTemplates [0x6b1badc3]
typedef struct DatIdIndex {         // flat hash map Id string -> row, 0x40; find: dat_id_index_find
    void*    begin;                 // 0x00 entries; entry+0x10 = Row*
    void*    end;                   // 0x08 (find() returns this when absent)
    void*    _10;
    void*    ctrl;                  // 0x18
    uint8_t  _20[0x18];
    float    max_load;              // 0x38 0.8
    uint8_t  _3c[2];
    uint8_t  shift;                 // 0x3E
    uint8_t  _3f;
} DatIdIndex;                       // key hash: FNV-1a over the UTF-16 bytes, folded with 0x9E3779B97F4A7C15
typedef struct DatTable {
    uint8_t* rows_begin;            // 0x00 packed rows (the file's rows, fixed up in place), row size per table (below)
    uint8_t* rows_end;              // 0x08 row count = (end - begin) / row size
    uint8_t* rows_cap;              // 0x10
    uint8_t* var_data;              // 0x18 variable section (strings, lists): the file's bytes after the rows, starting with 8 x 0xBB
    DatIdIndex id_index;            // 0x20 (GrantedEffectsPerLevel has no Id column: open what its map keys)
    // table-specific members (further indices) follow
} DatTable;

// Row sizes: the constant N of the loader's `count * N` check (Loaders::<T>::<T>).
// [0x6b1badc3, unchanged in 0x6b1d2c23]: Mods 693, BaseItemTypes 365, Stats 106, WorldAreas 736,
// GrantedEffects 298, ActiveSkills 348, BuffDefinitions 367, GrantedEffectsPerLevel 120,
// BuffTemplates 155; ModType 41 [0x6b1badc3].

// Stats.dat row (106 bytes); stat id = row index + 1 (stats_static_init, maybe_stats_set_by_name)
// +0x00 wchar_t* Id

// Mods.dat row (693 bytes). Offsets confirmed by Loaders::Mods::resolve_rows' fixups; names from the
// community schema [0x6b1badc3]:
// +0x00 wchar_t* Id; +0x0A DatRowRef ModType; +0x1E, +0x2E, +0x3E, +0x4E DatRowRef Stat1..Stat4;
// +0x62 wchar_t* Name; +0x6E DatList (count +0x6E, items +0x76)

// Main stat container (maybe Stats::StatContainer), 0x288, made with make_shared.
// confirmed: stats_container_get, stats_container_ctor, stats_container_ctor_child
typedef struct StatSource { uint32_t key[2]; int32_t value; } StatSource;   // 12 bytes (confirmed: maybe_stats_container_remove_source steps 12 and compares the key as two dwords). key: open (mod/buff/skill handle?)
typedef struct StatEntry {          // 40 bytes, sorted by id
    int32_t  id;                    // 0x00
    int32_t  _04;
    int32_t  value;                 // 0x08 final value (what get returns)
    int32_t  _0c;                   // 0x0C count? (open)
    StatSource* sources_begin;      // 0x10 the modifier sources (maybe_stats_container_remove_source)
    StatSource* sources_end;        // 0x18
    StatSource* sources_cap;        // 0x20
} StatEntry;
typedef struct StatContainer {
    void*    vtable;                // 0x000 maybe_StatContainer::vftable: [0] stats_container_get, [1] for_each, [2] dtor
    void*    vtable2;               // 0x008 a second base's one-slot vtable (the qword before maybe_StatContainer::vftable)
    uint8_t  _010[0xE0];            // 0x010 maybe_Stats::TrackedStatContainerBase: CRITICAL_SECTION +0x10, listeners +0x38..+0x48, +0xD8 an int
    Resource* stats_dat;            // 0x0F0 Stats.dat (resolves Ids, e.g. maybe_stats_set_by_name)
    struct StatContainer* parent;   // 0x0F8 shared_ptr<StatContainer> (ptr): get falls back to it; NULL at the root
    void*    parent_ctrl;           // 0x100 shared_ptr control block
    uint8_t  _108[0xE8];
    StatEntry* entries_begin;       // 0x1F0
    StatEntry* entries_end;         // 0x1F8
    StatEntry* entries_cap;         // 0x200
    uint8_t  _208[0x18];
    void*    children_begin;        // 0x220 child containers
    void*    children_end;          // 0x228
    uint8_t  _230[0x38];
    uint32_t* present_bits;         // 0x268 bit per stat id: set = may be held here (else straight to the parent)
    uint8_t  _270[0x18];
} StatContainer;                    // 0x288
// The player's Stats container (confirmed live [0x6b1c55aa]: ClientInternalStats.container is one,
// its parent another, whose parent is a StatContainer; 65, 181 and 299 stats; ids 240/241 held max
// life/mana): own stats, else the parent's. confirmed: maybe_stats_overlay_get
typedef struct StatOverlay {
    void*    vtable;                // 0x000 maybe_StatOverlay::vftable
    uint8_t  _008[0xE0];
    struct StatOverlay* parent;     // 0x0E8 a StatOverlay or a StatContainer (shared_ptr)
    void*    parent_ctrl;           // 0x0F0
    StatPair* pairs_begin;          // 0x0F8 sorted by id
    StatPair* pairs_end;            // 0x100
} StatOverlay;

// Plain sorted stat list (item/mod stat lists), 0x20. confirmed: stats_vector_get, stats_vector_has
typedef struct StatPair { int32_t id; int32_t value; } StatPair;
typedef struct StatVector {
    void*     vtable;               // 0x00 stats_vector::vftable
    StatPair* begin;                // 0x08
    StatPair* end;                  // 0x10
    StatPair* cap;                  // 0x18
} StatVector;

// Per-stat value cache some hot code reads stats through: value of stat id at values[id], valid when
// bit id of cached_bits is set, else read from the container and cached.
// guess: from large callers of stats_container_get (the pattern repeats per stat) [0x6b1badc3]
typedef struct StatCache {
    int32_t*  values;               // 0x00 indexed by stat id
    uint32_t* cached_bits;          // 0x08 bit per stat id
    uint8_t   _010[0xA0];
    StatContainer* container;       // 0xB0
} StatCache;

// Game::Components::Stats (0x1B8, pooled in g_stats_component_pool). confirmed: Game::Components::Stats::Stats
typedef struct StatsComponent {
    void*    vtable;                // 0x000 Game::Components::Stats::vftable (the player's: ClientInternalStats::vftable)
    void*    owner;                 // 0x008 entity
    uint8_t  _010[8];
    void*    vtable2;               // 0x018 a second vtable
    uint8_t  _020[0x138];
    void*    context;               // 0x158 the constructor's argument (open: some per-entity stats owner)
    void*    container;             // 0x160 StatContainerBase* = *(context+0x10): vtable[0] = int get(stat id)
    int32_t  _168;                  // 0x168 an int copied by one small function (open)
    uint8_t  _16c[0x4C];
} StatsComponent;

// ---- docs/game/entities.md ----------------------------------------------------
typedef struct Targetable Targetable;
// Game::GameObject — build 6b1badc3, size 0x280
struct GameObjectType;
struct Component {
    void *vtable;                 // +0x00  in-world component classes: slot 14 (+0x70) GetName (the registered name),
                                  //        +0x78 run on removal, +0x10 run after creation (GameObject ctors)
    struct GameObject *owner;     // +0x08
    uint8_t flag10;               // +0x10  live [0x6b1d2c23]: a strongbox's StateMachine's went 1 on the click, back to 0
                                  //        when the box went to the inactive entity map (meaning open)
};
struct PtrHashMapEntry { const char *key; int32_t index; int32_t _pad; };
// Flat hash map keyed by a pointer value (ptr_hashmap_find has the hash). For
// GameObjectType.component_index the key is the address of the component's
// name literal in .rdata, not its text: a reader scans begin..end and compares.
struct PtrHashMap {
    PtrHashMapEntry *begin;       // +0x00
    PtrHashMapEntry *end;         // +0x08
    void *_10;
    uint32_t *ctrl;               // +0x18 {tag|0x100, entry index} pairs
    uint8_t _20[0x1E];
    uint8_t shift;                // +0x3E  bucket = hash >> shift
};
// The loaded object of a .ot resource (Resource.data). guess: the class name
// Game::GameObjectType, from the RTTI vocabulary (component_descriptor_at).
struct GameObjectType {
    void *vtable;
    void *_08;
    void **descriptors_begin;     // +0x10 component descriptors (vfunc +0x08 = create component); confirmed: component_descriptor_at
    void **descriptors_end;       // +0x18
    void *_20;
    PtrHashMap component_index;   // +0x28 name literal -> index into descriptors and GameObject.components; confirmed: ptr_hashmap_find, the get_component_<Name> thunks
    uint8_t _68[0x28];
    void *name_90;                // +0x90  guess: with +0x98, the type's name ("Invalid static component index {} on type {}")
    uint8_t name_98[0x08];        // +0x98
    uint8_t _a0[0x1F8];
    uint8_t _298[0x08];           // +0x298 GameObject._50 = &this->_298 when the vector +0x2A0 is non-empty (confirmed: CreateComponents; meaning open)
    void *_2a0_begin, *_2a0_end;  // +0x2A0
    uint8_t _2b0[0x24];
    uint8_t id_kind;              // +0x2D4 passed to the entity manager's id allocator (confirmed: the GameObject ctors)
};
struct StdMapNode {               // MSVC std::map<uint32_t, GameObject*> node; confirmed: entity_manager_find_by_id
    struct StdMapNode *left, *parent, *right; // +0x00 +0x08 +0x10
    uint8_t color, is_nil;        // +0x18 +0x19
    uint8_t _1a[0x06];
    uint32_t key;                 // +0x20 id
    struct GameObject *value;     // +0x28
};
// {head, size}: the root is head->parent, the first node head->left (the world
// destructor iterates map_a so).
struct StdMap { StdMapNode *head; uint64_t size; };
struct EntityManager {            // embedded at ClientGameWorld+0x740 (world_get_entity_manager, world vfunc +0x1E0)
    void *vtable;                 // +0x00, +0x18 allocates ids
    uint32_t _08;                 // +0x08  count/threshold of the +0xD0 vector (entity_manager_add)
    StdMap map_a;                 // +0x10  checked first by find_by_id; "Replacing deleted object with id" when the id is still here.
                                  //        confirmed live [0x6b1c55aa]: what is active (in an area 18: the player, its effects, a
                                  //        checkpoint, a chest; in town 131: other players, the portal); every node's value a
                                  //        GameObject with id == key
    StdMap map_b;                 // +0x20  new objects are inserted here (entity_manager_add). confirmed live [0x6b1c55aa]: the
                                  //        area's doodads (1089 across the area; 186 in town), as PoE 1's sleeping map
    struct GameObject **pending_begin, **pending_end; // +0x30 +0x38 objects with GameObject.flags bit 2 (entity_manager_flush_pending)
    uint8_t _40[0x08];
    void *_48_begin, *_48_end;    // +0x48  a vector
    uint8_t _58[0x08];
    void **listeners_begin, **listeners_end; // +0x60  vfunc +0 (GameObject*) on removal (entity_manager_destroy_object)
    uint8_t _70[0x38];
    StdMap _a8;                   // +0xA8  a map (entity_manager_add)
    struct GameObject **destroy_begin, **destroy_end, **destroy_cap; // +0xB8 queued for destroy (entity_manager_flush_pending)
    struct GameObject **_d0_begin, **_d0_end; // +0xD0 (entity_manager_add)
    uint8_t _e0[0x08];
    struct GameObject **_e8_begin, **_e8_end; // +0xE8 objects not in map_b (entity_manager_destroy_object)
};
struct GameObject {
    void *vtable;                 // +0x00 Game::GameObject::vftable
    Resource *type_res;           // +0x08 the .ot resource: Resource.path the metadata path, Resource.data the GameObjectType*
    Component **components_begin; // +0x10 index = the value of GameObjectType.component_index
    Component **components_end;   // +0x18
    uint8_t _20[0x08];
    void *vtable2;                // +0x28 Game::GameObject::secondary_vftable
    uint8_t _30[0x20];
    void *_50;                    // +0x50 &GameObjectType._298 when its vector +0x2A0 is non-empty (confirmed: CreateComponents; meaning open)
    uint8_t _58[0x20];            // +0x58 an exception_ptr (from the ctor's unwind)
    void *world;                  // +0x78 owner ClientGameWorld (the ctors' world argument)
    uint8_t _80[0x08];            // +0x80 zeroed in the ctor
    uint32_t id;                  // +0x88 (>= 0x40000000: client-local; entity_manager_add and the world destructor treat them apart)
    uint8_t flags;                // +0x8C bit0 deleted / marked for deletion (Game::GameObject::Delete sets it, the world skips such
                                  //       objects), bit1 being destroyed, bit2 in EntityManager's pending list, bit4 CannotBeDeleted.
                                  //       confirmed: code. bit3 required by the enemy test
                                  //       (Actions::Internal::IsEnemyChecker_GOLocBool::invoke; meaning unknown;
                                  //       confirmed live [0x6b1d2c23]: set on every monster)
    uint8_t flags2;               // +0x8D bit2 tested by the world destructor; bit3 set when a MinimapIcon's hidden changes (MinimapIcon._39)
    uint8_t flags3;               // +0x8E bit0 = the ids vector holds 53; bit1 tested by the world
    uint8_t _8f[0x09];
    Component *positioned;        // +0x98 set by the Positioned ctor (owner->positioned = this)
    void *_a0;                    // +0xA0 non-null takes another removal path in the entity manager
    uint8_t _a8[0x20];
    struct GameObject *source;    // +0xC8 GameObject_from_stream_with_source's source (components shared through CreateComponents' lambda),
                                  //       GameObject_sub_object's parent
    struct GameObject **sub_begin, **sub_end, **sub_cap; // +0xD0 sub-objects (Game::GameObject::add_sub_object); Delete recurses
                                  //       into them, entity_manager_destroy_object throws if non-empty
    uint32_t *ids_begin, *ids_end, *ids_cap;             // +0xE8 some ids/flags (53 tested; meaning open)
    uint8_t small_100[0x80];      // +0x100 three small-buffer containers (the pointer at +8 points into inline storage); from the ctor
    uint8_t small_180[0x80];      // +0x180
    uint8_t small_200[0x80];      // +0x200
};                                // sizeof == 0x280 (confirmed: on_world_packet allocates it for 0x31B)
// The Chest section of a .ot (build 0x6b1d2c23). confirmed: the keys
// ChestDescriptor::parse_bool/_float/_int/_string store, by name.
struct ChestDescriptor {
    uint8_t _00[0x20];
    uint8_t opening_destroys;     // +0x20
    uint8_t large;                // +0x21
    uint8_t axis_aligned;         // +0x22
    uint8_t face_camera;          // +0x23
    uint8_t open_on_damage;       // +0x24  breakables (guess: barrels, pots)
    uint8_t locked;               // +0x25
    uint8_t open_chest_when_daemons_die; // +0x26
    uint8_t allocate_to_area_owner; // +0x27
    uint8_t disable_initial_animation_state; // +0x28
    uint8_t require_map_owner;    // +0x29
    uint8_t silent_lock;          // +0x2A
    uint8_t max_quality;          // +0x2B
    int32_t rarity;               // +0x2C
    void *quest_item;             // +0x30  resource
    uint8_t _38[0x10];
    void *_48;                    // +0x48  set: opening waits on the StateMachine "started" (maybe_can_target_entity; guess: strongboxes)
    uint8_t _50[0x08];
    float long_opening_time;      // +0x58
    float item_drop_delay;        // +0x5C
    uint8_t _60[0x04];
    int32_t drop_slots;           // +0x64
};
// Component "Chest" (Game::Components::Chest::Chest; ClientChest 0x1E0 bytes,
// maybe_ClientChestDescriptor::create_component). confirmed: the ctor.
struct Chest {
    void *vtable;                 // +0x00  Component's header, spelled out: an
    struct GameObject *owner;     // +0x08  embedded Component pads to 0x18
    uint8_t flag10;               // +0x10
    uint8_t _11[0x14F];
    ChestDescriptor *descriptor;  // +0x160 the type's .ot Chest section
    uint8_t opened;               // +0x168  (confirmed: ctor 0; read as the gate on opening by 62 callers, as PoE 1's kChestOpened; Chest::read_state bit 0)
    uint8_t locked;               // +0x169  descriptor->locked at construction, then Chest::read_state bit 1 (live: a strongbox's while its encounter runs)
    uint8_t _16a;                 // +0x16A  Chest::read_state bit 2
    uint8_t _16b;                 // +0x16B  Chest::read_state bit 4; also set by on_world_packet
    uint8_t _16c;                 // +0x16C  Chest::read_state bit 3
    uint8_t _16d;                 // +0x16D  Chest::read_state u8
    uint8_t _16e;                 // +0x16E  Chest::read_state u8; also set by on_world_packet
    uint8_t _16f[0x05];
    float item_drop_delay;        // +0x174
};
// Component "MinimapIcon" (MinimapIcon::create, 0x58 bytes).
// confirmed: create, GEAL Show/HideMinimapIcon.
struct MinimapIcon {
    void *vtable;                 // +0x00  Component's header, spelled out: an
    struct GameObject *owner;     // +0x08  embedded Component pads to 0x18
    uint8_t flag10;               // +0x10
    uint8_t _11[0x07];
    void *type;                   // +0x18  the component's type data
    void *row;                    // +0x20  MinimapIcons.dat row (type+0x48)
    void *_28;                    // +0x28  ref-counted (type+0x50)
    uint8_t _30[0x08];
    uint8_t hidden;               // +0x38  type+0x40 bit 0 at creation; GEAL HideMinimapIcon 1, ShowMinimapIcon 0
    uint8_t _39;                  // +0x39  set: a change of hidden marks the owner changed (+0x8D |= 8)
    uint8_t _3a[0x06];
    Chest *chest;                 // +0x40  the owner's, by vslot 1
    void *shrine;                 // +0x48  the owner's Shrine component
    void *transitionable;         // +0x50  the owner's Transitionable (type+0x40 bit 1)
};
// Component "Targetable" (maybe_Game::Components::Targetable::vftable). From
// maybe_can_target_entity [0x6b1d2c23]; size unknown.
struct Targetable {
    void *vtable;                 // +0x00  Component's header, spelled out
    struct GameObject *owner;     // +0x08
    uint8_t flag10;               // +0x10
    uint8_t _11[0x37];
    void *type;                   // +0x48  its type's data
    uint8_t _50[0x18];
    uint8_t _68;                  // +0x68  +0x68..+0x77: a block of u8 flags
    uint8_t targetable;           // +0x69  confirmed: maybe_can_target_entity rejects the entity when 0. confirmed live [0x6b1d2c23]
                                  //        (capture nearby): 1 on monsters, an area transition, a checkpoint; a strongbox's
                                  //        went 0 on the click
    uint8_t _6a[0x09];
    uint8_t _73;                  // +0x73  set: rejected (maybe_can_target_entity)
    uint8_t _74;                  // +0x74  set: rejected (maybe_can_target_entity)
    uint8_t _75[0x03];
};

// ---- docs/game/world.md -------------------------------------------------------
// Offsets relative to each struct; build 0x6b1badc3 unless marked.
typedef struct ClientTileMap ClientTileMap;
typedef struct Render Render;

struct TileMapTile {            // 0x38; TileMap.tiles[tx + cols * ty]
    void*   data;               // 0x00  null = no tile (confirmed: get_tile_height_at_grid)
    char    _pad08[0x28];
    int16_t height;             // 0x30  * TileMap.height_mult (confirmed: get_tile_height_at_grid)
    char    _pad32[4];
    uint8_t orientation;        // 0x36  passed to maybe_terrain_tile_get_cell_height, which rotates the cell by it (guess: orientation)
    char    _pad37;
};
struct TileHeightOverlay {      // 0x30; height = max(base + heights[]) over the overlays covering a cell (confirmed: get_height_at_grid)
    char     _pad00[4];
    uint16_t x0, y0, w, h;      // 0x04  grid cells
    int32_t  base;              // 0x0C
    char     _pad10[8];
    int8_t*  heights;           // 0x18  w*h, -128 = none
    char     _pad20[0x10];
};
struct StdVectorU8 { uint8_t* begin; uint8_t* end; uint8_t* cap; };
// What the minimap has revealed (build 0x6b1d2c23), InGameState+0x5A0 (a
// pointer: maybe_InGameState::render_minimap passes the qword there to
// minimap_visibility_flush_reveals). The map's draw (maybe_Minimap::render)
// gets the same object through MapView+0x338.
// confirmed: minimap_visibility_construct, minimap_visibility_flush_reveals;
// the grid read live (as the tile map's size, 0..1, 1 at the player).
struct VisibilityGrid {
    int32_t width;              // 0x00  tiles (confirmed live: the tile map's cols)
    int32_t height;             // 0x04  tiles
    float   width_f;            // 0x08  the same, as floats (confirmed live)
    float   height_f;           // 0x0C
    float*  values_begin;       // 0x10  vector<float> x + width * y, 0..1 (confirmed live)
    float*  values_end;         // 0x18
    float*  values_cap;         // 0x20
};
struct MinimapReveal { float x, y, radius; };  // tiles (world / 250)
struct MinimapVisibility {
    void*   owner;              // 0x000  set by the ctor's second argument, whose vslot 0 fills tiles_x/tiles_y
    int32_t tiles_x;            // 0x008  tile counts; maybe_Minimap::render uses them (confirmed: code [0x6b1d2c23])
    int32_t tiles_y;            // 0x00C
    char    _pad010[0x20];
    float   geometry_opacity;   // 0x030  0.7 from the ctor; the map's draw (as tiles_x)
    float   walkability_opacity;// 0x034  0.7 from the ctor; the map's draw (as tiles_x)
    void*   _038;               // 0x038  the ctor's fourth argument
    void*   ready;              // 0x040  minimap_visibility_flush_reveals does nothing while null (confirmed: code); 0 from the ctor
    uint8_t bases[0x18];        // 0x048  x/y/z bases of the map's draw (as tiles_x; layout open), zeroed by the ctor
    uint8_t walkable_revealed;  // 0x060  towns: all walkable ground revealed (confirmed; set by maybe_InGameState::update_minimap_reveal_mode)
    uint8_t fully_revealed;     // 0x061  (confirmed)
    uint8_t reset;              // 0x062  clears the grid on the next flush (confirmed)
    char    _pad063[5];
    MinimapReveal* reveals_begin;  // 0x068  queued by InGameState::queue_minimap_reveal (confirmed)
    MinimapReveal* reveals_end;    // 0x070
    MinimapReveal* reveals_cap;    // 0x078
    char    _pad080[0x18];
    float   revealed_bound[4];  // 0x098  (confirmed)
    uint8_t has_revealed_bound; // 0x0A8  (confirmed)
    char    _pad0a9[0x1AF];
    void*   visibility_texture; // 0x258  "Visibility", the GPU texture reveals are rendered into (confirmed: minimap_visibility_render_reveal)
    char    _pad260[8];
    void*   visibility_copy;    // 0x268  "Visibility Copy", its ping-pong copy (confirmed: as visibility_texture)
    char    _pad270[0x38];
    VisibilityGrid* grid;       // 0x2A8  (confirmed)
};
struct TileMap {                // base of Terrain::ClientTileMap (maybe_Terrain::TileMap::TileMap); 0x178 here
    void*        vtable;        // 0x000  maybe_Terrain::TileMap::vftable
    void*        world;         // 0x008  owning ClientGameWorld (confirmed: ctor argument)
    char         _pad010[8];
    int64_t      cols;          // 0x018  tiles in x, read as int32 (confirmed: bounds x < 23 * cols)
    int64_t      rows;          // 0x020  tiles in y (confirmed)
    TileMapTile* tiles;         // 0x028  cols*rows (confirmed: get_tile_height_at_grid)
    char         _pad030[0xA0];
    StdVectorU8  walk[4];       // 0x0D0  nibble grids (get_walk_value): [0] walk, [1] projectile / line of sight, [2] GEAL hull "none", [3] (confirmed: the ctor builds 4)
    int32_t      bytes_per_row; // 0x130  of every layer (confirmed)
    int16_t      height_mult;   // 0x134  tile height multiplier (confirmed: get_tile_height_at_grid)
    char         _pad136[2];
    int32_t      _138;          // 0x138  3 from the ctor
    char         _pad13c[4];
    uint8_t      lock[0x28];    // 0x140  CRITICAL_SECTION (ctor)
    TileHeightOverlay* overlays_begin; // 0x168  (confirmed: get_height_at_grid)
    TileHeightOverlay* overlays_end;   // 0x170
};
// Terrain::ClientTileMap, embedded in the world (ClientGameWorld+0x940,
// Game::ClientGameWorld::get_tile_map). confirmed: its ctor
// Terrain::ClientTileMap::ClientTileMap; its size is not known.
struct ClientTileMap {
    TileMap base;               // 0x000  vtable Terrain::ClientTileMap::vftable
    char    _pad178[0x78];
    void*   vtable_1f0;         // 0x1F0  further vtables (ctor)
    void*   vtable_1f8;         // 0x1F8  slot 7 = Terrain::ClientTileMap::BuildWalkabilityData
    void*   vtable_200;         // 0x200
};
struct Camera {                 // embedded at CameraController+0xA0; matrices row-major, row vectors: clip = (x, y, z, 1) * M
    void*  vtable;              // 0x000
    char   _pad008[4];
    float  frustum_corners[8][3]; // 0x00C  maybe_frustum_from_matrix, from camera_set_matrices (confirmed)
    float  frustum_planes[6][4];  // 0x06C
    char   _pad0cc[0x24];
    float  world_to_clip[16];   // 0x0F0  view * proj * post (confirmed: camera_set_matrices, camera_world_to_screen)
    float  view_proj[16];       // 0x130  (confirmed)
    float  proj[16];            // 0x170  current; m00/m11 unproject (confirmed)
    float  post[16];            // 0x1B0  post-projection (confirmed; content unknown, identity?)
    float  view[16];            // 0x1F0  current (confirmed)
    float  eye[3];              // 0x230  current (confirmed)
    char   _pad23c[0xC];
    float  screen_scale;        // 0x248  used to unproject (guess)
    float  zoom;                // 0x24C  used to unproject (guess)
    float  near_plane;          // 0x250  maybe_camera_set_near_far (guess: near/far)
    float  far_plane;           // 0x254
    char   _pad258[8];
    int32_t width;              // 0x260  viewport px (confirmed: camera_set_viewport; live = the client size)
    int32_t height;             // 0x264
    int32_t viewport_x;         // 0x268  (guess)
    int32_t viewport_y;         // 0x26C  (guess)
    char   _pad270[0x20];
    float  view_target[16];     // 0x290  while interpolating (confirmed)
    float  proj_target[16];     // 0x2D0  (confirmed)
    char   _pad310[0x50];
    float  eye_target[3];       // 0x360  (confirmed)
    float  look_at[3];          // 0x36C  (confirmed)
    char   _pad378[0xC];
    float  interpolation_left;  // 0x384  time left (confirmed)
    char   _pad388[0x20];
    float  fov;                 // 0x3A8  radians, maybe_camera_construct's argument (guess)
};
struct CameraController {       // InGameState+0x328; camera_controller_update
    char   _pad000[0x98];
    void*  world;               // 0x098  ClientGameWorld* (confirmed)
    Camera camera;              // 0x0A0  (confirmed)
};
struct Positioned {             // Game::Components::Positioned; Positioned::Dump prints the fields marked Dump
    void*    vtable;            // 0x000
    void*    owner;             // 0x008  GameObject*
    char     _pad010[0x148];
    void*    type;              // 0x158  PositionedType*: +0x21 static position, +0x2B, +0x78 scale base (confirmed)
    char     _pad160[0x80];
    uint16_t team;              // 0x1E0  low 15 bits; bit 15 = is minion (confirmed: Dump "Team"/"Is Minion")
    char     _pad1e2[2];
    uint32_t flags;             // 0x1E4  bit 5 flipped; bit 10 (+0x1E5 bit 2) locked orientation, bit 11 locked scale (confirmed: Dump)
    char     _pad1e8[0x10];
    int8_t   object_size;       // 0x1F8  terrain size = this + 1 (confirmed: Dump)
    int8_t   movement_size;     // 0x1F9  (confirmed: Dump)
    int8_t   targetting_size;   // 0x1FA  (confirmed: Dump)
    char     _pad1fb[0x4D];
    int32_t  destination[2];    // 0x248  grid, while moving (confirmed: Dump). Inside the movement segment that starts at +0x210 (maybe_movement_start_segment, from MoveTo), which keeps its endpoints per major axis (swapped when y is): whether this is always x, y is to confirm live
    char     _pad250[0x28];
    float    move_speed;        // 0x278  the segment's speed, MoveTo's (confirmed: code)
    float    move_length;       // 0x27C  grid (confirmed: code)
    float    move_time;         // 0x280  move_length / move_speed, seconds (confirmed: code)
    float    move_time_inverse; // 0x284
    float    move_elapsed;      // 0x288  set 0 at the segment's start (guess: the time elapsed on it)
    char     _pad28c[8];
    float    moving;            // 0x294  non-zero while moving (confirmed: Dump "Is Moving")
    char     _pad298[0x1B0];
    int32_t  terrain_height;    // 0x448  0x7FFFFFFF = unset (confirmed: get_terrain_height)
    int32_t  grid_x;            // 0x44C  (confirmed: Dump "Location"; live)
    int32_t  grid_y;            // 0x450
    float    orientation;       // 0x454  radians (confirmed: SetOrientation); maybe_Positioned::place_offset turns offsets by it
    char     _pad458[0x1C];
    float    scale[3];          // 0x474  (confirmed: maybe_Game::Components::Render::update_transform)
    char     _pad480;
    uint8_t  pushiness;         // 0x481  (confirmed: Dump)
    char     _pad482[0x32];
    float    world_x;           // 0x4B4  (confirmed: Dump "Position"; live)
    float    world_y;           // 0x4B8
};
// Game::Components::Render (Game::Components::Render::Render). No dump.
// The model's position (maybe_Game::Components::Render::update_transform):
// (Positioned.world_x, world_y, z) + RenderType+0x130 + position_offset.
struct Render {
    void*    vtable;            // 0x000  Game::Components::Render::vftable
    void*    owner;             // 0x008  GameObject*
    char     _pad010[0x120];
    void*    type;              // 0x130  RenderType* (confirmed: ctor)
    char     _pad138[0x68];
    float    position_offset[3];// 0x1A0  (confirmed: update_transform)
    char     _pad1ac[4];
    float    z;                 // 0x1B0  world z for the model (confirmed read; no writer found). Live [0x6b1d2c23]: 0 on monsters where the terrain is not; the player's matches get_world_z
    char     _pad1b4[0xC];
    float    _1c0[3];           // 0x1C0  zeroed by the ctor (guess: bounds/size)
    char     _pad1cc[0x1E8];
    float    _3b4;              // 0x3B4  the model's z instead of z (minus a height read through _3d8) when _3b8 is set and _3d8 non-null (code [0x6b1d2c23])
    uint8_t  _3b8;              // 0x3B8
    char     _pad3b9[0x1F];
    void*    _3d8;              // 0x3D8
};
struct ObjectMagicProperties {     // Game::Components::ObjectMagicProperties
    void *vtable;                     // 0x000
    void *owner;                      // 0x008  GameObject*
    uint8_t _010[0xC8 - 0x10];
    uint8_t pending_mods[0x40];       // 0x0C8  a pending std::function that builds the explicit mods (maybe_ObjectMagicProperties::build_pending_mods)
    uint8_t _108[0x144 - 0x108];
    uint32_t rarity;                  // 0x144  0 normal, 1 magic, 2 rare, 3 unique (bosses)
    uint8_t _148[8];
    struct ObjectMagicPropertiesMod *implicit_mods_begin; // 0x150 (confirmed: debug_dump "Implicit Mods: "; confirmed live [0x6b1d2c23])
    struct ObjectMagicPropertiesMod *implicit_mods_end;   // 0x158
    uint8_t _160[8];
    struct ObjectMagicPropertiesMod *explicit_mods_begin; // 0x168 built lazily: valid once pending_mods_impl is null (confirmed: debug_dump "Explicit Mods: "; confirmed live [0x6b1d2c23])
    struct ObjectMagicPropertiesMod *explicit_mods_end;   // 0x170
    uint8_t _178[0x1E8 - 0x178];
    void *pending_mods_impl;          // 0x1E8 non-null = explicit mods not built yet (confirmed: code; live null on a boss [0x6b1d2c23])
};
struct Pathfinding {            // Game::Components::Pathfinding; Pathfinding::Dump prints Speed, Base Speed, Phase Through Objects, Is Moving, Is Immobile
    void*    vtable;            // 0x000
    void*    owner;             // 0x008  GameObject*
    char     _pad010[0xB0];
    void*    pathfinder_vtable; // 0x0C0  embedded pathfinder: maybe_Pathfinder::vftable (confirmed: ctor)
    void*    pathfinder_owner;  // 0x0C8  its owner entity; maybe_pathfinder_find_path gets &this (confirmed)
    char     _pad0d0[0x469];
    uint8_t  phase_through_objects; // 0x539  (confirmed: Dump)
    char     _pad53a[6];
    int32_t* target_grid;       // 0x540  x, y (confirmed: maybe_Game::Components::Pathfinding::repath)
    void*    type;              // 0x548  PathfindingType*: +0x5A u16 base speed (confirmed: ctor)
    float    base_speed;        // 0x550  (confirmed: ctor, Dump)
    char     _pad554[0xC];
    uint8_t  flags;             // 0x560  bit0 moving, bit1 immobile (confirmed: Dump), bit3 direct (confirmed: repath)
    char     _pad561[7];
    int32_t  last_target[2];    // 0x568  the last target it pathed to (guess)
    char     _pad570[4];
    float    since_repath;      // 0x574  time since the last repath (guess)
};

// ---- docs/game/character.md ---------------------------------------------------
// Life pools, buffs, the Player component, items and inventories, the skill manager.

typedef struct PlayerClass PlayerClass;
typedef struct InventoryItemNode InventoryItemNode;
typedef struct Inventories Inventories;
typedef struct ThrownWeapon ThrownWeapon;
typedef struct WorldItem WorldItem;
typedef struct BaseComponent BaseComponent;
typedef struct BaseItemInfo BaseItemInfo;
typedef struct Mods Mods;
typedef struct StackComponent StackComponent;
typedef struct SkillGem SkillGem;
typedef struct Charges Charges;
typedef struct ChargesTemplate ChargesTemplate;
typedef struct Flask Flask;
typedef struct ActiveSkillRef ActiveSkillRef;
typedef struct ActiveSkillCooldown ActiveSkillCooldown;

// A Life pool, embedded in Life. The base vtable is VitalPool::vftable; each
// pool stores its own subclass's (LifePool, ManaPool, EnergyShieldPool,
// WardPool, DivinityPool, two unnamed). Subclasses append fields: Life's pool is
// 0x58 bytes, mana's 0x40 (this struct), the others 0x48-0x58.
struct VitalPool {
    void   *vtable;           // 0x00
    int32_t stat_a, stat_b;   // 0x08 two more stat ids (Life::Life stores them); what for is open
    struct Life *owner;       // 0x10 confirmed: Life::Life
    int32_t reserved_flat;    // 0x18 confirmed: VitalPool::get_reserved = flat + ceil(pct * max / 10000), as PoE 1
    int32_t reserved_pct;     // 0x1C 1/10000 of max. confirmed: VitalPool::get_reserved
    int32_t max_stat_id;      // 0x20 confirmed: Life::Life reads max from this stat (240 life, 241 mana; both confirmed live [0x6b1c55aa] as max life/mana)
    int32_t regen_stat_id;    // 0x24 guess: Life::update runs a pool's regen only when this stat is > 0
    int32_t stat_c;           // 0x28 a third stat id
    uint8_t no_raise;         // 0x2C guess: when set, VitalPool::set_current refuses raises above current
    uint8_t _pad2d[3];
    float   regen_remainder;  // 0x30 guess: the fraction regen carries between ticks
    int32_t max;              // 0x34 confirmed: Life::dump_info prints it; live [0x6b1c55aa]: life 112, mana 124, ES 28 matched the game
    int32_t current;          // 0x38 confirmed: dump_info; VitalPool::set_current clamps it to the unreserved max. Live as max [0x6b1c55aa]
};

// Spirit (PoE 2) is not a pool but a vector of these. Which of value/reserved is
// the total and which the free amount is open.
struct LifeSpiritEntry {      // 40 bytes
    uint8_t  _00[0x18];
    uint32_t reserved;        // 0x18 confirmed: Life::dump_info prints it as "({} reserved)"
    uint8_t  _1c[4];
    uint32_t value;           // 0x20 confirmed: dump_info prints it after the index
    uint8_t  index;           // 0x24 confirmed: dump_info prints it first ("Spirit {}"); index or kind
    uint8_t  _25[3];
};

// Component "Life". confirmed: Game::Components::Life::Life and Life::dump_info.
// The player's is Life itself, not a client subclass (confirmed live [0x6b1c55aa]).
struct Life {
    void   *vtable;           // 0x000 Game::Components::Life::vftable
    void   *owner;            // 0x008 entity
    uint8_t _010[0x198 - 0x10];
    void   *stats;            // 0x198 the owner's Stats component; a stat is (*(stats+0x160))->vfunc0(stat id). confirmed: Life::Life, Life::update
    void   *_1a0;             // 0x1A0 another of the owner's components
    struct VitalPool life;    // 0x1A8 LifePool. confirmed: dump_info
    uint8_t _life_ext[0x18];
    struct VitalPool mana;    // 0x200 ManaPool. confirmed: dump_info
    struct VitalPool es;      // 0x240 EnergyShieldPool. confirmed: dump_info
    uint8_t _es_ext[0x18];
    struct VitalPool unknown_a;   // 0x298 an unnamed pool, max stat 10951. Live [0x6b1c55aa]: max 30, current 0. guess: Rage (PoE 2's caps at 30; Life::update decays this pool while current > 0 unless stats 18913/18914/23970 are set)
    uint8_t _a_ext[0x08];
    struct VitalPool unknown_b;   // 0x2E0 an unnamed pool, max stat 28505. Live [0x6b1c55aa]: max 3000, current 0. What it is is open
    uint8_t _b_ext[0x10];
    struct VitalPool ward;        // 0x330 WardPool. confirmed: dump_info
    uint8_t _ward_ext[0x10];
    struct VitalPool divinity;    // 0x380 DivinityPool. confirmed: dump_info
    uint8_t _div_ext[0x10];
    struct LifeSpiritEntry *spirit_begin;  // 0x3D0 confirmed: dump_info walks it
    struct LifeSpiritEntry *spirit_end;    // 0x3D8
};

struct BuffInstance {         // Buffs::BuffInstance
    void    *_00;
    void    *definition;      // 0x08 BuffDefinitions row (row +0x00: Id wchar_t*). confirmed: Buffs::BuffInstance::dump prints its Id
    uint8_t  _10[8];
    float    duration;        // 0x18 total duration. guess: maybe_Game::Components::Buffs::apply_update resets remaining to it on refresh
    float    remaining;       // 0x1C time left. confirmed: Buffs::BuffInstance::tick subtracts dt * rate
    float    rate;            // 0x20 timer rate; 1.0 when the definition's byte +0x73 is set. confirmed: tick
    uint8_t  _24[0x40 - 0x24];
    int16_t  charges;         // 0x40 charges/stacks. confirmed: dump prints it, Game::Components::Buffs::remove_charges lowers it
    uint8_t  _42[0xF0 - 0x42];
    uint16_t id;              // 0xF0 buff instance id, the server's key. guess: apply_update matches updates by it
    uint8_t  _f2;
    uint8_t  flags;           // 0xF3 bit 0x10 = hidden. confirmed: Buffs::dump_info and Buffs::tick_buff skip such buffs
    uint8_t  _f4[0x138 - 0xF4];
    uint8_t  state;           // 0x138 4 = timer frozen. confirmed: tick skips then
    uint8_t  _139[0x150 - 0x139];
    void    *source;          // 0x150 shared_ptr (with 0x158). guess: the buff's source
    void    *source_ctrl;     // 0x158
    int32_t *values_begin;    // 0x160 vector<i32> effect values, named in order by the definition's m_AllMagnitudeStats (row +0xDC count, +0xE4 array of 16-byte {Stats row*, ?}) then m_NonEffect1ValueStats (row +0xCC/+0xD4). confirmed: dump, exception strings
    int32_t *values_end;      // 0x168
    uint8_t  _170[8];
    void    *listener;        // 0x178 listener object
};

// Component "Buffs", 0x180 bytes. confirmed: Game::Components::Buffs::create.
// Flask and charm effects and the frenzy/power/endurance charges are buffs in
// this list as in PoE 1 (guess: not checked in PoE 2).
struct Buffs {
    void   *vtable;
    void   *owner;
    uint8_t _10[0x158 - 0x10];
    void   *creator;              // 0x158 the create argument
    struct BuffInstance **begin;  // 0x160 confirmed: dump_info walks it (same offset as PoE 1)
    struct BuffInstance **end;    // 0x168
    struct BuffInstance **cap;    // 0x170
};

// Component "Player"; the player's is a ClientPlayer (confirmed live [0x6b1c55aa]).
// ClientInstanceSession+0x188 holds the local player's (its owner is the same
// entity as the session's actor's: confirmed live [0x6b1c55aa]).
struct Player {
    void    *vtable;          // Game::Components::Player::vftable; the player's: Game::Components::ClientPlayer::vftable
    void    *owner;
    uint8_t  _10[0x1B0 - 0x10];
    uint8_t  name[0x20];      // 0x1B0 character name, std::wstring (size +0x1C0, cap +0x1C8). confirmed: Player::dump_info; live [0x6b1c55aa]
    uint8_t  _1d0[0x1E0 - 0x1D0];
    uint32_t experience;      // 0x1E0 confirmed: dump_info
    uint8_t  _1e4[0x20C - 0x1E4];
    uint8_t  level;           // 0x20C confirmed: dump_info; live [0x6b1c55aa] (1..100)
};

// Component "PlayerClass".
struct PlayerClass {
    void    *vtable;
    void    *owner;
    uint8_t  _10[0x158 - 0x10];
    uint8_t  class_and_ascendancy;  // 0x158 low 5 bits: class (index into g_class_names), high 3 bits: ascendancy (g_ascendancy_names[class]). confirmed: Player::dump_info
};

struct InventoryEntry {           // 24 bytes, sorted by id
    uint32_t id;                  // an Inventories.dat id (Game::Components::Inventories::OnWeaponThrown looks such ids up there)
    uint32_t _pad;
    struct Inventory *inv;        // std::shared_ptr<Inventory> with ctrl
    void *ctrl;
};

// Items::InventorySet; the local player's is embedded in its ClientInstanceSession
// at +0x1B8 (about 30 sites pass that to Items::InventorySet::get_inventory; confirmed
// live [0x6b1c55aa]); another is at +0x358 (what it holds is open).
struct InventorySet {
    uint8_t  _00[0x150];
    uint32_t *slot_ids_begin, *slot_ids_end, *slot_ids_cap;  // 0x150 slot index -> inventory id. confirmed: Items::InventorySet::get_inventory_by_slot
    struct InventoryEntry *begin, *end, *cap;  // 0x168 confirmed: get_inventory's binary search; live [0x6b1c55aa]: 122 entries, sorted, id 1 the 12x5 main inventory
};

// A cell holder and an item-map value.
struct InventoryHolder {
    void    *item;            // 0x00 the item entity (GameObject). guess: use sites
    uint8_t  _08[0x10];       // the item's x/y were not found (PoE 1: at +0x08)
    uint32_t key;             // 0x18 the item key; non-zero when a cell is occupied. guess: use sites
};

struct InventoryItemNode {    // std::map<u32 key, InventoryHolder*> node
    uint8_t  _00[0x20];
    uint32_t key;             // 0x20
    uint8_t  _24[4];
    struct InventoryHolder *holder;  // 0x28
};

// Items::Inventory. Layout from use sites, guess (it matches PoE 1's), except
// where live.
struct Inventory {
    uint8_t  _00[0x140];
    int32_t  _140;            // compared with 19/37/40
    int32_t  type;            // 0x144 inventory type
    uint8_t  _148, _149, _14a[6];
    uint32_t cols, rows;      // 0x150 confirmed live [0x6b1c55aa]: 12 x 5 for the main inventory
    uint8_t  _158[0x160 - 0x158];
    uint8_t  flag_160, flag_161;
    uint8_t  _162[0x170 - 0x162];
    struct InventoryHolder **cells;  // 0x170 cols * rows, index x + y * cols
    uint8_t  _178[0x188 - 0x178];
    struct InventoryItemNode *items_map_head;  // 0x188 std::map<u32 key, InventoryHolder*>
    uint64_t items_count;     // 0x190
};

struct ThrownWeapon {         // 12 bytes
    uint32_t inventory_id;    // 2, 3, 14, 15, 79 or 80
    uint32_t visual_item;     // the visual item's key
    uint8_t  _8, _pad[3];
};

// Component "Inventories", 0x138 bytes. confirmed: Game::Components::Inventories::create.
// guess: an actor's visible equipment, not the player's bag (that is the InventorySet).
struct Inventories {
    void    *vtable;          // maybe_Game::Components::Inventories::vftable
    void    *owner;
    uint8_t  _10[0xC0 - 0x10];
    void    *descriptor;      // 0xC0 the create argument
    uint8_t  map[0x40];       // 0xC8 std::unordered_map
    struct ThrownWeapon *thrown_begin, *thrown_end, *thrown_cap;  // 0x108 confirmed: Inventories::OnWeaponThrown appends to it
    uint8_t  _120[0x138 - 0x120];
};

// Component "WorldItem": an item lying on the ground.
struct WorldItem {
    void    *vtable;          // Game::Components::WorldItem::vftable
    void    *owner;
    uint8_t  _10[0x28 - 0x10];
    struct GameObject *item;  // 0x28 the item entity it owns. confirmed: Game::Components::WorldItem::dtor deletes it (PoE 1: also +0x28)
};

// Item components. Offsets from g_item_filter_properties' getters (one per item
// filter property: ItemLevel, Rarity, Identified, ...) unless noted. confirmed: code.
struct BaseItemInfo {
    uint8_t  _00[0x10];
    uint8_t  width;           // 0x10
    uint8_t  height;          // 0x11
    uint8_t  _12[0x50 - 0x12];
    void    *names;           // 0x50 a row whose +0xA0 is the base name (wchar_t*). confirmed: maybe_Mods::ensure_display_name
};

struct BaseComponent {        // component "Base"
    void    *vtable;
    void    *owner;
    struct BaseItemInfo *info;  // 0x10
    uint8_t  _18[0xC6 - 0x18];
    uint8_t  influence;       // 0xC6 influence bits
    uint8_t  flags;           // 0xC7 bit 0 corrupted
};

struct Mods {                 // component "Mods"; the mod lists were not located
    void    *vtable;
    void    *owner;
    uint8_t  _10[8];
    uint8_t  display_name[0x20];  // 0x18 std::wstring, built once by maybe_Mods::ensure_display_name
    uint8_t  _38[0x90 - 0x38];
    uint8_t  identified;      // 0x90
    uint8_t  _91[3];
    uint32_t rarity;          // 0x94 (PoE 1: +0xB4)
    uint8_t  _98[0x240 - 0x98];
    uint32_t item_level;      // 0x240
    uint8_t  _244[4];
    uint32_t unidentified_tier;  // 0x248
    uint8_t  _24c[0x264 - 0x24C];
    uint8_t  mirrored;        // 0x264
    uint8_t  _265[2];
    uint8_t  display_name_built;  // 0x267 confirmed: ensure_display_name sets it
    uint8_t  _268[2];
    uint8_t  synthesised;     // 0x26A
};

struct StackComponent {       // component "Stack"
    void    *vtable;
    void    *owner;
    uint8_t  _10[8];
    uint32_t size;            // 0x18 stack size
};

struct SkillGem {             // component "SkillGem"
    void    *vtable;
    void    *owner;
    uint8_t  _10[0x24 - 0x10];
    uint32_t level;           // 0x24 gem level
};

struct ChargesTemplate {
    uint8_t  _00[0x10];
    int32_t  per_use;         // 0x10 charges per use. confirmed: maybe_Charges::get_per_use
    int32_t  per_use_alt;     // 0x14 used instead when get_per_use's 4th argument is set
};

// Component "Charges" (flasks, charms). A flask or charm can be used when it has
// no Charges, or current >= maybe_Charges::get_per_use (template plus LocalStats).
// confirmed: maybe_Sessions::ClientInstanceSession::flask_has_charges
struct Charges {
    void    *vtable;
    void    *owner;
    struct ChargesTemplate *tmpl;  // 0x10
    uint32_t current;         // 0x18 confirmed: compared with the per-use cost before a use
};

struct Flask {                // component "Flask"
    void    *vtable;
    void    *owner;
    uint8_t  _10[0x28 - 0x10];
    void    *row;             // 0x28 Flasks.dat row: +0x20 i32 kind (2 and 3 change which stat scales the charges used; guess: 3 is charms), +0x10 also compared
};

struct ActiveSkillRef { struct ActiveSkillInstance *skill; void *ctrl; };  // shared_ptr

struct ActiveSkillCooldown {  // 0x50 bytes
    uint8_t  _00[0x44];
    uint32_t skill_key;       // 0x44 the ActiveSkillInstance cooldown key it belongs to (66 = special/global). guess: maybe_Skills::ActiveSkillManager::for_each_cooldown_of
    uint8_t  _48[8];
};

// Skills::ActiveSkillManager, embedded in ClientActor at +0x9E0 (what
// maybe_ClientActor::get_skill_manager returns; PoE 1: Actor+0x598).
// confirmed: Skills::ActiveSkillManager::ActiveSkillManager
struct ActiveSkillManager {
    void   *vtable;           // Skills::ActiveSkillManager::vftable
    uint8_t _08[0x140 - 0x08];
    void   *owner;            // 0x140 entity
    struct ActiveSkillRef *skills_begin, *skills_end, *skills_cap;  // 0x148 confirmed: Game::Components::Actor::dump_info lists "Active Skills" from it
    struct ActiveSkillCooldown *cooldowns_begin, *cooldowns_end;    // 0x160 guess: for_each_cooldown_of
};

// ---- docs/game/actions.md -----------------------------------------------------
typedef struct InGameInputManager InGameInputManager;
typedef struct PacketHandler PacketHandler;
typedef struct PacketDispatcher PacketDispatcher;
typedef struct Tcpstream Tcpstream;
typedef struct SkillsBar SkillsBar;
typedef struct SkillsBarSlot SkillsBarSlot;

// Network packet header (confirmed: Write methods and packet builders [0x6b1badc3])
struct Packet {
    void   *vtable;          // 0x00: 0 dtor, 1 Write(Tcpstream&), 2 Read(Tcpstream&), 3 Clone; base Network::Packet::vftable
    uint16_t id;             // 0x08: sent big-endian
    uint8_t  _pad0a[6];
    uint8_t  player_index;   // 0x10: the local player's ClientInstanceSession.player_index; the game session routes by it
    uint8_t  _pad11[7];
    // payload from 0x18
};

// Packet 0x1B7 payload at Packet+0x18 (confirmed: Sessions::ClientInstanceSession::use_skill;
// UseSkillPayload::write sends it as u32 skill_key, u16 input_flags, u8 extra,
// [u8 flags|8, u32 target_id] or [u8 flags], i32 x, i32 y, big-endian [0x6b1d2c23])
struct UseSkillPayload {
    uint32_t skill_key;      // 0x00: ActiveSkillInstance.skill_key; Move = 0x20002909
    uint32_t target_id;      // 0x04: entity id (GameObject.id), 0 = ground
    int32_t  x;              // 0x08: grid; relative to the player when target_id == 0
    int32_t  y;              // 0x0C
    uint16_t input_flags;    // 0x10
    uint8_t  flags;          // 0x12: bit 2 OR-ed in by use_skill (see its comment)
    uint8_t  extra;          // 0x13: 0xFF from the move and interaction paths
};

// HeldSkillData, 0x30 bytes (confirmed: built by press_skill; name from RTTI)
struct HeldSkillData {
    int32_t  input_action;   // 0x00
    uint32_t _pad04;
    void    *skill;          // 0x08: weak_ptr<ActiveSkillInstance> object
    void    *skill_ctrl;     // 0x10
    uint32_t skill_key;      // 0x18: ActiveSkillInstance.skill_key
    uint32_t flags;          // 0x1C: 1 instant, 2, 0x10 ...
    uint64_t index;          // 0x20
    uint8_t  _28[2];
    uint8_t  can_start;      // 0x2A (guess)
    uint8_t  _2b[5];
};

struct InputActionQueueBase {         // InputActionQueueKeyboardMouse is 0x220 bytes (its ctor's allocation)
    void *vtable;                     // 0x000: InputActionQueueKeyboardMouse::vftable / InputActionQueueGamepad::vftable
    uint8_t _008[0xA0 - 0x08];
    struct HeldSkillData *held_skills_begin, *held_skills_end, *held_skills_cap;       // 0x0A0 (confirmed: press_skill)
    uint8_t _0b8[0x118 - 0xB8];
    struct HeldSkillData *held_instants_begin, *held_instants_end, *held_instants_cap; // 0x118 (confirmed: press_skill, when a vfunc says instant)
    uint8_t _130[0x1D8 - 0x130];
    struct InGameInputManager *input_manager;  // 0x1D8 the owner (confirmed: process_held_skill reads its session handle through it)
};

// The in-game input manager, owner of the action queue (guess: InGameInputManagerKeyboardMouse;
// layout from maybe_InGameInputManagerKeyboardMouse::InGameInputManagerKeyboardMouse [0x6b1badc3]).
// How to reach it from a global is open (the in-game state owns it).
struct InGameInputManager {
    void *vtable;                     // 0x000
    uint8_t _008[0x388 - 0x08];
    uint64_t session_handle;          // 0x388 the local player's; session_from_handle -> ClientInstanceSession* (confirmed: the action queue passes it [0x6b1badc3, 0x6b1d2c23])
    uint8_t _390[0x3E0 - 0x390];
    void *bindings;                   // 0x3E0 key bindings (guess: maybe_InGameInputManager::get_input_device_kind looks input actions up here)
    struct InputActionQueueBase *action_queue;  // 0x3E8 (confirmed: the ctor builds an InputActionQueueKeyboardMouse here)
    void *target_selector;            // 0x3F0 hover; its +0xA8 the hovered entity (guess: as PoE 1's hover)
};

// A packet handler (confirmed: PacketHandler::handle [0x6b1badc3])
struct PacketHandler {
    void *vtable;                     // 0x00: 0 dtor, 1 PacketHandler::handle(pid, stream), 2 create(out, pid, stream)
    void *target;                     // 0x08: its vfunc 0 gets (stream, unique_ptr<Packet>)
};

// The receiving end (confirmed: PacketDispatcher::receive_one, add_handler [0x6b1badc3])
struct PacketDispatcher {
    uint8_t one_byte_pids;            // 0x00: pids are u8 when set, else big-endian u16
    uint8_t _01[7];
    void *pid_names_begin, *pid_names_end;  // 0x08 pid names, used in "Unable to deserialise packet with pid" (shape guess; whether populated is open)
    struct PacketHandler **handlers_begin, **handlers_end, **handlers_cap;  // 0x18 tried in order; add_handler inserts at the front
};

// Network::Tcpstream (confirmed: write/read/flush and ClientInstanceGameSession::send_packet [0x6b1d2c23])
struct Tcpstream {
    uint8_t _000[0x240];
    uint8_t writing;                  // 0x240 set by send_packet around Write
    uint8_t _241;
    uint8_t locked;                   // 0x242 send_packet takes the SRW lock at 0x248 when set
    uint8_t _243[5];
    void *lock;                       // 0x248 SRWLOCK
    uint8_t _250[2];
    uint8_t read_underflow;           // 0x252 set by read
    uint8_t nonblocking;              // 0x253 write throws Network::OperationWouldBlock instead of waiting
    uint8_t _254[4];
    uint64_t send_used;               // 0x258 bytes buffered
    uint8_t _260[0x280 - 0x260];
    uint8_t *send_begin, *send_end;   // 0x280 send buffer
};

struct SessionHolder {                // 0x360 bytes
    uint8_t _000[0x348];
    struct ClientInstanceGameSession *new_game_session;  // 0x348 session_holder_create_game_session stores here; null in an area (confirmed live [0x6b1c55aa]); where it moves to 0x350 is open
    struct ClientInstanceGameSession *game_session;      // 0x350 the game session in an area; session_from_handle looks players up in it (confirmed live [0x6b1c55aa])
};

// The connection (one per game); holds one ClientInstanceSession per local player
// (local co-op) and one ClientInstanceAccountSession per account.
struct ClientInstanceGameSession {    // 0x2B08 bytes
    void *vtable;                     // 0x000: Sessions::ClientInstanceGameSession::vftable, slot 0 ProcessPacket
    uint8_t _008[0x20 - 0x08];
    void **account_sessions_begin, **account_sessions_end, **account_sessions_cap; // 0x020 (confirmed: session_holder_create_game_session)
    uint8_t _038[0x48 - 0x38];
    struct ClientInstanceSession **instance_sessions_begin, **instance_sessions_end, **instance_sessions_cap; // 0x048 one per local player; the first gets packets whose index matches none (confirmed)
    uint8_t _060[0x2270 - 0x60];
    struct ClientGameWorld *world;    // 0x2270 the world it ticks and feeds packets to: the InGameState's (confirmed live [0x6b1c55aa], README; OnFrame reads its paused byte [0x6b1d2c23]); its handler is the dispatcher's second
    struct Tcpstream *tcpstream;      // 0x2278 (confirmed: send_packet, OnFrame)
    uint8_t _2280[0x2290 - 0x2280];
    struct PacketHandler packet_handler;  // 0x2290 vtable maybe_GameSessionPacketHandler::vftable, target this (confirmed: the ctor)
    struct PacketDispatcher dispatcher;   // 0x22A0 (confirmed: OnFrame)
    uint8_t _22d0[0x23D8 - 0x22D0];
    uint64_t last_send_time;          // 0x23D8 written by send_packet (confirmed [0x6b1badc3])
    uint8_t _23e0[0x23F0 - 0x23E0];
    uint32_t connection_state;        // 0x23F0: > 1 = receiving (confirmed: OnFrame)
};

struct ClientInstanceSession {        // 0x8FA8 bytes; one per local player
    uint8_t _000[0x181];
    uint8_t player_index;             // 0x181 the local player's index (Packet.player_index)
    uint8_t _182[0x188 - 0x182];
    void *local_player_component;     // 0x188 the player entity's ClientPlayer; +8 the entity (confirmed live [0x6b1c55aa])
    uint8_t _190[0x198 - 0x190];
    struct Actor *local_actor;        // 0x198 the player entity's ClientActor (confirmed live [0x6b1c55aa])
    void *_1a0;                       // 0x1A0: its byte +0x68C is a mode; 2 changes use_skill's flags (guess)
    struct ClientInstanceGameSession *game_session;  // 0x1A8
    void *account_session;            // 0x1B0 ClientInstanceAccountSession* (confirmed: ProcessPacket offers it packets first)
    union {                           // pins the offsets whatever InventorySet's size
        struct InventorySet inventories;  // 0x1B8 Items::InventorySet, the player's inventories (confirmed live [0x6b1c55aa]: 122 inventories, id 1 the 12x5 main inventory; character.md)
        uint8_t _1b8[0x358 - 0x1B8];
    };
    union {
        struct InventorySet inventories_b;  // 0x358 a second InventorySet, contents unknown (guess; character.md)
        uint8_t _358[0x7920 - 0x358];
    };
    uint8_t _7920[2];
    uint8_t action_sent;              // 0x7922 set by use_skill after sending on some paths (confirmed [0x6b1d2c23]; meaning guess)
    uint8_t _7923[0x7DF0 - 0x7923];
    uint8_t input_blocked;            // 0x7DF0 use_skill sends nothing when set (guess: blocked)
    uint8_t _7df1[0x8F00 - 0x7DF1];
    uint8_t sends_blocked;            // 0x8F00 use_skill sends nothing when set (guess: disconnected)
    uint8_t _8f01[0x8FA8 - 0x8F01];
};

struct Actor {                        // Game::Components::Actor (client: ClientActor)
    void *vtable;                     // 0x000; vfuncs 0x178/0x180 return the ActiveSkillManager (maybe_ClientActor::get_skill_manager)
    void *entity;                     // 0x008
    uint8_t _010[0x238 - 0x10];
    void *animated_object;            // 0x238 the Animated component's object (confirmed: maybe_Game::Components::Actor::link_animation_controller, vslot 2)
    struct AnimationController *animation_controller; // 0x240 that object's AnimationController (confirmed: same; confirmed live [0x6b1d2c23] on monsters)
    uint8_t _248[0x250 - 0x248];
    struct Action *current_action;    // 0x250: null = idle (confirmed: Actor::dump_info "Current Action ="; confirmed live [0x6b1d2c23]: the player's dodge, monsters.md)
    struct Action *pathing_action;    // 0x258
    struct Action *queued_action;     // 0x260 (confirmed: "queued action has been deleted")
    void *action_context;             // 0x268 ActionContext, [0] the actor's GameObject; Action.context points here (confirmed: Game::Components::Actor::handle_packet, maybe_Game::Components::Actor::AddDetachedAction)
    uint8_t _270[0x278 - 0x270];
    uint8_t _278;                     // 0x278 when set, a 0x1DA packet with an action id >= 0 only re-syncs the position (confirmed: handle_packet; meaning unknown)
    uint8_t _279[0x280 - 0x279];
    struct Action **detached_actions_begin; // 0x280 detached actions (delayed hits, Volcano, Firewall, ...) that outlive the action that made them (confirmed: Game::Components::Actor::DetachedActionFinished's error string, AddDetachedAction, Actions::Action::detach; confirmed live [0x6b1d2c23])
    struct Action **detached_actions_end;   // 0x288
    struct Action **detached_actions_cap;   // 0x290
    uint8_t _298[0x2B0 - 0x298];
    // 0x2B0: 25 bits named by g_actor_state_flag_names (confirmed: Actor::dump_info):
    // 0 CurrentActionSent, 1 ActionInProgress, 2 EndActionAfterLock,
    // 3 DeleteActionAfterLock, 4 PathingActionStartConfirmed,
    // 5 QueuedActionStartConfirmed, 6 Dead, 7 Moving, 8 ActionBlock,
    // 9 Interrupted, 10 CannotQueueActions, 11 StartingAction, 12 HasBeenMoving,
    // 13 DodgeRolling, 14 ActiveBlocking, 15 PlayingInstantActionAnimation,
    // 16 InCheckActionQueue, 17 BlockedByConstraint, 18 ShouldRunOnSpot,
    // 19 Mounted, 20 Mount, 21 SprintHeld, 22 FullyConstructed, 23 Shattered,
    // 24 Sliced
    uint8_t state_flags[4];
    uint8_t _2b4[0x398 - 0x2B4];
    int32_t animation;                // 0x398: Animation.dat row, 1376 = none
    uint8_t _39c[0x3B0 - 0x39C];
    int32_t additive_animation;       // 0x3B0
    uint8_t _3b4[0x4CB - 0x3B4];
    uint8_t actions_created;          // 0x4CB (guess: from dump_info [0x6b1badc3])
};

// Scripted handlers by a u32 hash of their name ("on_event_<animation
// event>", maybe_type_id_hash), then the parent's (maybe_EventHandlerSet::find,
// maybe_EventHandlerSet::find_up_chain; maybe_Actions::Action::run_event_handlers).
// confirmed: code [0x6b1e2cdf]
struct EventHandlerSet {
    void *vtable;                     // 0x00
    void *entries_begin;              // 0x08 88-byte entries sorted on a u32 hash at +0; their handlers a vector at +0x10 (none when empty)
    void *entries_end;                // 0x10
    void *entries_cap;                // 0x18
    uint16_t _20;                     // 0x20
    uint8_t _22[0x28 - 0x22];
    struct EventHandlerSet *parent;   // 0x28 looked in next; an Action's is its ActiveSkillInstance (Actions::Action::Action)
};

struct ActiveSkillInstance {
    EventHandlerSet handlers;         // 0x00 the parent of its actions' handler sets (confirmed: code [0x6b1e2cdf])
    uint8_t _030[0x40 - 0x30];
    uint32_t skill_key;               // 0x40: what use_skill sends (confirmed); the top 3 bits a kind (guess: the queue tests 0x6/0x8; built-ins 0x2, e.g. Move 0x20002909)
    uint16_t skill_id;                // 0x44: the action type key = ActiveSkillsRow.action_type's key (confirmed: Skills::ActiveSkillInstance::ActiveSkillInstance)
    uint8_t _046[2];
    DatRowRef action_type;            // 0x48 ActionTypes row (confirmed: the ctor)
    void *granted_effect;             // 0x58: GrantedEffectsPerLevelRow handle {row*, Resource*}; that row's +0 the GrantedEffects row (the name) (confirmed: dat_gepl_get_active_skill, the Actor dump; confirmed live [0x6b1d2c23])
    void *granted_effect_table;       // 0x60
    uint8_t _068[0x70 - 0x68];        // 0x68 a u8 from the packet (maybe_read_skill_level_ref)
    void *stat_set_level;             // 0x70 set 0's GrantedEffectStatSetsPerLevel row (handle; confirmed: maybe_skill_level_ref_copy from maybe_read_skill_created)
    void *stat_set_level_table;       // 0x78
    void *stat_set_next_level;        // 0x80 the same StatSet's next level row (handle)
    void *stat_set_next_level_table;  // 0x88
    uint32_t stat_set_level_arg;      // 0x90 a u32 from the packet
    uint8_t _094[4];
    void *stat_set_levels_begin;      // 0x98 vector of 40-byte {row handle, next row handle, u32}: the additional sets'
    void *stat_set_levels_end;        // 0xA0
    uint8_t _0a8[0xB8 - 0xA8];
    struct ActiveSkillManager *manager; // 0xB8 its manager (guess: decompiled use)
    uint8_t _0c0[8];
    uint32_t detached_host_id;        // 0xC8 entity id of the detached host; Skills::ActiveSkillManager::CreateAction looks up a parent skill when set (confirmed: maybe_Skills::ActiveSkillInstance::get_detached_host)
    uint8_t _0cc[4];
    void *detached_host;              // 0xD0 weak cache of that entity
    uint8_t _0d8[8];
    uint8_t cooldown_key[0x10];       // 0xE0 the cooldown match key (Skills::ActiveSkillManager::PutSkillOnCooldownInternal)
    uint32_t cooldown_group;          // 0xF0 = GrantedEffectsPerLevelRow.cooldown_group; 66 = special (confirmed: the ctor)
    uint8_t _0f4[0x128 - 0xF4];
    void *stat_sets_begin;            // 0x128 vector<shared_ptr<StatContainer>>: additional stat sets 1.. (Skills::ActiveSkillInstance::get_stat_container)
    void *stat_sets_end;              // 0x130
    uint8_t _138[0x170 - 0x138];
    void *stats;                      // 0x170 shared_ptr<StatContainer>: the skill's resolved stats, set 0 (confirmed: get_stat_container; confirmed live [0x6b1d2c23]: monsters' skills and their stats are in the client)
    void *stats_ctrl;                 // 0x178
    uint8_t _180[0x188 - 0x180];
    uint8_t flags;                    // 0x188: bit 1 tested by the action queue (guess: width)
    uint8_t _189[0x192 - 0x189];
    uint8_t flags2;                   // 0x192 (guess)
};

// UI::Controls::InGame::SkillsBar (confirmed: SkillsBar::SkillClickedHandler [0x6b1badc3, found again 0x6b1d2c23])
struct SkillsBar {
    uint8_t _000[0x2E0];
    struct ClientInstanceSession *session;   // 0x2E0
    uint8_t _2e8[0x318 - 0x2E8];
    struct SkillsBarSlot **slots_begin, **slots_end;  // 0x318 the slot controls
};
struct SkillsBarSlot {
    uint8_t _000[0x2D8];
    struct ActiveSkillInstance *skill;  // 0x2D8 weak_ptr<ActiveSkillInstance>
    void *skill_ctrl;                   // 0x2E0
};

// ---- docs/game/ui.md ----------------------------------------------------------
typedef struct UiRoot UiRoot;
typedef struct EventSignal EventSignal;
typedef struct EventEntryVtbl EventEntryVtbl;
typedef struct EscapeState EscapeState;
typedef struct PauseScreen PauseScreen;

/* UI::Controls::Control, the base of every control (0x228 bytes: its clone
   allocates and scalar_deleting_dtor frees 0x228; confirmed [0x6b1badc3]).
   Built by UI::Controls::Control::Control; vtable UI::Controls::Control::vftable
   (its comment lists the known slots). */
struct UiControl {
    void **vtable;               /* 0x000 */
    struct UiControl *self;      /* 0x008 points to the control itself; this+8 is the "children holder" find_child_by_path / insert_child take (confirmed: ctor, callers) */
    struct UiControl **children_begin; /* 0x010 small-vector of children, 4 inline slots at 0x028 (confirmed: ctor; find_child_by_path and the OnUpdates iterate begin..end) */
    struct UiControl **children_end;   /* 0x018 */
    struct UiControl **children_cap;   /* 0x020 */
    uint8_t  _pad028[0x48 - 0x28];
    void    *vec48[3];           /* 0x048 a second small-vector (inline slots at 0x060); what it holds is unknown (confirmed shape: ctor) */
    uint8_t  _pad060[0x88 - 0x60];
    uint64_t alloc_size;         /* 0x088 sizeof the concrete class; clone and the factory's create_* store it (confirmed) */
    void    *control_manager;    /* 0x090 UI::Controls::ControlManager* (confirmed: ctor argument; get_scale_for_mode is called on it) */
    uint8_t  name[0x20];         /* 0x098 std::wstring, the name in the .ui file; find_child_by_path compares it (confirmed) */
    struct UiControl *parent;    /* 0x0B8 (confirmed: get_absolute_position, show) */
    uint8_t  text[0x20];         /* 0x0C0 std::wstring, unknown text (ctor) */
    uint8_t  _pad0e0[0xF8 - 0xE0];
    float    text_scale;         /* 0x0F8 recomputed by set_scale (guess: effective/text scale) */
    uint8_t  _pad0fc[0x100 - 0xFC];
    float    pos_x, pos_y;       /* 0x100 relative to the parent, UI units (confirmed: get_absolute_position; move_by adds to it) */
    float    child_off_x, child_off_y; /* 0x108 added to the position of children with flag 0x400 (confirmed: code; guess: a content/scroll offset) */
    uint8_t  _pad110[0x118 - 0x110];
    float    scale;              /* 0x118 set_scale writes it; get_absolute_position rescales across parents whose scale differs (guess: the control's scale) */
    uint8_t  _pad11c[0x120 - 0x11C];
    void    *vec120[2];          /* 0x120 begin/end of 0x20-byte entries; vslot 25 is true when non-empty (confirmed: code; meaning unknown) */
    uint8_t  _pad130[0x168 - 0x130];
    uint32_t flags;              /* 0x168 initialised by the ctor to
                                    0x400000 | 0x100000 | 0x40000 | 0x2000 | 0x800 | 0x400 | 0x200 | 0xF3. Bits (same values as PoE 1's):
                                    0x800 visible: Control::show sets it, UserTogglePanel and hundreds of OnUpdates test it (confirmed); on screen only if every parent has it too (guess: PoE 1's walk, not seen as a function);
                                    0x40000 tested by the hit-test lambda of Control::ControlUnderRect (RTTI) (PoE 1's "panel" bit); confirmed live [0x6b1d2c23]: set on the windows (inventory, stash, NPC windows, WorldScreen, passive tree), not on the HUD's containers or item tooltips;
                                    0x400 the child is offset by the parent's child_off (confirmed: get_absolute_position);
                                    0x1000 tested by vslot 14; update_large_map_hidden sets it on the large map while a full-view panel is open (guess: hidden);
                                    0x10000 set by vslot 41; 0x2 set by vslot 55; 0x100 tested by push_draw_state (vslot 48); PoE 1's 0x80000 ("takes input") is not identified */
    uint8_t  _pad16c[0x172 - 0x16C];
    uint8_t  scale_mode;         /* 0x172 how UI units become pixels: 1 (sx,sx), 2 (sy,sy), 3 (sx,sy), else (1,1) (confirmed: ControlManager::get_scale_for_mode) */
    uint8_t  _pad173[0x175 - 0x173];
    uint8_t  bits175;            /* 0x175 bit 0 read by vslot 27, bit 4 by vslot 28 (confirmed: code; meaning unknown) */
    uint8_t  alpha;              /* 0x176 0..255 (confirmed: set_alpha) */
    uint8_t  _pad177[0x228 - 0x177];
};

/* The common widget base most controls derive from (0x2c8 bytes): built by
   ui_construct_widget_base, vtable g_ui_widget_base_vftable; no RTTI name
   (confirmed: code [0x6b1badc3]). */
struct UiWidget {
    struct UiControl base;       /* 0x000 */
    void *vt228, *vt230, *vt238; /* 0x228 secondary vtables (confirmed: ctor) */
    uint8_t _pad240[0x270 - 0x240];
    float width, height;         /* 0x270 UI units, a ctor argument; the width/height slots (Control vslots 18/19, 20 the pair) read it (confirmed: code) */
    uint8_t _pad278[0x280 - 0x278];
    float max_width, max_height; /* 0x280 initialised to FLT_MAX (confirmed: ctor) */
    uint8_t _pad288[0x2C8 - 0x288];
};

/* g_ui_viewport_rect: the UI's viewport in pixels, the window letterboxed to
   a maximum aspect ratio (confirmed: maybe_..::ControlManager::update_viewport [0x6b1badc3]). */
struct UiViewportRect { int32_t left, top, right, bottom; };

/* UI::Controls::InGame::UserInterface_MouseAndKeyboard, the PC in-game UI
   root (InGameState.ui_root; vtable ..::UserInterface_MouseAndKeyboard::vftable,
   631 slots). A Control: every HUD part and panel is below it. The panel
   members are the 122 pointers 0x748..0xB18, of which 113 held a control
   (confirmed live [0x6b1c55aa]). */
struct UiRoot {
    struct UiControl base;       /* 0x000 */
    uint8_t _pad228[0x3B8 - 0x228];
    struct UiControl *hud;       /* 0x3B8 the HUD container, named "HUD"; the FloatingPauseScreen is its child (confirmed: create_floating_pause_screen [0x6b1d2c23]) */
    uint8_t _pad3c0[0x4A0 - 0x3C0];
    struct UiControl *menu_buttons[(0x658 - 0x4A0) / 8]; /* 0x4A0 HUD menu buttons (to +0x650); on_menu_button_clicked compares the clicked control with them and toggles a panel (guess: shape) */
    uint8_t _pad658[0x710 - 0x658];
    struct UiControl *open_panels[2]; /* 0x710 the two open side panels, left and right: HidePanel acts only on these (confirmed); confirmed live [0x6b1c55aa]: the inventory opens in [1], the stash and the character panel in [0] */
    uint8_t open_panel_bytes[2]; /* 0x720 one byte per open-panel slot (HidePanel; meaning unknown) */
    uint8_t _pad722[0x728 - 0x722];
    struct UiControl *full_view_728; /* 0x728 in full_view_panel_open's list; update_large_map_hidden asks it too (confirmed: code [0x6b1d2c23]) */
    uint8_t _pad730[0x748 - 0x730];
    /* 0x748..0xB18: the panels (ShowPanel / UserTogglePanel targets). Those named live [0x6b1c55aa]: */
    struct UiControl *inventory;     /* 0x748 opens right (confirmed live) */
    struct UiControl *stash;         /* 0x750 opens left; class maybe_UI::Controls::InGame::StashPanel (confirmed live) */
    struct UiControl *panel_758;
    struct UiControl *panel_760;     /* 0x760 ShowPanel target */
    struct UiControl *panel_768;     /* 0x768 a menu-button target */
    struct UiControl *passive_tree;  /* 0x770 in neither open slot; maybe_UI::Controls::InGame::PassiveSkillTreePanel; a full-view panel (confirmed live) */
    struct UiControl *panel_778;     /* 0x778 a full-view panel (full_view_panel_open) */
    struct UiControl *character;     /* 0x780 opens left; maybe_UI::Controls::InGame::CharacterPanel (confirmed live) */
    struct UiControl *panel_788[3];  /* 0x788 menu-button targets (0x788, 0x790, 0x798) */
    struct UiControl *panel_7a0;
    struct UiControl *panel_7a8;     /* 0x7A8 a menu-button target */
    struct UiControl *full_view_7b0[3]; /* 0x7B0 full-view panels (0x7B0..0x7C0) */
    struct UiControl *world_screen;  /* 0x7C8 WorldScreen, the map menu; a full-view panel (confirmed live) */
    struct UiControl *panel_7d0;     /* 0x7D0 a menu-button target */
    struct UiControl *panel_7d8[2];  /* 0x7D8 ShowPanel targets (0x7D8, 0x7E0) */
    uint8_t _pad7e8[0x808 - 0x7E8];
    struct UiMaps *maps;             /* 0x808 the maps' container (rendering.md; UI root vslot 159 returns it); laid out between the open side panels by maybe_ui_layout_between_side_panels (guess) */
    uint8_t _pad810[0x840 - 0x810];
    struct UiControl *world_overlay; /* 0x840 named "world_overlay": the world's own full-view control, always visible (confirmed live [0x6b1d2c23]) */
    uint8_t _pad848[0x8C8 - 0x848];
    struct UiControl *npc_buy_window; /* 0x8C8 the vendor's NPCBuyWindow; in neither open slot (confirmed live) */
    uint8_t _pad8d0[0x9C8 - 0x8D0];
    struct UiControl *panel_9c8;     /* 0x9C8 update_large_map_hidden asks it (confirmed: code [0x6b1d2c23]) */
    uint8_t _pad9d0[0x9D8 - 0x9D0];
    struct UiControl *full_view_9d8; /* 0x9D8 a full-view panel (full_view_panel_open) */
    uint8_t _pad9e0[0xB18 - 0x9E0];
    struct UiControl *panel_b18;     /* 0xB18 the last panel member; a menu-button target */
    uint8_t _padb20[0xB58 - 0xB20];
    struct UiControl *floating_pause_screen; /* 0xB58 the Esc menu that does not pause (in town), a UI::Controls::InGame::FloatingPauseScreen; the root's ctor makes it (confirmed: create_floating_pause_screen [0x6b1d2c23]); confirmed live [0x6b1d2c23]: shown with Esc in town, its visible flag follows the menu */
};

/* An event's signal (ui.md "Events"): a control's event is a 1-byte member
   whose address keys the signal in a global map, one map per signature, each
   with its getter (maybe_event_get_signal_a, maybe_event_get_signal_b, ...:
   (event member*, out shared_ptr<EventSignal>, bool create)). The entries
   are type-erased, back to back: each starts with its vtable (EventEntryVtbl),
   a null vtable ends them (confirmed: the getters, maybe_event_signal_grow
   and the connect helpers [0x6b1e2cdf]; confirmed live [0x6b1e2cdf]: the
   overlay's panel appends its own entries). */
struct EventSignal {
    void *iterations;            /* 0x000 the firings under way (a chain); maybe_event_signal_grow moves their positions when it moves the entries (confirmed) */
    uint8_t *entries;            /* 0x008 the entries: inline_entries until grown, then the heap (confirmed) */
    uint8_t inline_entries[104]; /* 0x010 the first entries; once grown, the first 8 bytes hold the heap buffer's capacity (doubled each time, 256 at first) (confirmed) */
};
struct EventEntryVtbl {
    void *(*destroy)(void *entry, uint32_t flags); /* 0 the entry's destructor; flags & 1 frees it (confirmed) */
    uint64_t (*size)(void *entry);                 /* 1 the entry's size, the step to the next (confirmed) */
    uint32_t (*kind)(void *entry);                 /* 2 2 for the game's plain lambdas, 0 for others (meaning a guess: how it may be moved) */
    void (*invoke)(void *entry, void *arg);        /* 3 the call; the arguments are the signature's (confirmed) */
};

/* States::EscapeState, the game state of the Esc menu that pauses
   (TheGame.slots[3], GameApp.escape). Only what the UI reads. */
struct EscapeState {
    struct GameState base;       /* 0x000 */
    uint8_t _pad210[0xF40 - 0x210];
    void *pause_screen_part;     /* 0xF40 &PauseScreen.part2C8 of the menu it built: set by States::EscapeState::Activated (confirmed: code); confirmed live [0x6b1c55aa]: null with the menu closed. The overlay takes the PauseScreen's visible flag as "the menu is open" (guess) */
};

/* UI::Controls::InGame::PauseScreen, the Esc menu that pauses; built by
   EscapeState::Activated from Metadata/UI/InGameState/EscapeMenu.ui
   (HotCoolEscapeMenu.ui when its bool is set) (confirmed: its ctor's strings [0x6b1badc3]). */
struct PauseScreen {
    struct UiWidget base;        /* 0x000 (guess: the widget base; its own part starts at 0x2C8) */
    uint8_t part2C8[0x18];       /* 0x2C8 what EscapeState.pause_screen_part points to (confirmed: Activated) */
    struct UiControl *escape_menu_inner; /* 0x2E0 the child "escape_menu_inner" (confirmed: ctor, find_child_by_path) */
};

// ---- docs/game/rendering.md ---------------------------------------------------
// Build 0x6b1d2c23. Live readings at 2560x1440.
typedef struct Draw2D Draw2D;
typedef struct Draw2DImpl Draw2DImpl;
typedef struct UiVertex UiVertex;
typedef struct UiDrawState UiDrawState;
typedef struct UiDrawContext UiDrawContext;
typedef struct Draw2DCmdDraw Draw2DCmdDraw;
typedef struct Draw2DCmdTexture Draw2DCmdTexture;
typedef struct Draw2DCmdState Draw2DCmdState;
typedef struct Draw2DCmdRect Draw2DCmdRect;
typedef struct Draw2DCmdCallback Draw2DCmdCallback;
typedef struct MapViewIcon MapViewIcon;
typedef struct MapViewPoi MapViewPoi;
typedef struct MapView MapView;
typedef struct UiMaps UiMaps;

// The UI 2D renderer, the singleton maybe_UI::Draw2D::get returns. confirmed: code.
struct Draw2D {
    void*       vtable;         // 0x00
    Draw2DImpl* impl;           // 0x08
};
// Its impl, 0xEC8 bytes (Draw2D::get allocates it). confirmed: code.
struct Draw2DImpl {
    char    _pad000[8];
    void*** debug_batch_b;      // 0x008  **p: a debug batch the UI pass draws (maybe_debug_quads_render, maybe_debug_lines_render) after list 1 (confirmed: BuildUIPass::lambda_2)
    void*** debug_batch_a;      // 0x010  the same, drawn first
    char    _pad018[0x1B0];
    void*   vertex_buffers[3];  // 0x1C8  vector of vertex buffers, 0x3333 UiVertex each (maybe_UI::Draw2D::alloc_vertices)
    char    _pad1e0[0xCB0];
    void*   vertex_buffer;      // 0xE90  the current one
    uint64_t vertices_used;     // 0xE98  in the current one
    char    _padea0[0x10];
    void*   lists[2];           // 0xEB0  UI::Draw2DCommandList*: 0 render-to-texture UI, 1 the UI pass
    int32_t list_index;         // 0xEC0  the current list; -1 outside the UIRender task (GameApp::ui_render_task sets it)
    char    _padec4[4];
};
// A UI vertex (maybe_UI::make_vertex fills one). confirmed: code; the meanings
// read live [0x6b1d2c23] over a frame's 3054 vertices.
struct UiVertex {
    float    pos[2];            // 0x00  the target's pixels (0..2560, 0..1440; the camera's viewport is the same size). The UI's BaseResolution is also 2560 wide: pixels and UI units part only at another resolution
    float    uv[2];             // 0x08  0 untextured
    uint32_t colour;            // 0x10  ARGB
    float    param;             // 0x14  1.0 in every vertex seen live
    float    textured;          // 0x18  0 untextured fills (live: a full-screen fade 0xff000000), 1 text glyphs and sprites
    float    corner[2];         // 0x1C  textured: 0 or 1 by corner (live)
    uint32_t colour2;           // 0x24  textured: a second colour (live, text's: 0xff8a8a8a, 0xffc39c4f); make_vertex writes 0
};
// The UI draw state, g_ui_brush (maybe_ui_draw_state_init): a brush the UI
// draws with, and the draw context. confirmed: code; guess: the names tint_a/_b.
struct UiDrawState {
    uint32_t colour;            // 0x000  ARGB
    uint32_t tint_a;            // 0x004  ARGB
    char     _pad008[4];
    uint32_t tint_b;            // 0x00C  ARGB
    uint32_t vertex_colour_a;   // 0x010  gamma(colour x tint_a, per channel) (maybe_UI::Brush::update_colour_a)
    uint32_t vertex_colour;     // 0x014  gamma(colour x tint_b) (maybe_UI::Brush::update_colour_b; -1 when both -1); what draws put in UiVertex.colour (draw2d_line)
    float    vertex_param;      // 0x018  1.0 (init); into UiVertex.param (draw2d_line)
    char     _pad01c[0xBC];
    uint32_t* gamma;            // 0x0D8  the table update_colour_a/_b map each channel through
    char     _pad0e0[0x10];
    UiDrawContext* context;     // 0x0F0  (confirmed live [0x6b1d2c23]: maybe_UI::DrawContext::vftable)
};
// The draw context (maybe_UI::DrawContext::vftable: vslot 1 begin(state,
// float2 scale packed in a u64), 2 end()). confirmed: code.
struct UiDrawContext {
    void**   vtable;            // 0x000
    char     _pad008[0xF0];
    UiDrawState* state;         // 0x0F8  set by begin, cleared by end
    uint64_t scale;             // 0x100  float2, set by begin (ControlManager::render: the UI scale of mode 3), cleared by end
};
// UI commands (UI::Draw2DCommandList::execute_command switches on type;
// command_arena_alloc gives each). confirmed: code [0x6b1d2c23]. Each value
// with its size and who records it.
enum Draw2DCommandType {
    DRAW2D_CMD_TEXTURE = 0,     // 24: bind a texture (Draw2DCmdTexture); the most common (live [0x6b1d2c23]: 469 of a frame's 1077 commands)
    DRAW2D_CMD_PUSH_STATE = 1,  // 16: push a state, e.g. a blend/effect (Draw2DCmdState; maybe_UI::Controls::Control::push_draw_state, 1280 callers)
    DRAW2D_CMD_POP_STATE = 2,   // 4: pop it (maybe_UI::draw2d_pop_state)
    DRAW2D_CMD_DRAW = 3,        // 8: draw `count` vertices from the vertex stream (Draw2DCmdDraw; draw2d_triangle/_quad/_line, after Draw2D::alloc_vertices)
    DRAW2D_CMD_BATCH = 5,       // 5208: a batch, a vector of 25-byte entries (10 inline)
    DRAW2D_CMD_CLIP = 6,        // 24: the clip rect, pixels (Draw2DCmdRect; maybe_UI::draw2d_pop_clip, ...; live: the corner minimap's 0x88e, 9, 0x9f8, 0x173 before its command 9)
    DRAW2D_CMD_TARGET = 7,      // 24: the target rect (Draw2DCmdRect; ControlManager::render; live 0, 0, 2560, 1440 at the start of TheGame's UI; zero with set 0 = the default)
    DRAW2D_CMD_MODE = 8,        // 8: a mode (u32 at +4) into the executing renderer's +0x58 (82 sites)
    DRAW2D_CMD_CALLBACK = 9,    // 72: a std::function called with the pass's Device::CommandBuffer* and target (Draw2DCmdCallback; MapView::draw)
    DRAW2D_CMD_SCOPE_BEGIN = 10, // 4: push the target scope (maybe_UI::Draw2DCommandList::begin_scope; ControlManager::render, MapView::draw)
    DRAW2D_CMD_SCOPE_END = 11,  // 4: pop it
    DRAW2D_CMD_END = 13,        // 4: end a scope
    DRAW2D_CMD_END_STATES = 14, // 4: end a scope, with the state stack
    DRAW2D_CMD_LIST_RECT = 15,  // 24: a rect (maybe_UI::Draw2D::select_list)
};
struct Draw2DCmdDraw {          // type 3: draw `count` vertices from the vertex stream, in order
    uint32_t type;              // 0x00
    uint32_t count;             // 0x04
};
struct Draw2DCmdTexture {       // type 0: bind a texture
    uint32_t type;              // 0x00
    char     _pad04[4];
    void*    texture[2];        // 0x08  std::shared_ptr
};
struct Draw2DCmdState {         // type 1: push a state (a blend, an effect); type 2 (4 bytes) pops it
    uint32_t type;              // 0x00
    char     _pad04[4];
    void*    state;             // 0x08
};
struct Draw2DCmdRect {          // type 6: the clip rect, pixels; type 7: the target rect (x, y, w, h)
    uint32_t type;              // 0x00
    int32_t  rect[4];           // 0x04  6: l, t, r, b; 7: x, y, w, h
    uint8_t  set;               // 0x14  6: clipping on; 7: 0 = the default target (the rect zero)
    char     _pad15[3];
};
struct Draw2DCmdCallback {      // type 9: a std::function called with the pass's Device::CommandBuffer* and target
    uint32_t type;              // 0x00
    char     _pad04[4];
    char     function[0x38];    // 0x08  std::function storage
    void*    function_impl;     // 0x40  its callable (MSVC _Impl*; MapView::draw copies MapView.gpu_draw_impl here)
};

// An icon on a map, MapView.icons (maybe_UI::Controls::InGame::MapView::add_icon
// writes them, maybe_Minimap::render draws them). confirmed: code; live
// [0x6b1d2c23] as noted (both maps, 12 dumps over three areas).
struct MapViewIcon {
    uint32_t row;               // 0x00  MinimapIcons.dat row index (MapView::draw picks rows by Id: MyPlayer, NPC, QuestObject, PartyMember, MissionTarget, ...); the player's is row 0 (live)
    float    world[3];          // 0x04  world x, y (live: the player's icon at its Positioned world x, y) and the terrain height there, positive up (-Positioned::get_world_z)
    float    size;              // 0x10  the row's pixels (MinimapIconsRow large or corner); live: most 2, the player's 1
    uint8_t  clip;              // 0x14  clipped to the map (circle or rect), and the walkability subgraph must match; live: most 1, the player's 0
    uint8_t  see_all;           // 0x15  ignores visibility (drawn over the unexplored); live: most 0, the player's 1
    char     _pad16[2];
    int32_t  mode;              // 0x18  2 hidden, 1 always drawn, unclipped, ignoring visibility (live: the player, and row 836 in Vastiri Outskirts), else 0
};
// A map's point of interest, MapView.pois (24 bytes each). From MapView::draw's code,
// which adds them as icons with see_all set.
struct MapViewPoi {
    char     _pad00[8];
    void*    object;            // 0x08  its world position at +0x30, its icon at +0x40 (a DatRowRef into MinimapIcons)
    char     _pad10[8];
};
// MinimapIcons.dat row (42 bytes; Resource.data -> DatTable rows, 1244 rows live [0x6b1d2c23]):
// +0x00 wchar_t* Id; +0x08 i32 pixels on the large map; +0x0C i32 pixels on the corner map.

// UI::Controls::InGame::MapView, 0x448 bytes (Clone). The large map and the
// corner minimap are each one. confirmed: code unless noted [0x6b1d2c23].
struct MapView {
    UiControl base;             // 0x000
    char     _pad228[0xD8];
    void*    gpu_draw_impl;     // 0x300  the callable of a std::function (the ctor's lambda -> maybe_UI::Controls::InGame::MapView::render_gpu) that MapView::draw records as command 9
    MapViewIcon* icons_begin;   // 0x308  the frame's icons: filled by MapView::draw (add_icon), read when command 9 runs; kept until the next draw (a hidden map keeps its last frame's)
    MapViewIcon* icons_end;     // 0x310
    MapViewIcon* icons_cap;     // 0x318  grown by maybe_vector_MapIcon_emplace_reallocate
    char     _pad320[8];
    float    centre[3];         // 0x328  what the draw centred on: the players' icon positions averaged, z the terrain height there, positive up (live: 460.938 both, in town)
    char     _pad334[4];
    MinimapVisibility* minimap; // 0x338  world.md's MinimapVisibility (the in-game state's), what render_gpu draws from
    char     _pad340[0x10];
    float    origin[2];         // 0x350  the map's pixel origin in the control, plus origin_offset (MapView::draw's labels)
    float    origin_offset[2];  // 0x358
    char     _pad360[2];
    uint8_t  large;             // 0x362  icons take MinimapIcons' large-map size (+0x08), else the corner one (+0x0C)
    char     _pad363[0x31];
    float    zoom;              // 0x394  written only by maybe_..::MapView::set_zoom (0.5 at creation, the layout's map_properties); read by MapView::draw and by render_gpu as command 9 runs
    char     _pad398[0x30];
    float    matrix[16];        // 0x3C8  4x4, row vectors: map pixel = origin + origin_offset + (p.x * viewport_w, p.y * viewport_h), p = (world - (cx, cy, -cz)) * matrix * zoom * viewport_h * 0.0003 * 0.25 (game/game_map.cpp; live: marks land on the game's)
    char     _pad408[0x20];
    MapViewPoi* pois_begin;     // 0x428  the area's points of interest
    MapViewPoi* pois_end;       // 0x430
    char     _pad438[0x10];
};
// What UI root vslot 159 returns (the UI root's +0x808): the two maps. The
// overlay's maps (confirmed live [0x6b1d2c23]).
struct UiMaps {
    char     _pad000[0x368];
    MapView* large;             // 0x368
    MapView* corner;            // 0x370  maybe_InGameState::render_minimap prepares whichever is visible (flag 0x800)
};

// ---- docs/game/monsters.md ----------------------------------------------------
// Monsters' actions, their timing and shapes, the monster itself, what lies on
// the ground. Build 0x6b1d2c23 unless a field says otherwise.
typedef struct AnimationController AnimationController;
typedef struct AnimationEvent AnimationEvent;
typedef struct AnimationMetadata AnimationMetadata;
typedef struct CurrentAnimation CurrentAnimation;
typedef struct DamagePattern DamagePattern;
typedef struct GeometryAttackAction GeometryAttackAction;
typedef struct GeometryTargetData GeometryTargetData;
typedef struct GroundEffect GroundEffect;
typedef struct GroundEffectGrowth GroundEffectGrowth;
typedef struct MeleeAttackAction MeleeAttackAction;
typedef struct MeleePatternEntry MeleePatternEntry;
typedef struct Monster Monster;
typedef struct MonsterDescriptor MonsterDescriptor;
typedef struct ObjectMagicPropertiesMod ObjectMagicPropertiesMod;
typedef struct SkillCooldownUse SkillCooldownUse;
typedef struct StartActionPacket StartActionPacket;
typedef struct SwingInfo SwingInfo;

// Actions::Action, the base of every action class (Actions::Action::vftable,
// 245 slots; constructor Actions::Action::Action). The derived classes' own
// fields start at 0x4F8 in every class looked at (GeometryAttackBase,
// MeleeAttackAction, GeometryTrigger, SingleGroundLaser, GenericProjectileSpell).
struct Action {
    void *vtable;                     // 0x000
    uint8_t _008[0xA8 - 0x08];
    EventHandlerSet event_handlers;   // 0x0A8 run on every animation event ("on_event_<name>"); parent its skill instance (confirmed: Actions::Action::Action, OnStandardEvent [0x6b1e2cdf])
    uint8_t _0d8[0xF0 - 0xD8];
    void **context;                   // 0x0F0 ActionContext*: [0] = the performer's GameObject (= Actor+0x268). confirmed: Actions::Action::Action; Skills::ActiveSkillManager::CreateAction's argument
    struct ActiveSkillInstance *skill;// 0x0F8 shared_ptr<ActiveSkillInstance>. confirmed: constructor; confirmed live [0x6b1d2c23] (its skill path read for every monster action)
    void *skill_ctrl;                 // 0x100
    uint8_t _108[0x120 - 0x108];
    uint16_t skill_id;                // 0x120 the action type key: u16 hash of the class's registered name (Actions::register_action_type), 0x2909 Move. confirmed: constructor; confirmed live [0x6b1d2c23] (the player's dodge 0xED4C = "DodgeRoll")
    uint8_t _122[2];
    uint16_t id;                      // 0x124 the server's action id (StartActionPacket.action_id); bit 15 set = client-side/predicted (tested < 0). confirmed: log "destroy queued action with id {}, but our queued action has id {}" (packet 0x1DB)
    uint8_t id_qualifier;             // 0x126 matched together with id by packet 0x334; Actions::Action::detach stores its argument here. confirmed: code
    uint8_t _127[0x150 - 0x127];
    int32_t completion_point;         // 0x150 when the action counts as complete: 2 pick one from the animation, 3 event 0xF41F, 4 contact, 5 event 0x8A9B, 6 event 0xF1D5, 7 a melee damage pattern, 8 a vfunc, 11 completed/none (constructor default, or the skill's ActiveSkills row +0x152). confirmed: maybe_Actions::Action::pick_completion_point, OnStandardEvent, OnContact, maybe_..::complete; the meanings of the values are a guess
    uint8_t _154[4];
    uint16_t flags;                   // 0x158 from StartActionPacket.flags: 0x20 ended (maybe_Actions::Action::finish), 0x40 cloned, 0x2000 location is valid; 0x1/0x80/0x800/0x8000 unknown. confirmed for 0x20 and 0x2000
    uint8_t flags2;                   // 0x15A 0x02 detached (Actions::Action::detach), 0x10 may end now (base slot 53 sets it; FrameMove ends on it), 0x20 unknown. confirmed: code
    uint8_t _15b[0x160 - 0x15B];
    struct Actor *owner;              // 0x160 owner Actor (differs from performer for totems/minions). confirmed: constructor, maybe_Game::Components::Actor::AddDetachedAction
    struct Actor *performer;          // 0x168 performing Actor. confirmed: same
    struct GameObject *target_entity; // 0x170 null = a ground target. confirmed: Actions::Action::set_target_entity; FrameMove prefers its Positioned grid over target_grid; confirmed live [0x6b1d2c23] (the player's entity when a monster attacks the player)
    IVec2 target_grid;                // 0x178 confirmed: Actions::Action::set_target_location (StartActionPacket.target_grid); confirmed live [0x6b1d2c23] (the player's cell +-1 when a monster attacks the player)
    IVec2 location;                   // 0x180 origin: the cast-from grid when flags & 0x2000, else the performer's position counts. confirmed: Actions::Action::ValidateTargetLocation, maybe_Actions::Action::apply_parameters
    uint8_t _188[0x1B0 - 0x188];
    IVec2 start_grid;                 // 0x1B0 the performer's grid when the action started (StartActionPacket.performer_grid). confirmed: write; its use a guess
    uint8_t _1b8[0x1CC - 0x1B8];
    uint8_t stat_set;                 // 0x1CC which of the skill's stat sets the action reads (Actions::Action::get_stats). confirmed: code
    uint8_t _1cd[3];
    float active_time;                // 0x1D0 seconds, += dt while running and not ended. confirmed: Actions::Action::FrameMove; confirmed live [0x6b1d2c23] (grows at real time)
    float age;                        // 0x1D4 seconds since created, += dt always. confirmed: FrameMove
    uint8_t _1d8[0x218 - 0x1D8];
    void *stat_overrides_begin;       // 0x218 override stack: vector of 32-byte entries indexed by stat set, checked before the skill's sets. confirmed: Actions::Action::get_stats
    void *stat_overrides_end;         // 0x220
    uint8_t _228[0x24C - 0x228];
    uint8_t in_trigger_contact;       // 0x24C set while maybe_Actions::Action::trigger_contact runs. confirmed: code
    uint8_t _24d[0x268 - 0x24D];
    uint8_t *layer;                   // 0x268 when non-null and its byte +0x1A is set, the action plays on animation layer 10, not the main track. confirmed: Actions::Action::get_current_animation
    uint8_t _270[0x2C0 - 0x270];
    float _2c0;                       // 0x2C0 the actor's vfunc +0x510(skill); 0.0 on the client. confirmed: constructor
    uint8_t _2c4[0x338 - 0x2C4];
    void *listeners_begin;            // 0x338 vector of 16-byte {?, listener*}; listener vfunc +0xB0 gets (location, target). confirmed: Actions::Action::set_target_location
    void *listeners_end;              // 0x340
    uint8_t _348[0x4F8 - 0x348];
};

// Packet 0x1DA, a monster (or any actor) starts an action; 0x40 bytes
// (maybe_StartActionPacket::vftable, read by maybe_StartActionPacket::Read,
// handled by Game::Components::Actor::handle_packet). confirmed: code
struct StartActionPacket {
    void *vtable;                     // 0x00
    uint8_t _08[8];
    uint32_t entity_id;               // 0x10 the performer
    uint32_t _14;                     // 0x14 common entity-packet header, unknown (a timestamp?)
    uint8_t _18;                      // 0x18 header, unknown
    uint8_t _19;
    uint16_t _1a;                     // 0x1A header, unknown
    uint8_t _1c[4];
    uint32_t target_id;               // 0x20 0 = none, == performer = self; on the wire only when flags bit 0x80 (stripped)
    IVec2 target_grid;                // 0x24 -> Action.target_grid
    IVec2 performer_grid;             // 0x2C -> Action.start_grid
    uint32_t skill_key;               // 0x34 ActiveSkillInstance.skill_key of the performer's skill
    uint16_t action_id;               // 0x38 -> Action.id
    uint16_t flags;                   // 0x3A -> Action.flags
    uint8_t create_arg;               // 0x3C passed to Skills::ActiveSkillManager::CreateAction; meaning unknown
    uint8_t _3d[3];
};

// A track of an AnimationController (its main track, and each extra layer), 0x68
// bytes: built by maybe_Animation::CurrentAnimation::from_request, advanced by
// maybe_Animation::CurrentAnimation::advance. confirmed: their code and the
// strings of Animation::Components::AnimationController::dump_info
struct CurrentAnimation {
    struct AnimationMetadata *meta; // 0x00 the animation set ("Current Animation" is a name of its)
    void *meta_handle;            // 0x08 refcounted handle that keeps meta (and its events) alive while the track plays
    int32_t index;                // 0x10 animation index, -1 = none (GEAL CurrentAnimationIndex)
    uint8_t _14[0x20 - 0x14];
    int32_t requested_index;      // 0x20 requested index (of a random set)
    float position;               // 0x24 seconds, 0..(end - start), in animation time ("Current Animation Position")
    uint32_t next_event;          // 0x28 index of the next event
    float next_event_time;        // 0x2C its time (or the length)
    float speed;                  // 0x30 "Current Animation Speed"; attack/cast speed shows here only (maybe_Game::Components::Actor::choose_variant_and_speed: speed = length / requested duration)
    uint8_t _34[4];
    float start;                  // 0x38 seconds; length = end - start (GEAL GetCurrentAnimationLength)
    float end;                    // 0x3C
    float real_time;              // 0x40 seconds since it started, += dt
    uint8_t _44[4];
    uint32_t serial;              // 0x48
    uint8_t _4c[8];
    uint8_t ignore_global_speed;  // 0x54 the global multiplier counts as 1
    uint8_t _55[0x68 - 0x55];
};

// Animation::Components::AnimationController, 0x228 bytes (pool
// g_pool_AnimationController, maybe_Animation::Components::AnimationController::create).
// confirmed: Animation::Components::AnimationController::dump_info's strings
struct AnimationController {
    void *vtable;                     // 0x000 Animation::Components::AnimationController::vftable
    uint8_t _008[0x160 - 0x08];
    void *descriptor;                 // 0x160 its +0xE8 = the default AnimationMetadata. confirmed: code
    uint8_t _168[8];
    void *listener;                   // 0x170 the ClientAnimationController's sub-object. guess
    float global_speed;               // 0x178 global animation speed multiplier, 1.0 ("Global Animation Speed Multiplier")
    uint32_t play_serial;             // 0x17C play counter
    struct CurrentAnimation track;    // 0x180 the main track
    uint8_t layers[0x10];             // 0x1E8 std::map<u32 layer, CurrentAnimation> {head, size}: extra layers; node +0x20 key, +0x28 value. confirmed: Actions::Action::get_current_animation
    uint8_t _1f8[0x228 - 0x1F8];
};

// An animation set (class name a guess): what an animation controller (.aoc)
// file holds, parsed in memory (maybe_Animation::AnimationMetadata::parse_animation).
struct AnimationMetadata {
    Resource *resource;               // 0x00 its data (+0x28) holds a vector of 312-byte animations at +0x40/+0x48
    uint8_t _08[8];
    void *events_begin;               // 0x10 vector<vector<AnimationEvent*>> indexed by animation index (24-byte inner vectors, events sorted by time). confirmed: maybe_Animation::AnimationMetadata::find_event; confirmed live [0x6b1d2c23]
    void *events_end;                 // 0x18
    void *events_cap;                 // 0x20
    uint8_t _28[0x78 - 0x28];
    uint8_t *animations_begin;        // 0x78 its own 352-byte animations: +0x20 length ms, +0x13C start ms. confirmed: from_request, subdivide_animation
    uint8_t *animations_end;          // 0x80
    uint8_t _88[8];
    void *random_sets;                // 0x90 64-byte random sets
    uint8_t _98[0xC0 - 0x98];
    struct MeleePatternEntry *melee_begin; // 0xC0 the melee damage patterns, sorted on the animation index; only Melee actions' animations have an entry. confirmed: Animation::AnimationMetadata::melee_patterns_for; confirmed live [0x6b1d2c23]
    struct MeleePatternEntry *melee_end;   // 0xC8
    struct MeleePatternEntry *melee_cap;   // 0xD0
};

struct MeleePatternEntry {            // 32 bytes. confirmed: Animation::AnimationMetadata::melee_patterns_for; confirmed live [0x6b1d2c23]
    uint32_t index;                   // 0x00 animation index
    uint32_t _pad;
    struct DamagePattern *begin;      // 0x08 vector<DamagePattern>
    struct DamagePattern *end;        // 0x10
    struct DamagePattern *cap;        // 0x18
};

// An animation event (as Animation::StandardEvent; gameplay names are
// maybe_Animation::NamedEvent::vftable, sound/effect events other classes).
// confirmed: maybe_Animation::AnimationMetadata::find_event, CurrentAnimation::advance
struct AnimationEvent {
    void *vtable;                     // 0x00
    int32_t type;                     // 0x08 standard types 0, 18..31, 33..46; 22..27 face/rotate/target-update windows (Actions::Action::OnStandardEvent)
    float time;                       // 0x0C seconds in animation time (the track's position scale); fires when position >= time. confirmed live [0x6b1d2c23] (contact came 0..35 ms after (time - position) / speed)
    uint8_t _10[8];
    uint8_t name[0x20];               // 0x18 std::string ("contact", "footstep", "start_target_update", ...)
    uint16_t hash;                    // 0x38 h16(name) | 0x8000, h16 = the action type hash. confirmed: "contact" = 0x9B8D, the hash maybe_Actions::Action::trigger_contact writes
    uint8_t _3a[6];
    struct AnimationEvent *next_named;// 0x40 next named standard event (the chain find_event walks)
    float contact_offset[3];          // 0x48 "contact" events: the point from the performer a geometry row's kind 3 stands for (maybe_Actions::place_event_offset); also read by action slot 183. confirmed: code [0x6b1e2cdf]
    float second_offset[3];           // 0x54 a second such point, kind 10 (maybe_Actions::event_second_offset); unset when all zero. confirmed: code
};

// One entry of melee_data.damage_patterns of an animation controller file,
// 0xD0 bytes (Animation::MeleeData::DamagePattern::parse; key names confirmed
// by its strings). The window and shape of a melee swing.
struct DamagePattern {
    uint32_t shape;                   // 0x00 0 Cone, 1 Rectangle, 2 Circle, 3 Hourglass, 4 Crescent (g_damage_pattern_shape_names)
    uint32_t _04;
    void *key_frames_begin;           // 0x08 vector<{f32 x, f32 y}> key_frames: first x = start, last x = end of the damage window, as fractions of the animation's length. confirmed: maybe_Animation::AnimationMetadata::subdivide_animation; confirmed live [0x6b1d2c23] (hits in the frame of start x)
    void *key_frames_end;             // 0x10
    void *key_frames_cap;             // 0x18
    float width;                      // 0x20 confirmed live [0x6b1d2c23]: a spider's rectangle 55 x 150, world units (guess on the unit)
    float length;                     // 0x24
    float angle;                      // 0x28 radians (live: circle sectors of 3.14 and 1.97)
    float x_axis_scale;               // 0x2C
    float detached_total_duration;    // 0x30
    uint8_t _34[4];
    uint8_t impact_bone[0x20];        // 0x38
    float impact_x_rotation[2];       // 0x58
    float impact_z_rotation[2];       // 0x60
    uint32_t impact_type;             // 0x68
    uint32_t _6c;
    uint32_t weapon_sound_type_override; // 0x70
    uint8_t _74[0x80 - 0x74];
    uint8_t index_within_animation;   // 0x80 its index into SwingInfo's initiator_swing_targets. confirmed: Actions::MeleeAttackAction::PredictDamage logs it by name [0x6b20cc8c]
    uint8_t _81;
    uint8_t previous_patterns_to_exclude_from; // 0x82
    uint8_t exclusion_set;            // 0x83
    uint8_t _84[0xA0 - 0x84];
    uint8_t damage_statset_index;     // 0xA0
    uint8_t pushiness_modifier;       // 0xA1
    uint8_t push_distance_limit;      // 0xA2
    uint8_t increment_damage_stage;   // 0xA3
    uint8_t defer_damage_prediction;  // 0xA4 (Actions::MeleeAttackAction::start_damage_pattern)
    uint8_t update_target_direction;  // 0xA5
    uint8_t push_targets;             // 0xA6
    uint8_t move_with_initiator;      // 0xA7
    uint8_t always_face_target_location; // 0xA8
    uint8_t is_detached;              // 0xA9
    uint8_t detached_pattern_inherit_animation_speed; // 0xAA
    uint8_t fixed_length;             // 0xAB
    uint32_t hand;                    // 0xAC MainHand / OffHand / Unspecified / ZeroLengthPattern
    void *crescent_exclusion;         // 0xB0 crescent exclusion circle
    uint32_t direction;               // 0xB8 Forward / Left / Right
    float local_offset[2];            // 0xBC world units (the code multiplies by 0.092, world -> grid)
    float offset[2];                  // 0xC4
    float rotation;                   // 0xCC radians
};

// Where a melee swing hits from and towards (Actions::MeleeAttackAction's
// SwingInfo, by its RTTI lambdas), 0x60 bytes behind a make_shared
// (maybe_Actions::MeleeAttackAction::make_swing_info). confirmed: code
struct SwingInfo {
    void *performer;                  // 0x00 GameObjectWeakPtr
    uint8_t _08[8];
    IVec2 origin;                     // 0x10 grid: the performer's as the action started (Actions::MeleeAttackAction::init_swing), again as a pattern that defers its prediction starts (Actions::MeleeAttackAction::start_damage_pattern); the hits (Actions::MeleeAttackAction::PushSwingConeInternal, ...) lay the pattern from it
    IVec2 direction;                  // 0x18 grid: set with origin, Action.target_grid - origin (scaled to the reach), or the performer's facing; the hits lay the pattern along it
    uint8_t _20;                      // 0x20 constructor: 0
    uint8_t _21[7];
    void *initiator_swing_targets_begin; // 0x28 vector<SwingTargets> (32 bytes each), indexed by DamagePattern.index_within_animation; Actions::MeleeAttackAction::PredictDamage appends, and logs it by name when its size is below that index [0x6b20cc8c]
    void *initiator_swing_targets_end; // 0x30
    void *initiator_swing_targets_cap; // 0x38
    IVec2 predicted_origin;           // 0x40 maybe_Actions::MeleeAttackAction::predict_swing_cone_sectors predicts from here instead of origin when it is not 0, 0 (the hits do not read it)
    uint8_t _48[0x60 - 0x48];
};

// Actions::MeleeAttackAction (Actions::MeleeAttackAction::MeleeAttackAction,
// the base of Melee, GenericMelee and the player's strikes). confirmed: code
struct MeleeAttackAction {
    struct Action base;               // 0x000
    uint8_t _4f8[8];
    struct SwingInfo *swing;          // 0x500 shared_ptr, made by Actions::MeleeAttackAction::OnStartAction (maybe_Actions::MeleeAttackAction::make_swing_info) when null
    void *swing_ctrl;                 // 0x508
};

// Where a geometry hit lands (maybe_Actions::GeometryAttackBase::GetTargetData),
// 32 bytes, grid units. confirmed: code
struct GeometryTargetData {
    IVec2 origin;                     // 0x00 grid: the performer's position, or Action.location when flags & 0x2000 (maybe_Actions::GeometryAttackBase::GetTargetData); a circle hit is centred here
    IVec2 vector;                     // 0x08 origin -> target. confirmed live [0x6b1d2c23]: a flamethrower turret's clones, constant length 2173.9 = 200 cells x 250/23 (so world units there; guess)
    float _10[2];                     // 0x10 Vector2f (rotation)
    float direction[2];               // 0x18 unit direction
};

// Actions::GeometryAttackBase: the one class registered as GeometryAttack
// (0xD9BD) and GeometrySpell (0xCCF6) by bit 2 of ASI+0x188
// (Actions::GeometryAttack::vftable, Actions::GeometryAttack::create), 0x638
// bytes. confirmed from code unless marked.
struct GeometryAttackAction {
    struct Action base;               // 0x000
    uint8_t geometry_channel[0x50];   // 0x4F8 GeometryChannelBase subobject; its +0x18 points back at the action
    uint8_t is_delayed_clone;         // 0x548 1 = a detached clone waiting to hit (maybe_Actions::GeometryAttackBase::OnContact). confirmed live [0x6b1d2c23]
    uint8_t _549[3];
    IVec2 origin;                     // 0x54C grid
    IVec2 target;                     // 0x554 grid; the base radius is |target - origin| when skill stat 17077 is 0 (Actions::GeometryAttackBase::get_base_radius)
    IVec2 last_origin;                // 0x55C last GeometryTargetData origin
    float delay;                      // 0x564 seconds: GeometryAttackRow.delay_ms / 1000 (/ the animation speed when GeometryAttackRow.delay_scaled_by_speed): the hit period. Once `duration` is 0 it counts down, the clone hitting every `tick` and as it reaches 0, each object once; then the clone ends unless `expanding`. confirmed: Actions::GeometryAttackBase::channel_frame_move
    float elapsed;                    // 0x568 OnContact sets 0; not read by the clone's step. confirmed live [0x6b1d2c23]: a turret clone read delay 0.004, elapsed 0.4
    float tick;                       // 0x56C GeometryAttackRow.tick_ms / 1000 (default 0.033), counted down between hits
    float _570;                       // 0x570 GeometryAttackRow._0ee / 1000
    float duration;                   // 0x574 seconds, GeometryAttackRow row+0x152 ms (/ the animation speed likewise): the wait before the first hit, counted down first (the clone does nothing else meanwhile). confirmed: Actions::GeometryAttackBase::channel_frame_move
    uint8_t expanding;                // 0x578 set when delay <= 0.01 s and duration > 0.01 s: one hit once the wait is over
    uint8_t _579[3];
    struct GeometryTargetData hit;    // 0x57C where the delayed hit lands
    uint8_t _59c[4];
    void *_5a0[3];                    // 0x5A0 vector<u32>
    DatRowRef row;                    // 0x5B8 GeometryAttack.dat row (Id = skill stat 5863). confirmed: Actions::GeometryAttackBase::GeometryAttackBase; confirmed live [0x6b1d2c23] (a serpent caster's cone, shape 2, 50 degrees)
    DatRowRef execute_geal;           // 0x5C8 ExecuteGEAL row
    void *hit_effects[3];             // 0x5D8 vector (hit-effect strings)
    uint8_t _5f0[0x620 - 0x5F0];
    void *effects[2];                 // 0x620 effects vector
    void *effect_object;              // 0x630 GameObjectWeakPtr: the spawned telegraph effect (Metadata/Effects/Effect, SleepableEffect or ServerEffect)
};

#pragma pack(push, 1)
// GeometryAttack.dat row, 342 bytes (poe2 community schema; the fields named
// here are confirmed by their use in Actions::GeometryAttackBase's code; the
// handle offsets by maybe_Loaders::GeometryAttack::free_row).
struct GeometryAttackRow {
    int32_t id;                       // 0x000 = the skill's stat 5863 (GrantedEffectsRow.skill_id)
    DatList animations;               // 0x004 [MiscAnimated] effects to play (weighted pick)
    DatList hit_effects;              // 0x014
    int32_t delay_ms;                 // 0x024 before the hit (or a speed: width / delay_ms when _111 is set)
    int32_t shape;                    // 0x028 1 circle, 2 cone, 3 rectangle, 4 cone with length, 5 triangle
    int32_t centre_kind;              // 0x02C where the shape stands: a kind of point (Actions::GeometryAttackBase::CalculateCentrePosition; monsters.md "Geometry attacks")
    uint8_t _030[0x39 - 0x30];
    int32_t to_kind;                  // 0x039 its direction's "to" point (Actions::GeometryAttackBase::CalculateToDirection)
    int32_t from_kind;                // 0x03D its direction's "from" point (Actions::GeometryAttackBase::CalculateFromDirection)
    uint8_t _041[0x45 - 0x41];
    uint8_t area_scales_size;         // 0x045 radius/length scale with the area of effect
    uint8_t _046;
    DatList weightings;               // 0x047 [i32] effect weights (m_Weightings)
    uint8_t _057[0x6B - 0x57];
    int32_t origin_offset;            // 0x06B random/extra offset of the origin
    uint8_t _06f_second_radius;       // 0x06F effect scale uses a second radius
    uint8_t _070;
    int32_t cone_angle;               // 0x071 degrees, plus skill stat 6420 (Actions::GeometryAttackBase::get_cone_angle)
    uint8_t _075[0x7A - 0x75];
    int32_t tick_ms;                  // 0x07A default 33
    uint8_t attached_to_performer;    // 0x07E
    DatRowRef buff_definition;        // 0x07F
    uint8_t _08f[0x9F - 0x8F];
    int32_t orientation_mode;         // 0x09F 2, 3, 4 used
    uint8_t width_scales_with_area;   // 0x0A3
    uint8_t _0a4;
    DatRowRef buff_visual;            // 0x0A5
    uint8_t _0b5;
    DatList effect_parameters;        // 0x0B6 [i32] effect parameter per animation
    uint8_t line_of_sight;            // 0x0C6 limit to line of sight
    uint8_t distance_check;           // 0x0C7
    DatRowRef geometry_channel;       // 0x0C8 GeometryChannel row
    uint8_t _0d8[0xEA - 0xD8];
    uint8_t sleepable_effect;         // 0x0EA the effect object is a SleepableEffect
    uint8_t _0eb;
    uint8_t scale_with_performer_size;// 0x0EC
    uint8_t _0ed;
    int32_t _0ee;                     // 0x0EE ms, GeometryAttackAction._570
    uint8_t _0f2;
    uint8_t delay_scaled_by_speed;    // 0x0F3 delays divided by the animation speed
    int32_t extra_rotation;           // 0x0F4 degrees
    uint8_t _0f8[0x100 - 0xF8];
    uint8_t always_detach;            // 0x100
    DatRowRef execute_geal;           // 0x101
    uint8_t _111;                     // 0x111
    uint8_t push_targets;             // 0x112
    uint8_t _113[0x122 - 0x113];
    DatRowRef ground_effect;          // 0x122 GroundEffectTypes row left after the hit
    uint8_t _132[0x13A - 0x132];
    int32_t push_direction_mode;      // 0x13A 3 = fixed
    uint8_t _13e[4];
    DatList monster_varieties;        // 0x142
    int32_t duration_ms;              // 0x152 an expanding/sweeping hit
};

// MonsterVarieties.dat row, 1046 bytes (Loaders::MonsterVarieties::MonsterVarieties).
// Every string/handle/list offset Loaders::MonsterVarieties::resolve_rows
// touches equals the community schema's, so the numeric columns between them
// sit where the schema says (their names are the schema's). The loader also
// keeps an index sorted on name (+0x60) and a map keyed by hash16 (+0x78).
// confirmed live [0x6b1d2c23] on seven monsters (Cinder Spider, Gilded Cobra, Lost
// Men Brute, Og ...): every field read plausible (docs/game/monsters.md).
struct MonsterVarietiesRow {
    wchar_t *id;                      // 0x000 the metadata path (= the entity's type path without "@<level>")
    DatRowRef monster_type;           // 0x008 MonsterTypes row (50 bytes: +0 Id, +0x0C IsSummoned, +0x0D Armour, +0x11 Evasion, +0x15 ES from life, +0x19 DamageSpread, +0x1D resistances list); dump "Monster Type"
    int32_t movement_speed;           // 0x018
    int32_t object_size;              // 0x01C live 2 (spiders, cultists) .. 4 (Brute, Og)
    int32_t min_attack_distance;      // 0x020 live 3..7
    int32_t max_attack_distance;      // 0x024 grid cells from the monster's edge (maybe_object_in_reach_of adds the object sizes); live 8..17
    DatList act_files;                // 0x028
    DatList ao_files;                 // 0x038
    wchar_t *base_monster_type_index; // 0x048 dump "Parent OT"
    DatList mods;                     // 0x050 inherent mods (Mods rows), e.g. a monster's implicits
    uint8_t _060[4];
    wchar_t *_064;                    // 0x064
    wchar_t *_06c;                    // 0x06C
    uint8_t _074[8];
    int32_t behaviour;                // 0x07C default behaviour (g_monster_behaviour_names): 1 Melee, 2 KeepAtRangeProjectile, 3 NoAI, 4 RangedAndMelee, 5 RangedWhileHasMana, 6 AIScript (then ais_file), ...; dump "Default Behaviour"; live 6 on every monster seen
    DatRowRef weapon_sound_type;      // 0x080
    uint8_t _090[8];
    DatList tags;                     // 0x098 Tags rows (44 bytes, +0 Id): melee, ranged, caster, undead, beast, ...
    int32_t experience_multiplier;    // 0x0A8 dump "TRE"; live 80..200
    DatList _0ac;                     // 0x0AC [i32]
    int32_t min_aggro_range;          // 0x0BC
    int32_t max_aggro_range;          // 0x0C0
    uint8_t _0c4[0xD0 - 0xC4];
    DatList granted_effects;          // 0x0D0 GrantedEffects rows: its skills; dump "Granted Effects"
    wchar_t *ais_file;                // 0x0E0 used when behaviour = 6 AIScript
    DatList mods2;                    // 0x0E8
    wchar_t *stance;                  // 0x0F8
    uint8_t _100[0x10];
    wchar_t *name;                    // 0x110 the display name
    int32_t damage_multiplier;        // 0x118 live 80..200
    int32_t life_multiplier;          // 0x11C live 80..200
    int32_t attack_speed;             // 0x120 ms per attack (live 1065..1590)
    uint8_t _124[0x198 - 0x124];
    DatList special_mods;             // 0x198
    uint8_t _1a8[0x1D1 - 0x1A8];
    uint16_t hash16;                  // 0x1D1 the loader's map key
    uint8_t _1d3[0x21C - 0x1D3];
    DatList part1_mods;               // 0x21C
    DatList part2_mods;               // 0x22C
    DatList endgame_mods;             // 0x23C
    uint8_t _24c[0x303 - 0x24C];
    uint8_t boss_health_bar;          // 0x303 live false on everything seen, also the rare landmark Og
    DatRowRef taunt_granted_effect;   // 0x304 GrantedEffects row
    uint8_t _314[0x367 - 0x314];
    int32_t poise_threshold;          // 0x367
    float attack_crit;                // 0x36B
    uint8_t _36f[0x389 - 0x36F];
    DatRowRef monster_category;       // 0x389
    uint8_t _399[0x416 - 0x399];
};

// GrantedEffectsPerLevel.dat row, 120 bytes. confirmed: loader fixups, dat_gepl_get_active_skill
struct GrantedEffectsPerLevelRow {
    DatRowRef granted_effect;         // 0x00 GrantedEffects row
    int32_t level;                    // 0x10
    uint8_t _14[4];
    int32_t stored_uses;              // 0x18
    int32_t cooldown_ms;              // 0x1C
    uint8_t _20[0x2C - 0x20];
    int32_t cooldown_group;           // 0x2C
    uint8_t _30[0x50 - 0x30];
    int32_t attack_time;              // 0x50
    uint8_t _54[0x5C - 0x54];
    DatList cost_amounts;             // 0x5C
    uint8_t _6c[0x78 - 0x6C];
};

// GrantedEffects.dat row, 298 bytes. confirmed: loader fixups, Skills::add_implicit_skill_stats
struct GrantedEffectsRow {
    wchar_t *id;                      // 0x000 e.g. GARattleCageSlam, MeleeAtAnimationSpeed2 (live)
    uint8_t _008[0x4C - 0x08];
    int32_t cast_time_ms;             // 0x04C
    DatRowRef active_skill;           // 0x050 ActiveSkills row
    uint8_t _060[0x72 - 0x60];
    DatRowRef animation;              // 0x072
    uint8_t _082[0x9C - 0x82];        //       0x082: the schema's MultiPartAchievement; the code takes an ActionTypes-like handle near here (row +8 u16), unverified
    int32_t skill_id;                 // 0x09C SkillID: becomes skill stat 5863, the Id of the skill's row in GeometryAttack/GeometryTrigger/MonsterMortar/... .dat
    int32_t _0a0;                     // 0x0A0 becomes skill stat 338
    int32_t _0a4;                     // 0x0A4 becomes skill stat 11021
    uint8_t _0a8;
    DatRowRef stat_set;               // 0x0A9
    uint8_t _0b9[0x12A - 0xB9];
};

// ActiveSkills.dat row, 348 bytes. confirmed: loader fixups
struct ActiveSkillsRow {
    wchar_t *id;                      // 0x000 e.g. geometry_attack, melee (live)
    wchar_t *displayed_name;          // 0x008
    uint8_t _010[8];
    DatRowRef action_type;            // 0x018 ActionTypes row: +0 Id (the registered class name, e.g. GeometryAttack), +8 u16 type key (14-byte rows)
    uint8_t _028[8];
    DatList target_types;             // 0x030 ActiveSkillTargetTypes (u32)
    DatList skill_types;              // 0x040 ActiveSkillType rows (24 bytes, +0 Id: Attack, Spell, Projectile, Area, Melee, Slam, ...)
    uint8_t _050[0xC6 - 0x50];
    wchar_t *ai_file;                 // 0x0C6
    uint8_t _0ce[0x109 - 0xCE];
    wchar_t *ai_script;               // 0x109
    uint8_t _111[0x152 - 0x111];
    int32_t completion_point;         // 0x152 the default Action.completion_point (Actions::Action::Action)
    uint8_t _156[0x15C - 0x156];
};
#pragma pack(pop)

// Game::Components::Monster, 0x20 bytes: everything lives in the per-type
// descriptor. confirmed: MonsterDescriptor::create_component, Game::Components::Monster::debug_dump
struct Monster {
    void *vtable;                     // 0x00 Game::Components::Monster::vftable
    struct GameObject *owner;         // 0x08
    uint8_t _10[8];
    struct MonsterDescriptor *descriptor; // 0x18 shared by every monster of the type
};

// The Monster section of a monster's .ot, per (type path, level): 0x60 bytes
// (MonsterDescriptor::vftable, MonsterCreator::create_descriptor). confirmed:
// the keys MonsterDescriptor::parse_bool/parse_string store, the dump
struct MonsterDescriptor {
    void *vtable;                     // 0x00
    uint8_t _08[8];
    DatRowRef variety;                // 0x10 MonsterVarieties row (found from the type path, MonsterCreator::set_variety_from_path); dump "Monster Variety"
    uint32_t level;                   // 0x20 1..100, parsed from the type path after its last '@' (MonsterDescriptor::finalize); dump "Level"
    uint8_t disable_default_monster_stats;          // 0x24
    uint8_t disable_default_attacker_monster_stats; // 0x25
    uint8_t flip_enabled;             // 0x26 dump "Flippable"
    uint8_t is_boss;                  // 0x27 read by boss audio cues ("BossIndicators/BossFreeze"); live false on rares (Og) and on the minions seen
    uint8_t use_alternate_stealth_detection_behaviour; // 0x28
    uint8_t preload_skills_when_added;// 0x29
    uint8_t _2a[6];
    void *preload_object_types[3];    // 0x30 vector<Resource*> (key preload_object_type)
    void *preloads[3];                // 0x48 vector<Resource*> built in finalize (from the variety's granted effects etc.)
};

// An entry of ObjectMagicProperties' mod vectors (implicit at 0x150, explicit at
// 0x168), 0x40 bytes. confirmed: Game::Components::ObjectMagicProperties::debug_dump
// ("Implicit Mods: " / "Explicit Mods: "); confirmed live [0x6b1d2c23] (Og:
// MonsterRare, MonsterRare1..16; MonsterArmourPenetration1, MonsterHinderAura1)
struct ObjectMagicPropertiesMod {
    uint8_t _00[0x28];
    void *mod;                        // 0x28 Mods row (+0 Id; +0x274 u32 compares mods, guess: family/hash)
    uint8_t _30[0x10];
};

// A use of a skill cooldown (maybe_Skills::ActiveSkillCooldown::add_use): a
// cooldown object holds a vector of these at +0x00/+0x08 and the max uses at +0x20
// (on cooldown when uses == max). guess: decompiled shape
struct SkillCooldownUse {
    float remaining;                  // 0x00 seconds
    float total;                      // 0x04
    float rate;                       // 0x08 (100 + recovery %) / 100
    uint32_t id;                      // 0x0C
};

// A ground effect's radius growth, 16 bytes (Game::Components::GroundEffect::growth_factor):
// factor = lerp(1, max(0, (percent + 100) / 100), elapsed / duration). confirmed: code
struct GroundEffectGrowth {
    int32_t rate;                     // 0x00
    int32_t percent;                  // 0x04
    float duration;                   // 0x08 percent / rate
    float elapsed;                    // 0x0C
};

// Game::Components::GroundEffect, 0xE0 bytes as ClientInternalGroundEffect
// (maybe_ClientInternalGroundEffectDescriptor::create_component,
// Game::Components::GroundEffect::GroundEffect). Its fields are what
// GroundEffect::read_state reads; the shape is GroundEffect::contains_location's,
// around the entity's Positioned grid and orientation. confirmed from code unless marked.
struct GroundEffect {
    void *vtable;                     // 0x00 Game::Components::GroundEffect::vftable
    struct GameObject *owner;         // 0x08 the ground effect entity
    uint8_t _10[8];
    void *vtable2;                    // 0x18
    void *descriptor;                 // 0x20 .ot section: +0x10 kind (2 = terrain marking), +0x14 component index of an Animated child
    struct GroundEffectGrowth growth; // 0x28 radius growth
    struct GroundEffectGrowth growth2;// 0x38 second growth
    IVec2 _48;                        // 0x48 (with growth2)
    uint8_t _50;                      // 0x50 set once
    uint8_t _51;                      // 0x51 state flag (read_state bit 6), unknown
    uint8_t _52[6];
    DatRowRef row;                    // 0x58 GroundEffects row (u16 index on the wire); its ground_effect_type -> GroundEffectTypes row, Id first (ChilledGround ...). confirmed live [0x6b1d2c23]
    int32_t radius;                   // 0x68 grid cells (u8 on the wire), scaled by the growths (GroundEffect::scaled_size); confirmed live [0x6b1d2c23] (ChilledGround 13)
    int32_t inner_radius;             // 0x6C grid cells, a ring; not scaled
    int32_t length;                   // 0x70 grid cells, a rectangle R across, L along the orientation (the exact extents, half or full, are a guess); scaled
    uint16_t angle;                   // 0x74 sector degrees centred on the orientation; 0 or >= 360 = full
    uint8_t _76[2];
    float time_rate;                  // 0x78 default 1.0
    float time_left;                  // 0x7C seconds, -= dt * rate (GroundEffect::update); +inf = no expiry. confirmed live [0x6b1d2c23] (3.835 -> 2.548 over 1.265 s)
    uint8_t ended;                    // 0x80 GroundEffect::end sets it; update returns early
    uint8_t fading;                   // 0x81 time_left <= fade_time; the row's EndEffect plays. live: the entity stays about 0.5 s after time_left reaches 0
    uint8_t active;                   // 0x82 default 1 (wire hi bit 0); the world's checks need it set. guess: name
    uint8_t _83;
    float fade_time;                  // 0x84
    uint8_t _88[2];
    uint16_t anim_state;              // 0x8A animation state
    int32_t anim_state2;              // 0x8C
    uint8_t world_registered;         // 0x90 in the world's ground-effect list (GroundEffect::register_with_world)
    uint8_t _91;                      // 0x91 wire hi bit 1, unknown (tested with type 50)
    uint8_t _92[0xC8 - 0x92];         //      0xA0, 0xA8..0xB8, 0xC0: effect/animation bookkeeping
    void *client_internal[3];         // 0xC8 vector, ClientInternalGroundEffect only
};

#pragma pack(push, 1)
// GroundEffects.dat row, 237 bytes (Loaders::GroundEffects::resolve_rows; names
// from the poe2 community schema, which matches in order and type).
struct GroundEffectsRow {
    DatRowRef ground_effect_type;     // 0x00 GroundEffectTypes row
    int32_t _10;                      // 0x10 part of the loader's secondary index key
    int32_t _14;                      // 0x14
    DatRowRef buff_visual1;           // 0x18 BuffVisuals
    float art_radius;                 // 0x28 the visual scale divisor (GroundEffect::update_visual_scale: scale = radius / art_radius). confirmed
    DatList _2c;                      // 0x2C [i32]
    uint8_t scale_z;                  // 0x3C scale z instead of xy. confirmed: update_visual_scale
    DatList ao_files;                 // 0x3D
    DatList animations;               // 0x4D [string], used by update
    wchar_t *end_effect;              // 0x5D
    DatRowRef buff_visual2;           // 0x65 BuffDefinitions
    DatRowRef misc_objects[4];        // 0x75
    uint8_t _b5[3];                   // 0xB5 bools
    DatRowRef buff_visual3;           // 0xB8 BuffVisuals
    DatRowRef buff_definition;        // 0xC8 (schema: "rid, all rows empty")
    uint8_t _d8[3];                   // 0xD8 bools (0xD9 tested in on_expired)
    DatRowRef animation;              // 0xDB MiscAnimated
    uint8_t _eb;
    uint8_t _ec;                      // 0xEC tested in vfunc +0x100
};

// GroundEffectTypes.dat row, 0x40 bytes (Loaders::GroundEffectTypes::resolve_rows;
// PoE 1 schema, poe2 does not redefine it). The client hard-codes row indices
// (0, 1, 7, 15, 27, 37, 40, 43, 47, 50; 54 = none), so indices are stable within a build.
struct GroundEffectTypesRow {
    wchar_t *id;                      // 0x00 e.g. ChilledGround (live)
    int32_t _08;
    float _0c;
    DatRowRef stat;                   // 0x10 Stats row
    DatRowRef buff_definition1;       // 0x20 the debuff on those standing in it
    DatRowRef buff_definition2;       // 0x30
};

// Projectiles.dat row, 368 bytes (Loaders::Projectiles::resolve_rows; poe2 schema).
// A row is found by the projectile entity's path (its Id).
struct ProjectilesRow {
    wchar_t *id;                      // 0x000 the .ot path, Metadata/Projectiles/<Name>
    DatList ao_files;                 // 0x008
    DatList loop_animation_ids;       // 0x018
    DatList impact_animation_ids;     // 0x028
    int32_t projectile_speed;         // 0x038
    uint8_t use_target_location;      // 0x03C
    int32_t collision_radius;         // 0x03D becomes the projectile's Positioned.object_size (Actions::ActionProjectile::create_projectile_object)
    uint8_t _041[2];
    wchar_t *inherits_from;           // 0x043
    DatRowRef misc_animated;          // 0x04B
    int32_t collision_candidate_radius; // 0x05B
    uint8_t _05f[0xCD - 0x5F];
    uint8_t inherit_owner_visual_scale; // 0x0CD confirmed: used
    uint8_t _0ce[0x106 - 0xCE];
    DatRowRef damage_effect1;         // 0x106 98-byte rows
    uint8_t _116[0x137 - 0x116];
    DatRowRef bounce_override;        // 0x137 43-byte rows
    uint8_t _147[0x170 - 0x147];
};
#pragma pack(pop)

// Actions::Components::HazardComponent, a sub-object of an Action whose skill
// leaves hazards (entities with a ProximityTrigger). confirmed:
// Actions::Components::HazardComponent::TriggerHazardInternal, maybe_..::SpawnHazard
struct HazardComponent {
    void *vtable;                     // 0x000
    uint8_t _008[8];
    struct Action *action;            // 0x010 the owning action
    uint8_t _018[0x10];
    void *hazard;                     // 0x028 weak ref to the hazard GameObject (its Positioned team is set to the performer's)
    void *animation_controller;       // 0x030 its AnimationController
    uint8_t _038[0x58 - 0x38];
    float delay;                      // 0x058
    uint8_t _05c[0x11C - 0x5C];
    float timing1;                    // 0x11C
    float timing2;                    // 0x120
    uint8_t _124[0x130 - 0x124];
    int32_t count;                    // 0x130
    uint8_t _134[0x164 - 0x134];
    int32_t trigger_reason;           // 0x164 the last TriggerReason
};
