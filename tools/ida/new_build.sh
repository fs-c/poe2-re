#!/bin/bash
# A new build of the game (a patch): its IDA database, with our findings
# carried over from the current build (docs/reversing.md: after a patch).
#
# Usage: tools/ida/new_build.sh EXE
#
#   1. samples/<stamp>/ for EXE (<stamp> its PE TimeDateStamp, in hex)
#   2. the current build's shapes (samples/current/shapes.json), made from its
#      database if missing: what the new build is matched against
#   3. the new database: auto-analysis (~8 min), then the baseline of IDA's
#      own names, extended by what tools/ida/mechanical.py derives
#   4. re/types.h and re/symbols.json applied to it: functions by shape,
#      globals through the functions that use them. What could not be placed
#      for sure goes to samples/<stamp>/not_placed.txt, with where to look
#   5. include/game/offsets.hpp ported (tools/ida/offsets.py): kBuild, each
#      kVt* from its vtable's name, the patterns checked. When a name was not
#      placed it is left as it is, reported in samples/<stamp>/offsets.txt
#   6. the new build's shapes, for the patch after it
#   7. samples/current switched to the new build
#
# re/symbols.json is left as it is: export from the new database (symbols.py
# export) once what was not placed has been found again there, else it is
# dropped from git. What is left to do: docs/reversing.md, after a patch.
#
# Database work in this script runs headless (idat); close the database in
# the IDA MCP first, or the two would write the same files.
set -euo pipefail

ROOT="$(cd "$(dirname "$(readlink -f "$0")")/../.." && pwd)"
IDAT=${IDAT:-/opt/ida-pro/idat}
SYMBOLS="$ROOT/tools/ida/symbols.py"
MECHANICAL="$ROOT/tools/ida/mechanical.py"
OFFSETS="$ROOT/tools/ida/offsets.py"
NAME=PathOfExileSteam.exe

[ $# -eq 1 ] && [ -f "$1" ] || { sed -n '2,26p' "$0" >&2; exit 2; }
exe=$(readlink -f "$1")

# The PE header's TimeDateStamp, as the overlay logs it (image_timestamp).
stamp=$(python3 -I - "$exe" <<'EOF'
import struct, sys
d = open(sys.argv[1], "rb").read(4096)
pe = struct.unpack_from("<I", d, 0x3C)[0]
print("%08x" % struct.unpack_from("<I", d, pe + 8)[0])
EOF
)
old=$(readlink "$ROOT/samples/current")
new_dir="$ROOT/samples/$stamp"
old_dir="$ROOT/samples/$old"
log_dir="$new_dir/logs"
[ "$stamp" != "$old" ] || { echo "new_build: $stamp is the current build already" >&2; exit 1; }
[ ! -e "$new_dir/$NAME.i64" ] || { echo "new_build: $new_dir/$NAME.i64 exists already" >&2; exit 1; }

# The symbols must be of the current build: its shapes are what they are
# matched by.
sym_stamp=$(python3 -I -c 'import json,sys; print("%08x" % int(json.load(open(sys.argv[1]))["image"]["timestamp"], 16))' "$ROOT/re/symbols.json")
[ "$sym_stamp" = "$old" ] || { echo "new_build: re/symbols.json is of build $sym_stamp, samples/current of $old" >&2; exit 1; }

# One idat run: SCRIPT ARG... on DATABASE_OR_EXE, its log to $log_dir/<step>.log.
# Its exit code is returned: what it means is the caller's (mechanical and
# apply exit 1 with something to report, not on failure).
idat() {
    local step=$1 target=$2; shift 2
    echo "new_build: $step"
    "$IDAT" -A -L"$log_dir/$step.log" -S"$*" "$target" >/dev/null 2>&1
}

mkdir -p "$log_dir"
cp -n "$exe" "$new_dir/$NAME"

if [ ! -f "$old_dir/shapes.json" ]; then
    idat old-shapes "$old_dir/$NAME.i64" "$SYMBOLS" shapes "$old_dir/shapes.json" ||
        { echo "new_build: old-shapes failed, see $log_dir/old-shapes.log" >&2; exit 1; }
fi

# A new database: -o names it; the script runs once auto-analysis is done.
echo "new_build: auto-analysis of $stamp (about 8 minutes)"
"$IDAT" -A -L"$log_dir/baseline.log" -S"$SYMBOLS baseline" -o"$new_dir/$NAME.i64" "$new_dir/$NAME" >/dev/null 2>&1 ||
    { echo "new_build: auto-analysis failed, see $log_dir/baseline.log" >&2; exit 1; }

# Before ours: what is ours replaces what a pass derived, not the other way.
# It exits 1 when a pass met a name it would not replace: reported, not a
# failure here.
idat mechanical "$new_dir/$NAME.i64" "$MECHANICAL" || true
grep -E '^[a-z_]+: |^  conflict:' "$log_dir/mechanical.log" | tee "$new_dir/mechanical.txt"
grep -q '^mechanical:' "$log_dir/mechanical.log" || { echo "new_build: mechanical did not finish, see $log_dir/mechanical.log" >&2; exit 1; }

# apply exits 1 when something was not placed: reported, not a failure here.
idat apply "$new_dir/$NAME.i64" "$SYMBOLS" apply "$ROOT/re/symbols.json" "$old_dir/shapes.json" || true
grep -E '^(types|port|apply):|^  not placed:' "$log_dir/apply.log" | tee "$new_dir/apply.txt"
grep '^  not placed:' "$log_dir/apply.log" > "$new_dir/not_placed.txt" || true
grep -q '^apply:' "$log_dir/apply.log" || { echo "new_build: apply did not finish, see $log_dir/apply.log" >&2; exit 1; }

# offsets exits 1 when something did not port: reported, not a failure here.
idat offsets "$new_dir/$NAME.i64" "$OFFSETS" port "$ROOT/include/game/offsets.hpp" || true
grep '^offsets:' "$log_dir/offsets.log" | tee "$new_dir/offsets.txt"
grep -q -e ' is of build ' -e ' left as it is$' "$new_dir/offsets.txt" || { echo "new_build: offsets did not finish, see $log_dir/offsets.log" >&2; exit 1; }
offsets=ported
! grep -q 'not ported' "$new_dir/offsets.txt" || offsets="not ported (samples/$stamp/offsets.txt)"

idat new-shapes "$new_dir/$NAME.i64" "$SYMBOLS" shapes "$new_dir/shapes.json" ||
    { echo "new_build: new-shapes failed, see $log_dir/new-shapes.log" >&2; exit 1; }

ln -sfn "$stamp" "$ROOT/samples/current"
lost=$(wc -l < "$new_dir/not_placed.txt")
echo "new_build: samples/current is $stamp now (was $old); $lost not placed (samples/$stamp/not_placed.txt); offsets.hpp $offsets"
echo "new_build: next: docs/reversing.md, after a patch, from step 3"
