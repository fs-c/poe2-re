# Monsters: what they do, how dangerous they are, what is on the ground

Build `0x6b1d2c23`. All addresses are RVAs (image base `0x140000000`).
"confirmed" = unambiguous from the code (decompiled, a string, a dump, a
loader fixup); "guess" = inferred. **confirmed live** says so. Most of this
was established from code, then checked live with a temporary probe
(`src/game/action_probe.cpp`, in commit 3f1f074; "Checked live").

What the auto-player (and the map) needs from here is what a player knows
by instinct:

- that a monster is starting an attack, which one, where it will land and
  **when** (the telegraph);
- how dangerous a monster is and how far it reaches (static knowledge);
- which ground is dangerous right now (ground effects, projectiles, delayed
  hits).

All of it is in the client: monsters' actions are simulated client-side as
the same C++ action classes the player's skills use, with their geometry and
their animations' event times.

## Summary

### Actions: one class per kind of skill, named by a hash

- Every skill behaviour is a class derived from `Actions::Action` (base
  vtable `Actions::Action::vftable` 0x3977570, 245 slots), registered at
  static init by name with `Actions::register_action_type(name, variant,
  factory)` (0x1c20ac0; it throws "Attempt to register unrecognised
  ActionType: "). About 1120 registrations: player skills, monster skills
  and generic, data-driven classes monsters share (`Melee`,
  `GeometryAttack`, `GeometrySpell`, `GeometryTrigger`,
  `GeometryProjectiles`, `EffectDrivenAttack/Spell`, `MonsterMortar`,
  `MonsterProjectileSpell`, `GroundSlam`, `LeapSlam`, `TableCharge`,
  `DonutCircle`, `SingleGroundLaser`, `TriggerBeam`, ...).
- The factory is `{?, +0x08 on_skill_added, +0x10 clone, +0x18 create, +0x20 int}`.
  `create(ActionContext*, shared_ptr<ActiveSkillInstance>*, u8)` allocates
  the class and runs its base constructors down to `Actions::Action::Action`
  (0x1c0a460). `Actions::create_action` (0x1c20dc0) looks the factory up in
  `Actions::action_type_registry` by `{type key, variant}`; the variant byte
  is 1 when the performer's kind (sub_141C207B0) is 14 or 81 (guess: a
  ranged weapon, so `Melee` has two classes).
- **The action type key** (`Action+0x120`, u16; also `ActiveSkillInstance+0x44`
  and `ActionTypes.dat` row `+0x08`) is a hash of the registered name:
  `h = 0; for c in name: h = (c ^ (h * 16777619)) mod 2^32; key = (h ^ (h >> 16)) & 0xFFFF`.
  `"Move"` gives 0x2909, the "Move skill id" of actions.md. **confirmed
  live [0x6b1d2c23]**: the player's dodge logged key 0xED4C, vtable
  0x376BA80 = `Actions::DodgeRoll::vftable` (`"DodgeRoll"` hashes to 0xED4C).
- `tools/ida/mechanical.py action_types` names, per registration,
  `Actions::<Name>::create`, `::clone`, `::on_skill_added` and
  `::vftable` where no other registration shares them (`_variant1/2` for a
  variant-only registration). GeometryAttack and GeometrySpell are one class
  (one factory; key 0xD9BD or 0xCCF6 by a flag of the skill), so their
  vtable (0x38382d0) is left unnamed; likewise GeometryProjectiles /
  GeometryProjectilesAttack (0x378faa8).
- Names for keys, from the game's data: `ActionTypes.dat` rows are 14 bytes,
  `+0x00` Id (the registered name), `+0x08` u16 key; the loaded table keeps a
  key index at `+0x60`. A skill reaches its row: ActiveSkills row `+0x18`.

### A monster's action, start to hit

```
server: world packet 0x1DA (Actor component; maybe_StartActionPacket::Read 0x2462360)
   skill key, target entity id, target grid, performer grid, action id, flags; no timing
 -> Game::Components::Actor::handle_packet (0x2529810)
 -> Skills::ActiveSkillManager::CreateAction (0x2297940) -> Actions::create_action
 -> Actor+0x260 (queued) -> update_actions -> Actor+0x250 (current)
 -> the action plays its animation on the performer's AnimationController;
    the animation's "contact" event is the hit (OnContact, base slot 73)
 -> delayed hits (GeometryAttack with a delay, Volcano, Firewall, ...) are
    clones on the Actor's detached list, Actor+0x280/+0x288
```

| Action + | What |
|---|---|
| 0x0F8 | `ActiveSkillInstance*` (shared_ptr) |
| 0x120 | u16 action type key |
| 0x124 | u16 action id (the server's) |
| 0x150 | i32 completion point (4 = at contact, 11 = done; GrantedEffects row +0x152 gives the default) |
| 0x158 | u16 flags: 0x20 ended, 0x2000 the origin at +0x180 is set |
| 0x160 / 0x168 | owner Actor / performing Actor |
| 0x170 | `GameObject*` target entity (null: a ground target) |
| 0x178 | IVec2 target grid |
| 0x180 | IVec2 origin (cast-from) grid when flags & 0x2000, else the performer's position |
| 0x1D0 | f32 active time, s |
| 0x268 | when set and its byte +0x1A: the action plays on animation layer 10 |

The skill: `ASI = *(Action+0xF8)`; `*(ASI+0x58)` is a **GrantedEffectsPerLevel**
row, whose `+0x00` is the GrantedEffects row (Id at `+0x00`, SkillID `+0x9C`,
ActiveSkills row `+0x50`: Id, DisplayedName `+0x08`, ActionType `+0x18`,
ActiveSkillTypes list `+0x40`). The skill's resolved stats: `*(ASI+0x170)`, a
stat container (data.md).

### When: time until contact

The game computes it itself: `Actions::Action::get_time_until_contact` (slot
203, 0x1c1a3f0, confirmed from code):

```
track = AnimationController+0x180 (the main CurrentAnimation)
        AnimationController = the Animated component's object (+0x438)'s
        "AnimationController" component (= Actor+0x240, guess)
events = (*(track+0x00))+0x10 [vector<vector<Event*>>] [*(i32*)(track+0x10)]
ev     = the event with hash 0xFBBD, else the one with 0x9B8D ("contact")
t      = ev->time (+0x0C) > track pos (+0x24) ? (ev->time - pos) / track speed (+0x30) : 0
```

The event times are parsed in memory (no file reads); attack and cast speed
show only as the track's speed (`+0x30`; the server sends no timing). An
event's name hash is the action-type hash of its name with 0x8000 set.

### Where and what shape

- **GeometryAttack / GeometrySpell** (keys 0xD9BD / 0xCCF6): the
  GeometryAttack.dat row (Id = the skill's SkillID, `GrantedEffects+0x9C`;
  kept at `Action+0x5B8`): `+0x28` shape (1 circle, 2 cone, 3 rectangle,
  4 cone with length, 5 triangle), `+0x24` delay ms, `+0x152` duration ms,
  `+0x71` cone degrees. Sizes from the skill's stats (17077 radius, 17080
  length, 6420 extra angle), grid units. A delayed hit: a clone on
  `Actor+0x280` with time left `+0x564 - +0x568` (guess).
- **Melee**: the swing's DamagePattern (Cone, Rectangle, Circle, Hourglass,
  Crescent; widths, lengths, angles, key frames) comes from the animation
  controller files (`melee_data.damage_patterns`), parsed in memory; where
  the running melee action keeps its pattern is not found yet.
- Other classes look up their own tables by the same SkillID (GeometryTrigger,
  MonsterMortar, GeometryProjectiles, MonsterProjectile*, SingleGroundLaser,
  TriggerBeam, ExpandingPulse, EffectDrivenSkill, TableCharge).

### How dangerous, how far

`Monster` component `+0x18` -> MonsterDescriptor: `+0x10` the
**MonsterVarieties** row, `+0x20` level, `+0x27` is_boss. The row: reach
(`+0x20/+0x24` Min/MaximumAttackDistance, grid cells from the monster's edge),
default behaviour (`+0x7C`: 1 Melee, 2 KeepAtRangeProjectile, 4 RangedAndMelee,
...), Tags `+0x98`, its skills `+0xD0` (GrantedEffects), Name `+0x110`,
Damage/Life multipliers and attack speed `+0x118/+0x11C/+0x120`.
ObjectMagicProperties: rarity `+0x144`, mods `+0x150` (implicit) and
`+0x168` (explicit). The runtime skills: ClientActor `+0x9E0`
(ActiveSkillManager) `+0x148/+0x150`.

### What is on the ground

- **Ground effects** are entities (in the entity maps) with a `GroundEffect`
  component: radius `+0x68`, inner radius `+0x6C` (a ring), length `+0x70`
  (a rectangle), sector degrees `+0x74`, time left `+0x7C` (s, +inf =
  permanent), ended `+0x80`; kind = GroundEffects row (`+0x58`) -> `+0x00`
  GroundEffectTypes row -> Id. Centre and orientation are the entity's
  Positioned; friend or foe its team.
- **Projectiles** are client-made entities (ids `>= 0x40000000`) of type
  `Metadata/Projectiles/<Name>`; motion is in their Positioned and the firing
  action. Mortar shells are projectiles.
- **Detached actions** (Volcano, StormCloud, Firewall, delayed geometry hits)
  live on the caster's `Actor+0x280/+0x288`. Hazards are entities with a
  `ProximityTrigger`.

### Hostile

The game's own test (`IsEnemyChecker`, 0x1c43a00) looks the two teams
(`Positioned+0x1E0 & 0x7FFF`, through source objects) up in a 256x256
friendliness matrix in `.rdata` (`g_team_friendly_matrix` 0x33c2170), after
a few stats and `go+0x8C` bit 3. The overlay's `team != player_team` is right
for monsters (0) against players (1), not in general (teams 2..119 are
hostile to 1, 128..255 allied with it).

### Checked live

The probe (`src/game/action_probe.cpp`, removed after commit 3f1f074;
restore it from there to check again) logged, for hostile monsters within
80 cells: `monster_action` (type, skill, target, animation, its events and
melee patterns, the game's time until contact), `monster_contact` (the
animation reached contact), `monster_action_end`, `monster_detached` /
`_end` (delayed hits), `monster_seen` (what the monster is),
`ground_effect` / `_end`, and `player_damaged`.

**confirmed live [0x6b1d2c23]** (Trial of the Sekhemas, monsters level 22):

- The skill path (`ASI+0x58` GEPL row -> `+0` GE row -> Id, `+0x50` ActiveSkills
  -> Id and ActionType): e.g. the Salt Golem boss's `GARattleCageSlam` /
  `geometry_attack` / `GeometryAttack`, `MeleeAtAnimationSpeed2` / `melee` / `Melee`.
- Type keys seen on monsters: DoNothing (0x039E, idle between attacks),
  Melee (0xB188), GeometryProjectiles (0x9503), GeometrySpell (0xCCF6),
  GeometryTrigger (0x27ED), DeceleratingProjectile (0x0427), TetheringArrow
  (0xC83E), MonsterProjectileWeapon (0xD441), TableCharge (0x2DF9),
  SummonSpecificMonsters (0xC539), EmptyActionAttack (0x222E), Emerge (0x4101),
  ChangeToStance1/3 (0x16C7/0x16C5).
- `target_id` is the player's and `target_grid` is the player's cell (±1) when
  a monster attacks the player; `ac_is_actor_240` always true (Actor+0x240 is
  the AnimationController).
- **Time until contact is exact**: for every skill whose animation has a
  `contact` event (projectiles, geometry, TetheringArrow, summons), the
  observed contact came 0..35 ms (one frame) after the predicted
  `(event time - position) / speed`, at the start of the action. Outliers
  (+0.25..0.45 s) are actions held back (stun, a stance change).
- **Melee animations have no `contact` event**: their hit comes from the
  melee damage patterns of the animation controller file ("Attack shapes",
  Melee). **confirmed live**: the controller (`track+0x00`, the events'
  object) keeps them at `+0xC0`, a vector sorted on the animation index of
  32-byte `{u32 index, pad, vector<DamagePattern> (0xD0 each)}` (parser
  sub_14206F2D0, lookup sub_1420931A0). Only Melee actions' animations have an
  entry. Seen: a spider's strike, a rectangle 55 x 150 (world units) at
  0.48..0.52; a serpent's tail whip, two circle sectors (radius 239 at
  angle 3.14, then 307 at 1.97; the angle is the sector in radians) at
  0.64..0.69 and 0.69..0.76. The key frames' x is the window's position as a
  **fraction of the animation** (confirmed from code:
  `maybe_Animation::AnimationMetadata::subdivide_animation` 0x2074d80 keeps a
  parent's pattern for a sub-animation when its keys lie in
  `[start/length, end/length]` and remaps them by
  `(x - start/length) * length/sublength`, length = the animation's `+0x20`
  ms; live, the swing sound / trail effects fall just before the window read
  so). Melee contact = `track start + from * (end - start)`, as the probe
  predicts it (`contact_from: melee`). **confirmed live**: in a fight with
  spiders, cobras and cultists the player's discrete hits came in the same
  frame as a predicted melee contact (0.000 s after it, four times), and an
  isolated hit 31 ms after the only (melee) contact near it. Most events on monster animations have no name
  hash: they are sound / effect / attached-object events
  (`maybe_Animation::SoundEvent::vftable` etc.); named gameplay events
  (`contact`, `footstep`, `start_target_update`, `start_collidable`) are
  `maybe_Animation::NamedEvent::vftable` (0x37825F8).
