#!/bin/bash
# Build on Linux, run in the Windows guest (`win-vm`). The guest mirrors the
# repo at ~/poe2-re (build/), so the event log beside the DLL is
# ~/poe2-re/build/events there.
#
# Usage: tools/deploy.sh [COMMAND] [ARG...]
#
#   load      build, copy, switch the game over to this build, and wait until
#             the overlay draws in the game (the default; poe2-load's console
#             opens on the guest desktop). Exit 0 once it draws, otherwise 1
#             with the overlay's status
#   status    how the overlay in the game is doing (poe2-load --status)
#   unload    unload the overlay (stops the running poe2-load)
#   pull      copy the guest's event log and crash reports into build/guest/
#   log [N]   the last N (default 40) lines of the newest event log file
#   capture   have the overlay read what docs/game/ describes (game/capture)
#             and print what it wrote (one "capture" event per check). Exit 0
#             when every check held, 1 when some did not, 2 when nothing was
#             read
#   exe       is the game in the guest the build in samples/current? Exit 0
#             when it is, 1 when the game was patched: its executable is then
#             copied to samples/incoming/, for tools/ida/new_build.sh
#
# A build is copied as build/poe2-load-<hash>.exe and poe2-inproc-<hash>.dll
# (<hash> of their bytes), beside the one running: switching over is then one
# unload and one load, by the new loader. load and unload take a lock, so
# deploys from several worktrees queue up rather than interleave.
#
# CONFIG=Debug selects the debug build (default Release).
set -euo pipefail

ROOT="$(cd "$(dirname "$(readlink -f "$0")")/.." && pwd)"
CONFIG=${CONFIG:-Release}
GUEST_DIR='poe2-re'                      # relative to the guest user's home
GAME_EXE='C:/Program Files (x86)/Steam/steamapps/common/Path of Exile 2/PathOfExileSteam.exe'
SAMPLE="$ROOT/samples/current/PathOfExileSteam.exe"
TASK='poe2-re-load'
LOCK="${XDG_RUNTIME_DIR:-/tmp}/poe2-re-deploy.lock"
# Builds kept in the guest besides the running one.
KEEP=3
# Seconds `load` waits for the new overlay to draw.
READY_S=${READY_S:-60}

build() {
    cmake --preset win64 -Wno-author >/dev/null
    cmake --build --preset "${CONFIG,,}"
}

lock() {
    exec 9>"$LOCK"
    if ! flock -n 9; then
        echo "deploy: waiting for another deploy (lock $LOCK)" >&2
        flock 9
    fi
}

# Run PowerShell in the guest from inside the mirrored directory.
guest() { win-vm exec "New-Item -ItemType Directory -Force \$HOME/$GUEST_DIR | Out-Null; Set-Location \$HOME/$GUEST_DIR; $1"; }

# The build's name: a hash of the loader and the DLL.
build_hash() { cat "$ROOT"/build/{poe2-load.exe,poe2-inproc.dll} | sha256sum | cut -c1-10; }

# The newest loader in the guest ($l, or none). Only one of a hash has
# --status (an older poe2-load.exe would take it for a load); any one unloads.
newest_loader() {
    echo "\$l = Get-ChildItem build/$1 -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1"
}

# Copies the build in under its hash, while the old one still runs.
stage() {
    local h=$1
    guest 'New-Item -ItemType Directory -Force build/incoming | Out-Null' >/dev/null
    win-vm cp "$ROOT"/build/{poe2-load.exe,poe2-inproc.dll,poe2-inproc.pdb} \
        "win:$GUEST_DIR/build/incoming/" >/dev/null
    guest "foreach (\$f in 'poe2-load.exe', 'poe2-inproc.dll', 'poe2-inproc.pdb') {
    \$to = 'build/' + (\$f -replace '\.', '-$h.')
    if (Test-Path \$to) { Remove-Item build/incoming/\$f } else { Move-Item build/incoming/\$f \$to }
}" >/dev/null
}

# Starts the build's loader on the interactive desktop (elevated), so its
# console is visible and it outlives this SSH session; it unloads the running
# overlay first. Then the old builds go, but the ones in use stay.
switch() {
    local h=$1
    guest "\$exe = (Resolve-Path build/poe2-load-$h.exe).Path
schtasks.exe /create /tn $TASK /tr \"\`\"\$exe\`\"\" /sc ONCE /st 23:59 /ru INTERACTIVE /it /rl HIGHEST /f | Out-Null
if (\$LASTEXITCODE) { exit \$LASTEXITCODE }
schtasks.exe /run /tn $TASK | Out-Null
\$code = \$LASTEXITCODE
schtasks.exe /delete /tn $TASK /f | Out-Null
Get-ChildItem build/poe2-load-*.exe | Sort-Object LastWriteTime -Descending | Select-Object -Skip $((KEEP + 1)) | ForEach-Object {
    \$old = \$_.BaseName -replace '^poe2-load-', ''
    Remove-Item build/poe2-load-\$old.exe, build/poe2-inproc-\$old.dll, build/poe2-inproc-\$old.pdb -ErrorAction SilentlyContinue
}
exit \$code" >/dev/null
}

