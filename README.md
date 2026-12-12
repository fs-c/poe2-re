# poe2-re

An injected overlay for Path of Exile 2 (`poe2-inproc.dll`), loaded with
`poe2-load`, toward an auto-player built on what the game itself does, found by
reversing it (`docs/reversing.md`), rather than on guesses.

For now it is the foundation: the loader, the DLL's lifecycle (prepare, start,
hot reload, unload), hooks (MinHook), the D3D11/D3D12 Present hook with an
ImGui panel, the event log, and crash reports.

- `src/load.cpp`: `poe2-load`, the loader
- `src/host`: the DLL's lifetime, hooks, Present, the renderers, window input,
  the game's image
- `src/game`: reading the game: its image, guarded reads, code patterns, the
  offsets (`include/game/offsets.hpp`), the capture
- `src/base`: the event log (plain C++, nothing of Windows or the game)
- `src/ui`: the ImGui panel and the area map
- `tools/deploy.sh`: build here, run in the guest
- `tools/ida/symbols.py`: our findings between the IDA database and `re/`
- `tools/ida/mechanical.py`: names derived from the binary on every build (`.dat` tables)
- `docs/game/`: how the game works, by subsystem
- `re/`: what we know of the game, in git (`symbols.json`, `types.h`)
- `samples/<stamp>/`: a build of the game, its IDA database and its shapes;
  `samples/current` is the one the game runs (not in git)

## Build and run

Built on Linux with clang-cl and lld-link against an `xwin splat` of the MSVC
CRT and Windows SDK (`~/.local/share/xwin`, or `XWIN_DIR`); `cmake` comes from
mise (`mise.toml`). The game runs in a Windows guest reached with `win-vm`.
`tools/deploy.sh` builds, copies to the guest (`~/poe2-re`) and runs there:

```bash
tools/deploy.sh                # build, switch the game over to it, wait until it draws
tools/deploy.sh status         # how the overlay in the game is doing
tools/deploy.sh unload
tools/deploy.sh log 40         # the newest event log's last lines
tools/deploy.sh capture        # the overlay checks docs/game/ against the game, prints what it read
tools/deploy.sh pull           # event logs and crash reports to build/guest/
tools/deploy.sh exe            # is the guest's game still the build in samples/current?
```

`poe2-load` runs on the guest desktop (a scheduled task, elevated, so it
outlives the SSH session); starting another one replaces it: the old one
unloads its DLL first. A build is copied in beside the running one as
`poe2-load-<hash>.exe` and `poe2-inproc-<hash>.dll`, so a switch is one unload
and one load (about 0.2 s). F10 shows and hides the panel.

F11 shows the area map (`src/ui/map.cpp`, after poe-re's): the walls and ground
of the walk grid, the player, monsters (filled awake, hollow asleep), exits,
everything with a minimap icon, by its icon's name, and what has none but can
be opened or used: chests not opened, by the name in their metadata path and
their rarity (coloured as monsters' are), and other interactables, by name. What the game's
minimap has not revealed yet is drawn dimmer. The game holds only what is near
the player, so the map remembers marks once it lets them go: exits and POIs
stay until the player comes back near and finds them gone, monsters and other
players show greyed where they were last seen, fading out over a minute. Shift+F11 switches it
between a window and an overlay over the whole screen, drawn as the game
draws the ground about the player. It is click-through unless Ctrl is held:
then drag pans, the wheel zooms, double-click follows the player again. Its
options are in the panel, saved with ImGui's in `%APPDATA%\poe2-re\imgui.ini`:
the map tab's look view has each layout's look, contrast (a dark halo
under walls, marks and labels, two-tone dashed walls, a pulse) and memory
(how dim the unexplored, how strong the last seen), its marks view
each kind of mark's (`monster`, `monster asleep`, `player`, a MinimapIcons Id, a chest's metadata name by rarity, or an interactable's metadata name): shown,
icon, colour, size, label and its text (`src/ui/marks.cpp`). What it shows is read once a frame
(`src/game/scene.cpp`), which also logs an `area` event on every area change,
an `action` event whenever the player's action changes, a `scene` event when
it stops (or starts again) being readable, and a `cover` event when what
covers the view changes: the map hides under an Esc menu, a window in the
middle, or windows on both sides (docs/game/ui.md, "What covers the view").

The loader finds the game as `PathOfExileSteam.exe` (or `PathOfExile.exe`)
running from a `Path of Exile 2` directory: PoE 1 ships executables of the
same names.

## The overlay's lifecycle

1. `LoadLibrary` (a remote thread): `DllMain` maps the IPC slot and starts the
   prepare thread, which finds the game's image and the D3D Present methods
   (on dummy swapchains), and plans the hooks: `prepared`.
2. The loader stops the running loader, whose overlay takes its hooks out
   and unloads; then it calls `poe2_inproc_start`: the event log opens, the
   hooks go in: `hooked`.
3. The game's next Present sets ImGui up on its swapchain and window:
   `drawing`. `poe2-load --status` exits 0 from here on.
4. `poe2_inproc_unload`: hooks out, the window's procedure back, every thread
   out of our hooks, then everything else down; the loader frees the DLL.

## The event log

JSON lines in `build/events/` beside the DLL in the guest:
`<game start>-<pid>-<nnn>.jsonl`, one file per overlay loaded into a game
process (and per 64 MiB). Each line is `{"t":..,"ev":"<kind>",...}`, `t` in
seconds since the game process started. Kinds so far: `log` (start, stop),
`host` (what the host did: `what`, `ok`, and why not), `perf`, `dropped`.

## Reversing

The IDA database of the executable is `samples/current/PathOfExileSteam.exe.i64` (IDA
Pro through its MCP, or headless). A new build of the game (a patch) gets
its own, with our findings carried over:

```bash
tools/deploy.sh exe            # exit 1: patched, the new executable in samples/incoming/
tools/ida/new_build.sh samples/incoming/PathOfExileSteam.exe
```

The rest of a port (what was not placed, the capture, the commit) is the
checklist in `docs/reversing.md` (after a patch), which also has the
conventions and how findings get to git.