- GeometrySpell row read: a serpent caster's cone (`geo_shape` 2, 50°).
- Delayed hits: GeometryProjectiles put two clones on the detached list at
  contact, which end about 1.05 s later.
- A Sanctum flamethrower turret (`GSSanctumFlamethrowerTurret`, GeometrySpell)
  keeps dozens of clones on its detached list while it burns; the player's
  discrete hits came from it, not from a current action. Its clones read as
  "Attack shapes" says: `+0x548` = 1, delay `+0x564` 0.004 s, elapsed `+0x568`
  0.4 s, TargetData `+0x57C` origin at the turret and `+0x584` a vector of
  constant length 2173.9 (= 200 cells x 250/23, so world units) turning from
  clone to clone: the flame's direction at its maximum range.
- Melee prediction ran (`contact_from: melee`, e.g. MeleeSpiderViperStrike
  0.957 s after its start, = 0.481 x 2.0 s) but no melee hit landed on the
  player in the window, so the unit stays a guess.

The track speed is what the game itself scales delays by
(`maybe_Actions::GeometryAttackBase::get_animation_speed` 0x1c2af60:
`AC+0x178 * AC+0x1B0`, i.e. the track's `+0x30` times the global speed), so
reading it is enough whatever sets it; where the action computes it from
stats is not traced (the action start, sub_141C293A0, passes no duration).

- **What a monster is** (`monster_seen`, Act 2-like area, level 24), read as
  "The monster itself" says, every field plausible:

| Monster | reach min/max | size | attack time | damage / life / xp | tags (some) |
|---|---|---|---|---|---|
| Cinder Spider | 3 / 8 | 2 | 1065 | 90 / 90 / 90 | beast, melee, spider |
| Gilded Cobra | 6 / 9 | 2 | 1320 | 100 / 100 / 100 | beast, melee |
| Spinesnatcher | 3 / 11 | 2 | 1590 | 92 / 80 / 80 | melee, undead |
| Skullslinger | 3 / 11 | 2 | 1500 | 80 / 80 / 80 | ranged, undead |
| Lost Men Zealot | 6 / 10 | 2 | 1500 | 135 / 135 / 135 | caster, fire_affinity |
| Lost Men Brute | 7 / 17 | 4 | 1500 | 180 / 180 / 180 | melee, monster_blocks_damage |
| Og, The Mangler (rare) | 6 / 14 | 4 | 1500 | 200 / 200 / 200 | humanoid |

  - Behaviour (`+0x7C`) was 6 (AIScript) on all of them; is_boss and the
    boss bar were false, also on the rare landmark Og.
  - The runtime skill list (ClientActor `+0x9E0`, `+0x148`) is in the client:
    11..15 entries without a GrantedEffectsPerLevel row (built-ins), then the
    variety's GrantedEffects in order, plus extras (Og: `CTS1BossFightStart`).
  - Mods: the Brute's implicit `MonsterBlock100`; Og's implicit `MonsterRare`,
    `MonsterRare1..16` and explicit `MonsterArmourPenetration1`,
    `MonsterHinderAura1` (`OMP+0x1E8` was null).
  - Teams: monsters 0, the player 1; `go+0x8C` bit 3 set on every monster.

- **Ground effects** (`ground_effect` / `_end`): a monster's trail of
  `ChilledGround` (entities `Metadata/Effects/Spells/ground_effects/VisibleServerGroundEffect`
  in entity map A), read as "Ground effects" says: type Id through
  `+0x58 -> +0 -> Id`, radius 13 cells, no ring / length / sector, team 0
  (hostile). Time left (`+0x7C`) is in seconds and counts down in real time
  (3.835 -> 2.548 over 1.265 s); the entity stays about 0.5 s after it reaches
  0 (the fade-out, `+0x81/+0x84`).

Still open live: a hasted / slowed monster (`speed` was 1 on every monster
seen).

## Detail

The sections below are each subsystem's reference, as established.


## Timing and target (the Action base, packet 0x1DA, animations)

### 1. Action base (`Actions::Action`, vtable 0x3977570, 245 slots)

#### Fields

| Off | Type | Meaning | How known |
|---|---|---|---|
| +0xF0 | ActionContext* | `ctx[0]` = performer GameObject* (= Actor+0x268) | confirmed (ctor; CreateAction arg) |
| +0xF8/+0x100 | shared_ptr<ActiveSkillInstance> | skill | confirmed |
| +0x120 | u16 | action type key | confirmed |
| +0x124 | u16 | **action id** (server-assigned; bit 15 set = client-side/predicted, tested `< 0`) | confirmed: packet 0x1DA +0x38; log "destroy queued action with id {}, but our queued action has id {}" (0x1DB) |
| +0x126 | u8 | id qualifier, matched together with +0x124 by packet 0x334 | confirmed |
| +0x150 | i32 | **completion point**: 2 = pick one from the animation; 3 = wait for event 0xF41F, 4 = contact, 5 = 0x8A9B, 6 = 0xF1D5, 7 = melee damage pattern, 8 = vfunc; 11 = completed/none (ctor default, or GrantedEffect row +0x152) | confirmed (code of `pick_completion_point`, `OnStandardEvent`, `OnContact`, `complete`); value meanings are guesses |
| +0x158 | u16 | flags: 0x20 **ended** (`finish`), 0x40 cloned/duplicant, 0x2000 origin at +0x180 valid, 0x1/0x80/0x800/0x8000 others. From packet 0x1DA +0x3A | confirmed for 0x20, 0x2000 |
| +0x15A | u8 | flags: 0x10 "may end now" (slot 53 sets it; FrameMove ends on it), 0x20 | confirmed |
| +0x160 / +0x168 | Actor* | owner actor / performing actor (differ for totems/minions) | confirmed |
| **+0x170** | GameObject* | **target entity** (null = ground target) | confirmed (`set_target_entity` 0x1c1a8d0; FrameMove uses `target+0x98 -> Positioned +0x44C` before +0x178) |
| **+0x178** | IVec2 | **target grid location** | confirmed (`set_target_location` 0x1c1a850, packet +0x24) |
| +0x180 | IVec2 | origin (cast-from) grid, valid when +0x158 & 0x2000, else the performer's position | confirmed (`ValidateTargetLocation`, 0x1c1c7b0, `apply_parameters`) |
| +0x1B0 | IVec2 | performer grid when the action started (packet +0x2C) | confirmed write; use is a guess |
| +0x1CC | u8 | stat-container selector for `sub_141C12290(action, +0x1CC)` (action stats) | confirmed |
| **+0x1D0** | float | **active time** (s), += dt while running and not ended | confirmed (FrameMove) |
| +0x1D4 | float | time since created (s), += dt always | confirmed |
| +0x24C | u8 | set while `trigger_contact` runs | confirmed |
| +0x268 | ptr | if non-null and byte +0x1A: the action plays on animation layer 10 | confirmed (`get_current_animation`) |
| +0x2C0 | float | actor vfunc +0x510(skill): **0.0 on the client** | confirmed |
| +0x338/+0x340 | vector<{?, listener*}> | action listeners (16-byte entries; vfunc +0xB0 gets (location, target)) | confirmed |

`+0x2B0` (actions.md) is the Actor's flag bitset, not the action's.

#### Base vtable slots (named)

| Slot | Off | RVA | Name | How |
|---|---|---|---|---|
| 34 | +0x110 | 0x1c1ca60 | `maybe_Actions::Action::apply_parameters` | guess |
| 52 | +0x1A0 | 0x1c0f730 | `maybe_Actions::Action::get_max_duration` (stat 17602 / 1000) | guess |
| 55 | +0x1B8 | 0x1c194a0 | `Actions::Action::OnStartAction` | confirmed: derived OnStartAction lambdas sit at slot 55 |
| 64 | +0x200 | 0x1c10df0 | `Actions::Action::FrameMove(dt)` | confirmed (derived lambdas) |
| 65 | +0x208 | 0x1c11bb0 | `Actions::Action::RenderFrameMove` | confirmed |
| 72 | +0x240 | 0x1c16cd0 | `Actions::Action::OnStandardEvent` | confirmed (ShadowThiefSlash lambda) |
| 73 | +0x248 | 0x15deaf0 | `Actions::Action::OnContact` | confirmed (5 classes' lambdas) |
| 99 | +0x318 | 0x1c18b70 | `Actions::Action::get_time_until_cancellable` | confirmed code; name ours |
| 137 | +0x448 | 0x1c12e50 | `maybe_Actions::Action::trigger_contact` (synthesises a "contact" event) | guess |
| 147 | +0x498 | (nullsub) | DeserialiseFromCloning | confirmed (slot only) |
| 150 | +0x4B0 | (nullsub) | DeserialiseForClientResume | confirmed (slot only) |
| 160 | +0x500 | (nullsub) | DeserialiseActionUpdate (called by packet 0x334) | confirmed (slot + call) |
| 203 | +0x658 | 0x1c1a3f0 | `Actions::Action::get_time_until_contact` | confirmed code; name ours |

Non-virtual: `Actions::Action::SendActionUpdate` 0x1c0ca30 (RTTI lambda), `LimitAction` 0x1c0fb40 and
`ValidateTargetLocation` 0x1c0cec0 (both were already named), `get_current_animation` 0x1c17d70,
`set_target_entity` 0x1c1a8d0, `set_target_location` 0x1c1a850, `maybe_..::finish` 0x1c1ae60,
`maybe_..::complete` 0x1c204c0, `maybe_..::pick_completion_point` 0x1c20560.

Method:
1. Take each lambda's typeinfo (string `.?AV<lambda..>@..@<Class>@Actions@@` minus 0x10).
2. Find its `target_type` function, then the `_Func_impl` vtable, then the function that stores that vtable: that function is the method.
3. Look up the method's slot in the derived class's vtable. The same slot in the base vtable is the base method.

### 2. How a monster's action starts on the client

```
world packet 0x1DA (474), queued instance packet
 -> Game::ClientGameWorld::on_world_packet (0x2514ad0)   entity id at packet+0x10 -> entity_manager_find_by_id
    (Actor opcodes: 111,112,0x1DA-0x1E1,0x1EB-0x1F1,0x20E-0x214,0x23D,0x23E,0x2B5,0x308,0x334,0x335,0x33D-0x346,0x351)
 -> Game::Components::Actor::handle_packet (0x2529810), case 0x1DA:
      ASI = binary search Actor vfunc+0x178 (ActiveSkillManager) +0x148 by ASI+0x40 == packet+0x34
      Skills::ActiveSkillManager::CreateAction (0x2297940)(.., &action, &ASI, Actor+0x268, packet+0x3C)
      action+0x124 = packet+0x38 (action id)
      Actions::Action::set_target_location(action, packet+0x24)
      action+0x158 = packet+0x3A (flags), action+0x1B0 = packet+0x2C
      target id packet+0x20 (0 = none; == performer = self) -> Actions::Action::set_target_entity
      maybe_Game::Components::Actor::queue_action (0x2206580): stores into Actor+0x260 and runs update_actions -> current Actor+0x250
```

Packet 0x1DA object (0x40 bytes, vtable `maybe_StartActionPacket::vftable` 0x3ab4090, Read
`maybe_StartActionPacket::Read` 0x2462360). Wire format is big-endian, in this order:

| Wire | Field | Meaning |
|---|---|---|
| u32 | +0x10 | performer entity id |
| u32 | +0x14 | ? (common entity-packet header) |
| u8 | +0x18 | ? (header) |
| u16 | +0x1A | ? (header) |
| u16 | +0x3A | action flags; bit 0x80 on the wire = a target id follows (the bit is stripped) |
| [u32] | +0x20 | target entity id |
| varint ×2 | +0x2C/+0x30 | performer grid |
| varint ×2 | +0x24/+0x28 | target grid |
| u32 | +0x34 | skill key (ASI+0x40) |
| u16 | +0x38 | action id |
| u8 | +0x3C | passed to CreateAction |

If `+0x38` is ≥ 0 and the actor's byte +0x278 is set, the packet only re-syncs the position (teleport when ≥ 0x2110 = 92² cells away).

Other action packets in the same handler (confirmed by code or log strings):

- 0x1DB: destroy the queued action with id `+0x20`.
- 0x1DD: release / end.
- 0x1DE: retarget the current action with id `+0x20` to the grid at `+0x24`. Actor vfunc +0x138 clears the target entity and calls action vfunc +0x128.
- 0x1DF: "InstanceClientFinishChannellingAction".
- 0x334: action update. Matched by (+0x124 id, +0x126, +0x120 type key, ASI key), then action slot 160 `DeserialiseActionUpdate(stream)`.
- 0x335: action update to the listeners.

**No duration or attack speed travels in 0x1DA.** The speed is applied when the client plays
the animation (`maybe_Game::Components::Actor::play_animation` 0x2220ce0). It is passed in as
a requested duration (`req+0x4C`), turned into `speed = anim_length / duration`
(`sub_14221F690`), and ends up in `CurrentAnimation+0x30`. Not traced: where the action computes
that duration from (presumably the attack/cast time stats).

### 3. Animation timing

#### Reaching the controller

```
Actor (+0x240) -> AnimationController*            (maybe_..::Actor::link_animation_controller 0x2206520, Actor vtable slot 2)
Actor (+0x238) -> AnimatedObject (= Animated component +0x438; same layout as a GameObject: +0x08 type res, +0x10 components)
```

Or `get_component_Animated(entity)+0x438`, then `get_component_AnimationController` on that object.

#### AnimationController

`Animation::Components::AnimationController::vftable` 0x3a664f0, 0x228 bytes, pool
`g_pool_AnimationController` 0x4bfae30, allocated by
`maybe_Animation::Components::AnimationController::create` 0x207ff10. Fields confirmed by
`dump_info` (0x2084550, strings) and the GEAL getters:

| Off | Type | Meaning |
|---|---|---|
| +0x160 | ptr | descriptor (`+0xE8` = the default animation metadata) |
| +0x170 | ptr | listener (the ClientAnimationController's sub-object) |
| +0x178 | float | **global animation speed multiplier** (1.0) |
| +0x17C | u32 | play serial counter |
| **+0x180** | CurrentAnimation (0x68) | **main track** (below) |
| +0x1E8 | std::map<u32 layer, CurrentAnimation> | extra layers (node +0x20 key, +0x28 value) |

#### CurrentAnimation (at AC+0x180; offsets relative)

Built by `maybe_Animation::CurrentAnimation::from_request` 0x20807f0. Advanced by
`maybe_Animation::CurrentAnimation::advance` 0x2081700.

| Off | AC+ | Type | Meaning | How |
|---|---|---|---|---|
| +0x00 | 0x180 | AnimationMetadata* (+0x08 refcounted handle) | animation set | confirmed |
| +0x10 | 0x190 | i32 | **animation index** (-1 = none) | confirmed (dump, GEAL CurrentAnimationIndex) |
| +0x20 | 0x1A0 | i32 | requested index (random set) | confirmed |
| **+0x24** | **0x1A4** | float | **position, s, 0..(end-start)** | confirmed (dump "Current Animation Position") |
| +0x28 | 0x1A8 | u32 | index of the next event | confirmed |
| +0x2C | 0x1AC | float | time of the next event (or the length) | confirmed |
| **+0x30** | **0x1B0** | float | **speed** (includes attack speed) | confirmed (dump "Current Animation Speed") |
| +0x38 / +0x3C | 0x1B8 / 0x1BC | float | start / end, s; **length = end - start** | confirmed (GEAL GetCurrentAnimationLength) |
| +0x40 | 0x1C0 | float | real time since started (+= dt) | confirmed |
| +0x48 | 0x1C8 | u32 | serial | confirmed |
| +0x54 | 0x1D4 | u8 | ignore the global multiplier | confirmed |

Per frame: `pos = min(pos + dt * speed * G, end - start)`, where `G = (AC+0x1D4 && AC+0x178 != 0) ? 1 : AC+0x178`.
Every event whose `time <= pos` fires in order (confirmed, `advance`).

#### Events (parsed in memory, no file reading needed)

`AnimationMetadata` (class name a guess):

- `+0x00`: Resource* whose data (`+0x28`) holds a vector of 312-byte animations (`+0x40/+0x48`).
- `+0x78/+0x80`: its own 352-byte animations. `+0x20` is the length in ms, `+0x13C` the start in ms.
- `+0x90`: 64-byte random sets.
- **`+0x10`: `vector<vector<Event*>>` indexed by animation index**, 24 bytes per inner vector, events sorted by time.

Event (as `Animation::StandardEvent`):

| Off | Meaning |
|---|---|
| +0x08 | i32 type (standard types: 0, 18..31, 33..46) |
| **+0x0C** | **float time, s, in animation time** (same scale as the position) |
| +0x18 | std::string name |
| +0x38 | u16 hash |
| +0x40 | next named standard event (chain) |
| +0x48..+0x50 | for "contact" events: a 3-float offset, read by slot 183 (guess: the contact point relative to the performer) |

**Name hash = `h16(name) | 0x8000`**, where `h16` is the action type hash (Summary).
Confirmed: "contact" gives 0x9B8D, the hash `trigger_contact` writes with the name "contact".
The other names:

| Hash | Name |
|---|---|
| 0x9003 | start |
| 0xB566 | lock_cancelling |
| 0xD1C9 | teleport |
| 0xE018 | loop |
| 0xFD66 | beam_end |
| 0xF0BA | explode |
| 0xC078 | begin |
| 0xA859 | consume_flag |
| 0xFBBD | unknown; preferred over contact by `get_time_until_contact` |
| 0xF41F, 0x8A9B, 0xF1D5 | unknown; completion points 3/5/6 |

Lookup: `maybe_Animation::AnimationMetadata::find_event(meta, index, hash)` 0x2075d70.

#### Time until contact: what the game computes (slot 203, 0x1c1a3f0)

```
ca = Action::get_current_animation(action)  // AC+0x180, or layer 10 when action+0x268 && byte +0x1A
ev = find_event(ca.meta, ca.index, 0xFBBD) or find_event(.., 0x9B8D "contact")
t  = (ev && ev.time > ca.pos) ? (ev.time - ca.pos) / ca.speed : 0
```

The game leaves the global multiplier out. To be exact, divide by `speed * G`; G is normally 1.
Slot 99 gives the time until the animation ends or cancelling is unlocked: `(end - start - pos) / speed`.

### What the overlay needs (render thread, memory only)

1. Monster entity → Actor component → `action = Actor+0x250`. If null, the monster is idle; if `action+0x120 == 0x2909` it is moving.
2. Action state:
   - `ended = action+0x158 & 0x20`
   - `id = action+0x124`
   - `type key = action+0x120`
   - skill: `action+0xF8 -> ASI`, then `+0x40` key, `+0x58` GrantedEffect
   - `target = action+0x170` (GameObject*, its id at +0x88)
   - `target_grid = action+0x178`
   - `origin = (action+0x158 & 0x2000) ? action+0x180 : the performer's grid`
   - `elapsed = action+0x1D0`
3. Animation: `AC = Actor+0x240`, `ca = AC+0x180`. Unless the action uses layer 10 (`action+0x268 != 0 && byte [action+0x268]+0x1A`), in which case use the `AC+0x1E8` map entry with key 10.
4. Events: `meta = *(ca+0x00)`, `idx = *(u32*)(ca+0x10)` (skip if -1), `evs = meta+0x10 + 24*idx` (begin/end of Event*).
   Walk them; stop at the first with `*(u16*)(ev+0x38) == 0x9B8D`, or 0xFBBD if present (the game prefers it).
5. Time to contact = `(ev+0x0C - ca+0x24) / (ca+0x30 * G)`, where `G = (byte AC+0x1D4 && AC+0x178 != 0) ? 1 : AC+0x178`.
   Total animation = `(ca+0x3C - ca+0x38) / (speed*G)`; progress = `pos / (end - start)`.
6. Where it lands:
   - Ground-targeted: `action+0x178`.
   - Entity-targeted: the target's Positioned grid (`target+0x98 -> +0x44C`). The client turns toward it each frame.
   - The shape comes from the subclass ("Attack shapes").

Reading the event vectors is safe. They belong to loaded resources, and the main track's handle keeps them alive while it plays.

### Open

- Where the requested duration and speed come from per action (stat names). The live check below settles whether reading `ca+0x30` is enough.
- Event 0xFBBD's name, and those of 0xF41F / 0x8A9B / 0xF1D5.
- What the 0x1DA header fields +0x14/+0x18/+0x1A are (a timestamp?), and the meaning of +0x3C.
- What the "contact" event's +0x48 offset means.
- Whether all monster attacks carry a "contact" event. Spells may use other events, and some actions use `trigger_contact` (no event), e.g. instant or no-animation skills.
- Base slot names beyond those listed (245 slots).
- The ClientActor+0xC70 table (per action-id event times, `sub_1423094B0`). It looks like a record of past action durations per id. Not needed for timing.

### Check live (the overlay logs; no timed actions needed)

Per hostile monster within ~60 cells, on each change of `Actor+0x250` or of `action+0x124`, log:

- the entity id and metadata path
- the action pointer, `+0x120` (type key), `+0x124` (id), `+0x158` (flags), `+0x150` (completion point)
- the ASI key (+0x40) and GrantedEffect Id
- `+0x170` (target id via +0x88), `+0x178`, `+0x180` with the 0x2000 bit, `+0x1D0`
- AC: `+0x178`, `+0x1D4`, and `ca` `+0x10`, `+0x24`, `+0x30`, `+0x38`, `+0x3C`
- the animation name (`maybe_..::GetAnimationNameByIndex` 0x2075bd0, or skip)
- the event list (time, hash, name string from ev+0x18)
- the predicted `t_contact`

Then sample every frame until the action changes, and log:

- the frame at which `ca+0x24` crosses the contact time
- the frame at which the player's Life (or ES) drops, if the monster hit the player
- when `+0x158 & 0x20` (ended) appears

What settles each point:

| Point | Settled when |
|---|---|
| Field offsets | Target id equals the player's id when a monster attacks the player; `+0x178` lies near the player's grid; `+0x1D0` grows at real time |
| Speed carries attack speed | Hasted / slowed monsters (Temporal Chains, frenzy) show `ca+0x30` different from 1.0, and `(end-start)/speed` matches the observed attack time |
| `t_contact` correct | Predicted contact time minus observed damage frame is within one or two frames (network latency adds a constant) |
| Event coverage | The share of monster actions (by GrantedEffect Id) whose animation has 0x9B8D / 0xFBBD / neither |
| Layer 10 | Whether any monster action has `action+0x268` with byte +0x1A set |


## Attack shapes (the data-driven classes and their tables)

### 1. Action classes (registration, create, size, vtable)

The vtables and `::create/::clone/::on_skill_added` were named by the coordinator's mechanical pass. I only checked them and added sizes and base constructors (all confirmed from the `create` code). Factory slot order: +8 on_skill_added, +0x10 clone, +0x18 create. The type key is the u16 name hash; the action stores it at `Action+0x120`.

| Class (key) | create | size | vtable | base ctor / notes |
|---|---|---|---|---|
| GeometryAttack (0xD9BD) + GeometrySpell (0xCCF6) | 0x16a7ed0 (shared) | 0x638 | 0x38382d0 **shared, unnamed** | `Actions::GeometryAttackBase::GeometryAttackBase` 0x1c29960. One factory, one class. The ctor passes 0xD9BD or 0xCCF6 to the base depending on bit 2 of `ASI+0x188`. |
| GeometryTrigger (0x27ED) | 0x160e780 | 0x5a8 | 0x37643c8 | `Actions::GeometryTrigger::GeometryTrigger` 0x16938e0 |
| GeometryProjectiles (0x9503) / GeometryProjectilesAttack (0x4BC1) | 0x165e7b0 / 0x1684660 | 0x8d8 | 0x378faa8 **shared, unnamed** | sub_141D3D6D0 (loads GeometryProjectiles) |
| EffectDrivenAttack (0xBE8F) | 0x16a88a0 | 0x598 | 0x385eb20 | sub_141D70DC0, EffectDrivenSkill loader sub_141E91890 |
| EffectDrivenSpell (0xDF08) | 0x160e5c0 | 0x598 | 0x3726ff8 | same |
| Melee variant1 (0xB188) | 0x15da2f0 | 0x6e0 | 0x36a1c60 (`Melee_variant1`) | MeleeAttackAction ctor sub_141D4CAD0 (shared with GenericMelee) |
| Melee variant2 | 0x15da3f0 | 0x7b8 | 0x36a0718 (`Melee_variant2`) | sub_141CEC330 (the projectile-attack base of MonsterMortar/MonsterProjectile*). `create_action` picks variant byte 1 when sub_141C207B0 (reads skill stats + WieldableClasses) returns kind 14 or 81. Guess: the ranged "Melee" of a bow/crossbow wielder. |
| GenericMelee (0xA5B2) | 0x16a4f50 | 0x6e0 | 0x38394b0 | sub_141D4CAD0 |
| MonsterMortar (0x8AF4) | 0x165d620 | 0x7d8 | 0x37ae4c0 | sub_141CEC330; MonsterMortar row handle at +0x7B0 |
| MonsterMortarAttack (0x1535) | 0x16839d0 | 0x7c0 | 0x3801080 | same pattern (MonsterMortar.dat) |
| MonsterProjectileSpell (0x8227) | 0x165d0a0 | 0x7d8 | 0x37a3f30 | same pattern (MonsterProjectileSpell.dat) |
| MonsterProjectileWeapon (0xD441) | 0x1682170 | 0x7d8 | 0x37ea540 | sub_141CEC330; its on_skill_added loads MonsterProjectileAttack |
| GroundSlam (0x4C41) | 0x16a3b10 | 0x710 | 0x38532a0 | sub_141E6AB30 (slam base) |
| LeapSlam (0x9779) | 0x16a45a0 | 0x5f0 | 0x38b5b58 | `Actions::LeapSlamBase::LeapSlamBase` 0x1d47be0 |
| DistanceScaledGroundSlam (0x2390) | 0x16a3d70 | 0x920 | 0x37e5f60 | sub_141E6AB30 |
| ChannelledSlam (0x3BCC) | 0x16aaf10 | 0x600 | 0x38faff8 | sub_141E6AB30 |
| SingleGroundLaser (0x722E) | 0x160daa0 | 0x550 | 0x3741638 | sub_141DD1F90 (loads SingleGroundLaser) |
| TriggerBeam (0x4873) | 0x160cbd0 | 0x520 | 0x3742818 | sub_141D70DC0 + TriggerBeam.dat in create |
| DonutCircle (0xF111) | 0x160de80 | 0x538 | 0x371c970 | sub_141D70DC0 |
| MortarInCone (0x986A) | 0x165e670 | 0x7b0 | 0x37b8008 | sub_141CEC330 |
| ExpandingPulse (0xF337) | 0x160c9e0 | 0x530 | 0x36d88b8 | sub_141E09920 (loads ExpandingPulse) |
| DashToTarget (0x26FA) | 0x160ef00 | 0x518 | 0x3720878 | sub_141D70DC0 |
| TableCharge (0x2DF9) | 0x16a4030 | 0x590 | 0x3886608 | sub_141C889A0 (loads TableCharge) |

sub_141D70DC0 is the generic skill-action base constructor, called by about 500 creates. Not named yet.

### 2. How an action finds its table row (confirmed)

**One mechanism covers almost every table: skill stat 5863.**
- `sub_1422963E0` (commented, not renamed) adds implicit stats to a skill from its `GrantedEffects` row:
  - `+0x9C` `SkillID` (i32, the schema name) becomes **stat 5863**
  - `+0xA0` becomes stat 338, `+0xA4` becomes stat 11021
  - for GeometryAttack skills (key 0xD9BD/0xCCF6) it also declares stats 17077 and 17080.
- Each action constructor reads `Actions::Action::get_stats(action, action+0x1CC)->vtable[0](5863)`. It looks that value up as the **i32 Id (column 0)** in the table's `Loaders+0x20` index (`dat_int_id_index_find` 0x1c5620 / `dat_row_handle_by_int_id` 0x283a1d0) and stores the `{Row*, Resource*}` handle in the action.
- Tables reached this way (every function containing `mov edx, 5863`):
  - GeometryAttack (action +0x5B8), GeometryTrigger (+0x4F8), MonsterMortar (+0x7B0)
  - GeometryProjectiles, MonsterProjectileSpell, MonsterProjectileAttack, SingleGroundLaser, TriggerBeam
  - ExpandingPulse, EffectDrivenSkill, TableCharge, SpawnObject, MoveDaemon, AegisVariations, AddBuffToTargetVarieties, SuicideExplosion, MonsterShapeshift, ExecuteGEAL.
- **Reader shortcut:** `ASI+0x58` (GrantedEffectsPerLevel row) → `+0x00` (GrantedEffects row) → `+0x9C` i32 → find the row with that Id in `<Table>.dat`. No stat names are needed.

Stat containers:
- `Actions::Action::get_stats` 0x1c12290: an override stack at `action+0x218` (vector of 32-byte entries indexed by stat set). Otherwise `Skills::ActiveSkillInstance::get_stat_container(ASI=[action+0xF8], idx=action+0x1CC)`: idx 0 gives `ASI+0x170`, idx n gives the vector `ASI+0x128`[n-1].
- So **a skill's stats are at `*(ASI+0x170)` → StatContainerBase, `vtable[0](id)`**. `Skills::ActiveSkillInstance::get_stat` (0x18d100) does exactly that.

#### Row layouts

Row sizes are from the loaders and all match the schema. Offsets are computed from the schema; those marked ✔ were checked against fixups or uses in the code.

**GeometryAttack** (342 = 0x156, poe2 schema):
- Handles freed by the row destructor sub_142A21FF0 ✔: lists at +0x04 Animation, +0x14 HitEffect, +0x142 MonsterVariety; refs at +0x7F BuffDefinition, +0xA5 BuffVisual, +0xC8 GeometryChannel, +0x101 ExecuteGEAL, +0x122 GroundEffect.
- Fields as the code uses them (✔ all):

| Off | Type | Use |
|---|---|---|
| +0x00 | i32 | Id (= skill stat 5863) |
| +0x04 | [MiscAnimated] | effects to play (weighted pick) |
| +0x24 | i32 | **delay ms** before the hit (or speed: width / +0x24 when +0x111 is set) |
| +0x28 | i32 | **shape**: 1 circle, 2 cone, 3 rectangle, 4 cone with length, 5 triangle |
| +0x45 | bool | radius/length scale with the area of effect |
| +0x47 | [i32] | effect weights (`m_Weightings`) |
| +0x6B | i32 | random/extra offset of the origin |
| +0x6F | bool | effect scale uses a second radius |
| +0x71 | i32 | **cone angle, degrees** (plus stat 6420) |
| +0x7A | i32 | tick ms (default 33) |
| +0x7E | bool | effect attached to the performer |
| +0x9F | i32 | orientation/sweep mode (2,3,4 used) |
| +0xA3 | bool | width scales with the area of effect |
| +0xB6 | [i32] | effect parameter per animation |
| +0xC6/+0xC7 | bool | limit to line of sight / distance check |
| +0xEA | bool | sleepable effect |
| +0xEC | bool | scale with performer size |
| +0xEE | i32 | ms (stored at +0x570) |
| +0xF3 | bool | delays divided by animation speed |
| +0xF4 | i32 | extra rotation, degrees |
| +0x100 | bool | always detach |
| +0x112 | bool | push targets |
| +0x122 | GroundEffectTypes | ground effect left after the hit |
| +0x13A | i32 | push direction mode (3 = fixed) |
| +0x152 | i32 | **duration ms** (expanding / sweeping hit) |

- Other tables, from the schema only (sizes ✔ from loaders; not otherwise checked):
  - **GeometryTrigger** (234): +0x00 Id, +0x04 GrantedEffect, +0x14 Animation, +0x73 GroundMarker [MiscAnimated], +0x94 MiscAnimated, +0xAE Stats, +0xBE StatValues, +0xD2 f32.
  - **GeometryChannel** (130, PoE 1 schema): +0x00 Id string, +0x08 AnimationStart, +0x18 AnimationEnd, +0x28 MiscAnimated, +0x52 MiscAnimated2, +0x72 EPK string.
  - **GeometryProjectiles** (128): +0x00 Id, +0x04 Projectile, +0x3F GeometryChannel.
  - **SingleGroundLaser** (112): +0x00 Id, +0x04 MiscBeams, +0x14 MiscAnimated, +0x3E MiscBeamsPulse, +0x4E MiscAnimatedPulse.
  - **TriggerBeam** (125): +0x00 Id, +0x04 [MiscBeams], +0x14 [MiscBeams], +0x24 [i32].
  - **MonsterMortar** (136, PoE 1 schema): +0x00 Id, +0x04 Projectile, +0x14 Animation, +0x24 ImpactAnimation, +0x4F BounceAnimation, +0x63/+0x67/+0x6B f32, +0x70 ImpactAnimation2, +0x80 string. The code checks the byte at row+0x3A in create.
  - **MonsterProjectileAttack** (27): +0x00 Id, +0x04 Projectile.
  - **MonsterProjectileSpell** (42): +0x00 Id, +0x04 Projectile, +0x14 Animation.
  - **EffectDrivenSkill** (119, PoE 1 schema): +0x00 Id, +0x04 [MiscAnimated].
  - **IndicatorConditions** (116): +0x00 Id string, +0x0C MonsterStats, +0x22 ConditionStat, +0x64 Rarity.
  - **GenericSkillIndicator** (148): +0x00 Stat ✔, +0x10 Indicator GameObjectTasks ✔ (its row +8 u16 is used as a key), +0x20 Condition [IndicatorConditions], +0x60 list of Stats handles ✔ (also tested on the skill), +0x74 MiscAnimated, +0x84 MiscEffectPacks.
- **GrantedEffects** +0x82: the schema calls it MultiPartAchievement, but the code takes an ActionTypes-like handle near there (row+8 u16). Unverified; not relied on.

### 3. The resolved shape in the running action

#### GeometryAttackBase (GeometryAttack / GeometrySpell), confirmed from code unless marked

| Off | What |
|---|---|
| +0x4F8 | GeometryChannelBase subobject (vtable 0x3831b60; +0x18 = back pointer to the action, i.e. `+0x510 == this`) |
| +0x548 | u8: 1 = detached delayed clone |
| +0x54C / +0x554 | IVec2 origin / IVec2 target (grid). Base radius = distance between them when stat 17077 is 0 |
| +0x55C | IVec2: last TargetData origin |
| +0x564 | f32 delay s (row+0x24/1000, / anim speed) |
| +0x568 | f32 elapsed |
| +0x56C | f32 tick |
| +0x570 | f32 |
| +0x574 | f32 duration s |
| +0x578 | u8 expanding (no delay, duration>0) |
| +0x57C | TargetData (32 bytes, below) for the delayed hit |
| +0x5A0 | vector<u32> |
| +0x5B8 | `{GeometryAttack_Row*, Resource*}` |
| +0x5C8 | ExecuteGEAL handle |
| +0x5D8 | vector (hit-effect strings) |
| +0x620 | effects vector |
| +0x630 | GameObjectWeakPtr: the spawned effect object |

- **TargetData** (`maybe_..::GetTargetData` 0x1c2f6e0): +0x00 IVec2 origin (grid; the performer position, or the explicit target when the action's `+0x158 & 0x2000`), +0x08 IVec2 vector origin→target (grid), +0x10 Vector2f, +0x18 Vector2f unit direction.
- **Shape sizes** (grid units; world = grid × 10.869565):
  - `get_base_radius` 0x1c31270: stat 17077, else the origin-target distance.
  - `get_radius` 0x1c31070: base × area scaling (row+0x45, `maybe_Actions::Action::get_area_radius` 0x1c0db50 = (base + stat 5405 + vfunc+0x538) × `get_area_radius_percent` 0x1c0d940 / 100) or × performer size (row+0xEC).
  - `get_length` 0x1c30f60: stat 17080 (area calc of 17081/17080 when row+0x45).
  - `get_width` 0x1c31170: base radius scaled when row+0xA3.
  - `get_cone_angle` 0x1c30d10: (stat 6420 + row+0x71) in degrees → radians; ≤0 means a full circle.
  - The triangle (shape 5) uses length × (17077 or 17080·sin60°).
- **The hit itself** (`GenerateCallback` 0x1c2d3d0):
  - shape 1: circle at the origin with `get_radius`
  - shape 2: sector along `TargetData+0x08` with the angle
  - shape 3: rectangle from the origin to origin + `+0x08`, width `get_width`, length `get_length` or the radius
  - shape 4: sector with length
  - shape 5: triangle.
  - With the fraction arguments (expanding/sweeping hits), the circle test gets an inner radius: `GetCirclePushAreaTest_lambda_1` 0x1c3e6d0 tests `|p-c| ≤ outer+r`, `≥ inner−r`, inside the sector.
- **Timeline** (`maybe_..::OnContact` 0x1c2b300, called from the contact event):
  - it plays the effect first (`maybe_..::PlayEffect` → `PlayEffectInternal`);
  - with no delay and no duration, it hits immediately (`maybe_..::DoHit` 0x1c2b790);
  - otherwise it **clones the action and detaches it** (sub_141C19B20: `+0x15A |= 2`; the clone is pushed onto the performer Actor's vector at `Actor+0x280/+0x288`). The clone holds TargetData +0x57C, delay +0x564 and elapsed +0x568, so **time left = +0x564 − +0x568** (guess: elapsed advances in a FrameMove I did not decode). It hits when the delay runs out, or sweeps over +0x574.

#### GeometryTrigger
- `Trigger` 0x1ddb250 (from the lambda) and the ctor 0x16938e0: row at +0x4F8, state +0x508..+0x5A0 (not decoded).
- Its row has `GroundMarker` [MiscAnimated] (+0x73), a ground telegraph by name (from the schema).

#### Melee (MeleeAttackAction)
- The **DamagePattern comes from the animation controller file**, not from a .dat. `Animation::MeleeData::DamagePattern::parse` 0x20765c0 reads `melee_data.damage_patterns[]` (keys confirmed by string). The parser for the controller file is sub_14206F2D0 (name, view, events, melee_data, damage_patterns...).
- DamagePattern layout (0xD0 bytes, confirmed):

| Off | What |
|---|---|
| +0x00 | u32 shape: 0 Cone, 1 Rectangle, 2 Circle, 3 Hourglass, 4 Crescent (enum table 0x3a66740) |
| +0x08 | vector<{f32,f32}> key_frames: first element `.x` = start, last element `.x` = end of the damage window (guess: normalised animation time) |
| +0x20 | f32 width |
| +0x24 | f32 length |
| +0x28 | f32 angle |
| +0x2C | f32 x_axis_scale |
| +0x30 | f32 detached_total_duration |
| +0x38 | impact_bone |
| +0x58, +0x60 | f32[2] each: impact_x_rotation, impact_z_rotation |
| +0x68 | impact_type |
| +0x70 | weapon_sound_type_override |
| +0x82 | u8 previous_patterns_to_exclude_from |
| +0x83 | u8 exclusion_set |
| +0xA0 | u8 damage_statset_index |
| +0xA1 | u8 pushiness_modifier |
| +0xA2 | u8 push_distance_limit |
| +0xA3..+0xAB | bools: increment_damage_stage, defer_damage_prediction, update_target_direction, push_targets, move_with_initiator, always_face_target_location, is_detached, detached_pattern_inherit_animation_speed, fixed_length |
| +0xAC | hand (MainHand/OffHand/Unspecified/ZeroLengthPattern) |
| +0xB0 | crescent exclusion circle ptr |
| +0xB8 | direction (Forward/Left/Right) |
| +0xBC | f32[2] local_offset (world units; the code multiplies by 0.092) |
| +0xC4 | f32[2] offset |
| +0xCC | f32 rotation (radians) |

- `PredictDamage` 0x1d50310 switches on the shape: Cone/Hourglass go to sub_141D50A50, Rectangle to sub_141D51130, Circle to sub_141D516B0, Crescent to `PredictSwingCrescent` 0x1d51790.
- The reach passed in comes from the action's vfunc +0x8E0 (guess: weapon/melee range).
- Pattern sizes are scaled by `maybe_..::scale_pattern_size` 0x1d4f800: × area % unless stat 16938; × performer size if stat 8934.
- The prediction runs through `sub_141D4FA90` / thunk `sub_141D4F940` (vtable 0x36a06f0 slot of the +0x4F8 subobject, an animation listener). It skips when stat 9033 is set unless `defer_damage_prediction` is.

#### Others (partial)
- **DonutCircle**: on_skill/contact (vtable +0x1B8 = sub_141CA4530) clones, detaches, stores the target at +0x520 and spawns a MiscAnimated (hash id 489725289). Its radius is **26 × area% / 100** (grid), hard-coded in sub_141CA4630; the effect object is at +0x518. Hits come from that effect's events (not decoded).
- **ExpandingPulse**: uses ExpandingPulse.dat, plus stats 10867, 20297, 17987, ... in vtable +0x1B8 (not decoded).
- **SingleGroundLaser** (`FrameMove` 0x1dd2a50), **TriggerBeam**, **MonsterMortar/MortarInCone/MonsterProjectile***: row found as above. Where the mortar lands is the projectile's business ("Ground effects, projectiles").
- **EffectDriven***: `EffectDrivenSkillBase::OnEffectDrivenEvent` 0x1e92f60. Hits are driven by events in the animation (EffectDrivenEvent); `GenerateCallback` at 0x1ca65f0 (Spell) and 0x1e95280 (Attack).

### 4. Telegraphs

- **GeometryAttack**:
  - The "telegraph" is the effect spawned by `PlayEffectInternal` at contact. It is a **client GameObject** of type `Metadata/Effects/Effect` (or `SleepableEffect` / `ServerEffect`; row+0xEA picks), animated with the chosen MiscAnimated (`.ao`) and scaled to the radius/width. Its rectangle length scale is `length / (row-anim param × 0.092)`.
  - The object does not carry the shape or the time itself. The detached clone in `Actor+0x280` carries both: TargetData plus `get_radius`, and delay/elapsed.
  - The effect object's GameObject is at clone/action `+0x630` (weak ptr).
- **GenericSkillIndicator**:
  - Built at skill add (`Skills::ActiveSkillManager::SkillInstanceAdded`): for each GSI row whose `Stat` (and the stats in the +0x60 list) is non-zero on the monster's skill, `ClientActor` vfunc +0x2D8 (sub_141904120) creates a 200-byte indicator task (ctor sub_141A7DFA0, commented). The task is keyed by the `Indicator` GameObjectTasks row's u16 and kept in a sorted list at `(entity+0x78)+0x88`. Guess: the entity's task list.
  - The task listens to the ActiveSkillManager (Actor vfunc +0x188) and holds `{stat id, GSI row}` pairs at +0x98..+0xA0.
  - The vfunc that actually shows the MiscAnimated was **not found** (open).
- **IndicatorConditions** is only read by the GenericSkillIndicator loader (it is a referenced table).
- **GeometryTrigger**.GroundMarker: by name a ground marker; its use is not decoded.

### For a reader outside the game (overlay)

1. For each monster: `Actor+0x250` is the current action. Identify it by `u16 Action+0x120` (the keys in table 1) or by vtable RVA.
2. Skill row: `ASI = [action+0xF8]`; `[[ASI+0x58]]` → GrantedEffectsPerLevel row, its `+0x00` → GrantedEffects row; i32 at `+0x9C` = SkillID. Find the GeometryAttack (or other) row with that Id (rows from the table's `Loaders+0x00/+0x08`, 342 bytes; or the int index at `Loaders+0x20`, entries `{i32, Row*}` 16 bytes). Alternatively read `[action+0x5B8]` directly for a GeometryAttack action.
3. Shape: `row+0x28`. Sizes come from the skill's stat container `[[ASI+0x170]]` (vtable[0](id), or `stats_container_get` semantics): 17077 radius, 17080 length, 6420 extra angle. Add row+0x71 (degrees). Apply area scaling when row+0x45/+0xA3 (the main container's area stats; easier: compare against the effect object's scale). Grid → world × 10.869565.
4. Where and when: for an action not yet at contact, origin = the performer's position (or `action+0x180` when `+0x158 & 0x2000`) and direction to the target. After contact, for delayed hits, walk the performer Actor's detached list `Actor+0x280..+0x288` (Action*). For each GeometryAttack clone (`+0x548 == 1`): TargetData at `+0x57C` (origin IVec2, vector IVec2), time left = `f32[+0x564] − f32[+0x568]`, duration `+0x574`.
5. Melee: the shapes are in the animation controller's DamagePatterns (per animation), not readable from .dat. The overlay would need the running MeleeAttackAction's current pattern (not located yet) or the AnimationController's melee data.

### Open / to check live

- **Stat names**:
  - Log the `Stats.dat` Id of rows 5862, 17076, 17079, 17080, 6419, 5404 (stat id − 1). Expected: 5863 ≈ a "skill variation/table id" stat; 17077/17080/17081 ≈ the geometry radius/length family; 6420 ≈ an angle.
  - Settled when the names read sensibly. For a GeometryAttack skill, `get_stat(ASI, 5863)` must equal `GrantedEffects.+0x9C`.
- **GeometryAttack live**:
  - While fighting monsters, log for each `Actor+0x250` whose `+0x120 ∈ {0xD9BD, 0xCCF6}`: the GrantedEffect Id string, row Id, `row+0x28` shape, `row+0x24` delay, `row+0x152` duration, `row+0x71`, stats 17077/17080/6420, `+0x54C/+0x554`.
  - Then, over time, the detached list `Actor+0x280` entries with `+0x548 == 1`: `+0x564/+0x568/+0x574`, TargetData `+0x57C`.
  - Settled when: elapsed (+0x568) increases to the delay and the clone disappears at the hit; the radius drawn from these numbers matches the game's effect.
- **Melee variant2**: confirm that kind 14/81 is a bow/crossbow (log `sub_141C207B0`'s result, or the variant byte of Melee actions of archer monsters).
- **GenericSkillIndicator**: log the monster entity's task list `(entity+0x78)+0x88` and whether an indicator task appears for monsters with such skills. The display path is still unknown.
- **DamagePattern units**: whether key_frames are normalised time and width/length/angle are in world units / degrees. The code multiplies offsets by 0.092 (world → grid) and treats rotation as radians.
- **Not decoded**: GeometryTrigger fields, SingleGroundLaser/TriggerBeam/ExpandingPulse/slam shapes, the FrameMove that advances `+0x568`.


## The monster itself (Monster, MonsterVarieties, skills, mods, hostility)

### 1. The `Monster` component

Tiny: **0x20 bytes**, everything lives in the per-type descriptor it points to.

| Off | Type | What | How |
|---|---|---|---|
| +0x00 | vtable | `Game::Components::Monster::vftable` 0x3a84ab0 (slot 14 `type_name` 0x20d17d0 returns "Monster"; slot 13 `debug_dump` 0x21ee270) | confirmed |
| +0x08 | GameObject* | owner | confirmed (`MonsterDescriptor::create_component` 0x21eb9f0) |
| +0x10 | u8 | component base byte | ctor |
| +0x18 | MonsterDescriptor* | the type's `.ot` Monster section (shared by every monster of that type) | confirmed (ctor, dump) |

**MonsterDescriptor** (0x60 bytes, vtable `MonsterDescriptor::vftable` 0x3a83b88,
made by `MonsterCreator::create_descriptor` 0x20d17e0; creator vtable 0x3a6f3a8,
registered as "Monster" at registry+0x208, creator+0x10 = MonsterVarieties.dat resource):

| Off | Type | What | How |
|---|---|---|---|
| +0x10 | Row* | **MonsterVarieties row** (handle row) | confirmed (dump prints its Id as "Monster Variety") |
| +0x18 | Resource* | MonsterVarieties.dat (handle resource) | confirmed (dtor releases it) |
| +0x20 | u32 | **monster level** 1..100 | confirmed: `MonsterDescriptor::finalize` 0x21ec010 parses it from the type path after the last `@` ("Unable to parse monster level of", "...at level"); dump "Level"; `create_component` throws "Creating monster with no level" when 0 |
| +0x24 | u8 | disable_default_monster_stats | confirmed (`parse_bool` 0x21ebb80) |
| +0x25 | u8 | disable_default_attacker_monster_stats | confirmed |
| +0x26 | u8 | flip_enabled (dump "Flippable") | confirmed |
| +0x27 | u8 | **is_boss** | confirmed key; used by boss audio cues (0x19afea0, 0x1b164f0 "BossIndicators/BossFreeze") |
| +0x28 | u8 | use_alternate_stealth_detection_behaviour | confirmed |
| +0x29 | u8 | preload_skills_when_added | confirmed |
| +0x30/+0x38/+0x40 | vector<Resource*> | preload_object_type | confirmed (`parse_string` 0x21ebce0) |
| +0x48/+0x50/+0x58 | vector<Resource*> | preloads built in finalize (from the variety's granted effects etc.) | decompiled |

So **the type resource is per (path, level)**: an entity's type path
(`*(*(go+8)+8)` wstring) ends in `@<level>`; the descriptor holds the level.
The variety row is found from the path (`MonsterCreator::set_variety_from_path`
0x20d16b0, guess: Id-index lookup of the path in MonsterVarieties).

### 2. `MonsterVarieties` row (1046 = 0x416 bytes)

Loader `Loaders::MonsterVarieties::MonsterVarieties` 0x284eb70, fixups in
0x284f9c0. **Every string/handle/list offset the fixup touches equals the
schema's** (checked all of them, 0x08 .. 0x406, and the referenced row sizes
MonsterTypes 50, Tags 44, GrantedEffects 298, WeaponSoundTypes 16); numeric
columns sit between confirmed ones, so their offsets are certain and their
names are the schema's. Extra indices: loader+0x60 vector sorted on row+0x110
(Name), loader+0x78 map keyed by row+0x1D1 (HASH16).

| Off | Type | Field | What it tells | How |
|---|---|---|---|---|
| 0x000 | wchar* | Id (metadata path) | | fixup + dump |
| 0x008 | handle | MonsterType -> MonsterTypes (50 B: +0 Id, +0x0C IsSummoned, +0x0D Armour, +0x11 Evasion, +0x15 ES from life, +0x19 DamageSpread, +0x1D resistances list) | type | fixup + dump "Monster Type" |
| 0x018 | i32 | MovementSpeed | speed | position |
| 0x01C | i32 | ObjectSize | | position |
| 0x020 | i32 | MinimumAttackDistance | reach | position |
| 0x024 | i32 | **MaximumAttackDistance** | reach, grid cells (see 3) | position + code (0x230cee0) |
| 0x028/0x038 | list<wchar*> | ACTFiles / AOFiles | animations | fixup |
| 0x048 | wchar* | BaseMonsterTypeIndex (dump "Parent OT") | | fixup + dump |
| 0x050 | list<handle> | Mods (inherent) -> Mods | e.g. monster implicits | fixup (Mods table) |
| 0x064/0x06C | wchar* | (unnamed strings) | | fixup |
| 0x07C | i32 | **default behaviour** (schema: unnamed) | Melee / ranged ... (below) | confirmed: dump "Default Behaviour", names table `g_monster_behaviour_names` 0x3408420 |
| 0x080 | handle | WeaponSoundType | | fixup |
| 0x098 | list<handle> | **Tags** -> Tags (44 B, +0 Id) | e.g. melee/ranged/caster/undead tags | fixup |
| 0x0A8 | i32 | ExperienceMultiplier (dump "TRE") | danger proxy | dump |
| 0x0AC | list<i32> | ? | | fixup |
| 0x0BC/0x0C0 | i32 | MinAgroRange / MaxAgroRange | aggro radius | position |
| 0x0D0 | list<handle> | **GrantedEffects** -> GrantedEffects (its skills) | what it can do | fixup + dump "Granted Effects" |
| 0x0E0 | wchar* | AISFile (used when behaviour = 6 AIScript) | | fixup + dump |
| 0x0E8 | list<handle> | Mods2 | | fixup |
| 0x0F8 | wchar* | Stance | | fixup |
| 0x110 | wchar* | **Name** (display name) | | fixup |
| 0x118 | i32 | DamageMultiplier | difficulty | position (schema) |
| 0x11C | i32 | LifeMultiplier | difficulty | position (schema) |
| 0x120 | i32 | AttackSpeed | | position (schema) |
| 0x198 | list<handle> | Special_Mods | | fixup |
| 0x21C/0x22C/0x23C | list<handle> | Part1/Part2/Endgame_Mods | | fixup |
| 0x303 | bool | BossHealthBar | boss | position (schema) |
| 0x304 | handle | TauntGrantedEffect -> GrantedEffects | | fixup (298) |
| 0x367 | i32 | PoiseThreshold | | position |
| 0x36B | f32 | AttackCrit | | position |
| 0x389 | handle | MonsterCategory | | fixup |

Default behaviour (`+0x7C`) names, confirmed from the table the dump uses:
1 Melee, 2 KeepAtRangeProjectile, 3 NoAI, 4 RangedAndMelee, 5 RangedWhileHasMana,
6 AIScript, 7 PietyEscape, 8 WeaverBoss, 9 AlwaysTargetSelf, 10..21 boss
scripts (Dominus, Atziri, Merveil, Daresso, Malachai, Rigwald, Shaper, Architect,
...), 22 FollowPath, 23 Menagerie, 24 NPCFollower, 25 Escort, 26 AlwaysFlee,
27 BlightPath, 28 BlightPathAIScript, 29 Formation, 30 PackFormation,
31 MetaMinion, 32 MonkeyTreeTraversal, 33 MeleeCone, 34 BrequelPath.

**Difficulty**: level (desc+0x20), rarity (ObjectMagicProperties+0x144),
is_boss (desc+0x27) / BossHealthBar (+0x303), Damage/Life multipliers
(+0x118/+0x11C), ExperienceMultiplier (+0xA8), its mods (section 5).
**Reach / kind**: MaximumAttackDistance (+0x24), behaviour (+0x7C), Tags,
GrantedEffects + their ActiveSkills types (section 4).

### 3. `maximum_attack_distance` / `minimum_attack_distance` strings

Not monster data: they are int keys of the **item `Weapon` component's `.ot`
section** (`WeaponDescriptor::parse_int` 0x2b49260, keys minimum_damage,
maximum_damage, weapon_speed, reload_time, critical_chance,
minimum_attack_distance, maximum_attack_distance -> weapon data at
descriptor+0x14..+0x2C). Confirmed (key strings; the creator's GetName returns
"Weapon"; finalize throws "Weapon component on an item that doesn't have a
WieldableClass"). Out of the auto-player's monster path.

The monster's reach is `MonsterVarieties.MaximumAttackDistance` (+0x24). Used by
`maybe_object_in_reach_of` 0x230cee0 (attacker go, other go, skill stats,
other's stats): reach = stat(21802 or 21803) + attacker `Positioned+0x1F8`
(i8 object size) + other's size; for an attacker with a Monster component also
`stat + variety+0x24 + own size`, the larger wins; compared with the grid
distance between `Positioned+0x44C/+0x450`. So **MaximumAttackDistance is in
grid cells, measured from the monster's edge** (its object size added).
confirmed: decompiled; the stats' names and the exact caller semantics (it is
reached from retaliation-like action code, 0x1d80560/0x1e90f30) are a guess.

### 4. A monster's skills at runtime

Path: `ClientActor` vfunc `+0x180` = `maybe_ClientActor::get_skill_manager`
(`lea rax,[rcx+0x9E0]`; the base Actor's slot returns 0) ->
`Skills::ActiveSkillManager` (RTTI class): `+0x140` owner GameObject,
`+0x148/+0x150` vector of 16-byte `{ActiveSkillInstance*, ctrl}`,
`+0x160/+0x168` vector of 0x50-byte cooldown entries. The Actor dump prints the
list only when Actor `+0x4CB` (actions created) is set.

**ActiveSkillInstance** (`Skills::ActiveSkillInstance`, RTTI; vtable
0x3a8ee40, ctor 0x2291b60):

| Off | What | How |
|---|---|---|
| +0x40 | u32 skill key (sent to server) | actions.md |
| +0x44 | u16 action type key = ActiveSkills.ActionType -> ActionTypes row +0x08 | ctor |
| +0x48 | ActionTypes handle | ctor |
| **+0x58** | **GrantedEffectsPerLevel handle** `{row*, Resource*}` (not a GrantedEffects handle: row +0x00 is the GE handle) | confirmed: Actor dump and `dat_gepl_get_active_skill` 0x18c7e0 read `[[ASI+0x58]+0]` = GE row, GE+0x50 = ActiveSkills; ctor reads GEPL +0x24/+0x28/+0x2C |
| +0xB8 | ActiveSkillManager* (its +0x140 = owner) | 0x2293200 |
| +0xE0 | 16 bytes (cooldown match key) | PutSkillOnCooldownInternal |
| +0xF0 | u32 cooldown group (= GEPL +0x2C), 66 = special | ctor |
| +0x128/+0x130 | vector<shared_ptr<StatContainer>> additional stat sets | `get_stat_container` 0x22930b0 |
| +0x170/+0x178 | shared_ptr<StatContainer>: **the skill's resolved stats** | idem |

Rows (all checked against loader fixups):
- GrantedEffectsPerLevel (120 B): +0x00 GE handle, +0x10 Level, +0x18 StoredUses,
  +0x1C Cooldown (ms), +0x2C CooldownGroup, +0x50 AttackTime, +0x5C CostAmounts list.
- GrantedEffects (298 B): +0x00 Id, +0x4C CastTime (ms), +0x50 ActiveSkill handle,
  +0x72 Animation handle, +0xA9 StatSet handle.
- ActiveSkills (348 B): +0x00 Id, +0x08 DisplayedName, +0x18 ActionType handle,
  +0x30 ActiveSkillTargetTypes (u32 list), **+0x40 ActiveSkillTypes** (list of
  ActiveSkillType handles; row 24 B, +0 Id: "Attack", "Spell", "Projectile",
  "Area", "Melee", "Slam", ...), +0xC6 AIFile, +0x109 AiScript.

Reading a skill's stats without calling code: `*(ASI+0x170)` is a
StatContainerBase; vtable[0] is `get(stat id)`. Identify the class by vtable
(`maybe_StatContainer::vftable` 0x3b49db8: sorted 40-byte entries at
+0x1F0/+0x1F8 + bitset +0x268 + parent +0xF8; `maybe_StatOverlay::vftable`
0x3b49568: pairs at +0xF8/+0x100, parent +0xE8; `stats_vector::vftable`
0x3443240: pairs +0x08/+0x10) and read as docs/game/data.md says. Set index n
(1..) is `*(ASI+0x128)[n-1]`. Code: `Skills::ActiveSkillInstance::get_stat`
0x18d100 (skill, id, set), `get_stats` 0x1d6b30.

Cooldowns: `PutSkillOnCooldownInternal` 0x2298800 skips the cooldown when skill
stat 9722 is set, else rate uses stat 3196 (+ the action's vfunc 0x560) as
recovery %; `maybe_Skills::ActiveSkillCooldown::add_use` 0x229c3e0: a cooldown
object holds a vector of 16-byte uses `{f32 remaining, f32 total, f32 rate =
(100+recovery)/100, u32 id}` at +0x00/+0x08 and the max uses at +0x20 (on
cooldown when uses == max). ASM `+0x160` entries (0x50): +0x00 u8, +0x04 =
ASI+0xE0, +0x08 ActiveSkills row index, +0x0C group, +0x10 the cooldown
object; `for_each_cooldown_of` matches +0x44. guess (decompiled shape). Whether
the server feeds monster cooldowns to the client at all is open.

Static alternative (no runtime needed): MonsterVarieties +0xD0 GrantedEffects
list -> each GE +0x50 -> ActiveSkills (Id, name, types).

### 5. Monster-wide numbers

- Stats component (`+0x160` container, read as data.md) holds the monster's
  stats; ids are Stats.dat row index + 1 (resolve names from Stats.dat, do not
  hard-code). Ids the client tests on monsters (names unknown here, resolve
  live): hostility 2370, 17634, 12266, 5958; reach 21802/21803, 1467, 23564,
  17997 (an angle in degrees), 20607, 23186/23187; skill cooldown 9722, 3196,
  10955, 16978; skill/level 1 (guess: `level`), 1142, 17700, 22723, 24823, 25024.
- **ObjectMagicProperties** (`debug_dump` 0x21f30d0): +0x144 rarity;
  **implicit mods** vector at **+0x150/+0x158**, 0x40-byte entries, entry
  **+0x28 = Mods row*** (row +0 Id, e.g. a monster's "hasted"/"extra damage"
  mod Id); **explicit mods** at **+0x168/+0x170** (same entries), built
  lazily: the dump first runs `sub_14291D800(OMP+0xC8)`, which runs a pending
  std::function whose impl pointer is at **OMP+0x1E8** (non-null = not built
  yet). confirmed: dump strings "Implicit Mods: " / "Explicit Mods: ". Mods row
  +0x274 u32 is used to compare mods (family/hash; guess).

### 6. Hostility (the game's own test)

`Actions::Internal::IsEnemyChecker<...>` (RTTI) wraps a std::function; its
body `Actions::Internal::IsEnemyChecker_GOLocBool::invoke` 0x1c43a00 (and
`..._GOLoc::invoke` 0x1e215b0, same test), confirmed via the `_Do_call` of the
std::function whose RTTI type is the checker. The target is an enemy when:

1. `go+0x8C` bit 3 is set (meaning unknown; not set -> skipped),
2. target stat 2370 == 0,
3. it has an Actor (objects without one are never enemies here),
4. target stat 17634 != 0 -> enemy regardless of team; else stat 12266 != 0 ->
   not an enemy; else **team test**: `team(target)` =
   `Game::Components::Positioned::get_team` 0x20edb40 (walk `go+0xC8` source
   objects to the root, its `Positioned+0x1E0 & 0x7FFF`); not an enemy when bit
   `checker_team + team(target)*256` of **`g_team_friendly_matrix`** (0x33c2170,
   .rdata, 8 KiB) is set. checker_team = u16 at checker+0x40 (the performer's),
5. NPC component +0x20 set, or stat 5958 != 0 -> not an enemy.

Static matrix rows (friendly sets): 0 ↔ {0, 120-127}; 1 ↔ {1, 128-255};
n in 2..119 ↔ {n, 120-125}; 120-125 ↔ nearly all but 1; 126/127 ↔ {0, 120-125, self};
128..255 ↔ {1, self}. guess: 1 = players' side (128+ its allies), 0 =
monsters, 2..119 other factions; PoE 1 used `Positioned+0x1E0 & 0x7F != 1` as
hostile. The overlay's current `team != player_team` is right for 0 vs 1 but
not in general (e.g. teams 2..119 vs 1 are hostile, 128+ vs 1 are not).

### For a reader outside the game (overlay)

1. Entity `go` with component "Monster" (`m`): `desc = *(m+0x18)`;
   `variety = *(desc+0x10)`; `level = u32 desc+0x20`; `is_boss = u8 desc+0x27`.
2. From `variety`: Id `*(wchar**)+0x00`, Name `*(wchar**)(+0x110)`, type Id
   `**(wchar***)(+0x08)`, behaviour `i32 +0x7C`, reach `i32 +0x20/+0x24`
   (grid cells, + `i8 Positioned+0x1F8`), multipliers `i32 +0x118/+0x11C/+0x120`,
   XP `i32 +0xA8`, tags `{u64 n @+0x98, ptr @+0xA0}` of 16-byte handles ->
   row +0 Id, skills `{n @+0xD0, ptr @+0xD8}` -> GE row -> `+0x50` ActiveSkills.
3. Rarity `u32 OMP+0x144`; mods: implicit `OMP+0x150..+0x158` (stride 0x40,
   `**(wchar***)(e+0x28)`), explicit `OMP+0x168..+0x170` when `OMP+0x1E8 == 0`.
4. Runtime skills: Actor component `a` -> skill manager `a+0x9E0` (check the
   Actor's vtable is ClientActor 0x3929970) -> `+0x148/+0x150` (stride 16) ->
   ASI -> `*(ASI+0x58)` GEPL row -> `*(GEPL+0)` GE row (Id `+0`) -> `*(GE+0x50)`
   ActiveSkills row (Id, DisplayedName +0x08, types list +0x40). Skill stats:
   `*(ASI+0x170)` container.
5. Hostile: team rule above (matrix bytes can be read from the image at
   0x33c2170; prefer an AOB to a reader of it, e.g. the `byte_1433C2170`
   reference in 0x1c43a00, over the RVA).
6. Current skill being used: Actor `+0x250` action -> `+0xF8` ASI (Action base
   is in "Timing and target").

### Open / check live

Log near monsters (capture check, per nearest hostile monster):
- path (`@level` suffix) vs `desc+0x20`; variety Id == path without `@..`;
  name `+0x110`; `+0x7C` behaviour; `+0x20/+0x24`; `+0x118/+0x11C/+0x120`;
  tag Ids; GrantedEffects Ids. Settles: the numeric column names (expect
  attack distances ~ 1..15 for melee, larger for ranged; multipliers ~100 or
  percent; AttackSpeed a ms value), whether ranged monsters have behaviour 2/4/5.
- `is_boss`: true on the act boss (WifeMonster), false on its minions.
- skill manager: count of ASIs on monsters, each `GE Id / ActiveSkills Id /
  types`, `*(ASI+0x170)` vtable RVA (which container class), and 3-5 stats of
  it with names from Stats.dat. Settles whether monsters' skills (and their
  stats) are in the client, and `Actor+0x4CB`.
- ASM `+0x160` vector size on monsters before/after they use a cooldown skill:
  settles whether monster cooldowns are tracked client-side.
- OMP: implicit/explicit mod Ids of magic/rare monsters, and `OMP+0x1E8`.
- Teams: player `Positioned+0x1E0`, hostile monsters, the player's minions,
  NPCs in town; and `go+0x8C & 8` on each. Settles the team meanings and bit 3.
- Stats.dat Ids of 2370, 17634, 12266, 5958, 21802, 21803, 1467 (row id-1).

Not done: the Positioned "size" bytes +0x1F9/+0x207/+0x208 used for the other
object in the reach test; `MonsterCreator::set_variety_from_path` details
(0x21ed7b0 does more: ConquerorsUnitTypes etc.).


## Ground effects, projectiles, detached actions

### 1. GroundEffect component

The component is created by `maybe_ClientInternalGroundEffectDescriptor::create_component`
(`0x2565a70`; 0xE0 bytes from pool `g_pool_ClientInternalGroundEffect` 0x4c08420)
-> ctor `Game::Components::GroundEffect::GroundEffect` (`0x20cc4a0`).
Vtables (this build): `GroundEffect::vftable` `0x3a6f7f8`,
`ClientInternalGroundEffect::vftable` `0x3abd988`. GetName (slot 14, `0x20c7060`)
returns "GroundEffect" (confirmed). The vtables in entities.md (0x3a70000 / 0x3abc788) are
from an older build.

Fields are known from `read_state` (`0x20ce2d0`, mirrored by `write_state`
`0x20cdeb0`), `update` (`0x20cc820`), `contains_location` (`0x20cea90`),
`scaled_size` (`0x20cce50`) and `render_param_GroundEffectShape` (`0x1926fc0`).
All are confirmed from code unless marked otherwise.

| Off | Type | Meaning |
|---|---|---|
| +0x08 | GameObject* | owner (the ground effect entity) |
| +0x18 | vtable | secondary |
| +0x20 | GroundEffectDescriptor* | `.ot` section (`+0x10` kind: 2 = special terrain-marking kind; `+0x14` component index of an Animated child) |
| +0x28 | growth1 {i32 rate, i32 percent, f32 duration (= percent/rate), f32 elapsed} | radius growth; factor = lerp(1, max(0,(percent+100)/100), elapsed/duration) (`growth_factor` 0x20c70b0) |
| +0x38 | growth2 {same} + IVec2 at +0x48, set-once flag +0x50 | second growth |
| +0x51 | u8 | state flag bit6 (unknown) |
| +0x58 | GroundEffects Row* | from `read_full`: u16 row index into GroundEffects.dat |
| +0x60 | Resource* | GroundEffects.dat resource |
| +0x68 | i32 | **radius**, grid cells (u8 on the wire) |
| +0x6C | i32 | **inner radius** (ring), grid cells, not scaled by growth |
| +0x70 | i32 | **length** (rectangle), grid cells, scaled by growth |
| +0x74 | u16 | **sector angle**, degrees (0 or >= 360 = full) |
| +0x78 | f32 | time rate (default 1.0) |
| +0x7C | f32 | **time left**, seconds (guess on the unit: `-= dt*rate` each frame). `+inf` (0x7F800000) = no expiry |
| +0x80 | u8 | **ended** (set by `end` 0x20cd000; `update` returns early) |
| +0x81 | u8 | fading (time left <= +0x84; the row's EndEffect plays) |
| +0x82 | u8 | default 1, wire hi-bit0; the world's checks need it set ("active", guess) |
| +0x84 | f32 | fade-out time |
| +0x8A/+0x8C | u16/i32 | animation state (from `read_full`) |
| +0x90 | u8 | registered in world+0x198 |
| +0x91 | u8 | wire hi-bit1 (unknown; tested with type 50) |
| +0xA0, +0xA8..+0xB8, +0xC0 | | effect/animation bookkeeping |
| +0xC8..+0xD8 | vector | ClientInternal only |

**Size in world units** = `scaled_size(base) * 250/23`, where
`scaled_size(base) = (int)(base * growth_factor(+0x28) * growth_factor(+0x38))`.
Callers pass `+0x68` (radius) or `+0x70` (length). The visual scale on Positioned
(`+0x474..`) is set to `radius / GroundEffects.row+0x28` (f32 art radius)
(`update_visual_scale` 0x20cd760).

**Shape** (`contains_location(this, IVec2 grid, f32 tolerance)`, centre =
Positioned grid `+0x44C`, orientation = Positioned `+0x454`):
- inner == 0 && length == 0: a circle of radius R. When `+0x74` > 0, a sector of that
  many degrees centred on the orientation.
- inner != 0: a ring from inner to R (with the same sector rule). The shader parameter
  confirms it: `GroundEffectShape = (angle/360, 1 - inner/R, 0)`.
- length != 0: a rectangle of R across, L along the orientation (the exact
  extents, half or full, are a guess).

**World list**: `GroundEffect::register_with_world` (`0x20cf630`) pushes a weak
ref (`{GameObject*}`, 8 bytes, null once destroyed) into **world+0x198/+0x1A0**
(vector) for GroundEffectTypes indices {0,1,7,15,27,37,40,43,47,50} only
(`is_world_tracked_type` 0x20cf390). `world_remove_ground_effect` (`0x21a1020`)
removes it. These are the types the client's own logic consults (e.g.
`0x1dbb700`/`0x1dbbae0` test type 1 with `!ended && +0x82` against a radius, and
type 27 checks a StateMachine `on_fire`, i.e. flammable ground).
It is a subset, so the overlay should use the entity maps instead.

#### GroundEffects.dat (row 237 bytes; `Loaders::GroundEffects::resolve_rows` 0x29aaae0)

Offsets confirmed by the fixups. Names are from dat-schema `poe2/_Core.gql` (they match in order and type).

| Off | Field |
|---|---|
| +0x00 | GroundEffectTypesKey (handle {Row*, Resource*}) |
| +0x10 / +0x14 | i32, i32 (part of the loader's secondary index key) |
| +0x18 | BuffVisual1 (BuffVisuals) |
| +0x28 | f32: art radius (used as the scale divisor; confirmed) |
| +0x2C | [i32] (count, ptr) |
| +0x3C | bool: scale z instead of xy (confirmed in update_visual_scale) |
| +0x3D | AOFile [string] |
| +0x4D | [string] (animation names; used by update) |
| +0x5D | EndEffect string |
| +0x65 | BuffVisual2 (BuffDefinitions) |
| +0x75, +0x85, +0x95, +0xA5 | MiscObjects handles |
| +0xB5..B7 | bools |
| +0xB8 | BuffVisual3 (BuffVisuals) |
| +0xC8 | BuffDefinitions handle (schema: "rid, all rows empty") |
| +0xD8..DA | bools (+0xD9 tested in on_expired) |
| +0xDB | Animation (MiscAnimated) |
| +0xEB, +0xEC | bools (+0xEC tested in vfunc +0x100) |

#### GroundEffectTypes.dat (row 0x40; `Loaders::GroundEffectTypes::resolve_rows` 0x28bc3f0)

Confirmed: +0x00 Id (wchar*), +0x08 i32, +0x0C f32, +0x10 Stat (Stats),
+0x20 BuffDefinition1, +0x30 BuffDefinition2 (schema: PoE 1 `_Core.gql`; poe2
does not redefine it). The client hard-codes row indices (0, 1, 7, 15, 27, 37, 40, 43, 47,
50, 54 as "none"), so the indices are stable within a build, but their Ids are not
known statically. Read them live.

#### Harmful or not

- The kind: the type Id (e.g. burning/chilled/caustic ground). The effect is the type's
  BuffDefinitions (+0x20/+0x30): the debuff applied to those standing in it.
- Friend or foe: the ground effect entity's Positioned team
  (`+0x1E0 & 0x7FFF`). When the entity has a source object (`go+0xC8`), the
  game's own Positioned dump takes the team from the source's Positioned instead
  (`Positioned::Dump` 0x20edd30, `maybe_Game::Components::Positioned::get_team` 0x20edb40).
  Hostile = team differs from the local player's (guess, check live).

### 2. Projectiles

- `Game::Components::Projectile::vftable` `0x3a78278` and
  `Game::Components::ClientProjectile::vftable` `0x3933b38`: **confirmed** (slot 14
  returns "Projectile"; creators allocate from pools named "Projectile" /
  "ClientProjectile", `0x20f84e0` / `0x1988230`). They were `maybe_` and are renamed.
- Component layout: +0x08 owner, +0x18 descriptor, +0x20 u8 delete_on_sleep;
  ClientProjectile +0x28 f32 last world z. No position, velocity or lifetime here.
  Descriptor (`.ot` "Projectile" section): +0x58/+0x70/+0x88 event lists
  `on_explode_hit_object`, `on_explode_hit_terrain`, `on_chain`; +0xA0 `delete_on_sleep`.
- The entity: `Actions::ActionProjectile::create_projectile_object` (`0x1d07570`)
  makes a **client-made** GameObject (helper `0x1c0d3d0`, Action base: not renamed)
  whose type resource is the Projectiles row Id (action+0x578 = Projectiles handle),
  sets the Positioned team to the caster's (source's if any), and sets
  `Positioned+0x1F8` (object size) = `Projectiles.CollisionRadius`. Client-made
  GameObjects go through `entity_manager_add` (`0x2199ff0` from the ctor), so
  **projectiles are in the entity maps** with ids `>= 0x40000000` (confirmed
  from code; check live).
- Metadata path: `Metadata/Projectiles/<Name>` (Projectiles.Id is the `.ot`
  path; hundreds of such literals in the binary: `FireMortar`, `CausticMortar`,
  `BoneMortar`, `TarMortar`, `DeceleratingProjectile...`, ...).
- Motion: the action keeps the projectile at **action+0x510**
  (`maybe_Actions::ActionProjectile::SetProjectile`, vfunc +0xB78). The per-projectile action
  is a clone of the firing action (e.g. the FireRain lambda at `0x1d07190`:
  create object, `clone_action`, SetProjectile on the clone). Movement is
  `ActionProjectile::StartMovingProjectile` (`0x1cf7610`) / `MoveProjectile`
  (`0x1cfad50`), which drive the projectile's Positioned (`Positioned::MoveTo`
  `0x20f30b0`, plus `0x20f4010`). For a reader: position = Positioned world
  `+0x4B4/+0x4B8` (grid `+0x44C`), speed `Positioned+0x294` (non-zero while
  moving; guess that it is the speed), destination Positioned `+0x244..+0x24C`
  (Dump prints `+0x248` or `+0x24C/+0x244` depending on the flags at `+0x235/+0x236`; guess).
  Velocity from frame-to-frame deltas is the robust fallback.
- `Projectiles.dat` (row 368 B; `Loaders::Projectiles::resolve_rows` 0x2a35540;
  confirmed against poe2 schema): +0x00 Id, +0x08 AOFiles, +0x18 LoopAnimationIds,
  +0x28 ImpactAnimationIds, **+0x38 ProjectileSpeed i32**, +0x3C UseTargetLocation,
  **+0x3D CollisionRadius i32**, +0x43 InheritsFrom, +0x4B MiscAnimated,
  +0x5B CollisionCandidateRadius, +0xCD InheritOwnerVisualScale (confirmed used),
  +0x106 DamageEffect1 (98-B rows), +0x137 BounceOverride (43-B rows), ... A row is found
  by the entity's path (`dat_id_index_find` on the Id).

### 3. Delayed and detached danger

- **Detached actions**: `Game::Components::Actor::DetachedActionFinished`
  (`0x2214bc0`, Actor vfunc +0x120; confirmed by its error string) erases from
  **Actor+0x280/+0x288** (`vector<Action*>`, capacity +0x290).
  `maybe_Game::Components::Actor::AddDetachedAction` (`0x2226a60`) pushes there,
  rebinds the action's context (+0xF0 = actor+0x268) and +0x160/+0x168 = actor.
  Six callers, all of them classes that clone themselves (`Actions::clone_action`): StormCloud,
  SolarOrb, Firewall, AwakenedForest, `0x1c267d0`, `0x1ed1df0`. The Actor is
  the one of `maybe_Skills::ActiveSkillInstance::get_detached_host` (`0x2294840`:
  entity id at ASI+0xC8, weak cache ASI+0xD0), or the caster's when there is none.
  `Volcano::CreateVolcanoDetachedAction` (0x1f44b50, vfunc +0xBD0),
  `IceVolcanoFragment::...` (0x1d3cb00), `RectangleMortarWithRotatingOrbs::StartDetached`
  (0x1e5a360), `ShieldWaves::StartDetachedAction` (0x203c330),
  `DeathFromAboveClient::OnDetachedActionFinished` (0x1664460) are the class hooks.
  A reader iterates each monster Actor's `+0x280..+0x288` and reads each Action's
  type key (+0x120) and target location (+0x178; +0x180 is the origin when flags +0x158 & 0x2000).
- **Mortars**: `Actions::MonsterMortar::create` builds on `GenericProjectileSpell`
  (`0x1cec330`, embeds ActionProjectile at +0x4F8). The shell is a projectile entity
  (`Metadata/Projectiles/*Mortar*`). The landing point is the action's target location.
  Its time is the projectile's flight; the ballistic state is in the ActionProjectile
  (`ApplyForceToBallistic` 0x1d08f80, `DoBallisticBounce` 0x1cffa20).
- **Hazards**: `Actions::Components::HazardComponent` (a sub-object of an Action:
  +0x10 Action*, **+0x28 weak ref to the hazard GameObject**, +0x30 its
  AnimationController, +0x58 f32 delay, +0x11C/+0x120 f32 timings, +0x130
  count, +0x164 trigger reason). `maybe_...::SpawnHazard` (0x1ec9de0, with
  RemoveExcessHazard inlined) sets the hazard object's Positioned team to the
  performer's and hooks its **ProximityTrigger** component.
  `TriggerHazardInternal` (0x1eca690) fires it. So a hazard is an entity with
  `ProximityTrigger` (strings: SetProximityTriggerRadius / RectWidth / RectHeight /
  LineEnd / CentreOffset: its trigger shapes; layout not traced).
- **Ground lasers**: `Actions::SingleGroundLaser::FrameMove` (named in the
  database) shows the action fields: +0x4F8 SingleGroundLaser row, +0x52C active,
  +0x51C 0.1 s tick timer, +0x520/+0x528 pulse timer/interval, +0x534 remaining
  time (counts down by dt; at <= 0 the action ends), target `action+0x178`.
  It lives as the monster's current or detached action.
- **Beams**: `Game::Components::Beam` (vtable 0x3a71c20, GetName "Beam");
  ClientBeam (0x392ade8, pool 0x4be0260) has four vec3 at +0x68..+0x98
  (endpoints, guess); +0x20/+0x30 look like weak refs to the end objects (guess).
  Beam entity types: `Metadata/Effects/BeamEffect`, `SleepableBeamEffect`,
  `ServerBeamEffect`, `SleepableServerBeamEffect`.

### 4. Metadata families (for cheap filtering)

- Projectiles: `Metadata/Projectiles/` (confirmed: Projectiles.Id = `.ot` path).
- Effects: base types `Metadata/Effects/Effect`, `PermanentEffect`,
  `SleepableEffect`, `ServerEffect`, `SleepableServerEffect`,
  `PermanentServerEffect`, `ServerResumingEffect`, `PermanentServerResumingEffect`,
  plus the beam ones above. Ground effects are most likely under `Metadata/Effects/...`
  (guess; their `.ot` paths are not in the exe).
- Recommended: test the component, not the path. Use `GroundEffect`, `Projectile`,
  `ProximityTrigger` and `Beam` through the type's name map (one hash lookup), with an
  optional prefilter on the `Metadata/Effects/` and `Metadata/Projectiles/` prefixes.

### What the overlay reads, step by step

1. For each entity in map A (world+0x740+0x10), skip `go+0x8C` bit0.
2. Ground effect: `ge = get_component(go, "GroundEffect")`. Skip it if `ge+0x80`
   (ended). Read `row = *(ge+0x58)`, `typeRow = *(row+0x00)`, `typeId = *(wchar**)typeRow`,
   and `typeIdx = (typeRow - *(*(row+0x08)+0x28))/0x40` (or read the Id). Then
   R = `ge+0x68`, inner `+0x6C`, L `+0x70`, angle `+0x74`, growth structs
   `+0x28`/`+0x38` -> `scaled_size`. Time left is `+0x7C` (inf = permanent). The centre is
   `Positioned(go+0x98)+0x4B4/+0x4B8`, the orientation `+0x454`, the team `+0x1E0 & 0x7FFF`
   (or the source's, `go+0xC8`).
3. Projectile: has the "Projectile" component, or its path starts with `Metadata/Projectiles/`.
   Read its position, team, size `+0x1F8` (= collision radius, grid) and
   speed/destination from Positioned. The Projectiles row comes from the path.
4. Monster: iterate `Actor+0x280..+0x288` (detached actions) beside `+0x250`
   (current action). Read action type key +0x120 and target location.
5. Hazards: entities with "ProximityTrigger" and a hostile team.

### Open points and what to log live

1. **Ground effect type Ids and teams**: log for every GroundEffect entity: path,
   id, team, typeIdx, typeId, R/inner/L/angle, scaled radius, time left, +0x82,
   +0x80, and `go+0xC8` (and its path). Fight burning/chilled/caustic-ground monsters.
   This settles the type names, whether the team separates monster ground from the player's own,
   and the R units (does the drawn circle match the art?).
2. **Projectiles in the maps**: log entities whose path starts with
   `Metadata/Projectiles/`: id (expect `>= 0x40000000`), which map, team,
   Positioned `+0x1F8`, `+0x294`, `+0x244..+0x24C` and position over 3 frames.
   This settles whether +0x294 is the speed (compare it with the per-frame displacement / dt) and which
   field is the destination.
3. **Detached actions**: log, for monsters within 100 cells, the size of
   `Actor+0x280..+0x288` and each action's type key. A Volcano or mortar
   monster should show entries while its effect lingers.
4. Whether a mortar's landing point is the action's `+0x180` (flag 0x2000) or
   the projectile's Positioned destination: log both for a mortar monster.
5. ProximityTrigger layout (radius/rect/line per trigger, entries of 216 bytes
   at component+0x158..+0x160) was not traced.
6. GroundEffect `+0x82` / `+0x91` meanings, and the rectangle's exact extents.
