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
/* TheGame: state machine (0x148 bytes). g_the_game = 0x4c12098 */
struct GameStateSlot { struct GameState *state; void *ctrl; };   /* shared_ptr */
struct TheGame {
  void *vtable;                      /* 0x000 0x34347e8 (confirmed) */
  void *lock;                        /* 0x008 SRWLOCK (confirmed) */
  struct GameStateSlot *stack_begin; /* 0x010 vector<shared_ptr<GameState>>, top = end-1 (confirmed) */
  struct GameStateSlot *stack_end;   /* 0x018 */
  struct GameStateSlot *stack_cap;   /* 0x020 */
  struct GameStateSlot *iter_begin;  /* 0x028 copy iterated by on_frame/dispatch (confirmed) */
  struct GameStateSlot *iter_end;    /* 0x030 */
  struct GameStateSlot *iter_cap;    /* 0x038 */
  int64_t iterating;                 /* 0x040 nesting counter (confirmed) */
  uint8_t dirty;                     /* 0x048 re-sync iter copy at end of iteration (confirmed) */
  uint8_t _pad49[7];
  struct GameStateSlot slots[13];    /* 0x050 by state id; slots[4] = InGameState (+0x90) (confirmed) */
  uint8_t pending[0x28];             /* 0x120 deque<{shared_ptr state, int op}> deferred push/pop (+0x140 = size) (confirmed shape) */
};

/* Common GameState header (only what TheGame reads) */
struct GameState {
  void *vtable;                      /* 0x000 */
  uint8_t _unk008[0x200];
  uint8_t flags208;                  /* 0x208 ? (1 for most in-game states) */
  uint8_t id;                        /* 0x209 slot index in TheGame (confirmed) */
  uint8_t opaque_frame;              /* 0x20A stop TheGame::on_frame below this state (confirmed) */
  uint8_t blocks_input;              /* 0x20B stop dispatch below this state (confirmed) */
  uint8_t blocks_input2;             /* 0x20C used by TheGame vslot4 (confirmed) */
};

/* Engine (0x2B0 bytes; name from [ENGINE] logs). g_engine = 0x4c14498 */
struct Engine {
  uint8_t _unk000[0xA8];
  void *device;                      /* 0x0A8 frames run when non-null; +0x10 = frame dt (double) (confirmed) */
  void *frame_listener;              /* 0x0B0 vslot0(listener, graph) each frame (confirmed) */
  void *unk0B8;                      /* 0x0B8 vslot4 called by main_loop when !+0x60 */
  uint8_t _unk0C0[0x0A];
  uint8_t quit;                      /* 0x0CA leave main_loop (confirmed) */
  uint8_t _unk0CB[0x180 - 0xCB];
  uint8_t graph_a[0x88];             /* 0x180 Job2::Graph (confirmed) */
  uint8_t graph_b[0x88];             /* 0x208 Job2::Graph (confirmed) */
  uint8_t use_graph_b;               /* 0x290 (confirmed) */
  uint8_t _pad291[7];
  void *active_graph;                /* 0x298 Job2::Graph* used for this frame (confirmed) */
};

// ---- docs/game/data.md --------------------------------------------------------
// Resource (base), 0x130 bytes for .dat table resources. confirmed: Resource::Resource (0x26233c0)
typedef struct Resource {
    void*    vtable;          // 0x000 Resource::vftable / maybe_LoaderResource::vftable; [1] wait_loaded
    wchar_t* path_ptr;        // 0x008 std::wstring path: inline buffer (16 bytes) or pointer when path_cap > 7
    uint8_t  path_buf[8];     // 0x010 rest of the inline buffer
    uint64_t path_len;        // 0x018 in wchar_t
    uint64_t path_cap;        // 0x020
    void*    data;            // 0x028 loaded data (Loaders::<T>* for a .dat); exception_ptr if failed
    uint8_t  _030[8];         // 0x030
    uint32_t last_use_epoch;  // 0x038
    int32_t  refcount;        // 0x03C
    int32_t  state;           // 0x040 0 new, 1 loading, 2 loaded, 3 failed
    uint8_t  _044[4];         // 0x044
    uint8_t  mutex[0x50];     // 0x048 std::mutex
    uint8_t  cond[0x48];      // 0x098 std::condition_variable
    uint64_t type_id;         // 0x0E0 hash of PrettyName<Loaders::<T>>
    void*    fn_create;       // 0x0E8 create(data, ctx)
    void*    fn_destroy;      // 0x0F0
    void*    fn_free_ctx;     // 0x0F8
    void*    fn_upload;       // 0x100
    void*    fn_108;          // 0x108
    void*    ctx;             // 0x110
    uint64_t data_size;       // 0x118
    uint64_t data_align;      // 0x120
    uint8_t  no_upload;       // 0x128
    uint8_t  _129[7];
} Resource;                   // 0x130

