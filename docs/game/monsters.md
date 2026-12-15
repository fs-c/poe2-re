# Monsters: what they do, how dangerous they are, what is on the ground

Names are the database's (re/symbols.json), types and fields re/types.h's; neither the
addresses nor the offsets are repeated here. "confirmed" = unambiguous from the code;
"guess" = inferred; **confirmed live [build]** = read in the running game.

What the auto-player (and the map) needs from here is what a player knows by
instinct:

- that a monster is starting an attack, which one, where it will land and
  **when** (the telegraph);
- how dangerous a monster is and how far it reaches (static knowledge);
- which ground is dangerous right now (ground effects, projectiles, delayed
  hits).

All of it is in the client: monsters' actions are simulated client-side as the
same C++ action classes the player's skills use, with their geometry and their
animations' event times. Most of this was established from code, then checked
live with a temporary probe (`src/game/action_probe.cpp`, in commit 3f1f074;
"Checked live" below). How to reach an entity, its components and the player is
in [README.md](README.md) "How to reach things".

## Actions

Every skill behaviour is a class derived from `Actions::Action` (`re/types.h`
`Action`; `Actions::Action::vftable`, 245 slots), registered at static init by
name with `Actions::register_action_type`. About 1120 registrations: player
skills, monster skills, and generic, data-driven classes that monsters share
(`Melee`, `GeometryAttack`, `GeometrySpell`, `GeometryTrigger`,
`GeometryProjectiles`, `EffectDrivenAttack/Spell`, `MonsterMortar`,
`MonsterProjectileSpell`, `GroundSlam`, `LeapSlam`, `TableCharge`,
`DonutCircle`, `SingleGroundLaser`, `TriggerBeam`, ...). A factory's `create`
allocates the class and runs its base constructors down to
`Actions::Action::Action`; `Actions::create_action` finds the factory in
`Actions::action_type_registry` by type key and a variant byte (1 when
`maybe_Actions::get_performer_weapon_kind` says 14 or 81, guess: a bow or
crossbow wielder, which is why `Melee` has two classes).