# Waits until the overlay of build <hash> draws, or fails, or READY_S passes.
wait_ready() {
    local h=$1
    guest "\$end = (Get-Date).AddSeconds($READY_S)
do {
    \$line = & build/poe2-load-$h.exe --status; \$code = \$LASTEXITCODE
    \$ours = \$line -match 'file=poe2-inproc-$h\.dll'
    if (\$ours -and \$code -le 1) { break }
    Start-Sleep -Milliseconds 250
} while ((Get-Date) -lt \$end)
\$line
if (-not \$ours) { 'deploy: the new overlay did not come up (still the old one, or none)'; exit 1 }
exit \$code"
}

status() { guest "$(newest_loader 'poe2-load-*.exe'); if (-not \$l) { 'status=none'; exit 3 }; & \$l.FullName --status; exit \$LASTEXITCODE"; }

unload() { guest "$(newest_loader 'poe2-load*.exe'); if (\$l) { & \$l.FullName --unload; exit \$LASTEXITCODE }"; }

# The running loader runs the capture; its events are in the newest log file,
# written out within about a second (the log's flush).
capture() {
    local code=0
    guest "$(newest_loader 'poe2-load-*.exe'); if (-not \$l) { 'capture: no loader in the guest'; exit 2 }; & \$l.FullName --capture; exit \$LASTEXITCODE" || code=$?
    sleep 2
    guest "\$f = Get-ChildItem build/events/*.jsonl -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1
if (-not \$f) { 'deploy: no event log in the guest'; exit 1 }
\$lines = @(Get-Content \$f.FullName | Where-Object { \$_ -match '\"ev\":\"capture\"' })
\$begin = -1
for (\$i = 0; \$i -lt \$lines.Count; \$i++) { if (\$lines[\$i] -match '\"what\":\"begin\"') { \$begin = \$i } }
if (\$begin -ge 0) { '== ' + \$f.Name; \$lines[\$begin..(\$lines.Count - 1)] }"
    return $code
}

load() {
    local h
    h=$(build_hash)
    stage "$h"
    switch "$h"
    echo "poe2-load-$h started on the guest desktop"
    wait_ready "$h"
}

pull() {
    mkdir -p "$ROOT/build/guest/events"
    win-vm cp -r "win:$GUEST_DIR/build/events/." "$ROOT/build/guest/events/" 2>/dev/null || true
    # Crash reports (host/crash.cpp) are written beside the DLL.
    guest "Get-ChildItem build/poe2-inproc-*-*.txt, build/poe2-inproc-*-*.dmp -ErrorAction SilentlyContinue | ForEach-Object { \$_.Name }" |
        tr -d '\r' | while read -r f; do
            [ -n "$f" ] && win-vm cp "win:$GUEST_DIR/build/$f" "$ROOT/build/guest/" || true
        done
    echo "build/guest/: $(find "$ROOT/build/guest" -type f | wc -l) files"
}

show_log() {
    local n=${1:-40}
    guest "\$f = Get-ChildItem build/events/*.jsonl -ErrorAction SilentlyContinue | Sort-Object LastWriteTime | Select-Object -Last 1
if (-not \$f) { 'deploy: no event log in the guest'; exit 1 }
'== ' + \$f.Name
Get-Content -Tail $n \$f.FullName"
}

# The guest's game's SHA-256.
guest_sha() { guest "(Get-FileHash -Algorithm SHA256 '$GAME_EXE').Hash.ToLower()" | tr -d '\r'; }

# The guest's game against samples/current: the same bytes, or a patch.
check_exe() {
    local gsha ssha
    gsha=$(guest_sha)
    ssha=$(sha256sum "$SAMPLE" | cut -d' ' -f1)
    echo "guest:   $gsha"
    echo "samples: $ssha ($(readlink "$ROOT/samples/current"))"
    if [ "$gsha" = "$ssha" ]; then
        echo "the game in the guest is the build in samples/current"
        return 0
    fi
    mkdir -p "$ROOT/samples/incoming"
    win-vm cp "win:$GAME_EXE" "$ROOT/samples/incoming/"
    echo "the game was patched; next: tools/ida/new_build.sh samples/incoming/PathOfExileSteam.exe"
    return 1
}

# Before a load: the overlay is built against samples/current.
warn_patched() {
    if [ "$(guest_sha)" != "$(sha256sum "$SAMPLE" | cut -d' ' -f1)" ]; then
        echo "deploy: WARNING: the game in the guest is not the build in samples/current (patched? tools/deploy.sh exe)" >&2
    fi
}

cmd=${1:-load}
shift || true
case "$cmd" in
    load)   build; warn_patched; lock; load ;;
    status) status ;;
    unload) lock; unload ;;
    pull)   pull ;;
    log)    show_log "$@" ;;
    capture) lock; capture ;;
    exe)    check_exe ;;
    -h|--help|help) sed -n '2,29p' "$0" ;;
    *)      echo "deploy: unknown command: $cmd (try --help)" >&2; exit 2 ;;
esac