// Resource manager (*g_resource_manager). confirmed: resource_get_or_create_*
typedef struct ResourceShardEntry { uint64_t path_hash; Resource* resource; } ResourceShardEntry;
typedef struct ResourceShard {      // flat hash map, 0x40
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
    uint8_t  _680[8];
    uint8_t  async_load;            // 0x688
} ResourceManager;

// Resource::ChildHandle<Loaders::T, Loaders::T_Row>: a resolved row reference in a row. confirmed: Loaders::Mods::resolve_rows
typedef struct DatRowRef {
    void*     row;                  // 0x00 row in the other table (NULL = none)
    Resource* table;                // 0x08 the other table's resource (refcounted)
} DatRowRef;

// Loaders::<T> (Resource.data of a .dat table); first fields common. confirmed: Loaders::Mods::Mods
typedef struct DatIdIndex {         // flat hash map Id -> row, 0x40
    void*    begin;                 // 0x00 entries; entry+0x10 = Row*
    void*    end;                   // 0x08 (find() returns this when absent)
    void*    _10;
    void*    ctrl;                  // 0x18
    uint8_t  _20[0x18];
    float    max_load;              // 0x38 0.8
    uint8_t  _3c[2];
    uint8_t  shift;                 // 0x3E
    uint8_t  _3f;
} DatIdIndex;
typedef struct DatTable {
    uint8_t* rows_begin;            // 0x00 packed rows, row size per table (Stats 106, Mods 693, ...)
    uint8_t* rows_end;              // 0x08
    uint8_t* rows_cap;              // 0x10
    uint8_t* var_data;              // 0x18 variable section (strings, lists)
    DatIdIndex id_index;            // 0x20
    // table-specific members follow
} DatTable;

// Stats.dat row (106 bytes); stat id = row index + 1
// +0x00 wchar_t* Id

// Main stat container (maybe Stats::StatContainer), 0x288. confirmed: stats_container_get, ctors
typedef struct StatSource { uint64_t key; int32_t value; } StatSource;   // 12 bytes, packed
typedef struct StatEntry {          // 40 bytes, sorted by id
    int32_t  id;                    // 0x00
    int32_t  _04;
    int32_t  value;                 // 0x08 final value (what get returns)
    int32_t  _0c;                   // 0x0C count?
    StatSource* sources_begin;      // 0x10
    StatSource* sources_end;        // 0x18
    StatSource* sources_cap;        // 0x20
} StatEntry;
typedef struct StatContainer {
    void*    vtable;                // 0x000 0x3b48af8: [0] get(id), [1] for_each, [2] dtor
    void*    vtable2;               // 0x008 0x3b48af0
    uint8_t  _010[0xE0];            // 0x010 TrackedStatContainerBase: CRITICAL_SECTION +0x10, listeners +0x38..
    Resource* stats_dat;            // 0x0F0
    struct StatContainer* parent;   // 0x0F8 shared_ptr<StatContainer> (ptr)
    void*    parent_ctrl;           // 0x100 shared_ptr control block
    uint8_t  _108[0xE8];
    StatEntry* entries_begin;       // 0x1F0
    StatEntry* entries_end;         // 0x1F8
    StatEntry* entries_cap;         // 0x200
    uint8_t  _208[0x18];
    void*    children_begin;        // 0x220 child containers
    void*    children_end;          // 0x228
    uint8_t  _230[0x38];
    uint32_t* present_bits;         // 0x268 bit per stat id: may be held locally
    uint8_t  _270[0x18];
} StatContainer;                    // 0x288
// The player's Stats container (confirmed live [0x6b1c55aa]: ClientInternalStats+0x160,
// and its parent): own stats, else the parent's. confirmed: maybe_stats_overlay_get
typedef struct StatOverlay {
    void*    vtable;                // 0x000
    uint8_t  _008[0xE0];
    struct StatOverlay* parent;     // 0x0E8 a StatOverlay or a StatContainer (shared_ptr)
    void*    parent_ctrl;           // 0x0F0
    StatPair* pairs_begin;          // 0x0F8 sorted by id
    StatPair* pairs_end;            // 0x100
} StatOverlay;

