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
    action_types
                per action class registered by name (docs/game/monsters.md):
                Actions::<Name>::create, ::clone, ::on_skill_added,
                ::vftable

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
        """Names the function (or the global) at `ea` unless another name of
        ours is there."""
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
        comment = "%s\nconfirmed: tools/ida/mechanical.py %s" % (how, self.pass_name)
        func = ida_funcs.get_func(ea)
        if func is not None and func.start_ea == ea:
            ida_funcs.set_func_cmt(func, comment, True)
        else:
            ida_bytes.set_cmt(ea, comment, True)
        self.named.append(ea)

    def report(self, what):
        print("%s: %s, %d named, %d conflicts" % (self.pass_name, what, len(self.named), len(self.conflicts)))
        for ea, current, wanted in self.conflicts:
            print("  conflict: %s is %s, the pass would name it %s" % (
                symbols._hex(ea - symbols._image_base()), current, wanted))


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
    n.report("%d tables" % len(at))
    return n


def _string_ea(strings, text):
    eas = [ea for ea, t, _ in strings if t == text]
    return eas[0] if len(eas) == 1 else None


def _register_args(call):
    """[(name, variant, factory)] registered by the call to
    register_action_type at `call`: the name (rcx) and the variant (edx), and
    the factory record's qwords: {index: function} (r8 points at the record
    on the stack; its qwords are stored from registers loaded with lea just
    before). None when not read."""
    insns = []
    ea = call
    for _ in range(48):
        ea = idc.prev_head(ea)
        # Not past the previous call: the stack slots then are another
        # registration's.
        if ea == idc.BADADDR or _func_start(ea) != _func_start(call) \
                or idc.print_insn_mnem(ea) == "call":
            break
        insns.append(ea)
    insns.reverse()
    name = variant = record = None
    regs, stack = {}, {}
    for ea in insns:
        mnem = idc.print_insn_mnem(ea)
        op0 = idc.print_operand(ea, 0)
        if mnem == "lea" and idc.get_operand_type(ea, 1) == ida_ua.o_mem:
            target = idc.get_operand_value(ea, 1)
            if op0 == "rcx":
                name = target
            else:
                regs[op0] = target
        elif mnem == "lea" and op0 == "r8":
            record = idc.get_operand_value(ea, 1)
        elif mnem == "mov" and idc.get_operand_type(ea, 0) == ida_ua.o_displ \
                and idc.print_operand(ea, 1) in regs:
            stack[idc.get_operand_value(ea, 0)] = regs[idc.print_operand(ea, 1)]
        elif op0 == "edx":
            if mnem == "xor" and idc.print_operand(ea, 1) == "edx":
                variant = 0
            elif mnem == "mov" and idc.get_operand_type(ea, 1) == ida_ua.o_imm:
                variant = idc.get_operand_value(ea, 1)
    if variant is None or record is None:
        return None
    fields = {}
    for disp, target in stack.items():
        index = ((disp - record) & 0xFFFFFFFFFFFFFFFF) // 8
        if (disp - record) % 8 == 0 and index < 5:
            fields[index] = target
    names = [name] if name is not None else []
    if name is None:
        # A wrapper register_<x>(name, ...) passes on its caller's name: one
        # registration per caller.
        for c in idautils.CodeRefsTo(_func_start(call), 0):
            ea = idc.prev_head(c)
            for _ in range(4):
                if idc.print_insn_mnem(ea) == "lea" and idc.print_operand(ea, 0) == "rcx" \
                        and idc.get_operand_type(ea, 1) == ida_ua.o_mem:
                    names.append(idc.get_operand_value(ea, 1))
                    break
                ea = idc.prev_head(ea)
            else:
                return None
    texts = [idc.get_strlit_contents(s, -1, ida_nalt.STRTYPE_C) for s in names]
    if not texts or not all(texts):
        return None
    return [(t.decode(), variant, fields) for t in texts]