**The action type key** (`Action.skill_id`, also `ActiveSkillInstance.skill_id`
and the ActionTypes.dat row's key) is a hash of the registered name:

```
h = 0; for c in name: h = (c ^ (h * 16777619)) mod 2^32
key = (h ^ (h >> 16)) & 0xFFFF
```

`"Move"` gives 0x2909 (actions.md). **confirmed live [0x6b1d2c23]**: the
player's dodge logged key 0xED4C with vtable `Actions::DodgeRoll::vftable`, and
`"DodgeRoll"` hashes to 0xED4C. An animation event's name hash is the same hash
with 0x8000 set ("Timing"). Names for keys come from ActionTypes.dat (the
registered name and the key); a skill reaches its row through
`ActiveSkillsRow.action_type`.

`tools/ida/mechanical.py action_types` names, per registration,
`Actions::<Name>::create`, `::clone`, `::on_skill_added` and `::vftable`
(`_variant1/2` for a variant-only registration); each `create`'s comment gives
the object size and base constructor. Two pairs are one class each:
GeometryAttack (0xD9BD) / GeometrySpell (0xCCF6), one factory whose
constructor picks the key by a flag of the skill (`Actions::GeometryAttack::vftable`);
and GeometryProjectiles (0x9503) / GeometryProjectilesAttack (0x4BC1)
(`Actions::GeometryProjectiles::vftable`). The base constructors shared by many
classes: `maybe_actions_construct_generic_base` (about 500 creates),
`Actions::MeleeAttackAction::MeleeAttackAction` (Melee, GenericMelee, the
player's strikes), `Actions::GenericProjectileSpell::GenericProjectileSpell`
(mortars, monster projectiles, the ranged `Melee_variant2`),
`maybe_actions_construct_slam_base`.

### The skill behind an action, and its table row

```
Action.skill -> ActiveSkillInstance
  .granted_effect -> GrantedEffectsPerLevelRow (not a GrantedEffects row)
    .granted_effect -> GrantedEffectsRow (id, skill_id)
      .active_skill -> ActiveSkillsRow (id, displayed_name, skill_types)
        .action_type -> ActionTypes row (the class name)
ActiveSkillInstance.stats -> the skill's resolved stats (data.md "Containers")
```

**One mechanism reaches almost every per-class table: skill stat 5863.**
`Skills::add_implicit_skill_stats` turns `GrantedEffectsRow.skill_id` into stat
5863 (and declares stats 17077 and 17080 for geometry skills). Each class's
constructor reads stat 5863 through `Actions::Action::get_stats` and looks it up
as the i32 Id of its table (`dat_row_handle_by_int_id`): GeometryAttack
(`GeometryAttackAction.row`), GeometryTrigger, MonsterMortar,
GeometryProjectiles, MonsterProjectileSpell, MonsterProjectileAttack,
SingleGroundLaser, TriggerBeam, ExpandingPulse, EffectDrivenSkill, TableCharge,
SpawnObject, MoveDaemon, AegisVariations, AddBuffToTargetVarieties,
SuicideExplosion, MonsterShapeshift, ExecuteGEAL (every function containing
`mov edx, 5863`). **A reader needs no stat names**: take
`GrantedEffectsRow.skill_id` and find the row with that Id in the class's table.
The tables' columns the code was not checked against are noted on their
loaders (`Loaders::<Table>::<Table>`).

An action's stats: `Actions::Action::get_stats` takes the action's override
stack (`Action.stat_overrides_begin`) first, else
`Skills::ActiveSkillInstance::get_stat_container` for `Action.stat_set` (0 =
`ActiveSkillInstance.stats`, n = the n-th additional set); read a container as
data.md says (`Skills::ActiveSkillInstance::get_stat` does exactly that).

### The base class's flow

`Actions::Action::OnStartAction` starts it, `Actions::Action::FrameMove` runs it
every frame (advancing `Action.active_time`, turning the performer, ending it
at `maybe_Actions::Action::get_max_duration`), the animation's events arrive in
`Actions::Action::OnStandardEvent`, which sends "contact" to
`Actions::Action::OnContact` (the hit), and the action completes at the point
`maybe_Actions::Action::pick_completion_point` chose (`Action.completion_point`).
Actions without a contact event (instant, animation-less) synthesise one
(`maybe_Actions::Action::trigger_contact`). Unnamed slots worth knowing: 53 sets
"may end now", 147/150/160 are `DeserialiseFromCloning`,
`DeserialiseForClientResume` and `DeserialiseActionUpdate` (empty on the base;
packet 0x334 calls 160), 183 reads a contact event's offset.

How the base slots were found: take each lambda's typeinfo (string
`.?AV<lambda..>@..@<Class>@Actions@@`), find its `target_type` function, then the
`_Func_impl` vtable, then the function that stores that vtable: that is the
method; look up its slot in the derived class's vtable, and the same slot of the
base vtable is the base method.

## A monster's action, start to hit

```
server: world packet 0x1DA (StartActionPacket: skill key, target entity, target
        and performer grid, action id, flags; no timing)
 -> Game::ClientGameWorld::on_world_packet -> Game::Components::Actor::handle_packet
 -> Skills::ActiveSkillManager::CreateAction -> Actions::create_action
 -> maybe_Game::Components::Actor::queue_action: Actor.queued_action, then
    maybe_Game::Components::Actor::update_actions makes it Actor.current_action
 -> the action plays its animation on the performer's AnimationController;
    the animation's "contact" event is the hit (Actions::Action::OnContact)
 -> delayed hits (GeometryAttack with a delay, Volcano, Firewall, ...) are
    clones on the performer's detached list (Actor.detached_actions_begin)
```

The other action packets (destroy, retarget, finish channelling, action
updates) are in `Game::Components::Actor::handle_packet`'s comment.

**No duration or attack speed travels in 0x1DA.** The speed is applied when the
client plays the animation: `maybe_Game::Components::Actor::play_animation`
gets a requested duration, `maybe_Game::Components::Actor::choose_variant_and_speed`
turns it into `speed = length / duration`, and it ends up in
`CurrentAnimation.speed`. The track speed is also what the game scales delays by
(`maybe_Actions::GeometryAttackBase::get_animation_speed`:
`AnimationController.global_speed * CurrentAnimation.speed`), so reading it is
enough whatever sets it. Not traced: which stats the action computes the
duration from (`maybe_Actions::DoNothing::OnStartAction` passes none).

## Timing

The performer's `AnimationController` is `Actor.animation_controller` (set by
`maybe_Game::Components::Actor::link_animation_controller` from the Animated
component's object, `Actor.animated_object`). Its main track is
`AnimationController.track`, a `CurrentAnimation`; extra layers are in
`AnimationController.layers`, and an action whose `Action.layer` says so plays
on layer 10 (`Actions::Action::get_current_animation`).

Per frame (`maybe_Animation::CurrentAnimation::advance`):
`position = min(position + dt * speed * G, end - start)`, where `G =
AnimationController.global_speed`, or 1 when `CurrentAnimation.ignore_global_speed`
is set; every event whose `time <= position` fires, in order.

The events are parsed in memory (no file reads): `AnimationMetadata.events_begin`
holds, per animation index, the `AnimationEvent*`s sorted by time
(`maybe_Animation::AnimationMetadata::find_event`). They stay alive while the
track plays (`CurrentAnimation.meta_handle`), so reading them is safe. An
event's `hash` is `h16(name) | 0x8000`, `h16` the action type hash. Known:

| Hash | Name |
|---|---|
| 0x9B8D | contact |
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

Most events on monster animations have no name hash: they are sound / effect /
attached-object events (`maybe_Animation::SoundEvent::vftable` etc.); the named
gameplay events (`contact`, `footstep`, `start_target_update`,
`start_collidable`) are `maybe_Animation::NamedEvent::vftable`.

### When: time until contact

The game computes it itself, `Actions::Action::get_time_until_contact`
(confirmed from code):

```
track = the action's CurrentAnimation (main track, or layer 10)
ev    = the event of track.index with hash 0xFBBD, else 0x9B8D ("contact")
t     = ev.time > track.position ? (ev.time - track.position) / track.speed : 0
```

The game leaves the global multiplier out; to be exact, divide by `speed * G`
(G is normally 1). `Actions::Action::get_time_until_cancellable` gives the time
until the animation ends or cancelling unlocks: `(end - start - position) /
speed`. Total animation time is `(end - start) / (speed * G)`, progress
`position / (end - start)`.

**confirmed live [0x6b1d2c23]: it is exact.** For every skill whose animation
has a `contact` event (projectiles, geometry, TetheringArrow, summons) the
observed contact came 0..35 ms (one frame) after the predicted time, taken at
the start of the action. Outliers (+0.25..0.45 s) were actions held back (stun,
a stance change). Melee animations have no `contact` event ("Melee").

### Scripted events

Many big wind-ups are **an action with no hit of its own**: EmptyActionAttack /
EmptyActionSpell (`Actions::EmptyActionAttack::vftable`, the generic base with
a few slots; its `maybe_Actions::GenericActionBase::OnStandardEvent` triggers
nothing) play an animation whose **named events** (`slam1`, `slam2`, `left`,
`right`, ...) start the actions that hit. Seen with the old probe [0x6b1d2c23]
(every case it logged): the Salt Golem's `EAASaltGolemFallingRocks` (3.5 s; at
each `slam1` / `slam2` a `GTSaltGolemFallingRocks` GeometryTrigger and a
`GASaltGolemFallingRock` clone with a 3.6 s delay appeared on its detached
list, in the event's frame, the track speed taken into account) and the Sabre
Spider's `EAAHarvestSpiderLacerate` (at `right` and `left`,
`GASabreSpiderLacerateRight/Left` clones with a 0.087 s delay; the player was
hit at the second). So the events' times are the hits', known from the
action's start; the shape only once the hitting action exists.