// Plain sorted stat list. confirmed: stats_vector_get
typedef struct StatPair { int32_t id; int32_t value; } StatPair;
typedef struct StatVector {
    void*     vtable;               // 0x00 0x3442108
    StatPair* begin;                // 0x08
    StatPair* end;                  // 0x10
    StatPair* cap;                  // 0x18
} StatVector;

// Game::Components::Stats (0x1B8). confirmed: Game::Components::Stats::Stats
typedef struct StatsComponent {
    void*    vtable;                // 0x000 0x3a76fd0
    void*    owner;                 // 0x008 entity
    uint8_t  _010[0x148];
    void*    context;               // 0x158
    void*    container;             // 0x160 StatContainerBase*: vtable[0] = int get(stat id)
    int32_t  _168;                  // 0x168
    uint8_t  _16c[0x4C];
} StatsComponent;

// ---- docs/game/entities.md ----------------------------------------------------
// Game::GameObject — build 6b1badc3, size 0x280
struct GameObjectType;
struct Component {
    void *vtable;                 // +0x00, GetName at +0x70, on-remove +0x78
    struct GameObject *owner;     // +0x08
    uint8_t flag10;               // +0x10
};
struct PtrHashMapEntry { const char *key; int32_t index; int32_t _pad; };
struct PtrHashMap {               // flat hash map keyed by pointer value
    PtrHashMapEntry *begin;       // +0x00
    PtrHashMapEntry *end;         // +0x08
    void *_10;
    uint32_t *ctrl;               // +0x18 {tag|0x100, entry index} pairs
    uint8_t _20[0x1E];
    uint8_t shift;                // +0x3E
};
struct GameObjectType {
    void *vtable;
    void *_08;
    void **descriptors_begin;     // +0x10 component descriptors (vfunc +0x08 = create component)
    void **descriptors_end;       // +0x18
    void *_20;
    PtrHashMap component_index;   // +0x28 name literal -> index
};
struct StdMapNode {               // std::map<uint32_t, GameObject*> node
    struct StdMapNode *left, *parent, *right; // +0x00 +0x08 +0x10
    uint8_t color, is_nil;        // +0x18 +0x19
    uint32_t key;                 // +0x20 id
    struct GameObject *value;     // +0x28
};
struct StdMap { StdMapNode *head; uint64_t size; };
struct EntityManager {            // embedded at ClientGameWorld+0x740
    void *vtable;                 // +0x00, +0x18 allocates ids
    uint32_t _08;
    StdMap map_a;                 // +0x10 (checked first by find_by_id)
    StdMap map_b;                 // +0x20 (new objects inserted here)
    struct GameObject **pending_begin, **pending_end; // +0x30 +0x38
};
struct GameObject {
    void *vtable;                 // +0x00 = 0x3a7f338 (RVA)
    Resource *type_res;           // +0x08
    Component **components_begin; // +0x10
    Component **components_end;   // +0x18
    uint8_t _20[0x08];
    void *vtable2;                // +0x28 = 0x3a7f350
    uint8_t _30[0x48];
    void *world;                  // +0x78 owner ClientGameWorld
    uint8_t _80[0x08];
    uint32_t id;                  // +0x88 (>= 0x40000000: client-local)
    uint8_t flags;                // +0x8C bit0 deleted, bit1 destroying, bit2 pending, bit4 cannot-be-deleted
    uint8_t flags2;               // +0x8D
    uint8_t flags3;               // +0x8E
    uint8_t _8f[0x09];
    Component *positioned;        // +0x98
    void *_a0;                    // +0xA0
    uint8_t _a8[0x20];
    struct GameObject *source;    // +0xC8
    struct GameObject **sub_begin, **sub_end, **sub_cap; // +0xD0
    uint32_t *ids_begin, *ids_end, *ids_cap;             // +0xE8
    uint8_t _100[0x180];
};                                // sizeof == 0x280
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
    void *_48;                    // +0x48  set: opening waits on the StateMachine "started" (guess: strongboxes)
    uint8_t _50[0x08];
    float long_opening_time;      // +0x58
    float item_drop_delay;        // +0x5C
    uint8_t _60[0x04];
    int32_t drop_slots;           // +0x64
};
// Component "Chest" (Game::Components::Chest::Chest 0x20c61a0; ClientChest
// 0x1E0 bytes). confirmed: the ctor.
struct Chest {
    void *vtable;                 // +0x00  Component's header, spelled out: an
    struct GameObject *owner;     // +0x08  embedded Component pads to 0x18
    uint8_t flag10;               // +0x10
    uint8_t _11[0x14F];
    ChestDescriptor *descriptor;  // +0x160
    uint8_t opened;               // +0x168  (confirmed: ctor 0; read as opened by 62 callers; Chest::read_state bit 0)
    uint8_t locked;               // +0x169  descriptor->locked at construction, then Chest::read_state bit 1 (live: a strongbox's while its encounter runs)
    uint8_t _16a[0x0A];
    float item_drop_delay;        // +0x174
};
// Component "MinimapIcon" (MinimapIcon::create 0x21ea340, 0x58 bytes).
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