def _vtable_stored(start):
    """The last vtable `start` stores at offset 0 of an object: lea of a
    .rdata address into a register, then mov [reg], reg."""
    rdata = ida_segment.get_segm_by_name(".rdata")
    loaded, found = {}, None
    for ea in idautils.FuncItems(start):
        mnem = idc.print_insn_mnem(ea)
        if mnem == "lea" and idc.get_operand_type(ea, 1) == ida_ua.o_mem:
            target = idc.get_operand_value(ea, 1)
            if rdata.start_ea <= target < rdata.end_ea:
                loaded[idc.print_operand(ea, 0)] = target
        elif mnem == "mov" and idc.get_operand_type(ea, 0) == ida_ua.o_phrase \
                and idc.print_operand(ea, 1) in loaded:
            found = loaded[idc.print_operand(ea, 1)]
    return found


def _action_vtable(create):
    """The vtable of the action `create` makes: the last one it stores, or,
    when it constructs out of line, the last one the constructor it calls
    stores (the first callee that stores one)."""
    vt = _vtable_stored(create)
    if vt is not None:
        return vt
    for ea in idautils.FuncItems(create):
        insn = ida_ua.insn_t()
        if ida_ua.decode_insn(insn, ea) and insn.itype == ida_allins.NN_call \
                and insn.Op1.type == ida_ua.o_near:
            vt = _vtable_stored(insn.Op1.addr)
            if vt is not None:
                return vt
    return None


def action_types(strings=None):
    """docs/game/monsters.md, action types: every action class registers by
    name with Actions::register_action_type(name, variant, factory), the
    factory being {?, on_skill_added, clone, create, int}. Names per
    registration: Actions::<Name>::create / clone (with _variant<N> for a
    variant-only registration), on_skill_added and the vtable when no other
    registration shares them."""
    strings = strings if strings is not None else _strings()
    unrecognised = _string_ea(strings, "Attempt to register unrecognised ActionType: ")
    n = _Namer("action_types")
    if unrecognised is None:
        n.report("no 'unrecognised ActionType' string")
        return n
    # The string is formatted by a helper whose only caller is the register
    # function.
    helpers = _funcs_referencing(unrecognised)
    registers = set().union(*(_callers(h) for h in helpers)) if len(helpers) == 1 else set()
    if len(registers) != 1:
        n.report("register_action_type not found")
        return n
    register = registers.pop()
    regs = []
    for call in idautils.CodeRefsTo(register, 0):
        args = _register_args(call)
        if args is None:
            print("  action_types: call at %s not read" % symbols._hex(call - symbols._image_base()))
            continue
        for name, variant, fields in args:
            suffix = "" if variant == 0 else "_variant%d" % variant
            regs.append((name + suffix, dict(fields)))
    # Who uses each function or vtable, in any role: identical code is
    # folded, so one function can be one class's clone and another's create.
    uses = {}
    for name, fields in regs:
        if 3 in fields:
            vt = _action_vtable(fields[3])
            if vt is not None:
                fields["vt"] = vt
        for f in fields.values():
            uses.setdefault(f, set()).add(name)
    count = {}
    for name, _ in regs:
        count[name] = count.get(name, 0) + 1
    for name in sorted(k for k, v in count.items() if v != 1):
        print("  action_types: %s registered %d times, not named" % (name, count[name]))
    for name, fields in regs:
        if count[name] != 1:
            continue
        what = "the %s action (Actions::register_action_type)" % name
        for index, method, how in ((3, "create", "Creates %s: create(ActionContext*, shared_ptr<ActiveSkillInstance>*, u8)."),
                                   (2, "clone", "Clones %s: clone(const Action&)."),
                                   (1, "on_skill_added", "The on_skill_added hook of %s.")):
            if index in fields and uses[fields[index]] == {name} \
                    and list(fields.values()).count(fields[index]) == 1:
                n.name(fields[index], "Actions::%s::%s" % (name, method), how % what)
        if "vt" in fields and uses[fields["vt"]] == {name}:
            n.name(fields["vt"], "Actions::%s::vftable" % name, "The vtable of %s." % what)
    n.report("%d registrations" % len(regs))
    return n


def run():
    strings = _strings()
    named = []
    conflicts = 0
    for p in (dat_tables, action_types):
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
