#!/usr/bin/env python3
"""What a patch moves is not written down by hand (docs/reversing.md "What
goes where"): reports every RVA-sized number in the docs, re/types.h, the
overlay's sources and the database's comments (re/symbols.json, so export
first), every IDA auto-name (sub_14...) there, and every field offset in
docs/game/. Exit 1 if any.

    tools/check_addresses.py

An RVA is cited by its database name, a field by its re/types.h name. The
overlay's vtable RVAs (offsets.hpp `kVt*`) are ported by tools/ida/offsets.py
and are the one exception.
"""

import json
import pathlib
import re
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
# The image's RVAs (SizeOfImage is about 0x53da000); below, field offsets and
# small constants; above, hashes, colours and build stamps.
RVA_MIN, RVA_MAX = 0x10000, 0x6000000
HEX = re.compile(r"(?<![\w])0x([0-9a-fA-F]{5,8})\b")
FIELD = re.compile(r"\+\s?0x[0-9a-fA-F]+\b")
# What IDA calls what nobody named: it changes with the address.
AUTO = re.compile(r"\b(?:sub|off|qword|dword|word|byte|unk|loc)_14[0-9A-F]{7}\b")


def rvas(line):
    for m in HEX.finditer(line):
        v = int(m.group(1), 16)
        # A single bit is a flag, not an address.
        if RVA_MIN <= v < RVA_MAX and v & (v - 1):
            yield m.group(0)


def report(where, hits):
    for h in hits:
        print("%s: %s" % (where, h))
    return len(hits)


def main():
    found = 0
    files = sorted(ROOT.glob("docs/**/*.md")) + [ROOT / "re/types.h"]
    files += sorted(p for d in ("src", "include") for p in (ROOT / d).rglob("*")
                    if p.suffix in (".cpp", ".hpp", ".h"))
    for path in files:
        rel = path.relative_to(ROOT)
        in_docs = rel.parts[:2] == ("docs", "game")
        for n, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            if "kVt" in line:
                continue
            hits = list(rvas(line)) + AUTO.findall(line)
            if in_docs:
                hits += FIELD.findall(line)
            found += report("%s:%d" % (rel, n), hits)
    symbols = json.loads((ROOT / "re/symbols.json").read_text(encoding="utf-8"))["symbols"]
    for sym in symbols:
        comment = sym.get("comment", "")
        found += report("re/symbols.json %s (%s)" % (sym["rva"], sym.get("name", "comment")),
                        list(rvas(comment)) + AUTO.findall(comment))
    if found:
        print("%d addresses or offsets: cite the database's name, or the field's in re/types.h"
              % found)
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main())