// ---- docs/game/world.md -------------------------------------------------------
// Offsets relative to each struct; build 0x6b1badc3.
struct TileMapTile {            // 0x38
    void*   data;               // 0x00  null = no tile
    char    _pad08[0x28];
    int16_t height;             // 0x30  * TileMap.height_mult
    char    _pad32[4];
    uint8_t orientation;        // 0x36  (guess)
    char    _pad37;
};
struct TileHeightOverlay {      // 0x30
    char     _pad00[4];
    uint16_t x0, y0, w, h;      // 0x04
    int32_t  base;              // 0x0C
    char     _pad10[8];
    int8_t*  heights;           // 0x18  w*h, -128 = none
    char     _pad20[0x10];
};
struct StdVectorU8 { uint8_t* begin; uint8_t* end; uint8_t* cap; };
// What the minimap has revealed, at InGameState+0x5A0 (build 0x6b1d2c23).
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
    void*   owner;              // 0x000  set by the ctor's second argument
    char    _pad008[0x58];
    uint8_t walkable_revealed;  // 0x060  towns: all walkable ground revealed (confirmed)
    uint8_t fully_revealed;     // 0x061  (confirmed)
    uint8_t reset;              // 0x062  clears the grid on the next flush (confirmed)
    char    _pad063[5];
    MinimapReveal* reveals_begin;  // 0x068  queued by InGameState::queue_minimap_reveal (confirmed)
    MinimapReveal* reveals_end;    // 0x070
    MinimapReveal* reveals_cap;    // 0x078
    char    _pad080[0x18];
    float   revealed_bound[4];  // 0x098  (confirmed)
    uint8_t has_revealed_bound; // 0x0A8  (confirmed)
    char    _pad0a9[0x1FF];
    VisibilityGrid* grid;       // 0x2A8  (confirmed)
};
struct TileMap {                // base of Terrain::ClientTileMap
    void*        vtable;        // 0x000
    void*        world;         // 0x008
    char         _pad010[8];
    int64_t      cols;          // 0x018  tiles in x (read as int32)
    int64_t      rows;          // 0x020  tiles in y
    TileMapTile* tiles;         // 0x028  cols*rows
    char         _pad030[0xA0];
    StdVectorU8  walk[4];       // 0x0D0  nibble grids: [0] walk, [1] projectile/LOS
    int32_t      bytes_per_row; // 0x130
    int16_t      height_mult;   // 0x134
    char         _pad136[0x32];
    TileHeightOverlay* overlays_begin; // 0x168
    TileHeightOverlay* overlays_end;   // 0x170
};
struct Camera {                 // embedded at CameraController+0xA0
    void*  vtable;              // 0x000
    char   _pad008[0xE8];
    float  world_to_clip[16];   // 0x0F0  view*proj*post, row vectors
    float  view_proj[16];       // 0x130
    float  proj[16];            // 0x170
    float  post[16];            // 0x1B0
    float  view[16];            // 0x1F0
    float  eye[3];              // 0x230
    char   _pad23c[0x24];
    int32_t width;              // 0x260
    int32_t height;             // 0x264
};
struct CameraController {
    char   _pad000[0x98];
    void*  world;               // 0x098  ClientGameWorld*
    Camera camera;              // 0x0A0
};
struct Positioned {
    void*    vtable;            // 0x000
    void*    owner;             // 0x008  GameObject*
    char     _pad010[0x148];
    void*    type;              // 0x158  PositionedType*
    char     _pad160[0x80];
    uint16_t team;              // 0x1E0  bit15 = minion
    char     _pad1e2[0x16];
    int8_t   object_size;       // 0x1F8  terrain size = +1
    int8_t   movement_size;     // 0x1F9
    int8_t   targetting_size;   // 0x1FA
    char     _pad1fb[0x24D];
    int32_t  terrain_height;    // 0x448  0x7FFFFFFF = unset
    int32_t  grid_x;            // 0x44C
    int32_t  grid_y;            // 0x450
    float    orientation;       // 0x454
    char     _pad458[0x5C];
    float    world_x;           // 0x4B4
    float    world_y;           // 0x4B8
};
struct ObjectMagicProperties {     // Game::Components::ObjectMagicProperties
    void *vtable;                     // 0x000
    void *owner;                      // 0x008  GameObject*
    uint8_t _010[0x144 - 0x10];
    uint32_t rarity;                  // 0x144  0 normal, 1 magic, 2 rare, 3 unique (bosses)
};
struct Pathfinding {
    char     _pad000[0x540];
    int32_t* target_grid;       // 0x540
    void*    type;              // 0x548
    float    base_speed;        // 0x550
    char     _pad554[0xC];
    uint8_t  flags;             // 0x560  bit0 moving, bit1 immobile
};

