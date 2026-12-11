# Reversing Path of Exile 2

What we learn of the game is kept in four places, each for what it is good
at:

| Where | What | In git |
|---|---|---|
| `samples/current/PathOfExileSteam.exe.i64` | the IDA database of the build the game runs: where the work happens (renames, comments, prototypes, struct types applied) | no (large, and the game's) |
| `re/symbols.json` | every name, comment and prototype we gave, by RVA, exported from the database | yes |
| `re/types.h` | the game's types we know (structs, enums), as C: the source of truth, imported into the database | yes |
| `docs/game/` | how the game works, by subsystem: how to reach its objects, what is confirmed, what to check live | yes |

The database is for working; git is what lasts. A finding goes into the
database first, then `tools/ida/symbols.py export` writes it out to
`re/symbols.json`, which is committed with whatever uses it. So a finding is
reviewable as a diff, survives a lost or rebuilt database, and can be carried
to the next patch's database (`tools/ida/new_build.sh`).

## The database

- `samples/<stamp>/` holds one build of the game: `PathOfExileSteam.exe` as
  on disk, its database, and its functions' shapes (`shapes.json`, what a
  later build is matched against). `samples/current` links to the one the
  game runs; older builds stay, to compare against. The executable is
  copied from the guest (`tools/deploy.sh exe` says whether the guest's game is still that
  build). It is not packed, and its `.pdata` gives exact function bounds.
- The database keeps the PE's preferred image base `0x140000000`. The game
  runs at another base every start (ASLR; the overlay's `host` `start` event
  logs it as `image_base`), so **every address we write down, in code, in
  events and in docs, is an RVA** (`ea - 0x140000000`).
- The build is told by the PE header's `TimeDateStamp` (`image_timestamp` in
  the `start` event; the panel shows it), and names its directory in
  `samples/`.

## Conventions in the database

**Names.** Only what we are sure of gets a plain name; a guess is marked as
one, so that nobody builds on it unknowingly:

- Functions: `Class::method` when the class is known (from RTTI, a vtable, or
  a string naming it), else `subsystem_verb_noun`, e.g.
  `Game::wnd_proc`, `net_send_packet`.
- A tentative name starts with `maybe_` (`maybe_Entity::get_component`). It
  loses the prefix once it is confirmed.
- Globals: `g_name`; vtables: `Class::vftable` (IDA's RTTI names stay).
- Struct fields: `field_XX` until known; then a name, and a comment saying how
  we know.

**Comments.** Every renamed function gets a function comment (repeatable)
that says what it does and **how we know**, one of:

- `confirmed: <how>`: checked live (the overlay or a probe read it in the
  running game), or unambiguous from the code (a string it logs names it)
- `guess: <why>`: inferred, not checked

and the build stamp it was established on when that matters, e.g.
`[0x6b1badc3]`.

**Saving.** Save the database after every batch of changes
(`save_database`), and export (`tools/ida/symbols.py export`) before
committing. A type goes into `re/types.h` first and is applied from there
(`symbols.py apply_types`), never edited in the database alone.

## Finding code

- From a string: the game logs and asserts a lot; walk back from a string's
  xrefs.
- From RTTI: class names (`.?AV...@@`) give vtables, and vtables give methods.
- From the running game: an address the overlay logs as `code_name`
  (`PathOfExileSteam.exe+0x<rva>`) is an RVA into the database. The game
  window's procedure is the first one: the `host` `subclass` event logs it as
  `prev`.
- From a live object: its first 8 bytes are its vtable; minus `image_base`,
  an RVA.

## Names a script derives

Some names follow from the binary itself: a `.dat` table's path, its
`PrettyName<Loaders::T>` string and its `<T>_Row` string name the table's
resource constructor, cache lookup, loader and getters. `tools/ida/mechanical.py`
holds such passes. It names only what it finds for sure, never renames a name
of ours (it reports a conflict instead), and records what it named into the
baseline: those names are not exported to `re/symbols.json`, they are derived
again on every build (`new_build.sh` runs it after the baseline, before our
symbols are applied). When a pattern names many things, write a pass rather
than naming them by hand.

## Repetitive work with subagents

Broad sweeps (naming every function that references a family of strings,
walking an RTTI hierarchy, labelling a vtable's methods) suit subagents. Give
each a narrow, disjoint scope (one class, one string family, one address
range) so that two never rename the same function, and the conventions above.
Each reports what it named and how sure it is. The main agent reviews before
anything is exported and committed.

- Agents share one database and one `execute_python` namespace: each prefixes
  its helper variables (`w_`, `cf_`, ...) or they overwrite each other.
- Give every agent the same brief (conventions, what is known, the comment
  format with the build stamp) and the same naming scheme for shared things
  (`Game::GameObject::get_component_<Name>`, `Game::Components::<Name>::...`,
  namespaces as the RTTI vocabulary has them: `Sessions::`, `Items::`,
  `Buffs::`, `Stats::`), so their names agree without a renaming pass.
- Each writes its findings to its own `docs/game/<subsystem>.md`; struct
  layouts go to `re/types.h` (merged by the main agent, which checks that the
  file parses: `symbols.py apply_types` reports errors).

## After a patch

Steam updates the game in the guest. `tools/deploy.sh load` warns when the
game is no longer the build in `samples/current`; `tools/deploy.sh exe` says
so (exit 1) and copies the new executable to `samples/incoming/`. Then, with
the database closed in the IDA MCP:

```bash
tools/ida/new_build.sh samples/incoming/PathOfExileSteam.exe
```

makes `samples/<stamp>/` with the new database (auto-analysis, then the
baseline: it tells our names from IDA's own, which IDA marks as a user's
too), applies `re/types.h` and `re/symbols.json` to it, and switches
`samples/current` over. About 12 minutes, unattended.

How the symbols are carried over (`symbols.py apply`): a function's *shape*
is its sequence of instruction mnemonics, the same wherever the code moved.
Functions whose shape is unique in both builds are anchors (about 60000);
every other function is expected where its nearest anchors moved to, and is
taken there only when a function of its shape is there and the anchors
agree. A global is found through the instructions of carried-over functions
that used it. A function whose code changed is not placed but reported, with
the RVA its neighbours point to (`samples/<stamp>/not_placed.txt`): a person
(or an agent) finds it there and names it again. Nothing is guessed. On a
simulated patch (three insertions, 5% of functions changed) it placed every
unchanged function right and none wrong, and pointed at every changed one.

Then:

1. Find what was not placed (`not_placed.txt`: the old name, where to look),
   and check that names whose meaning depends on the function's body still
   hold where the patch was large.
2. `re/types.h`: a struct that grew shows as the same shift of every field
   after the insertion; check the fields the overlay reads, live.
3. Export (`symbols.py export re/symbols.json`) once nothing is missing, and
   commit: `re/symbols.json` is now of the new build.
4. The overlay's offsets (`include/game/offsets.hpp`): `kBuild` to the new
   stamp, each `kVt*` to the RVA its vtable's name has in the new database,
   and each pattern checked unique there (the capture refuses another build).
   Then deploy and `tools/deploy.sh capture`, in an area: every check should
   hold; one that does not points at what the patch moved.
