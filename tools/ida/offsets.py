"""The overlay's build-specific values in include/game/offsets.hpp, from a
database (docs/reversing.md: after a patch).

    port(path)  sets kBuild to the database's build and each kVt* to the RVA
                its vtable's name (the line's trailing comment) has here, and
                checks that each *Aob pattern matches once in .text. Writes
                `path` only when all of it holds; else reports what does not
                and leaves it as it is

From the IDA MCP (execute_python):

    exec(open("/path/to/poe2-re/tools/ida/offsets.py").read())
    port("/path/to/poe2-re/include/game/offsets.hpp")

Headless (tools/ida/new_build.sh runs it):

    idat -A -S"tools/ida/offsets.py port include/game/offsets.hpp" samples/current/PathOfExileSteam.exe.i64

The offsets into objects are not touched: a patch that moves a field shows
in the capture (tools/deploy.sh capture), not here.
"""

import re

import ida_auto
import ida_bytes
import ida_idaapi
import ida_name
import ida_nalt
import ida_pro
import ida_segment
import idc

# `inline constexpr std::uint32_t kVtX = 0x...;  // Some::Name::vftable`
VT = re.compile(
    r"^(inline constexpr std::uint32_t (kVt\w+) = )(0x[0-9a-fA-F]+)(;.*)$", re.M
)
VT_NAME = re.compile(r";\s*//\s*(\S+::vftable)\s*$")
BUILD = re.compile(r"^(inline constexpr std::uint32_t kBuild = )(0x[0-9a-fA-F]+)(;)$", re.M)
# `inline constexpr std::string_view kXAob =\n    "48 39 ..." "...";`
AOB = re.compile(r"inline constexpr std::string_view (k\w+Aob) =\s*((?:\"[^\"]*\"\s*)+);")


def _timestamp():
    # The PE header's TimeDateStamp: the build (as symbols.py has it).
    base = ida_nalt.get_imagebase()
    pe = ida_bytes.get_dword(base + 0x3C)
    return ida_bytes.get_dword(base + pe + 8)


def _matches(pattern, limit=2):
    """Where `pattern` (IDA-style bytes, `??` a wildcard) is in .text, up to
    `limit` of them."""
    text = ida_segment.get_segm_by_name(".text")
    found, ea = [], text.start_ea
    while len(found) < limit:
        ea = ida_bytes.find_bytes(pattern, ea, range_end=text.end_ea)
        if ea == ida_idaapi.BADADDR:
            break
        found.append(ea)
        ea += 1
    return found


def port(path):
    """True when `path` now holds this database's values."""
    base = ida_nalt.get_imagebase()
    src = open(path).read()
    problems, changed = [], []

    def vt(m):
        const, old = m.group(2), m.group(3)
        name = VT_NAME.search(m.group(4))
        if not name:
            problems.append("%s: no `// <name>::vftable` comment" % const)
            return m.group(0)
        ea = ida_name.get_name_ea(ida_idaapi.BADADDR, name.group(1))
        if ea == ida_idaapi.BADADDR:
            problems.append("%s: %s is not in this database" % (const, name.group(1)))
            return m.group(0)
        new = "0x%x" % (ea - base)
        if int(new, 16) != int(old, 16):
            changed.append("%s %s -> %s (%s)" % (const, old, new, name.group(1)))
        return m.group(1) + new + m.group(4)

    out, count = VT.subn(vt, src)
    if count == 0:
        problems.append("no kVt* constants found")

    build = "0x%x" % _timestamp()
    m = BUILD.search(out)
    if not m:
        problems.append("no kBuild constant found")
    elif int(m.group(2), 16) != int(build, 16):
        changed.append("kBuild %s -> %s" % (m.group(2), build))
        out = out[: m.start(2)] + build + out[m.end(2) :]

    aobs = AOB.findall(src)
    if not aobs:
        problems.append("no *Aob patterns found")
    for const, literal in aobs:
        pattern = "".join(re.findall(r"\"([^\"]*)\"", literal))
        found = _matches(pattern)
        if len(found) != 1:
            problems.append("%s: %d matches in .text (%s)" % (const, len(found), pattern))
            continue
        # The global it finds (RIP-relative disp32 at +3 of a 7-byte insn).
        disp = ida_bytes.get_dword(found[0] + 3)
        disp -= (1 << 32) if disp >= 1 << 31 else 0
        target = found[0] + 7 + disp
        print("offsets: %s at 0x%x, its global %s" % (const, found[0] - base, ida_name.get_name(target) or "0x%x" % (target - base)))

    for c in changed:
        print("offsets: %s" % c)
    for p in problems:
        print("offsets: not ported: %s" % p)
    if problems:
        print("offsets: %s left as it is" % path)
        return False
    if out != src:
        open(path, "w").write(out)
    print("offsets: %s is of build %s (%d changed)" % (path, build, len(changed)))
    return True


if __name__ == "__main__":
    # idat -S"tools/ida/offsets.py port PATH" DATABASE
    ida_auto.auto_wait()
    args = idc.ARGV[1:]
    code = 2
    if len(args) == 2 and args[0] == "port":
        code = 0 if port(args[1]) else 1
    else:
        print("usage: offsets.py port PATH")
    ida_pro.qexit(code)
