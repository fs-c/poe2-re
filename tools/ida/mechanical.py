"""Names a script derives from the binary itself, on every build
(docs/reversing.md). They are recorded into the baseline (symbols.py
extend_baseline), so they are not exported as ours: after a patch they are
derived again rather than ported.

    run()   every pass: names what it finds for sure, never renames what has
            a name of another's (reports it instead), then extends the
            baseline with what it named

Passes:

    dat_tables  per Data/Balance/<T>.dat table (docs/game/data.md):
                resource_new_<T>, resource_get_or_create_<T>,
                Loaders::<T>::<T> (the loader), dat_get_<T>,
                dat_get_<T>_loaded

From the IDA MCP (execute_python):

    import sys; sys.path.insert(0, "/path/to/poe2-re/tools/ida")
    import mechanical; mechanical.run()

Headless (tools/ida/new_build.sh runs it after the baseline):

    idat -A -S"tools/ida/mechanical.py" samples/current/PathOfExileSteam.exe.i64

Plain IDAPython only.
"""

import os
import re
import sys

import ida_allins
import ida_auto
import ida_bytes
import ida_funcs
import ida_loader
import ida_nalt
import ida_name
import ida_pro
import ida_segment
import ida_ua
import idautils
import idc

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import symbols  # noqa: E402

# The longest dat getter (dat_get_<T>_loaded is ~158 bytes).
DAT_GETTER_MAX = 0xC0

# "class std::basic_string_view<...> __cdecl Utility::TypeIDImpl::PrettyName<class Loaders::<T>>(void)"
PRETTY_RX = re.compile(r"Utility::TypeIDImpl::PrettyName<class Loaders::(\w+)>\(void\)$")
PATH_RX = re.compile(r"^Data/Balance/(\w+)\.dat$")
ROW_RX = re.compile(r"^(\w+)_Row$")


def _strings():
    """[(ea, text, strtype)] of every C and UTF-16 string."""
    s = idautils.Strings(False)
    s.setup(strtypes=[ida_nalt.STRTYPE_C, ida_nalt.STRTYPE_C_16], minlen=4,
            only_7bit=False, display_only_existing_strings=False)
    return [(x.ea, str(x), x.strtype) for x in s]


def _func_start(ea):
    f = ida_funcs.get_func(ea)
    return f.start_ea if f is not None else None


def _funcs_referencing(ea):
    return {s for s in (_func_start(r) for r in idautils.DataRefsTo(ea)) if s is not None}


def _callees(start):
    out = set()
    for ea in idautils.FuncItems(start):
        insn = ida_ua.insn_t()
        if ida_ua.decode_insn(insn, ea) and insn.itype == ida_allins.NN_call \
                and insn.Op1.type == ida_ua.o_near:
            out.add(insn.Op1.addr)
    return out


def _callers(start):
    return {s for s in (_func_start(r) for r in idautils.CodeRefsTo(start, 0)) if s is not None}


def _rdata_pointers(targets):
    """{target: [ea of each qword in .rdata equal to it]}."""
    seg = ida_segment.get_segm_by_name(".rdata")
    out = {t: [] for t in targets}
    ea = seg.start_ea
    while ea + 8 <= seg.end_ea:
        v = ida_bytes.get_qword(ea)
        if v in out:
            out[v].append(ea)
        ea += 8
    return out


class _Namer:
    def __init__(self, pass_name):
        self.pass_name = pass_name
        self.named = []
        self.conflicts = []

    def name(self, ea, name, how):
        """Names the function at `ea` unless another name of ours is there."""
        current = ida_name.get_name(ea)
        if ida_bytes.has_user_name(ida_bytes.get_flags(ea)) and current != name \
                and not current.startswith(("sub_", "j_sub_")):
            base = symbols._load_baseline() or {}
            if symbols._hex(ea - symbols._image_base()) not in base:
                self.conflicts.append((ea, current, name))
                return
        if not ida_name.set_name(ea, name, ida_name.SN_NOWARN | ida_name.SN_NOCHECK):
            self.conflicts.append((ea, current, name))
            return
        func = ida_funcs.get_func(ea)
        ida_funcs.set_func_cmt(func, "%s\nconfirmed: tools/ida/mechanical.py %s" % (how, self.pass_name), True)
        self.named.append(ea)