How an event reaches them (confirmed from code [0x6b1e2cdf]): the tail of
`Actions::Action::OnStandardEvent` hashes `"on_event_" + the event's name`
(`maybe_type_id_hash`, seed 0) and passes it to
`maybe_Actions::Action::run_event_handlers` with the action's handler set
(`Action.event_handlers`, re/types.h `EventHandlerSet`): the handlers stored
under that hash (`maybe_EventHandlerSet::find`), else in the parent's
(`maybe_EventHandlerSet::find_up_chain`), whose first is the action's
`ActiveSkillInstance`. The sets are filled from a descriptor's keys:
`maybe_skill_handlers_parse_key` takes `skill_<GrantedEffects Id>` as one
skill's handlers, `maybe_parse_event_handler_key` the handler keys
(`on_event_*`, `on_animation_event_*`, `on_start_action`, `on_end_action`,
`projectile_on_event_*`, ...); which descriptor owns them (guess: the monster's
object type) and what a handler does (which skill it starts) are not decoded.

The overlay times such an action by its next event that has handlers (as the
game looks them up), drawn as a line to its aim, and logs once per monster and
skill which of its events have them (`scripted_events`). **To confirm live**:
that the handled events are the hits' (not footsteps, sounds), and that the
chain is read right (`handler_sets` gives each set's size).

Where it lands, before contact: a ground-targeted action at `Action.target_grid`;
an entity-targeted one at its target's Positioned grid (`Action.target_entity`;
the client turns toward it each frame); the origin is `Action.location` when
`Action.flags & 0x2000`, else the performer. The shape comes from the class
("Where and what shape").

## Where and what shape

### Geometry attacks

GeometryAttack / GeometrySpell (`GeometryAttackAction`) keep their
GeometryAttack.dat row (`GeometryAttackRow`): the shape (1 circle, 2 cone,
3 rectangle, 4 cone with length, 5 triangle), the delay, the duration, the cone
angle. Sizes come from the skill's stats, in grid cells (world = grid × 250/23):

- radius: `Actions::GeometryAttackBase::get_radius` = stat 17077, else the
  distance from origin to target (`get_base_radius`), scaled by the area of
  effect (`maybe_Actions::Action::get_area_radius`) when
  `GeometryAttackRow.area_scales_size`, else by the performer's size;
- length: `get_length`, stat 17080; width: `get_width`; cone angle:
  `get_cone_angle`, stat 6420 + `GeometryAttackRow.cone_angle` degrees (≤ 0 = a
  full circle); the triangle uses `maybe_Actions::GeometryAttackBase::get_triangle_width`.

The hit (`Actions::GeometryAttackBase::GenerateCallback`): a circle at the
origin, a sector along `GeometryTargetData.vector`, a rectangle from the origin
along it, a sector with length, or a triangle; an expanding/sweeping hit tests a
ring (`GetCirclePushAreaTest_lambda_1`).

**Timeline** (`maybe_Actions::GeometryAttackBase::OnContact`, at the contact
event): it plays the telegraph effect (`PlayEffectInternal`, a client
`Metadata/Effects/Effect` object kept at `GeometryAttackAction.effect_object`,
scaled to the size but carrying neither shape nor time), then hits at once
(`maybe_Actions::GeometryAttackBase::DoHit`) when there is no delay or duration, else **clones itself and
detaches the clone** (`Actions::Action::detach`) onto the performer's detached
list. The clone (`is_delayed_clone`) holds where (`hit`) and when
(confirmed from code: `Actions::GeometryAttackBase::channel_frame_move`, the
clone's step from `Actions::GeometryAttack::FrameMove`): it first waits
`GeometryAttackAction.duration` (counted down, nothing else meanwhile), then
counts down `GeometryAttackAction.delay`, hitting every `tick` and as it
reaches 0, each object once (a sweep or a growing area over that period);
then it ends (unless `expanding`: one hit after the wait). So the first hit
comes when `duration` reaches 0.

Where it lands is `maybe_Actions::GeometryAttackBase::GetTargetData`'s, at
contact: the centre, and a direction from a "from" point to a "to" point,
each a kind of point named by the row (`GeometryAttackRow.centre_kind`,
`.from_kind`, `.to_kind`; `CalculateCentrePosition`, `CalculateFromDirection`,
`CalculateToDirection`, confirmed from code): 2 self (the centre: the
owner's cell; from / to: `Action.location` when `flags & 0x2000`, else the
performer's), 4 the target cell kept at the start
(`Actions::GeometryAttackBase::OnStartAction` keeps the origin and
`Action.target_grid`), 5 the target entity's cell now, 11 the owner's
current action's `target_grid`, 12 the location or the performer; 3 and 10
the "contact" event's offset (`AnimationEvent.contact_offset`) and second
offset (`.second_offset`, unused when all zero) from the owner, moved as the
location or the performer is from the owner (`maybe_Actions::place_event_offset`,
`maybe_Actions::event_second_offset`); 6 adds the terrain's offset (not read
by the overlay); 1, 7, 8, 9 log "not implemented".

An offset is placed as `maybe_Positioned::place_offset` does (confirmed from
code): x negated when the owner is flipped (`Positioned.flags` bit 5); times
the animation's scale (`AnimationController.descriptor`'s) when the event's
`type` is 0; x and y times `Positioned.scale`'s x and y, then turned by
`Positioned.orientation` and scaled by the PositionedType's scale times
`scale`'s z, from the centre of the owner's cell; the cell it falls in. The
Chimera's slam, wind blast and frost breath (Chimeral Wetlands) are such
rows: the centre at the contact offset, the cone from the second offset to
it. A zero direction falls back to the performer's
facing; the row can add a random offset (`GeometryAttackRow.origin_offset`)
and a rotation (`.extra_rotation`, degrees). So a cast's shape is known from its start, before contact: the
overlay draws it there.

