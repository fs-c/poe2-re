#pragma once

// Where the game keeps what we read, for build kBuild (docs/game/*.md say how
// each is known; re/types.h has the layouts). Sites in code are found by
// pattern; offsets into objects are of this build only: the capture refuses
// another (after a patch they are checked again, docs/reversing.md).

#include <cstdint>
#include <string_view>

namespace poe2::game::off {

// The PE TimeDateStamp of the build these are of.
inline constexpr std::uint32_t kBuild = 0x6b1e2cdf;

// ---- Globals (sites in .text; RIP-relative disp32 at +3, 7-byte insn) ------

// TheGame::get: `cmp [g_the_game], rbp; jnz; mov ecx, 0x148` (control-flow.md).
inline constexpr std::string_view kTheGameAob =
    "48 39 2D ?? ?? ?? ?? 0F 85 ?? ?? ?? ?? B9 48 01 00 00";
// session_holder_get: the same shape, the allocation 0x378 (actions.md).
inline constexpr std::string_view kSessionHolderAob =
    "48 39 2D ?? ?? ?? ?? 0F 85 ?? ?? ?? ?? 48 89 5C 24 30 B9 78 03 00 00";
inline constexpr std::uint32_t kGlobalDisp = 3;
inline constexpr std::uint32_t kGlobalInsnLen = 7;

// ---- TheGame (control-flow.md) ---------------------------------------------

inline constexpr std::uint32_t kTheGameStackBegin = 0x10;  // vector<shared_ptr<GameState>>
inline constexpr std::uint32_t kTheGameStackEnd = 0x18;
inline constexpr std::uint32_t kTheGameSlots = 0x50;  // [13] shared_ptr by state id
inline constexpr std::uint32_t kTheGameSlotCount = 13;
inline constexpr std::uint32_t kSharedPtrSize = 0x10;
inline constexpr std::uint32_t kTheGameInGameState = 0x90;  // slot 4
inline constexpr std::uint32_t kGameStateId = 0x209;        // u8, its slot
// The Esc menu: TheGame's slot 3 is the EscapeState; its builder
// (States::EscapeState::Activated) keeps PauseScreen+0x2C8 at +0xF40 (guess:
// that the PauseScreen's visible flag says the menu is open).
inline constexpr std::uint32_t kTheGameSlotEscape = 3;
inline constexpr std::uint32_t kEscapeStatePauseScreen = 0xF40;
inline constexpr std::uint32_t kPauseScreenFromStored = 0x2C8;

// ---- InGameState (world.md, ui.md) ------------------------------------------

inline constexpr std::uint32_t kInGameWorld = 0x290;         // ClientGameWorld*
inline constexpr std::uint32_t kInGameWorldLoading = 0x4F8;  // the next area's, while loading
inline constexpr std::uint32_t kInGameUiRoot = 0x308;  // valid while the byte at +0x318 is set
inline constexpr std::uint32_t kInGameUiRootValid = 0x318;
inline constexpr std::uint32_t kInGameCameraController = 0x328;
// maybe_InGameState::render_ui (InGameState vslot 4, the UIRender task):
// the state's UI (rendering.md "How a frame's UI gets drawn").
inline constexpr std::uint32_t kInGameRenderUiSlot = 4;
// What the minimap has revealed (world.md "Minimap"): a MinimapVisibility.
inline constexpr std::uint32_t kInGameMinimapVisibility = 0x5A0;

// ---- MinimapVisibility (world.md "Minimap")
// ---------------------------------------

// u8 flags: the whole walkable area is revealed (towns), everything is.
inline constexpr std::uint32_t kVisibilityWalkableRevealed = 0x60;
inline constexpr std::uint32_t kVisibilityFullyRevealed = 0x61;
inline constexpr std::uint32_t kVisibilityGrid = 0x2A8;  // VisibilityGrid*
// VisibilityGrid: i32 width, height (tiles), vector<float> of width * height
// at +0x10 (x + width * y), 0 unexplored to 1 explored.
inline constexpr std::uint32_t kVisibilityGridWidth = 0x00;
inline constexpr std::uint32_t kVisibilityGridHeight = 0x04;
inline constexpr std::uint32_t kVisibilityGridValues = 0x10;

// ---- Sessions (actions.md, character.md)
// -------------------------------------

// The game session in an area (confirmed live; session_from_handle reads it).
// session_holder_create_game_session stores a new one at +0x348, null live.
inline constexpr std::uint32_t kSessionHolderGameSession = 0x350;
inline constexpr std::uint32_t kGameSessionInstanceSessions =
    0x48;                                                       // vector<ClientInstanceSession*>
inline constexpr std::uint32_t kGameSessionWorld = 0x2270;      // the world OnFrame ticks
inline constexpr std::uint32_t kInstanceSessionPlayer = 0x188;  // Player component (guess)
inline constexpr std::uint32_t kInstanceSessionActor = 0x198;   // Actor component
inline constexpr std::uint32_t kInstanceSessionInventories = 0x1B8;  // InventorySet, embedded

// ---- ClientGameWorld (entities.md, world.md, control-flow.md)
// ----------------

inline constexpr std::uint32_t kWorldArea = 0xA8;  // WorldAreas row: Id +0, Name +8 (wchar_t*)
inline constexpr std::uint32_t kWorldLocalPlayers = 0x5D0;  // vector<GameObject*>
inline constexpr std::uint32_t kWorldLocalPlayer = 0x670;   // guess
inline constexpr std::uint32_t kWorldEntityManager = 0x740;
inline constexpr std::uint32_t kWorldPaused = 0x8C0;  // u8: the tick's dt is 0
inline constexpr std::uint32_t kWorldTileMap = 0x940;

// EntityManager: two std::map<u32 id, GameObject*>.
inline constexpr std::uint32_t kEntityMapA = 0x10;
inline constexpr std::uint32_t kEntityMapB = 0x20;
// MSVC std::map: {head, size}; a node {left, parent, right, color, is_nil, key,
// value}.
inline constexpr std::uint32_t kMapSize = 0x08;
inline constexpr std::uint32_t kNodeLeft = 0x00;
inline constexpr std::uint32_t kNodeParent = 0x08;
inline constexpr std::uint32_t kNodeRight = 0x10;
inline constexpr std::uint32_t kNodeIsNil = 0x19;
inline constexpr std::uint32_t kNodeKey = 0x20;
inline constexpr std::uint32_t kNodeValue = 0x28;

// ---- GameObject (entities.md) -----------------------------------------------

inline constexpr std::uint32_t kObjectType = 0x08;        // the .ot resource
inline constexpr std::uint32_t kObjectComponents = 0x10;  // Component*[] begin, end at +0x18
inline constexpr std::uint32_t kObjectWorld = 0x78;
inline constexpr std::uint32_t kObjectId = 0x88;
inline constexpr std::uint32_t kObjectFlags = 0x8C;
inline constexpr std::uint32_t kObjectPositioned = 0x98;
inline constexpr std::uint32_t kResourcePath = 0x08;  // std::wstring
inline constexpr std::uint32_t kResourceData = 0x28;  // GameObjectType* for a .ot
// GameObjectType: entries {const char* name literal, i32 index} of 16 bytes.
inline constexpr std::uint32_t kTypeComponentIndex = 0x28;
inline constexpr std::uint32_t kComponentIndexEntry = 0x10;
inline constexpr std::uint32_t kComponentOwner = 0x08;

// ---- Components
// ---------------------------------------------------------------

// Positioned (world.md)
inline constexpr std::uint32_t kPositionedTeam = 0x1E0;
inline constexpr std::uint32_t kPositionedTerrainHeight = 0x448;  // 0x7FFFFFFF unset
inline constexpr std::uint32_t kPositionedGrid = 0x44C;           // i32 x, y
inline constexpr std::uint32_t kPositionedWorld = 0x4B4;          // f32 x, y
// How the game places an offset from an object (maybe_Positioned::place_offset):
// mirrored when flipped, scaled, turned by its orientation.
inline constexpr std::uint32_t kPositionedType = 0x158;          // PositionedType*
inline constexpr std::uint32_t kPositionedTypeScale = 0x78;      // f32
inline constexpr std::uint32_t kPositionedFlags = 0x1E4;         // u32
inline constexpr std::uint32_t kPositionedFlipped = 0x20;
inline constexpr std::uint32_t kPositionedOrientation = 0x454;   // f32 radians
inline constexpr std::uint32_t kPositionedScale = 0x474;         // f32 x, y, z
inline constexpr float kWorldPerGrid = 250.0f / 23.0f;
inline constexpr float kWorldZPerHeight = -7.8125f;
// MinimapIcon (world.md "Minimap"): its MinimapIcons.dat row (Id at +0), and
// u8 hidden (confirmed: GEAL HideMinimapIcon sets it, ShowMinimapIcon clears it).
inline constexpr std::uint32_t kMinimapIconRow = 0x20;
inline constexpr std::uint32_t kMinimapIconHidden = 0x38;
// ObjectMagicProperties (entities.md): the rarity, 0 normal, 1 magic, 2 rare,
// 3 unique (its debug dump, vtable slot 13, prints "Rarity: " and the u32's
// name).
inline constexpr std::uint32_t kObjectMagicPropertiesRarity = 0x144;
// Its mods (monsters.md "Monster-wide numbers"): vectors of 0x40-byte
// entries, each a Mods row* at +0x28 (Id first). The explicit ones are built
// lazily: valid once the pending function at +0x1E8 is null.
inline constexpr std::uint32_t kOmpImplicitMods = 0x150;
inline constexpr std::uint32_t kOmpExplicitMods = 0x168;
inline constexpr std::uint32_t kOmpModsPending = 0x1E8;
inline constexpr std::uint32_t kOmpModSize = 0x40;
inline constexpr std::uint32_t kOmpModRow = 0x28;

// A monster (monsters.md "The monster itself"): Monster component +0x18 its
// type's MonsterDescriptor: +0x10 MonsterVarieties row, +0x20 u32 level,
// +0x27 u8 is_boss.
inline constexpr std::uint32_t kMonsterDescriptor = 0x18;
inline constexpr std::uint32_t kMonsterDescriptorVariety = 0x10;
inline constexpr std::uint32_t kMonsterDescriptorLevel = 0x20;
inline constexpr std::uint32_t kMonsterDescriptorIsBoss = 0x27;
// MonsterVarieties row (1046 bytes): numeric columns between loader-confirmed
// ones, names from the community schema.
inline constexpr std::uint32_t kVarietyMinAttackDistance = 0x20;  // i32
inline constexpr std::uint32_t kVarietyMaxAttackDistance = 0x24;  // i32 cells from the edge
inline constexpr std::uint32_t kVarietyBehaviour = 0x7C;          // i32, g_monster_behaviour_names
inline constexpr std::uint32_t kVarietyExperience = 0xA8;         // i32
inline constexpr std::uint32_t kVarietyTags = 0x98;               // {u64 n, ptr} of 16-byte handles
inline constexpr std::uint32_t kVarietyGrantedEffects = 0xD0;     // {u64 n, ptr} of 16-byte handles
inline constexpr std::uint32_t kVarietyName = 0x110;              // wchar*
inline constexpr std::uint32_t kVarietyDamageMultiplier = 0x118;  // i32
inline constexpr std::uint32_t kVarietyLifeMultiplier = 0x11C;    // i32
inline constexpr std::uint32_t kVarietyAttackSpeed = 0x120;       // i32
inline constexpr std::uint32_t kVarietyBossHealthBar = 0x303;     // u8
inline constexpr std::uint32_t kPositionedSize = 0x1F8;           // i8, cells
// Positioned's movement segment (maybe_movement_start_segment, from MoveTo):
// f32 speed, length (grid), length / speed (s), and +0x78 (guess: the time
// elapsed on it; set 0 at the start).
inline constexpr std::uint32_t kPositionedMover = 0x210;
inline constexpr std::uint32_t kMoverSpeed = 0x68;
inline constexpr std::uint32_t kMoverLength = 0x6C;
inline constexpr std::uint32_t kMoverTime = 0x70;
inline constexpr std::uint32_t kMoverElapsed = 0x78;
// Positioned.destination (grid, while moving; its axes to confirm live).
inline constexpr std::uint32_t kPositionedDestination = 0x248;
// The ClientActor's skills: +0x9E0 ActiveSkillManager, its +0x148/+0x150
// vector of 16-byte shared_ptr<ActiveSkillInstance>.
inline constexpr std::uint32_t kActorSkillManager = 0x9E0;
inline constexpr std::uint32_t kSkillManagerSkills = 0x148;

// A GroundEffect component (monsters.md "Ground effects"): +0x58 GroundEffects
// row (+0 its GroundEffectTypes row, Id first); the shape in grid cells.
// Two radius growths, {i32 rate, i32 percent, f32 duration, f32 elapsed}
// each (GroundEffect::growth_factor, scaled_size).
inline constexpr std::uint32_t kGroundEffectGrowth = 0x28;
inline constexpr std::uint32_t kGroundEffectGrowth2 = 0x38;
inline constexpr std::uint32_t kGroundEffectRow = 0x58;
inline constexpr std::uint32_t kGroundEffectRadius = 0x68;  // i32
inline constexpr std::uint32_t kGroundEffectInner = 0x6C;   // i32
inline constexpr std::uint32_t kGroundEffectLength = 0x70;  // i32
inline constexpr std::uint32_t kGroundEffectAngle = 0x74;   // u16 degrees
inline constexpr std::uint32_t kGroundEffectTimeLeft = 0x7C;  // f32 s, +inf none
inline constexpr std::uint32_t kGroundEffectEnded = 0x80;   // u8
// Chest (entities.md "Chest"): its type's ChestDescriptor (the .ot's Chest
// section), opened, locked (both as the server sends them; a strongbox is
// locked while its encounter runs).
inline constexpr std::uint32_t kChestDescriptor = 0x160;
inline constexpr std::uint32_t kChestOpened = 0x168;
inline constexpr std::uint32_t kChestLocked = 0x169;
// Targetable (entities.md "Targetable"): u8, the targeting check rejects the
// entity when 0 (confirmed: code; 1 live on what can be targeted).
inline constexpr std::uint32_t kTargetableTargetable = 0x69;
// Render (world.md): the entity's z (guess: read so, no writer found)
inline constexpr std::uint32_t kRenderZ = 0x1B0;

// Life (character.md): pools embedded; in each, max/current and reservation.
inline constexpr std::uint32_t kLifeLife = 0x1A8;
inline constexpr std::uint32_t kLifeMana = 0x200;
inline constexpr std::uint32_t kLifeEs = 0x240;
inline constexpr std::uint32_t kLifeUnknownA = 0x298;
inline constexpr std::uint32_t kLifeUnknownB = 0x2E0;
inline constexpr std::uint32_t kLifeWard = 0x330;
inline constexpr std::uint32_t kLifeDivinity = 0x380;
inline constexpr std::uint32_t kLifeSpirit = 0x3D0;  // vector of 40-byte entries
inline constexpr std::uint32_t kPoolReservedFlat = 0x18;
inline constexpr std::uint32_t kPoolReservedPct = 0x1C;  // 1/10000 of max
inline constexpr std::uint32_t kPoolMax = 0x34;
inline constexpr std::uint32_t kPoolCurrent = 0x38;

// Buffs (character.md)
inline constexpr std::uint32_t kBuffsList = 0x160;      // vector<BuffInstance*>
inline constexpr std::uint32_t kBuffDefinition = 0x08;  // BuffDefinitions row, Id at +0
inline constexpr std::uint32_t kBuffDuration = 0x18;    // guess
inline constexpr std::uint32_t kBuffRemaining = 0x1C;
inline constexpr std::uint32_t kBuffCharges = 0x40;  // i16

// Player (character.md)
inline constexpr std::uint32_t kPlayerName = 0x1B0;  // std::wstring
inline constexpr std::uint32_t kPlayerExperience = 0x1E0;
inline constexpr std::uint32_t kPlayerLevel = 0x20C;  // u8

// Actor (actions.md)
inline constexpr std::uint32_t kActorCurrentAction = 0x250;
inline constexpr std::uint32_t kActorPathingAction = 0x258;
inline constexpr std::uint32_t kActorQueuedAction = 0x260;
inline constexpr std::uint32_t kActorStateFlags = 0x2B0;
// Actions (monsters.md "Actions"): the action type key is a u16 hash of the
// action class's registered name ("Move" -> 0x2909).
inline constexpr std::uint32_t kActionTypeKey = 0x120;  // u16
inline constexpr std::uint16_t kActionTypeMove = 0x2909;
inline constexpr std::uint32_t kActorAnimationController = 0x240;
inline constexpr std::uint32_t kActorDetachedActions = 0x280;  // vector<Action*>
inline constexpr std::uint32_t kActionSkill = 0xF8;  // ActiveSkillInstance*
inline constexpr std::uint32_t kActionStatSet = 0x1CC;  // u8: which of the skill's stat sets
inline constexpr std::uint32_t kActionId = 0x124;    // u16, the server's
inline constexpr std::uint32_t kActionCompletionPoint = 0x150;  // i32
inline constexpr std::uint32_t kActionFlags = 0x158;            // u16
inline constexpr std::uint16_t kActionFlagEnded = 0x20;
inline constexpr std::uint16_t kActionFlagOrigin = 0x2000;  // kActionOrigin holds it
inline constexpr std::uint32_t kActionOwner = 0x160;      // Actor*
inline constexpr std::uint32_t kActionPerformer = 0x168;  // Actor*
inline constexpr std::uint32_t kActionTargetEntity = 0x170;  // GameObject*
inline constexpr std::uint32_t kActionTargetGrid = 0x178;    // i32 x, y
inline constexpr std::uint32_t kActionOrigin = 0x180;        // i32 x, y
inline constexpr std::uint32_t kActionActiveTime = 0x1D0;    // f32 s
inline constexpr std::uint32_t kActionLayer = 0x268;  // its byte +0x1A: plays on layer 10
// An animation event's scripted handlers (monsters.md "Scripted events"): an
// event handler set, its 88-byte entries sorted on a u32 hash of the
// handler's name ("on_event_<event>", maybe_type_id_hash), each with a
// vector of handlers; then its parent's. The action's set is embedded; its
// parent is the ActiveSkillInstance, itself a set.
inline constexpr std::uint32_t kActionEventHandlers = 0xA8;
inline constexpr std::uint32_t kHandlerSetEntries = 0x08;  // begin, end at +0x10
inline constexpr std::uint32_t kHandlerSetParent = 0x28;
inline constexpr std::uint32_t kHandlerEntrySize = 88;
inline constexpr std::uint32_t kHandlerEntryHandlers = 0x10;  // begin, end at +0x18
// An ActiveSkillInstance's skill: GrantedEffectsPerLevel row -> +0 its
// GrantedEffects row (Id first) -> +0x50 its ActiveSkills row (Id first) ->
// +0x18 its ActionTypes row (Id first, the u16 key at +8).
inline constexpr std::uint32_t kAsiGrantedEffectPerLevel = 0x58;
inline constexpr std::uint32_t kGrantedEffectSkillId = 0x9C;  // i32, the Geometry*/... rows' Id
inline constexpr std::uint32_t kGrantedEffectActiveSkill = 0x50;
inline constexpr std::uint32_t kActiveSkillActionType = 0x18;
// GeometryAttack/GeometrySpell (one class, two keys) keep their
// GeometryAttack.dat row; delayed hits are clones on the Actor's detached
// list.
inline constexpr std::uint16_t kActionTypeGeometryAttack = 0xD9BD;
inline constexpr std::uint16_t kActionTypeGeometrySpell = 0xCCF6;
inline constexpr std::uint32_t kGeometryAttackRow = 0x5B8;
inline constexpr std::uint32_t kGeometryRowDelayMs = 0x24;   // i32
inline constexpr std::uint32_t kGeometryRowShape = 0x28;     // i32: 1 circle, 2 cone, 3 rect, 4, 5
inline constexpr std::uint32_t kGeometryRowAngle = 0x71;     // i32 degrees
inline constexpr std::uint32_t kGeometryRowDurationMs = 0x152;  // i32
// Where its shape stands and points (maybe_Actions::GeometryAttackBase::GetTargetData):
// i32 kinds of point for the centre (CalculateCentrePosition), the direction's
// from (CalculateFromDirection) and to (CalculateToDirection); direction = to - from.
inline constexpr std::uint32_t kGeometryRowCentre = 0x2C;
inline constexpr std::uint32_t kGeometryRowTo = 0x39;
inline constexpr std::uint32_t kGeometryRowFrom = 0x3D;
// Not modelled (logged with the shape): a random offset of the centre and an
// extra rotation in degrees (i32 each, 0 when none).
inline constexpr std::uint32_t kGeometryRowRandomOffset = 0x6B;
inline constexpr std::uint32_t kGeometryRowRotation = 0xF4;
// What OnStartAction keeps (grid, i32 x, y): the origin (the location when
// kActionFlagOrigin, else the performer's cell) and the target cell.
inline constexpr std::uint32_t kGeometryStartOrigin = 0x54C;
inline constexpr std::uint32_t kGeometryStartTarget = 0x554;
inline constexpr std::uint32_t kGeometryCloneDelayed = 0x548;  // u8, 1
// A delayed clone's countdowns (Actions::GeometryAttackBase::channel_frame_move):
// the wait before its first hit (re/types.h `duration`), then the period it
// hits through (`delay`), f32 seconds each.
inline constexpr std::uint32_t kGeometryCloneWait = 0x574;
inline constexpr std::uint32_t kGeometryCloneHitting = 0x564;
// Where it hits: GeometryTargetData, origin i32 x, y (grid) at +0, the unit
// direction f32 x, y at +0x18.
inline constexpr std::uint32_t kGeometryCloneTarget = 0x57C;
inline constexpr std::uint32_t kTargetDataDirection = 0x18;
// Its sizes, as its hit takes them (Actions::GeometryAttackBase::GenerateCallback),
// each float (Action*): get_radius (grid; a second argument unused),
// get_length (grid; 0: the radius), get_width (grid), get_cone_angle (the
// whole cone, radians; a full turn when the stats say <= 0). Function entries.
inline constexpr std::string_view kGeometryGetRadiusAob =
    "48 83 EC 48 48 8B 81 B8 05 00 00 4C 8B C1 80 78 45 00 0F 85 ?? ?? ?? ??";
inline constexpr std::string_view kGeometryGetLengthAob =
    "40 53 48 83 EC 40 48 8B D9 48 8B 89 10 05 00 00 48 8B 83 B8 05 00 00 80";
inline constexpr std::string_view kGeometryGetWidthAob =
    "48 83 EC 48 48 8B 81 B8 05 00 00 4C 8B C1 80 B8 A3 00 00 00 00 0F 85 ??";
inline constexpr std::string_view kGeometryGetConeAngleAob =
    "40 53 48 83 EC 20 48 8B D9 48 8B 89 10 05 00 00 0F B6 91 CC 01 00 00 E8 ?? ?? ?? ?? 48 8B "
    "C8 48 8B 10 4C 8B 02 BA 14";

// Animation (monsters.md "Timing"): the Animated component's object holds
// the AnimationController; its main track is a CurrentAnimation.
inline constexpr std::uint32_t kAnimatedObject = 0x438;
inline constexpr std::uint32_t kAnimationControllerSpeed = 0x178;  // f32, global
// u8: when set and the global speed is not 0, the global speed counts as 1
// (maybe_Actions::GeometryAttackBase::get_animation_speed).
inline constexpr std::uint32_t kAnimationControllerGlobalAsOne = 0x1D4;
inline constexpr std::uint32_t kAnimationControllerTrack = 0x180;  // CurrentAnimation
inline constexpr std::uint32_t kAnimationControllerDescriptor = 0x160;
inline constexpr std::uint32_t kAnimationDescriptorScale = 0x218;  // f32
inline constexpr std::uint32_t kTrackMeta = 0x00;      // AnimationMetadata*
inline constexpr std::uint32_t kTrackIndex = 0x10;     // i32, -1 none
inline constexpr std::uint32_t kTrackPosition = 0x24;  // f32 s
inline constexpr std::uint32_t kTrackSpeed = 0x30;     // f32
inline constexpr std::uint32_t kTrackStart = 0x38;     // f32 s
inline constexpr std::uint32_t kTrackEnd = 0x3C;       // f32 s
inline constexpr std::uint32_t kTrackIgnoreGlobal = 0x54;  // u8
inline constexpr std::uint32_t kMetaEvents = 0x10;  // vector<vector<Event*>> by index
// Melee damage patterns (melee_data.damage_patterns of the animation
// controller file; parser maybe_Animation::AnimationMetadata::parse_animation;
// confirmed live): a vector sorted on the animation index of 32-byte
// {u32 index, pad, vector<DamagePattern>}.
inline constexpr std::uint32_t kMetaMelee = 0xC0;
inline constexpr std::uint32_t kMeleeEntrySize = 0x20;
inline constexpr std::uint32_t kMeleePatterns = 0x08;
inline constexpr std::uint32_t kDamagePatternSize = 0xD0;
inline constexpr std::uint32_t kPatternShape = 0x00;  // 0 cone 1 rectangle 2 circle 3 hourglass 4 crescent
inline constexpr std::uint32_t kPatternKeyFrames = 0x08;  // vector<{f32, f32}>
inline constexpr std::uint32_t kPatternWidth = 0x20;
inline constexpr std::uint32_t kPatternLength = 0x24;
inline constexpr std::uint32_t kPatternAngle = 0x28;
inline constexpr std::uint32_t kPatternDetached = 0xA9;  // u8 is_detached
inline constexpr std::uint32_t kEventTime = 0x0C;   // f32 s, the track's position
inline constexpr std::uint32_t kEventName = 0x18;   // std::string
inline constexpr std::uint32_t kEventHash = 0x38;   // u16: name hash | 0x8000
inline constexpr std::uint16_t kEventContact = 0x9B8D;     // "contact"
inline constexpr std::uint16_t kEventContactAlt = 0xFBBD;  // preferred when present
inline constexpr std::uint32_t kEventType = 0x08;  // i32
// "contact" events: offsets from the owner (f32 x, y, z), a geometry row's
// points of kind 3 and 10 (maybe_Actions::place_event_offset,
// maybe_Actions::event_second_offset); the second unset when all zero.
inline constexpr std::uint32_t kEventOffset = 0x48;
inline constexpr std::uint32_t kEventSecondOffset = 0x54;

// Stats (data.md)
inline constexpr std::uint32_t kStatsContainer = 0x160;
inline constexpr std::uint32_t kStatEntries = 0x1F0;  // begin, end at +0x1F8
inline constexpr std::uint32_t kStatEntrySize = 40;   // i32 id +0, i32 value +8
inline constexpr std::uint32_t kStatEntryValue = 0x08;
inline constexpr std::uint32_t kStatParent = 0xF8;  // shared_ptr<StatContainer>
// A StatContainer's Stats.dat resource (Resource.data a DatTable): a stat's
// name is the Id (+0) of row id - 1 (data.md "Stat ids").
inline constexpr std::uint32_t kStatStatsDat = 0xF0;
inline constexpr std::uint32_t kStatsRowSize = 106;  // Loaders::Stats::Stats
// An ActiveSkillInstance's stats: set 0, and the additional sets 1.. (a
// vector of 16-byte shared_ptr<StatContainer>; Skills::ActiveSkillInstance::get_stat_container).
inline constexpr std::uint32_t kAsiStats = 0x170;
inline constexpr std::uint32_t kAsiStatSets = 0x128;
// Its data rows, as the server named them when it created the skill
// (Skills::ActiveSkillInstance::ActiveSkillInstance copies them; monsters.md
// "Damage"): set 0's GrantedEffectStatSetsPerLevel row (a handle, row first),
// and the additional sets' (a vector of 40-byte entries, the row first).
inline constexpr std::uint32_t kAsiStatSetLevel = 0x70;
inline constexpr std::uint32_t kAsiAdditionalStatSetLevels = 0x98;  // begin, end at +0xA0
inline constexpr std::uint32_t kAsiStatSetLevelEntrySize = 40;
// GrantedEffectStatSetsPerLevel rows (Loaders::GrantedEffectStatSetsPerLevel):
// lists are {u64 count, T* items}; a Stats list's items are 16-byte handles,
// the Stats row first.
inline constexpr std::uint32_t kStatSetLevelRowSize = 180;
inline constexpr std::uint32_t kStatSetLevelLevel = 0x10;           // i32
inline constexpr std::uint32_t kStatSetLevelSpellCrit = 0x14;       // i32, 1/100 %
inline constexpr std::uint32_t kStatSetLevelResolved = 0x1C;        // i32 list, per float stat
inline constexpr std::uint32_t kStatSetLevelAdditionalValues = 0x2C;  // i32 list
inline constexpr std::uint32_t kStatSetLevelFloatStats = 0x5C;      // Stats list
inline constexpr std::uint32_t kStatSetLevelAdditionalStats = 0x7C;  // Stats list
inline constexpr std::uint32_t kStatSetLevelInterpolations = 0x8C;  // i32 list
inline constexpr std::uint32_t kStatSetLevelFloatValues = 0x9C;     // f32 list
inline constexpr std::uint32_t kStatSetLevelActorLevel = 0xAC;      // f32
inline constexpr std::uint32_t kStatSetLevelBaseMultiplier = 0xB0;  // i32
// The player's container (confirmed live): its own sorted {i32 id, i32 value}
// pairs, else its parent's (maybe_stats_overlay_get).
inline constexpr std::uint32_t kStatOverlayPairs = 0xF8;  // begin, end at +0x100
inline constexpr std::uint32_t kStatOverlayParent = 0xE8;

// ---- Camera (world.md)
// ------------------------------------------------------------

inline constexpr std::uint32_t kControllerCamera = 0xA0;  // embedded
inline constexpr std::uint32_t kControllerWorld = 0x98;
inline constexpr std::uint32_t kCameraWorldToClip = 0xF0;  // float[16], row vectors
inline constexpr std::uint32_t kCameraWidth = 0x260;
inline constexpr std::uint32_t kCameraHeight = 0x264;

// ---- Tile map (world.md)
// ----------------------------------------------------------

inline constexpr std::uint32_t kTileMapCols = 0x18;  // tiles; read as i32
inline constexpr std::uint32_t kTileMapRows = 0x20;
inline constexpr std::uint32_t kTileMapLayers = 0xD0;  // 4 x vector<u8>, 0x18 apart
inline constexpr std::uint32_t kTileMapLayerStride = 0x18;
inline constexpr std::uint32_t kTileMapLayerCount = 4;
inline constexpr std::uint32_t kTileMapBytesPerRow = 0x130;
inline constexpr int kCellsPerTile = 23;

// ---- UI (ui.md)
// -------------------------------------------------------------------

inline constexpr std::uint32_t kUiChildren = 0x10;  // begin, end at +0x18
inline constexpr std::uint32_t kUiName = 0x98;      // std::wstring
inline constexpr std::uint32_t kUiParent = 0xB8;
inline constexpr std::uint32_t kUiPosition = 0x100;  // float x, y: from the parent, UI units
inline constexpr std::uint32_t kUiScale = 0x118;     // float
inline constexpr std::uint32_t kUiSize = 0x270;      // float w, h: UI units (Control vslots 18/19)
inline constexpr std::uint32_t kUiScaleMode = 0x172; // u8: 1 xx, 2 yy, 3 xy, else 1
inline constexpr std::uint32_t kUiFlags = 0x168;
inline constexpr std::uint32_t kUiFlagVisible = 0x800;
// UserInterface_MouseAndKeyboard (the in-game UI root): the two open side
// panels (left/right, guess), and the panels it holds (ui.md).
inline constexpr std::uint32_t kUiRootOpenPanels = 0x710;  // left, right (the inventory's)
inline constexpr std::uint32_t kUiRootInventory = 0x748;  // the inventory panel (confirmed live)
inline constexpr std::uint32_t kUiRootStash = 0x750;      // the stash panel (confirmed live)
inline constexpr std::uint32_t kUiRootPassiveTree = 0x770;  // the passive tree (confirmed live)
inline constexpr std::uint32_t kUiRootCharacter = 0x780;    // the character panel (confirmed live)
inline constexpr std::uint32_t kUiRootWorldMap = 0x7C8;     // WorldScreen, the map menu (confirmed live)
inline constexpr std::uint32_t kUiRootPanelsBegin = 0x748;
inline constexpr std::uint32_t kUiRootPanelsEnd = 0xB18;  // inclusive

// ---- Rendering (rendering.md) ----------------------------------------------

// Function entries: the pattern is the function's first bytes.
// maybe_UI::Draw2D::get: the UI 2D renderer, {vtable, impl*}.
inline constexpr std::string_view kDraw2DGetAob =
    "48 89 5C 24 10 57 48 83 EC 30 33 DB 65 48 8B 04 25 ?? ?? ?? ?? B9 14 00 00 00 48 8B 00 "
    "8B 0C 01 39 0D ?? ?? ?? ?? 0F 8E ?? ?? ?? ?? 48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 83 3D "
    "?? ?? ?? ?? FF 0F 85 ?? ?? ?? ?? 48 8D 05 ?? ?? ?? ?? 48 89 05 ?? ?? ?? ?? 48 C7 44 24 "
    "20 C8 0E 00 00";
// maybe_UI::Draw2D::alloc_vertices(Draw2D*, n): n 40-byte vertices in the
// vertex stream (null on failure); the caller records command 3 with n.
inline constexpr std::string_view kDraw2DAllocVerticesAob =
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 57 48 83 EC 30 48 8B 79 08";
// command_arena_alloc(list, bytes): a command appended to a list.
inline constexpr std::string_view kCommandArenaAllocAob =
    "48 89 5C 24 08 48 89 74 24 10 57 48 83 EC 20 48 8B 59 08 48 8D 7A 08";
// The brush's vertex colour (+0x14) from its colours +0 and +0xC
// (maybe_UI::Brush::update_colour_b).
inline constexpr std::string_view kBrushUpdateAob =
    "48 83 EC 28 4C 8B D9 8B 09 83 F9 FF 75 ?? 41 39 4B 0C";
// g_ui_brush, the brush most UI code draws with: `lea rcx, [g_ui_brush]; call`
// (disp at kGlobalDisp, kGlobalInsnLen long, as the globals above).
inline constexpr std::string_view kUiBrushAob = "48 8D 0D ?? ?? ?? ?? E8 ?? ?? ?? ?? 48 83 C7 08";

// The Draw2D singleton: its impl at +8 (0xEC8 bytes).
inline constexpr std::uint32_t kDraw2DImpl = 0x08;
inline constexpr std::uint32_t kDraw2DLists = 0xEB0;      // Draw2DCommandList*[2]
inline constexpr std::uint32_t kDraw2DListIndex = 0xEC0;  // i32, -1 outside the UIRender task
inline constexpr std::uint32_t kUiVertexSize = 40;
inline constexpr std::uint32_t kCommandDraw = 3;  // +4 u32 vertex count
// The scope every UI drawing is in (maybe_UI::Controls::ControlManager::render, the
// UIRender task's list 0): command 10, the draw context's begin(&g_ui_brush,
// float2 scale), command 7 (the target rect), ..., its end(), command 11.
inline constexpr std::uint32_t kCommandScopeBegin = 10;
inline constexpr std::uint32_t kCommandScopeEnd = 11;
inline constexpr std::uint32_t kCommandTarget = 7;  // i32 rect at +4, u8 at +0x14: 0 the default
inline constexpr std::uint32_t kCommandTargetSize = 24;

// The brush: colours at +0 and +0xC (ARGB), what goes into a vertex: the
// colour at +0x14, a float at +0x18.
inline constexpr std::uint32_t kBrushColour = 0x0C;
inline constexpr std::uint32_t kBrushVertexColour = 0x14;
inline constexpr std::uint32_t kBrushVertexParam = 0x18;
// The draw context, in the same draw state as the brush (g_ui_brush +0xF0):
// vslot 1 begin(draw state*, float2 scale packed in a u64), vslot 2 end().
inline constexpr std::uint32_t kBrushDrawContext = 0xF0;
inline constexpr std::uint32_t kDrawContextBegin = 1;
inline constexpr std::uint32_t kDrawContextEnd = 2;
// What begin keeps and end clears (draw state*, scale): a scope opened inside
// the game's (a control's draw) restores them after its end.
inline constexpr std::uint32_t kDrawContextKept = 0xF8;  // 2 u64

// The maps: UI root vslot 159 returns +0x808; on it the large map and the
// corner minimap, each a MapView. MapView+0x308: vector of 28-byte icons
// {u32 MinimapIcons row, float3 world (z the height, positive up), float
// pixels, u8 clipped to the map, u8 ignores visibility (+0x15), i32 1 always
// drawn / 2 hidden (+0x18)}.
inline constexpr std::uint32_t kUiRootMaps = 0x808;
inline constexpr std::uint32_t kMapsLarge = 0x368;
inline constexpr std::uint32_t kMapsCorner = 0x370;
inline constexpr std::uint32_t kMapViewIcons = 0x308;  // begin, end +8, capacity +0x10
inline constexpr std::uint32_t kMapIconSize = 28;
inline constexpr std::uint32_t kMapIconSeeAll = 0x15;
// MapView::draw (MapView vslot 47) and what it leaves for the projection of
// its labels (from the middle of MapView::draw): the centre it used
// (float3), the pixel origin (+0x350 plus +0x358, float2 each), the zoom
// and the 4x4 row-major matrix: rel = world - (cx, cy, -cz), world z negative
// up as Positioned::get_world_z (cz the height there, positive up); p = rel * M
// (row vector, w 0) * zoom * viewport_h * kMapScale; pixel = origin +
// (p.x * viewport_w, p.y * viewport_h).
// The label offsets are the control's own pixels: on screen they are at
// Control::get_absolute_position (UI units) through ui_rect_to_screen.
inline constexpr std::string_view kControlAbsolutePositionAob =
    "48 89 5C 24 10 57 48 83 EC 20 48 8B D9 48 8B FA 48 8B 89 B8 00 00 00";
inline constexpr std::string_view kControlUiRectToScreenAob =
    "40 53 48 83 EC 20 48 8B 81 90 00 00 00 49 8B D8 4C 8B DA 48 85 C0 74 ?? F3 0F 10 91 18 01 00 00";
inline constexpr std::uint32_t kMapViewDrawSlot = 47;
inline constexpr std::uint32_t kMapViewCentre = 0x328;
inline constexpr std::uint32_t kMapViewOrigin = 0x350;
inline constexpr std::uint32_t kMapViewOriginOffset = 0x358;
inline constexpr std::uint32_t kMapViewIconSizes = 0x362;  // u8: row +8 sizes, else +0xC
inline constexpr std::uint32_t kMapViewZoom = 0x394;
inline constexpr std::uint32_t kMapViewMatrix = 0x3C8;
inline constexpr float kMapScale = 0.0003f * 0.25f;
// dat_get_MinimapIcons_loaded(resource** out): the table's resource (a
// reference kept: +0x3C count), loaded. Its call in MapView::draw (E8 rel32).
inline constexpr std::string_view kMinimapIconsGetSiteAob =
    "E8 ?? ?? ?? ?? 90 49 8B 8C 24 08 03 00 00 49 3B 8C 24 10 03 00 00";
inline constexpr std::uint32_t kCallDisp = 1;
inline constexpr std::uint32_t kCallLen = 5;
// A .dat row reference's resource: +0x28 the table, whose rows begin at +0
// and end at +8 (add_icon: row index = (row - begin) / 42); MinimapIcons rows
// are 42 bytes, the Id (wchar_t*) first, the icon's pixels on the maps as
// i32 at +8 (MapView+0x362 set) or +0xC.
inline constexpr std::uint32_t kDatResourceTable = 0x28;
inline constexpr std::uint32_t kMinimapIconsRowSize = 42;
inline constexpr std::uint32_t kMinimapIconsLargePixels = 0x08;  // i32
inline constexpr std::uint32_t kMinimapIconsCornerPixels = 0x0C;
// The icon vector's grow (std::vector<28-byte>::_Emplace_reallocate(vector*,
// where, const entry*)), by its call in add_icon (lea r8, [rsp+20h]; lea rcx,
// [rbx+308h]; call: disp at 13, 17 long).
inline constexpr std::string_view kMapIconsGrowSiteAob =
    "4C 8D 44 24 20 48 8D 8B 08 03 00 00 E8 ?? ?? ?? ??";
inline constexpr std::uint32_t kMapIconsGrowSiteDisp = 13;
inline constexpr std::uint32_t kMapIconsGrowSiteLen = 17;
// Terrain::TileMap::get_height_at_world(TileMap*, float world[2]) -> float
// (the height, positive up: Positioned::get_world_z is minus it), by its call
// in get_world_z (E8 rel32). The TileMap is the world's (+0x940).
inline constexpr std::string_view kHeightAtWorldSiteAob =
    "E8 ?? ?? ?? ?? 0F 57 05 ?? ?? ?? ?? 48 8B 5C 24 30 48 83 C4 20 5F C3 0F 28";
// g_ui_viewport_rect: i32 {left, top, right, bottom} px. The site reads its
// bottom (mov eax, [rip+d]: disp at 2, 6 long).
inline constexpr std::string_view kViewportRectAob =
    "8B 05 ?? ?? ?? ?? 2B 05 ?? ?? ?? ?? 0F 57 E4 F3 48 0F 2A E0 F3 0F 59 25";
inline constexpr std::uint32_t kViewportRectSiteDisp = 2;
inline constexpr std::uint32_t kViewportRectSiteLen = 6;
inline constexpr std::uint32_t kViewportRectSiteField = 0x0C;
// The Minimap object (InGameState+0x5A0, world.md's MinimapVisibility) and
// its reveals: minimap_visibility_flush_reveals(minimap, render context)
// and minimap_visibility_render_reveal(minimap, context, float4*
// {x, y, radius, 0} tiles, radius): one reveal into the GPU texture only.
// The flush by its call in maybe_InGameState::render_minimap (E8 rel32): its
// own first bytes are a hook's while an overlay is switched to another.
inline constexpr std::string_view kFlushRevealsSiteAob =
    "E8 ?? ?? ?? ?? 80 BB 18 03 00 00 00 0F 84 ?? ?? ?? ?? 48 8B 9B 08 03 00 00";
inline constexpr std::string_view kRenderRevealAob =
    "48 8B C4 4C 89 40 18 48 89 50 10 55 53 56 57 41 54 41 55 41 56 41 57 48 8D A8 68 F4 FF FF";
inline constexpr std::uint32_t kMinimapReady = 0x40;   // flush does nothing while 0
inline constexpr std::uint32_t kMinimapTiles = 0x08;   // i32 cols, rows
inline constexpr std::uint32_t kMinimapFlags = 0x60;   // u8 x3: walkable revealed, all, reset
inline constexpr std::uint32_t kMinimapBounded = 0xA8; // u8: a revealed bound is pending

// ---- Inventories (character.md)
// ---------------------------------------------------

inline constexpr std::uint32_t kInventorySetEntries = 0x168;  // {u32 id; Inventory*; ctrl}
inline constexpr std::uint32_t kInventorySetEntrySize = 0x18;
inline constexpr std::uint32_t kInventoryType = 0x144;
inline constexpr std::uint32_t kInventoryCols = 0x150;
inline constexpr std::uint32_t kInventoryRows = 0x154;
inline constexpr std::uint32_t kInventoryItemCount = 0x190;

// ---- What the docs expect objects' vtables to be (RVAs)
// ----------------------------
// Each line names its vtable in the database: tools/ida/offsets.py sets the
// RVA from that name on a new build.

// clang-format off
inline constexpr std::uint32_t kVtTheGame = 0x3435968;  // TheGame::vftable
inline constexpr std::uint32_t kVtInGameState = 0x3663a90;  // States::InGameState::vftable
inline constexpr std::uint32_t kVtClientGameWorld = 0x39218f8;  // Game::ClientGameWorld::vftable
inline constexpr std::uint32_t kVtGameSession = 0x3ab96d0;  // Sessions::ClientInstanceGameSession::vftable
inline constexpr std::uint32_t kVtGameObject = 0x3a805e8;  // Game::GameObject::vftable
inline constexpr std::uint32_t kVtLife = 0x3a85268;  // Game::Components::Life::vftable
// The player's components are client subclasses (confirmed live).
inline constexpr std::uint32_t kVtPlayer = 0x3933cd0;  // Game::Components::ClientPlayer::vftable
inline constexpr std::uint32_t kVtStatsComponent = 0x3abd9a8;  // Game::Components::ClientInternalStats::vftable
inline constexpr std::uint32_t kVtStatContainer = 0x3b49e48;  // maybe_StatContainer::vftable
inline constexpr std::uint32_t kVtStatOverlay = 0x3b49620;  // maybe_StatOverlay::vftable
inline constexpr std::uint32_t kVtMapView = 0x393c4c0;  // UI::Controls::InGame::MapView::vftable
// clang-format on

}  // namespace poe2::game::off