def dat_tables(strings=None):
    """docs/game/data.md, .dat tables: the per-table functions, found from the
    table's PrettyName<Loaders::T> string, its path and its <T>_Row string."""
    strings = strings if strings is not None else _strings()
    at, paths, rows = {}, {}, {}
    for ea, text, _ in strings:
        m = PRETTY_RX.search(text)
        if m:
            # resource_new_<T> loads a pointer (in .rdata) into its PrettyName
            # string, at "Loaders::": IDA sees no reference to the string.
            at.setdefault(m.group(1), ea + text.index("Loaders::"))
        for rx, into in ((PATH_RX, paths), (ROW_RX, rows)):
            m = rx.match(text)
            if m:
                into.setdefault(m.group(1), ea)
    ptrs = _rdata_pointers(set(at.values()))
    n = _Namer("dat_tables")
    for t, target in sorted(at.items()):
        users = set()
        for p in ptrs[target]:
            users |= _funcs_referencing(p)
        if len(users) != 1:
            continue
        new = users.pop()
        n.name(new, "resource_new_%s" % t,
               "Allocates the Resource for Data/Balance/%s.dat (create callback: Loaders::%s::%s)." % (t, t, t))
        callers = _callers(new)
        if len(callers) != 1:
            continue
        get_or_create = callers.pop()
        n.name(get_or_create, "resource_get_or_create_%s" % t,
               "The %s.dat resource from the resource manager's cache, made by resource_new_%s if not there "
               "(manager, &path, &path)." % (t, t))
        if t in rows:
            loaders = _funcs_referencing(rows[t])
            if len(loaders) == 1:
                n.name(loaders.pop(), "Loaders::%s::%s" % (t, t),
                       "Loads %s.dat into Loaders::%s: reads the file, checks the row size (L\"%s_Row\")." % (t, t, t))
        if t in paths:
            getters = {}
            for f in _funcs_referencing(paths[t]):
                func = ida_funcs.get_func(f)
                callees = _callees(f)
                if func.end_ea - func.start_ea > DAT_GETTER_MAX or get_or_create not in callees:
                    continue
                # dat_get: resource_manager() and get_or_create; _loaded also
                # waits for the load.
                kind = {2: "", 3: "_loaded"}.get(len(callees))
                if kind is not None:
                    getters.setdefault(kind, []).append(f)
            for kind, fs in getters.items():
                if len(fs) == 1:
                    n.name(fs[0], "dat_get_%s%s" % (t, kind),
                           "The Data/Balance/%s.dat resource into *out (resource_get_or_create_%s)%s." % (
                               t, t, ", once loaded" if kind else ""))
    print("dat_tables: %d tables, %d named, %d conflicts" % (len(at), len(n.named), len(n.conflicts)))
    for ea, current, wanted in n.conflicts:
        print("  conflict: %s is %s, the pass would name it %s" % (
            symbols._hex(ea - symbols._image_base()), current, wanted))
    return n


def run():
    strings = _strings()
    named = []
    conflicts = 0
    for p in (dat_tables,):
        n = p(strings)
        named += n.named
        conflicts += len(n.conflicts)
    symbols.extend_baseline(named)
    print("mechanical: %d named, %d conflicts" % (len(named), conflicts))
    return conflicts


if __name__ == "__main__":
    # idat -A -S"tools/ida/mechanical.py" DATABASE
    ida_auto.auto_wait()
    code = 1 if run() else 0
    ida_loader.save_database(None, 0)
    ida_pro.qexit(code)