// ---- docs/game/character.md ---------------------------------------------------
/* Game types of the character subsystem, build 0x6b1badc3. */

struct VitalPool {            /* embedded in Life; base vtable 0x3a83af0 */
    void   *vtable;           /* +0x00 */
    int32_t stat_a, stat_b;   /* +0x08 */
    struct Life *owner;       /* +0x10 */
    int32_t reserved_flat;    /* +0x18 confirmed (get_reserved) */
    int32_t reserved_pct;     /* +0x1C 1/10000 of max, confirmed */
    int32_t max_stat_id;      /* +0x20 guess */
    int32_t regen_stat_id;    /* +0x24 guess */
    int32_t stat_c;           /* +0x28 */
    uint8_t no_raise;         /* +0x2C guess */
    uint8_t _pad2d[3];
    float   regen_remainder;  /* +0x30 guess */
    int32_t max;              /* +0x34 confirmed */
    int32_t current;          /* +0x38 confirmed */
};

struct LifeSpiritEntry {      /* 40 bytes, Life+0x3D0 vector */
    uint8_t  _00[0x18];
    uint32_t reserved;        /* +0x18 printed as "reserved" */
    uint8_t  _1c[4];
    uint32_t value;           /* +0x20 */
    uint8_t  index;           /* +0x24 */
    uint8_t  _25[3];
};

