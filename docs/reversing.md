# Reversing Path of Exile 2

What we learn of the game is kept in four places, each for what it is good
at:

| Where | What | In git |
|---|---|---|
| `samples/current/PathOfExileSteam.exe.i64` | the IDA database of the build the game runs: where the work happens (renames, comments, prototypes, struct types applied) | no (large, and the game's) |
| `re/symbols.json` | every name, comment and prototype we gave, by RVA, exported from the database | yes |
| `re/types.h` | the game's types we know (structs, enums), as C: the source of truth, imported into the database | yes |
| `docs/game/` | how the game works, by subsystem: how its pieces fit together, what was confirmed live, what is open; by name only | yes |

The database is for working; git is what lasts. A finding goes into the
database first, then `tools/ida/symbols.py export` writes it out to
`re/symbols.json`, which is committed with whatever uses it. So a finding is
reviewable as a diff, survives a lost or rebuilt database, and can be carried
to the next patch's database (`tools/ida/new_build.sh`).

## What goes where

A patch moves every function and global, and now and then a struct's
fields. Names survive it: `new_build.sh` carries the database's names and
comments to the new build, `re/types.h` is checked against it (the
capture), `include/game/offsets.hpp` is ported. So each fact is written down
once, where the next build will still find it:

- **A function, global or vtable**: its name in the database, and in its
  comment what it does and how we know. This is also what someone reading
  the code in IDA sees.
- **A struct's layout**: `re/types.h`, each field named and commented
  (what it holds, how we know); applied into the database.
- **What the overlay reads**: `include/game/offsets.hpp` (patterns and
  offsets, each with where it comes from).
- **How things fit together**: `docs/game/`. The flow across functions, the
  chains from the globals to the objects, what was confirmed live (with
  its build) and what is still open. A doc cites functions and globals by
  their database name and fields as `Struct.field` (`re/types.h`), never
  an RVA or an offset, and does not repeat what a comment or `re/types.h`
  already says.

The database's comments follow the same rule: a comment names the function
or global it mentions (naming it first if need be), not its RVA or IDA's
`sub_14...`. `tools/check_addresses.py` reports any RVA or IDA auto-name in
the docs, `re/types.h`, the sources and the exported comments
(`re/symbols.json`), and any offset in `docs/game/` (the one exception: the
`kVt*` vtable RVAs in `offsets.hpp`, which `offsets.py` ports). Run it after
the export, before committing.

## The database

- `samples/<stamp>/` holds one build of the game: `PathOfExileSteam.exe` as
  on disk, its database, and its functions' shapes (`shapes.json`, what a
  later build is matched against). `samples/current` links to the one the
  game runs; older builds stay, to compare against. The executable is
  copied from the guest (`tools/deploy.sh exe` says whether the guest's game is still that
  build). It is not packed, and its `.pdata` gives exact function bounds.
- The database keeps the PE's preferred image base `0x140000000`. The game
  runs at another base every start (ASLR; the overlay's `host` `start` event
  logs it as `image_base`), so **an address the overlay logs is an RVA**
  (`ea - 0x140000000`). Docs and comments do not cite addresses at all (see
  "What goes where").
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

IDA cuts a function comment at 1024 characters without a word: keep each
well below. What a comment would list field by field or value by value
belongs in `re/types.h` (a struct, an enum), which the comment names.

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
- Each records its findings as "What goes where" says: names and comments
  in the database, layouts in its own section of `re/types.h` (the main agent
  checks that the file parses: `symbols.py apply_types` reports errors), how
  it fits together in its own `docs/game/<subsystem>.md`.

## After a patch

Steam updates the game in the guest every few days. The whole port, in order:

1. `tools/deploy.sh exe`: exit 1 says the game was patched (`deploy.sh load`
   warns of it too), and copies the new executable to `samples/incoming/`.
2. Close the database in the IDA MCP (`close_database`), then, about 12
   minutes, unattended:

   ```bash
   tools/ida/new_build.sh samples/incoming/PathOfExileSteam.exe
   ```

   It makes `samples/<stamp>/` (`<stamp>` the PE TimeDateStamp) with the new
   database, carries our symbols over to it, ports the overlay's offsets and
   switches `samples/current` over; its last line says what is left to do.
3. What was not placed (`samples/<stamp>/not_placed.txt`: the old name, and
   the RVA its neighbours point to): find each there and name it again. Where
   the patch was large, check that names whose meaning depends on the
   function's body still hold.
4. The offsets (`include/game/offsets.hpp`): `new_build.sh` has set `kBuild`
   and each `kVt*` (`tools/ida/offsets.py port`, reported in
   `samples/<stamp>/offsets.txt`) and checked that each pattern matches once.
   When it says `not ported` it changed nothing: a vtable whose name was not
   carried over is found and named in step 3, a pattern that no longer
   matches once is made again from the site's new code; then run it again
   (from the MCP or headless, its docstring says how).
5. `re/types.h`: a struct that grew shows as the same shift of every field
   after the insertion. The overlay's offsets into objects are not ported:
   deploy (`tools/deploy.sh`) and, in an area, `tools/deploy.sh capture`.
   Every check should hold; one that does not points at what the patch moved.
6. Export (`symbols.py export re/symbols.json`) once nothing is missing, and
   commit `re/symbols.json` and `include/game/offsets.hpp` together, as
   `fix: port to build 0x<stamp>`: both are of the new build now.

How the symbols are carried over (`symbols.py apply`): a function's *shape*
is its sequence of instruction mnemonics, the same wherever the code moved.
Functions whose shape is unique in both builds are anchors (about 60000);
every other function is expected where its nearest anchors moved to, and is
taken there only when a function of its shape is there and the anchors
agree. A global is found through the instructions of carried-over functions
that used it. A function whose code changed is not placed but reported, with
the RVA its neighbours point to: a person (or an agent) finds it there and
names it again. Nothing is guessed. On a simulated patch (three insertions,
5% of functions changed) it placed every unchanged function right and none
wrong, and pointed at every changed one. The database itself: auto-analysis,
then the baseline (it tells our names from IDA's own, which IDA marks as a
user's too), then `re/types.h` and `re/symbols.json` applied.

The overlay's vtable RVAs follow from names: each `kVt*` line in
`offsets.hpp` ends in the name its vtable has in the database
(`// TheGame::vftable`), which the symbols carry over; a new one is added
the same way.
