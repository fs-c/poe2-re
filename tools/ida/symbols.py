"""Our findings between the IDA database and git (docs/reversing.md).

    baseline()    records what IDA's own analysis named, commented and typed,
                  in the database: run once, right after auto-analysis, before
                  anything is ours
    export(path)  every function and global we named, commented or typed
                  (what differs from the baseline), by RVA, to `path`
                  (re/symbols.json)
    shapes(path)  every function's shape, by RVA, to `path`
                  (samples/<build>/shapes.json): what apply() needs of the
                  build the symbols were found on
    apply(path, old_shapes=None)
                  re/types.h, then those symbols, onto this database. On the
                  build they were found on, by RVA. On another build (a
                  patch), with the old build's shapes: a function by its
                  shape, at the RVA its neighbours moved to; a global through
                  the instructions of ported functions that use it. What
                  cannot be placed for sure is reported with where to look,
                  not guessed

From the IDA MCP (execute_python):

    exec(open("/path/to/poe2-re/tools/ida/symbols.py").read())
    export("/path/to/poe2-re/re/symbols.json")

Headless:

    idat -A -S"tools/ida/symbols.py export re/symbols.json" samples/current/PathOfExileSteam.exe.i64

(tools/ida/new_build.sh runs the rest for a new build)

Plain IDAPython only (it runs under idat too). IDA marks many of its own
names as a user's (imports, RTTI, jump tables), so what is ours is what
differs from the baseline. Function comments are exported, instruction
comments are not: what should last goes in the function comment.
"""

import bisect
import hashlib
import json
import os
import statistics
import zlib

import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_name
import ida_nalt
import ida_netnode
import ida_pro
import ida_typeinf
import ida_ua
import idautils
import idc

FORMAT = 1
# Anchors (functions of a shape unique in both builds) whose shift is taken
# for a function's neighbourhood, and how far from the RVA that predicts a
# function of the right shape may start.
NEIGHBOURS = 8
SLACK = 0x40
# A function whose shape is unique in this build is taken for the old one
# only this near to where its neighbours predict it.
UNIQUE_SLACK = 0x10000
# Code references kept per global, to find it again after a patch.
DATA_REFS = 4
# The netnode the baseline is kept in, in the database.
BASELINE_NODE = "$ poe2-re baseline"


def _image_base():
    return ida_nalt.get_imagebase()


def _timestamp():
    # The PE header's TimeDateStamp: the build.
    base = _image_base()
    pe = ida_bytes.get_dword(base + 0x3C)
    return ida_bytes.get_dword(base + pe + 8)


def _hex(v):
    return "0x%x" % v


def _shape(func):
    """The function's instructions without their operands: the same code at
    another address (a patch) has the same shape."""
    h = hashlib.sha1()
    count = 0
    for ea in idautils.FuncItems(func.start_ea):
        insn = ida_ua.insn_t()
        if ida_ua.decode_insn(insn, ea) > 0:
            h.update(insn.get_canon_mnem().encode())
            h.update(b";")
            count += 1
    return "%s:%d" % (h.hexdigest()[:16], count)


def _type(ea):
    tif = ida_typeinf.tinfo_t()
    if not ida_nalt.get_tinfo(tif, ea):
        return None
    name = ida_name.get_name(ea)
    return ida_typeinf.print_tinfo("", 0, 0, ida_typeinf.PRTYPE_1LINE, tif, name, "")


def _user_name(ea):
    """The name a user gave `ea`, or None."""
    if not ida_bytes.has_user_name(ida_bytes.get_flags(ea)):
        return None
    return ida_name.get_name(ea) or None


def _func_comment(func):
    parts = [ida_funcs.get_func_cmt(func, rep) or "" for rep in (True, False)]
    text = "\n".join(p for p in parts if p)
    return text or None