Where and how large, as the hit (`Actions::GeometryAttackBase::GenerateCallback`)
takes them: a circle about `hit.origin` (grid) of `get_radius`; a rectangle
from the origin along the direction, `get_length` (else the radius) by
`get_width`; a cone of `get_cone_angle` (its whole width, radians) about the
direction. The overlay calls these getters once per clone (they read the
skill's stats; the area-of-effect maths is `maybe_Actions::Action::get_area_radius_percent`'s).
**confirmed live [0x6b1e2cdf]** that these clones are what the monsters' delayed hits are: Sandswept
Marsh's mortar impacts (`GSRottingRamGiantVomitImpact`, `GSDredgeMortarImpact`)
and the "burning ground on death" modifier's explosion
(`GSMonsterModBurningGroundNovaOnDeath`, cast by
`Metadata/Monsters/MonsterMods/GroundOnDeath/BurningGroundDaemon`), each a
GeometrySpell clone on its caster's detached list; the mortar shell before it
is a detached `MonsterProjectileSpell` (0x8227).

### Melee

**Melee animations have no `contact` event**: a swing's hit comes from the
**damage patterns** of the animation controller file (`melee_data.damage_patterns`,
parsed in memory by `maybe_Animation::AnimationMetadata::parse_animation` and
`Animation::MeleeData::DamagePattern::parse`), kept per animation index in
`AnimationMetadata.melee_begin` (`MeleePatternEntry`, a vector of
`DamagePattern`; `Animation::AnimationMetadata::melee_patterns_for`). Only Melee
actions' animations have an entry. A pattern is a shape (Cone, Rectangle,
Circle, Hourglass, Crescent) with width, length, angle and a damage window:
its key frames' x are **fractions of the animation** (confirmed from code:
`maybe_Animation::AnimationMetadata::subdivide_animation` keeps a parent's
pattern for a sub-animation when its keys lie in `[start/length, end/length]`
and remaps them by `(x - start/length) * length/sublength`). So:

```
melee contact = track start + first key frame x * (end - start)
```

The running action predicts the hit itself
(`Actions::MeleeAttackAction::on_damage_pattern_predict` /
`start_damage_pattern` -> `Actions::MeleeAttackAction::PredictDamage`, one
`PredictSwing*` per shape, sizes scaled by
`maybe_Actions::MeleeAttackAction::scale_pattern_size`); where the running action
keeps the pattern it is swinging was not looked for, since the animation's
patterns are enough.