struct Life {                 /* component "Life", vtable 0x3a84478 */
    void   *vtable;           /* +0x000 */
    void   *owner;            /* +0x008 entity */
    uint8_t _010[0x198 - 0x10];
    void   *stats;            /* +0x198 Stats component */
    void   *_1a0;
    uint8_t life[0x58];       /* +0x1A8 VitalPool */
    uint8_t mana[0x40];       /* +0x200 VitalPool */
    uint8_t es[0x58];         /* +0x240 VitalPool (ES subclass) */
    uint8_t _298[0x330 - 0x298];
    uint8_t ward[0x50];       /* +0x330 VitalPool */
    uint8_t divinity[0x50];   /* +0x380 VitalPool */
    struct LifeSpiritEntry *spirit_begin;  /* +0x3D0 */
    struct LifeSpiritEntry *spirit_end;    /* +0x3D8 */
};

struct BuffInstance {
    void    *_00;
    void    *definition;      /* +0x08 BuffDefinitions row */
    uint8_t  _10[8];
    float    duration;        /* +0x18 guess */
    float    remaining;       /* +0x1C confirmed */
    float    rate;            /* +0x20 */
    uint8_t  _24[0x40 - 0x24];
    int16_t  charges;         /* +0x40 */
    uint8_t  _42[0xF0 - 0x42];
    uint16_t id;              /* +0xF0 */
    uint8_t  _f2;
    uint8_t  flags;           /* +0xF3 bit 0x10 hidden */
    uint8_t  _f4[0x138 - 0xF4];
    uint8_t  state;           /* +0x138 */
    uint8_t  _139[0x160 - 0x139];
    int32_t *values_begin;    /* +0x160 */
    int32_t *values_end;      /* +0x168 */
    uint8_t  _170[8];
    void    *listener;        /* +0x178 */
};

struct Buffs {                /* component "Buffs", 0x180 bytes */
    void   *vtable;
    void   *owner;
    uint8_t _10[0x160 - 0x10];
    struct BuffInstance **begin;  /* +0x160 */
    struct BuffInstance **end;    /* +0x168 */
    struct BuffInstance **cap;    /* +0x170 */
};

struct Player {               /* component "Player", vtable 0x3a77b68 */
    void    *vtable;
    void    *owner;
    uint8_t  _10[0x1B0 - 0x10];
    uint8_t  name[0x20];      /* +0x1B0 std::wstring (size +0x1C0, cap +0x1C8) */
    uint8_t  _1d0[0x1E0 - 0x1D0];
    uint32_t experience;      /* +0x1E0 */
    uint8_t  _1e4[0x20C - 0x1E4];
    uint8_t  level;           /* +0x20C */
};

struct InventoryEntry { uint32_t id; uint32_t _pad; struct Inventory *inv; void *ctrl; };

struct InventorySet {
    uint8_t  _00[0x150];
    uint32_t *slot_ids_begin, *slot_ids_end;   /* +0x150 */
    uint8_t  _160[8];
    struct InventoryEntry *begin, *end;        /* +0x168 sorted by id */
};

struct InventoryHolder { void *item; uint8_t _08[0x10]; uint32_t key; };

struct Inventory {            /* layout from use sites, guess */
    uint8_t  _00[0x140];
    int32_t  _140;
    int32_t  type;            /* +0x144 */
    uint8_t  _148, _149, _14a[6];
    uint32_t cols, rows;      /* +0x150 */
    uint8_t  _158[0x170 - 0x158];
    struct InventoryHolder **cells;  /* +0x170 [x + y*cols] */
    uint8_t  _178[0x188 - 0x178];
    void    *items_map_head;  /* +0x188 std::map<u32, Holder*> */
    uint64_t items_count;     /* +0x190 */
};

struct ActiveSkillManager {   /* ClientActor+0x9E0, vtable 0x3abcf80 */
    void   *vtable;
    uint8_t _08[0x140 - 0x08];
    void   *owner;            /* +0x140 entity */
    struct { void *skill; void *ctrl; } *skills_begin, *skills_end, *skills_cap;  /* +0x148 */
    uint8_t *cooldowns_begin, *cooldowns_end;  /* +0x160 0x50-byte entries */
};

// ---- docs/game/actions.md -----------------------------------------------------
// Network packet header (confirmed: Write methods and packet builders)
struct Packet {
    void   *vtable;          // 0x00: 0 dtor, 1 Write(Tcpstream&), 2 Read(Tcpstream&), 3 Clone
    uint16_t id;             // 0x08: sent big-endian
    uint8_t  _pad0a[6];
    uint8_t  player_index;   // 0x10: ClientInstanceSession+0x181
    uint8_t  _pad11[7];
    // payload from 0x18
};