def _candidates():
    """Every function and global with a user name, a comment or a type:
    {rva: symbol without its shape}."""
    base = _image_base()
    out = {}
    for start in idautils.Functions():
        func = ida_funcs.get_func(start)
        if func is None or func.flags & ida_funcs.FUNC_LIB:
            continue
        name = _user_name(start)
        comment = _func_comment(func)
        t = _type(start)
        if name is None and comment is None and t is None:
            continue
        sym = {"rva": _hex(start - base), "kind": "func"}
        if name:
            sym["name"] = name
        if comment:
            sym["comment"] = comment
        if t:
            sym["type"] = t
        out[sym["rva"]] = sym
    for ea, _ in idautils.Names():
        if ida_funcs.get_func(ea) is not None:
            continue
        name = _user_name(ea)
        if name is None:
            continue
        sym = {"rva": _hex(ea - base), "kind": "data", "name": name}
        comment = ida_bytes.get_cmt(ea, True) or ida_bytes.get_cmt(ea, False)
        if comment:
            sym["comment"] = comment
        t = _type(ea)
        if t:
            sym["type"] = t
        out[sym["rva"]] = sym
    return out


def _load_baseline():
    node = ida_netnode.netnode(BASELINE_NODE, 0, False)
    if node == ida_netnode.BADNODE:
        return None
    blob = node.getblob(0, "B")
    return json.loads(zlib.decompress(blob)) if blob else None


def baseline():
    """Records what is named, commented and typed now as IDA's own. Once per
    database, right after auto-analysis; refuses to run again."""
    if _load_baseline() is not None:
        raise RuntimeError("the database has a baseline already")
    cands = _candidates()
    node = ida_netnode.netnode(BASELINE_NODE, 0, True)
    node.setblob(zlib.compress(json.dumps(cands).encode()), 0, "B")
    print("baseline: %d of IDA's own names, comments and types" % len(cands))
    return len(cands)


def _insn_index(func, ea):
    """The index of the instruction at `ea` among `func`'s, or None."""
    for i, item in enumerate(idautils.FuncItems(func.start_ea)):
        if item == ea:
            return i
    return None


def _data_refs(ea):
    """Up to DATA_REFS code references to `ea` as [function RVA, instruction
    index]: in a function of the same shape after a patch, the same
    instruction still refers to it."""
    base = _image_base()
    out = []
    for ref in idautils.DataRefsTo(ea):
        func = ida_funcs.get_func(ref)
        if func is None:
            continue
        i = _insn_index(func, ref)
        if i is not None:
            out.append([_hex(func.start_ea - base), i])
        if len(out) >= DATA_REFS:
            break
    return out


def all_shapes():
    """{rva: shape} of every function (library functions too: they anchor)."""
    base = _image_base()
    return {_hex(start - base): _shape(ida_funcs.get_func(start)) for start in idautils.Functions()}


def shapes(path):
    """Writes every function's shape to `path`, for apply() on a later build."""
    doc = {"timestamp": _hex(_timestamp()), "shapes": all_shapes()}
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        json.dump(doc, f, separators=(",", ":"))
    print("shapes: %d functions to %s" % (len(doc["shapes"]), path))


def extend_baseline(eas):
    """Records what `eas` are named, commented and typed now as the
    baseline's: what a script derives on every build (tools/ida/mechanical.py)
    is not exported as ours."""
    base_syms = _load_baseline()
    if base_syms is None:
        raise RuntimeError("the database has no baseline")
    cands = _candidates()
    base = _image_base()
    for ea in eas:
        rva = _hex(ea - base)
        if rva in cands:
            base_syms[rva] = cands[rva]
    node = ida_netnode.netnode(BASELINE_NODE, 0, False)
    node.setblob(zlib.compress(json.dumps(base_syms).encode()), 0, "B")