**Where a swing points is set as it starts**, not as it lands (confirmed from
code): `Actions::MeleeAttackAction::init_swing` (from `OnStartAction`) sets
`MeleeAttackAction.swing` (`SwingInfo`): `origin` the performer's cell,
`direction` towards `Action.target_grid` (or the performer's facing). The hits
(`PushSwingConeInternal` and the other `PushSwing*`) lay the pattern from
`SwingInfo.origin` along `SwingInfo.direction`, so a target that moves away
during the wind-up is no longer where the swing points. Only a pattern that
defers its prediction (`DamagePattern.defer_damage_prediction`, or skill stat
9033) sets both again as its window starts
(`Actions::MeleeAttackAction::start_damage_pattern`). The overlay reads
`SwingInfo` every frame, which follows both. Seen: the Mud Burrower boss's
cleave (`MeleeMudBurrowerLeftCleave`), drawn towards the player as it moved,
while the hit stayed where it started.

### Other classes

- **DonutCircle**: `Actions::DonutCircle::OnStartAction` clones and detaches
  itself; its effect (`maybe_Actions::DonutCircle::spawn_effect`) has a
  hard-coded radius of 26 cells × area% / 100, and its hits come from that
  effect's events (not decoded).
- **GeometryTrigger** (`Actions::GeometryTrigger::Trigger`): detaches onto
  the caster's detached list and keeps a ground marker object (the row's
  GroundMarker, a telegraph) until it fires: `maybe_Actions::GeometryTrigger::on_hit`
  (the virtual `maybe_Actions::GeometryAttackBase::DoHit` calls) triggers its
  geometry spell, whose delayed clones then show as geometry attacks, and
  ends the marker. When it fires (the row's timing) is not decoded, so the
  cast before is not drawn.
- **SingleGroundLaser** (`Actions::SingleGroundLaser::FrameMove`), **TriggerBeam**,
  **ExpandingPulse**, the slams: row found as above, shapes not decoded.
- **MonsterMortar / MortarInCone / MonsterProjectile***: the row as above; where
  a shell lands is the projectile's business ("On the ground").
- **EffectDriven***: hits driven by events in the animation
  (`Actions::EffectDrivenSkillBase::OnEffectDrivenEvent`, `GenerateCallback`).

### Telegraphs

- GeometryAttack: the effect object above; shape and time are on the clone.
- **GenericSkillIndicator**: at skill add, a monster gets an indicator task per
  GenericSkillIndicator.dat row whose stat is set on its skill
  (`maybe_Game::Components::ClientActor::add_skill_indicator`,
  `maybe_GenericSkillIndicatorTask::GenericSkillIndicatorTask`). What then shows
  the indicator's MiscAnimated was **not found**.

## The monster itself

A monster's `Monster` component is tiny: `Monster.descriptor`, a
`MonsterDescriptor` shared by every monster of the type, holds the
**MonsterVarieties row** (`MonsterDescriptor.variety`), the level and
`is_boss`. The type resource is per (path, level): an entity's type path ends in
`@<level>`, parsed by `MonsterDescriptor::finalize`; the variety is found from
the path (`MonsterCreator::set_variety_from_path`).

What the variety (`MonsterVarietiesRow`) tells:

- **difficulty**: level, rarity (`ObjectMagicProperties.rarity`), `is_boss` /
  `boss_health_bar`, `damage_multiplier` / `life_multiplier`,
  `experience_multiplier`, its mods ("Monster-wide numbers");
- **reach and kind**: `max_attack_distance` ("maximum_attack_distance"),
  `behaviour` (`g_monster_behaviour_names`: 1 Melee, 2 KeepAtRangeProjectile,
  3 NoAI, 4 RangedAndMelee, 5 RangedWhileHasMana, 6 AIScript, 7 PietyEscape,
  8 WeaverBoss, 9 AlwaysTargetSelf, 10..21 boss scripts (Dominus, Atziri,
  Merveil, Daresso, Malachai, Rigwald, Shaper, Architect, ...), 22 FollowPath,
  23 Menagerie, 24 NPCFollower, 25 Escort, 26 AlwaysFlee, 27 BlightPath,
  28 BlightPathAIScript, 29 Formation, 30 PackFormation, 31 MetaMinion,
  32 MonkeyTreeTraversal, 33 MeleeCone, 34 BrequelPath), `tags`, and its
  skills (`granted_effects` -> GrantedEffects -> ActiveSkills, with their
  ActiveSkillTypes: Attack, Spell, Projectile, Area, Melee, Slam, ...), which
  needs no runtime state.

### Reach: maximum_attack_distance

The strings `maximum_attack_distance` / `minimum_attack_distance` are not
monster data: they are int keys of the item `Weapon` component's `.ot` section
(`WeaponDescriptor::parse_int`; confirmed: key strings, and the Weapon
finalize throws "Weapon component on an item that doesn't have a
WieldableClass").

A monster's reach is `MonsterVarietiesRow.max_attack_distance`. Used by
`maybe_object_in_reach_of`: reach = a stat (21802 or 21803) + the attacker's
`Positioned.object_size` + the other's size; for an attacker with a Monster
component also `max_attack_distance` + stat + its own size, the larger wins;
compared with the grid distance. So **`max_attack_distance` is in grid cells,
measured from the monster's edge** (confirmed: decompiled; the stats' names and
the callers' semantics, retaliation-like action code, are a guess).

### Its skills at runtime

The ClientActor's `ActiveSkillManager` (`maybe_ClientActor::get_skill_manager`;
re/types.h `ActiveSkillManager`, character.md) lists its
`ActiveSkillInstance`s; each reaches its rows as in "Actions". The skill's
stats are `ActiveSkillInstance.stats`, read as data.md says. Cooldowns
(`Skills::ActiveSkillManager::PutSkillOnCooldownInternal`,
`maybe_Skills::ActiveSkillCooldown::add_use`, `SkillCooldownUse`): whether the
server feeds monster cooldowns to the client is open.

### Monster-wide numbers

- Its stats: the Stats component's container (data.md); ids are Stats.dat row
  index + 1, resolve names from Stats.dat rather than hard-coding them. Ids the
  client tests on monsters (names not resolved): hostility 2370, 17634, 12266,
  5958; reach 21802/21803, 1467, 23564, 17997 (an angle, degrees), 20607,
  23186/23187; skill cooldown 9722, 3196, 10955, 16978; skill/level 1 (guess:
  `level`), 1142, 17700, 22723, 24823, 25024.
- Its mods: `ObjectMagicProperties.implicit_mods` and `.explicit_mods`, vectors
  of `ObjectMagicPropertiesMod` (each a Mods row, Id first). The explicit ones are
  built lazily: valid once `ObjectMagicProperties.pending_mods_impl` is null
  (`maybe_ObjectMagicProperties::build_pending_mods`; confirmed: the debug dump's
  "Implicit Mods: " / "Explicit Mods: ").

### Hostility

The game's own test, `Actions::Internal::IsEnemyChecker_GOLocBool::invoke`
(and `Actions::Internal::IsEnemyChecker_GOLoc::invoke`), confirmed via the `_Do_call` of the std::function
whose RTTI type is the checker. The target is an enemy when:

1. `GameObject.flags` bit 3 is set (meaning unknown; set on every monster live),
2. its stat 2370 is 0,
3. it has an Actor (objects without one are never enemies here),
4. its stat 17634 is set (an enemy whatever the team), else not when stat 12266
   is set, else the **team test**: the teams (`Game::Components::Positioned::get_team`,
   the root source object's `Positioned.team & 0x7FFF`) are not friendly in
   **`g_team_friendly_matrix`** (256 × 256 bits, `.rdata`),
5. and not when its NPC component says so or stat 5958 is set.

The static matrix: 0 ↔ {0, 120-127}; 1 ↔ {1, 128-255}; n in 2..119 ↔ {n,
120-125}; 120-125 ↔ nearly all but 1; 126/127 ↔ {0, 120-125, self}; 128..255 ↔
{1, self}. guess: 1 = the players' side (128+ its allies), 0 = monsters,
2..119 other factions. So the overlay's `team != player_team` is right for
monsters (0) against players (1), not in general (teams 2..119 are hostile to 1,
128..255 allied with it). A reader should take the matrix from the image
through an AOB of the code that reads it.

## Damage

How much a hit takes off the player. The client does not compute a monster's
hit: `Game::Components::Actor::ProcessDamagePackageInternal` applies a
damage package the server computed (knockback, effects), and
`Actions::MeleeAttackAction::PredictDamage` only predicts whom a swing hits.
But the client keeps every entity's and skill's stats, calculated ones
included (data.md "Calculated stats"), and has the game's formulas for
the hit chance and armour. The overlay's estimate (`src/game/damage.cpp`):

- **The hit**: the action's stats (its skill's stat set `Action.stat_set`;
  `Actions::Action::get_stats`; the override stack is not read). An attack's
  damage is calculated there: `main_hand_minimum_<type>_damage` /
  `main_hand_maximum_<type>_damage` for physical, fire, cold, lightning and
  chaos; crits `main_hand_critical_strike_chance` (1/100 %) and
  `main_hand_critical_hit_damage_bonus` (%). Seen live [0x6b1e2cdf]: a level
  39 monster's 86..128 physical is its level's base damage times
  `monster_base_relative_offensiveness` (125 %), ± `monster_base_damage_range`
  (20 %). **Spells hold no damage stats on the client** (a fireball, its
  impact, a mortar: flags, radius, projectile counts only): the server
  sends a skill's stats when it creates it (`maybe_read_skill_created`:
  {id, value} pairs into the skill's StatOverlays) and leaves spells'
  damage out; the client resolves no skill level itself
  (EffectivenessCostConstants is read by its loader only).
- **A spell's base damage**: the skill's data rows come in the same packet
  (`maybe_read_skill_level_ref`, `maybe_read_stat_set_level`) and the
  ActiveSkillInstance keeps them (`ActiveSkillInstance.stat_set_level`, the
  additional sets' at `.stat_set_levels_begin`): its
  GrantedEffectStatSetsPerLevel row (`Loaders::GrantedEffectStatSetsPerLevel`,
  180 bytes, its layout confirmed by the row fixup) holds the float stats
  (`spell_minimum_base_<type>_damage`, ...), their values and their values
  resolved at the row's level, and the additional stats with values. How
  the server scales those by the monster is **not confirmed**: the
  monster's calculated stats hold its level's reference damage
  (`character_sheet_reference_physical_damage` / `_elemental_` / `_chaos_`),
  `monster_base_relative_offensiveness` and `combined_elemental_damage_+%_final`
  (`non_player_minion_elemental_damage_+%_final_from_monster_level`). The
  overlay's candidate is the row's resolved damage as it stands, logged with
  those numbers (`hit_taken`'s `basis`) and not used as known; spells are
  taken as never evaded.
- **Hit chance** against the player: `maybe_stats_chance_to_hit_player`,
  1 − 0.95 × evasion / (evasion + 4 × accuracy), at least 1 − the maximum
  chance to evade (the calculators use it when the attacker has
  `display_hit_chance_estimates_against_player`; else
  `maybe_stats_chance_to_hit`, 1.25 × accuracy / (accuracy + 0.3 × evasion)).
  The cap's default is the game constant `DefaultMaxEvadeChancePercent`; the
  overlay reads the player's `maximum_chance_to_evade_%`.
- **Armour** (physical): `maybe_stats_armour_reduction`, armour / (armour +
  10 × the hit), at most `maximum_physical_damage_reduction_%`, minus the
  attacker's penalty stats (not read). Confirmed live by the monsters'
  `estimate_mitigated_main_hand_*_physical_damage` (86 → 59 and 128 → 98
  against 389 armour).
- **Resistances**: the player's `<type>_damage_resistance_%` (capped).
- Not counted yet: block, damage taken modifiers, penetration, the
  attacker's skill-specific "more" multipliers unless they show in its
  calculated stats, energy shield's order (life and energy shield are taken
  together).

`hit_taken` events check it live: for each monster's skill whose hit could
reach the player, what the player's life and energy shield lost from its
first hit until a moment after its last (its projectile's flight for a
projectile), hits whose windows overlap taken together (`hits`), beside the
estimate of one hit. The capture's `damage_stats` check dumps the stats
behind it: the player's, and the nearest hostile monsters' with each skill's
stat sets, by name.

## On the ground

### Ground effects

Ground effects are entities (in the entity maps) with a `GroundEffect`
component (`maybe_ClientInternalGroundEffectDescriptor::create_component`,
`Game::Components::GroundEffect::GroundEffect`; re/types.h `GroundEffect`). Its
fields are what `Game::Components::GroundEffect::read_state` reads from the server.

- **Kind**: `GroundEffect.row` -> `GroundEffectsRow.ground_effect_type` ->
  `GroundEffectTypesRow.id` (burning, chilled, caustic ground ...); the type's
  buff definitions are the debuff on those standing in it. The client
  hard-codes some type row indices, so those are stable within a build.
- **Shape** (`Game::Components::GroundEffect::contains_location`), around the entity's
  `Positioned` grid and orientation: no inner radius and no length = a circle
  (a sector of `angle` degrees when set); an inner radius = a ring from it to the
  radius (`render_param_GroundEffectShape` confirms: `(angle/360, 1 -
  inner/radius, 0)`); a length = a rectangle, radius across, length along the
  orientation (half or full extents: guess). Radius and length grow
  (`Game::Components::GroundEffect::scaled_size`, two `GroundEffectGrowth`s); world size = cells ×
  250/23. The visual scale is radius / `GroundEffectsRow.art_radius`.
- **Time**: `time_left` in seconds (+inf = permanent), `ended`, then a fade
  (`fading`).
- **Friend or foe**: the entity's `Positioned.team`, or its source's
  (`GameObject.source`), as `Game::Components::Positioned::Dump` takes it.

The world keeps its own list of some types (`Game::Components::GroundEffect::register_with_world`,
`is_world_tracked_type`, `world_remove_ground_effect`), a subset: use the entity
maps instead.

### Projectiles

`Game::Components::Projectile` / `ClientProjectile` (confirmed: GetName and
their pools) carry no position, velocity or lifetime. The entity is
**client-made** (`Actions::ActionProjectile::create_projectile_object` via
`maybe_Actions::Action::create_client_object`), so projectiles are in the entity
maps with ids `>= 0x40000000`; its type is the Projectiles row Id,
`Metadata/Projectiles/<Name>` (`FireMortar`, `CausticMortar`, `BoneMortar`,
`TarMortar`, `DeceleratingProjectile...`; `ProjectilesRow`); its team is the
caster's; its `Positioned.object_size` = `ProjectilesRow.collision_radius`.
Motion: the per-projectile action is a clone of the firing action, which keeps
the projectile (`maybe_Actions::ActionProjectile::SetProjectile`) and moves it
(`Actions::ActionProjectile::StartMovingProjectile` / `MoveProjectile` ->
`Game::Components::Positioned::MoveTo`). A reader takes the position from
Positioned, and the velocity from frame-to-frame deltas (Positioned's speed and
destination fields are guesses). Mortar shells are projectiles: the landing
point is the action's target, the time the flight (ballistic state in the
ActionProjectile: `ApplyForceToBallistic`, `DoBallisticBounce`).

How it moves (confirmed from code): `Actions::ActionProjectile::MoveProjectile`
moves the projectile (its GameObject, kept by the action) to a cell through
`Game::Components::Positioned::MoveTo`, which starts a movement segment
(`maybe_movement_start_segment`): `Positioned.move_speed`, `.move_length`
(grid) and `.move_time` (length / speed). The segment keeps its endpoints
per major axis (swapped when y is), so the overlay does not read them: it
takes the velocity from the positions the projectile moves to (only frames
where the game moved it), and logs the first projectile of each type an
area (`projectile`: the measured speed and position beside the segment's
speed, length, time, `move_elapsed` and `Positioned.destination`) so that
those fields can be confirmed live.

### Detached actions, hazards, lasers, beams

- **Detached actions** (Volcano, StormCloud, Firewall, SolarOrb, delayed
  geometry hits) live on an Actor's `detached_actions` vector
  (`maybe_Game::Components::Actor::AddDetachedAction`, `Actions::Action::detach`;
  removed by `Game::Components::Actor::DetachedActionFinished`): the caster's, or
  the skill's detached host (`maybe_Skills::ActiveSkillInstance::get_detached_host`).
  Class hooks: `Actions::Volcano::CreateVolcanoDetachedAction`,
  `Actions::IceVolcanoFragment::CreateIceVolcanoDetachedAction`,
  `Actions::RectangleMortarWithRotatingOrbs::StartDetached`,
  `Actions::ShieldWaves::StartDetachedAction`,
  `Actions::DeathFromAboveClient::OnDetachedActionFinished`. A reader walks each
  monster's list beside `Actor.current_action` and reads each action's type key
  and target.
- **Hazards**: `Actions::Components::HazardComponent` (re/types.h) spawns a
  hazard entity with the performer's team and hooks its **ProximityTrigger**
  (`maybe_Actions::Components::HazardComponent::SpawnHazard`,
`Actions::Components::HazardComponent::TriggerHazardInternal`); its trigger shapes
  (SetProximityTriggerRadius / RectWidth / RectHeight / LineEnd / CentreOffset)
  are not traced.
- **Ground lasers**: `Actions::SingleGroundLaser::FrameMove` (its comment has the
  timers); the monster's current or detached action.
- **Beams**: `Game::Components::Beam` / `ClientBeam` (endpoints a guess, on its
  vtable's comment), entity types `Metadata/Effects/BeamEffect` and its
  sleepable/server variants.
- Effects' base types: `Metadata/Effects/Effect`, `PermanentEffect`,
  `SleepableEffect`, `ServerEffect`, `SleepableServerEffect`,
  `PermanentServerEffect`, `ServerResumingEffect`, `PermanentServerResumingEffect`.
  Test the component (`GroundEffect`, `Projectile`, `ProximityTrigger`, `Beam`),
  not the path; the `Metadata/Effects/` and `Metadata/Projectiles/` prefixes can
  prefilter.

## Checked live

The probe (`src/game/action_probe.cpp`, removed after commit 3f1f074; restore it
from there to check again) logged, for hostile monsters within 80 cells:
`monster_action` (type, skill, target, animation, its events and melee
patterns, the game's time until contact), `monster_contact`,
`monster_action_end`, `monster_detached` / `_end`, `monster_seen`,
`ground_effect` / `_end` and `player_damaged`.

**confirmed live [0x6b1d2c23]** (Trial of the Sekhemas, monsters level 22,
unless said):

- The skill path of "Actions" reads right: e.g. the Salt Golem boss's
  `GARattleCageSlam` / `geometry_attack` / `GeometryAttack`, and
  `MeleeAtAnimationSpeed2` / `melee` / `Melee`.
- Type keys seen on monsters: DoNothing (0x039E, idle between attacks), Melee
  (0xB188), GeometryProjectiles (0x9503), GeometrySpell (0xCCF6),
  GeometryTrigger (0x27ED), DeceleratingProjectile (0x0427), TetheringArrow
  (0xC83E), MonsterProjectileWeapon (0xD441), TableCharge (0x2DF9),
  SummonSpecificMonsters (0xC539), EmptyActionAttack (0x222E), Emerge (0x4101),
  ChangeToStance1/3 (0x16C7/0x16C5).
- `Action.target_entity` is the player and `Action.target_grid` the player's
  cell (±1) when a monster attacks the player; `Actor.animation_controller` was
  always the Animated object's AnimationController; `Action.active_time` grows
  at real time.
- Time until contact: exact ("When: time until contact").
- Melee: the patterns are at `AnimationMetadata.melee_begin` as described. Seen:
  a spider's strike, a rectangle 55 × 150 (world units) at 0.48..0.52; a
  serpent's tail whip, two circle sectors (radius 239 at angle 3.14, then 307 at
  1.97; the angle is the sector in radians) at 0.64..0.69 and 0.69..0.76. The
  swing sound / trail effects fall just before the window read as a fraction.
  In a fight with spiders, cobras and cultists the player's discrete hits came
  in the same frame as a predicted melee contact (0.000 s after it, four times),
  and an isolated hit 31 ms after the only (melee) contact near it. Earlier, a
  prediction (MeleeSpiderViperStrike 0.957 s after its start = 0.481 × 2.0 s)
  saw no hit on the player.
- GeometrySpell row: a serpent caster's cone (shape 2, 50°).
- Delayed hits: GeometryProjectiles put two clones on the detached list at
  contact, which ended about 1.05 s later. A Sanctum flamethrower turret
  (`GSSanctumFlamethrowerTurret`, GeometrySpell) keeps dozens of clones there
  while it burns; the player's discrete hits came from them, not from a current
  action. Its clones read: `is_delayed_clone` 1, `delay` 0.004 s, `elapsed`
  0.4 s, `hit.origin` at the turret, `hit.vector` of constant length 2173.9 (=
  200 cells × 250/23, so world units) turning from clone to clone: the flame's
  direction at its maximum range.
- **What a monster is** (`monster_seen`, an Act 2-like area, level 24), every
  field plausible:

| Monster | reach min/max | size | attack time | damage / life / xp | tags (some) |
|---|---|---|---|---|---|
| Cinder Spider | 3 / 8 | 2 | 1065 | 90 / 90 / 90 | beast, melee, spider |
| Gilded Cobra | 6 / 9 | 2 | 1320 | 100 / 100 / 100 | beast, melee |
| Spinesnatcher | 3 / 11 | 2 | 1590 | 92 / 80 / 80 | melee, undead |
| Skullslinger | 3 / 11 | 2 | 1500 | 80 / 80 / 80 | ranged, undead |
| Lost Men Zealot | 6 / 10 | 2 | 1500 | 135 / 135 / 135 | caster, fire_affinity |
| Lost Men Brute | 7 / 17 | 4 | 1500 | 180 / 180 / 180 | melee, monster_blocks_damage |
| Og, The Mangler (rare) | 6 / 14 | 4 | 1500 | 200 / 200 / 200 | humanoid |

  - `behaviour` was 6 (AIScript) on all of them; `is_boss` and
    `boss_health_bar` were false, also on the rare landmark Og.
  - The runtime skill list is in the client: 11..15 entries without a
    GrantedEffectsPerLevel row (built-ins), then the variety's GrantedEffects in
    order, plus extras (Og: `CTS1BossFightStart`).
  - Mods: the Brute's implicit `MonsterBlock100`; Og's implicit `MonsterRare`,
    `MonsterRare1..16` and explicit `MonsterArmourPenetration1`,
    `MonsterHinderAura1` (`pending_mods_impl` was null).
  - Teams: monsters 0, the player 1; `GameObject.flags` bit 3 set on every
    monster.
- **Ground effects**: a monster's trail of `ChilledGround` (entities
  `Metadata/Effects/Spells/ground_effects/VisibleServerGroundEffect` in entity
  map A), read as "Ground effects" says: radius 13 cells, no ring / length /
  sector, team 0 (hostile). `time_left` is in seconds and counts down in real
  time (3.835 -> 2.548 over 1.265 s); the entity stays about 0.5 s after it
  reaches 0 (the fade-out).

## Open

- A hasted / slowed monster: does `CurrentAnimation.speed` carry it (`speed` was
  1 on every monster seen), and does `(end - start) / speed` match the observed
  attack time?
- Event 0xFBBD's name, and those of 0xF41F / 0x8A9B / 0xF1D5; what a contact
  event's offset means; the unknown header fields of packet 0x1DA (a timestamp?)
  and its `create_arg`.
- Whether any monster action plays on layer 10 (`Action.layer`).
- Scripted events: what a handler does (which skill it starts, so that its
  shape is known before it hits), and the descriptor the handlers come from.
  Other wind-ups the overlay does not time yet (attack_skipped
  [0x6b1e2cdf]): DashToTarget / TableCharge / dash attacks (a leap or charge,
  no contact event), Melee actions whose animation has no damage pattern
  (`MeleeAtAnimationSpeed` on some monsters), stance changes before an
  attack, and a second contact of one animation (only the first is read).
- Stat names: Stats.dat Ids of 5863, 17077, 17080, 17081, 6420, 5405, and of the
  hostility / reach ids above (row = id - 1).
- `Melee_variant2`: whether weapon kind 14/81 is a bow/crossbow (log the variant
  of archer monsters' Melee actions).
- GenericSkillIndicator: whether indicator tasks appear on monsters with such
  skills, and what displays them.
- Not decoded: GeometryTrigger's fields, the SingleGroundLaser / TriggerBeam /
  ExpandingPulse / slam shapes, the FrameMove that advances a geometry clone's
  `elapsed`, ProximityTrigger's layout.
- Projectiles: whether Positioned's guessed speed / destination fields hold
  (compare with the per-frame displacement); whether a mortar lands on
  `Action.location` or the projectile's destination.
- Ground effects: the meaning of `active` and `_91`, the rectangle's extents;
  whether the team separates monsters' ground from the player's own.
- Monster cooldowns: does the skill manager's cooldown vector change on
  monsters when they use a cooldown skill?