// Packet 0x1B7 payload at Packet+0x18 (confirmed: Sessions::ClientInstanceSession::use_skill)
struct UseSkillPayload {
    uint32_t skill_key;      // 0x00: ActiveSkillInstance+0x40; Move = 0x20002909
    uint32_t target_id;      // 0x04: entity id, 0 = ground
    int32_t  x;              // 0x08: grid; relative to the player when target_id == 0
    int32_t  y;              // 0x0C
    uint16_t input_flags;    // 0x10
    uint8_t  flags;          // 0x12
    uint8_t  extra;          // 0x13
};

// HeldSkillData, 0x30 bytes (confirmed: built by press_skill; name from RTTI)
struct HeldSkillData {
    int32_t  input_action;   // 0x00
    uint32_t _pad04;
    void    *skill;          // 0x08: weak_ptr<ActiveSkillInstance> object
    void    *skill_ctrl;     // 0x10
    uint32_t skill_key;      // 0x18: ActiveSkillInstance+0x40
    uint32_t flags;          // 0x1C: 1 instant, 2, 0x10 ...
    uint64_t index;          // 0x20
    uint8_t  _28[2];
    uint8_t  can_start;      // 0x2A (guess)
    uint8_t  _2b[5];
};

struct InputActionQueueBase {         // KeyboardMouse is 0x220 bytes
    void *vtable;                     // 0x000
    uint8_t _008[0xA0 - 0x08];
    struct HeldSkillData *held_skills_begin, *held_skills_end, *held_skills_cap;       // 0x0A0
    uint8_t _0b8[0x118 - 0xB8];
    struct HeldSkillData *held_instants_begin, *held_instants_end, *held_instants_cap; // 0x118
    uint8_t _130[0x1D8 - 0x130];
    void *input_manager;              // 0x1D8: +0x388 session handle, +0x3E0 bindings, +0x3E8 this, +0x3F0 target selector
};

struct SessionHolder {                // 0x360 bytes
    uint8_t _000[0x348];
    struct ClientInstanceGameSession *new_game_session;  // 0x348 session_holder_create_game_session stores here; null in an area (confirmed live [0x6b1c55aa])
    struct ClientInstanceGameSession *game_session;      // 0x350 the game session in an area; session_from_handle looks players up in it (confirmed live [0x6b1c55aa])
};

struct ClientInstanceGameSession {    // 0x2B08 bytes
    void *vtable;                     // 0x000: 0x3ab8368, slot 0 ProcessPacket
    uint8_t _008[0x20 - 0x08];
    void **account_sessions_begin, **account_sessions_end, **account_sessions_cap; // 0x020
    uint8_t _038[0x48 - 0x38];
    struct ClientInstanceSession **instance_sessions_begin, **instance_sessions_end, **instance_sessions_cap; // 0x048
    uint8_t _060[0x2270 - 0x60];
    void *instance_connection;        // 0x2270 (guess)
    void *tcpstream;                  // 0x2278: Tcpstream*
    uint8_t _2280[0x2290 - 0x2280];
    void *packet_handler_vtable;      // 0x2290: 0x3ab8350
    void *packet_handler_target;      // 0x2298: this
    uint8_t packet_dispatcher[0x30];  // 0x22A0
    uint8_t _22d0[0x23F0 - 0x22D0];
    uint32_t connection_state;        // 0x23F0: > 1 = receiving
};

struct ClientInstanceSession {        // 0x8FA8 bytes
    uint8_t _000[0x181];
    uint8_t player_index;             // 0x181
    uint8_t _182[0x188 - 0x182];
    void *local_player_component;     // 0x188 (guess ClientPlayer; +8 entity)
    uint8_t _190[0x198 - 0x190];
    void *local_actor;                // 0x198: ClientActor*
    void *_1a0;                       // 0x1A0: +0x68C mode byte
    struct ClientInstanceGameSession *game_session;  // 0x1A8
    void *account_session;            // 0x1B0
};