def collect():
    """Ours: what differs from the baseline, with each function's shape."""
    base_syms = _load_baseline()
    if base_syms is None:
        raise RuntimeError("the database has no baseline (symbols.baseline(), after auto-analysis)")
    out = []
    for rva, sym in _candidates().items():
        if base_syms.get(rva) == sym:
            continue
        if "name" not in sym and "comment" not in sym:
            continue  # a type the decompiler derived, not one we gave
        base_sym = base_syms.get(rva)
        if base_sym is not None and {k: v for k, v in sym.items() if k != "type"} == {
                k: v for k, v in base_sym.items() if k != "type"}:
            continue  # the baseline's, but for a type the decompiler derived
        if sym.get("name", "").startswith("j_") and "comment" not in sym:
            continue  # IDA names a thunk after its target: derived from ours
        ea = _image_base() + int(rva, 16)
        if sym["kind"] == "func":
            sym["shape"] = _shape(ida_funcs.get_func(ea))
        else:
            refs = _data_refs(ea)
            if refs:
                sym["refs"] = refs
        out.append(sym)
    out.sort(key=lambda s: int(s["rva"], 16))
    return out


def export(path):
    """Writes re/symbols.json: one symbol per line, so that a change is a
    readable diff."""
    syms = collect()
    head = {"format": FORMAT, "timestamp": _hex(_timestamp()), "image_base": _hex(_image_base())}
    lines = ['{"image": %s,' % json.dumps(head, sort_keys=True), ' "symbols": [']
    for i, s in enumerate(syms):
        lines.append("  " + json.dumps(s, sort_keys=True) + ("," if i + 1 < len(syms) else ""))
    lines.append("]}")
    os.makedirs(os.path.dirname(os.path.abspath(path)), exist_ok=True)
    with open(path, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("export: %d symbols to %s" % (len(syms), path))
    return len(syms)


def _types_path(symbols_path):
    return os.path.join(os.path.dirname(os.path.abspath(symbols_path)), "types.h")


def apply_types(path):
    """re/types.h into the database's local types. Returns the number of
    errors (0: all parsed)."""
    if not os.path.exists(path):
        return 0
    with open(path, encoding="utf-8") as f:
        text = f.read()
    # As text: PT_FILE reports an error for any file (IDA 9.4's legacy parser).
    errors = ida_typeinf.parse_decls(None, text, None, ida_typeinf.PT_REPLACE)
    print("types: %s parsed, %d errors" % (path, errors))
    return errors


def _apply_one(ea, sym):
    ok = True
    if "name" in sym:
        ok &= bool(ida_name.set_name(ea, sym["name"], ida_name.SN_NOWARN | ida_name.SN_NOCHECK))
    if "comment" in sym:
        func = ida_funcs.get_func(ea)
        if sym["kind"] == "func" and func is not None:
            ok &= bool(ida_funcs.set_func_cmt(func, sym["comment"], True))
        else:
            ok &= bool(ida_bytes.set_cmt(ea, sym["comment"], True))
    if "type" in sym:
        ok &= bool(idc.SetType(ea, sym["type"]))
    return ok


class _Port:
    """Where the old build's functions are in this one: anchors are the
    functions whose shape is unique in both builds; any other RVA moved as
    its nearest anchors did."""

    def __init__(self, old_shapes):
        self.old = {int(r, 16): sh for r, sh in old_shapes.items()}
        self.new = {int(r, 16): sh for r, sh in all_shapes().items()}
        self.by_shape = {}
        for rva, sh in self.new.items():
            self.by_shape.setdefault(sh, []).append(rva)
        old_by_shape = {}
        for r, sh in old_shapes.items():
            old_by_shape.setdefault(sh, []).append(int(r, 16))
        pairs = sorted((olds[0], self.by_shape[sh][0]) for sh, olds in old_by_shape.items()
                       if len(olds) == 1 and len(self.by_shape.get(sh, ())) == 1)
        self.anchor_old = [o for o, _ in pairs]
        self.anchor_delta = [n - o for o, n in pairs]
        print("port: %d anchors (functions of a shape unique in both builds)" % len(pairs))

    def predict(self, old_rva):
        """Where `old_rva` is expected now: moved as its NEIGHBOURS nearest
        anchors did (their median shift); and whether they all moved alike
        (then the prediction is exact, unless the function itself changed)."""
        i = bisect.bisect_left(self.anchor_old, old_rva)
        lo = max(0, i - NEIGHBOURS // 2)
        deltas = self.anchor_delta[lo:lo + NEIGHBOURS]
        return old_rva + int(statistics.median(deltas)), min(deltas) == max(deltas)

    def func(self, old_rva, shape):
        """(The function's RVA now, None), or (None, where to look)."""
        same = self.by_shape.get(shape, [])
        expect, alike = self.predict(old_rva)
        if len(same) == 1 and abs(same[0] - expect) <= UNIQUE_SLACK:
            return same[0], None
        # Small functions come in runs of the same shape (thunks, stubs):
        # where the neighbours agree, the one exactly at the prediction.
        if alike and expect in self.new and self.new[expect] == shape:
            return expect, None
        near = [r for r in same if abs(r - expect) <= SLACK]
        if len(near) == 1:
            return near[0], None
        return None, expect

    def data(self, refs):
        """A global's RVA now, through the instructions that used it in
        ported functions; all of them must agree. Or None."""
        base = _image_base()
        found = set()
        for func_rva, index in refs:
            old_func = int(func_rva, 16)
            new_func, _ = self.func(old_func, self.old.get(old_func))
            if new_func is None:
                continue
            items = list(idautils.FuncItems(base + new_func))
            if index >= len(items):
                continue
            # An `rva` operand ([rcx+rax*8+rva table]) refers to the image
            # base too: not the global.
            targets = [t - base for t in idautils.DataRefsFrom(items[index]) if t != base]
            if len(targets) == 1:
                found.add(targets[0])
        return found.pop() if len(found) == 1 else None


def apply(path, old_shapes=None):
    """re/types.h and re/symbols.json onto this database. On another build,
    `old_shapes` is the shapes file (shapes()) of the build the symbols were
    exported from. Returns the symbols that were not placed."""
    type_errors = apply_types(_types_path(path))
    with open(path, encoding="utf-8") as f:
        doc = json.load(f)
    same_build = int(doc["image"]["timestamp"], 16) == _timestamp()
    base = _image_base()
    port = None
    if not same_build:
        if old_shapes is None:
            raise RuntimeError("symbols from build %s, this is %s: give the old build's shapes"
                               % (doc["image"]["timestamp"], _hex(_timestamp())))
        with open(old_shapes, encoding="utf-8") as f:
            old = json.load(f)
        if old["timestamp"] != doc["image"]["timestamp"]:
            raise RuntimeError("the shapes are of build %s, the symbols of %s"
                               % (old["timestamp"], doc["image"]["timestamp"]))
        port = _Port(old["shapes"])
    applied, moved, lost = 0, 0, []
    for sym in doc["symbols"]:
        old_rva = int(sym["rva"], 16)
        where = None
        if port is None:
            rva = old_rva
        elif sym["kind"] == "func":
            rva, where = port.func(old_rva, sym["shape"])
        else:
            rva = port.data(sym.get("refs", []))
        if rva is None or not _apply_one(base + rva, sym):
            lost.append((sym, where))
            continue
        applied += 1
        moved += rva != old_rva
    print("apply: %d applied (%d moved), %d not placed, %d type errors%s"
          % (applied, moved, len(lost), type_errors, "" if same_build else " (from build %s)" % doc["image"]["timestamp"]))
    for sym, where in lost:
        hint = " (look near %s)" % _hex(where) if where is not None else ""
        print("  not placed: %s %s%s" % (sym["rva"], sym.get("name", "<comment>"), hint))
    return [sym for sym, _ in lost]


if __name__ == "__main__":
    # idat -S"tools/ida/symbols.py COMMAND ARG..." DATABASE
    ida_auto.auto_wait()
    args = idc.ARGV[1:]
    code = 2
    if args == ["baseline"]:
        baseline()
        ida_loader.save_database(None, 0)
        code = 0
    elif len(args) == 2 and args[0] in ("export", "shapes"):
        (export if args[0] == "export" else shapes)(args[1])
        code = 0
    elif len(args) in (2, 3) and args[0] == "apply":
        code = 1 if apply(*args[1:]) else 0
        ida_loader.save_database(None, 0)
    else:
        print("usage: symbols.py baseline | export PATH | shapes PATH | apply PATH [OLD_SHAPES]")
    ida_pro.qexit(code)