struct Actor {                        // Game::Components::Actor
    void *vtable;                     // 0x000
    void *entity;                     // 0x008
    uint8_t _010[0x250 - 0x10];
    void *current_action;             // 0x250: Actions::Action*
    void *pathing_action;             // 0x258
    void *queued_action;              // 0x260
    uint8_t _268[0x2B0 - 0x268];
    uint8_t state_flags[4];           // 0x2B0: 25 bits, see g_actor_state_flag_names
    uint8_t _2b4[0x398 - 0x2B4];
    int32_t animation;                // 0x398: 1376 = none
    uint8_t _39c[0x3B0 - 0x39C];
    int32_t additive_animation;       // 0x3B0
};

struct Action {                       // Actions::Action
    void *vtable;                     // 0x000
    uint8_t _008[0xF8 - 0x08];
    void *skill;                      // 0x0F8: ActiveSkillInstance*
    uint8_t _100[0x120 - 0x100];
    uint16_t skill_id;                // 0x120: 0x2909 = Move
    uint8_t _122[0x158 - 0x122];
    uint16_t flags;                   // 0x158: 0x2000 = explicit location at 0x180
    uint8_t _15a[0x168 - 0x15A];
    struct Actor *performer;          // 0x168
    uint8_t _170[0x180 - 0x170];
    int32_t location[2];              // 0x180
};

struct ActiveSkillInstance {
    uint8_t _000[0x40];
    uint32_t skill_key;               // 0x40: sent by use_skill
    uint16_t skill_id;                // 0x44
    uint8_t _046[0x58 - 0x46];
    void *granted_effect;             // 0x58: {row*, ...}
};

// ---- docs/game/ui.md ----------------------------------------------------------
/* UI::Controls::Control, sizeof 0x228 (Clone allocates 0x228). [6b1badc3] */
struct UiControl {
    void **vtable;               /* 0x000 */
    struct UiControl *self;      /* 0x008 this+8 is the children holder */
    struct UiControl **children_begin; /* 0x010 small-vector, 4 inline slots at 0x028 */
    struct UiControl **children_end;   /* 0x018 */
    struct UiControl **children_cap;   /* 0x020 */
    uint8_t  _pad028[0x88 - 0x28];
    uint64_t alloc_size;         /* 0x088 sizeof the concrete class */
    void    *control_manager;    /* 0x090 UI::Controls::ControlManager* */
    uint8_t  name[0x20];         /* 0x098 std::wstring, .ui name */
    struct UiControl *parent;    /* 0x0B8 */
    uint8_t  _pad0c0[0x100 - 0xC0];
    float    pos_x, pos_y;       /* 0x100 relative to parent, UI units */
    float    child_off_x, child_off_y; /* 0x108 added for children with flag 0x400 */
    uint8_t  _pad110[0x118 - 0x110];
    float    scale;              /* 0x118 maybe */
    uint8_t  _pad11c[0x168 - 0x11C];
    uint32_t flags;              /* 0x168 0x800 visible, 0x40000 hit-test/panel (guess) */
    uint8_t  _pad16c[0x172 - 0x16C];
    uint8_t  scale_mode;         /* 0x172 1 (sx,sx) 2 (sy,sy) 3 (sx,sy) else 1 */
    uint8_t  _pad173[0x176 - 0x173];
    uint8_t  alpha;              /* 0x176 */
    uint8_t  _pad177[0x228 - 0x177];
};

/* Common widget base (ctor 0x2c1a820, vtable 0x3444450), sizeof 0x2c8. */
struct UiWidget {
    struct UiControl base;       /* 0x000 */
    void *vt228, *vt230, *vt238; /* 0x228 secondary vtables */
    uint8_t _pad240[0x270 - 0x240];
    float width, height;         /* 0x270 UI units (vslots 18/19/20) */
    uint8_t _pad278[0x280 - 0x278];
    float max_width, max_height; /* 0x280 init FLT_MAX */
    uint8_t _pad288[0x2C8 - 0x288];
};

struct UiViewportRect { int32_t left, top, right, bottom; }; /* g_ui_viewport_rect 0x4bbdfc0 */
