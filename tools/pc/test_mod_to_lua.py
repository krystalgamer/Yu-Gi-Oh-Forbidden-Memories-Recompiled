#!/usr/bin/env python3
"""Test tools/pc/mod_to_lua.py: small pieces of C (tests/pc/mod_to_lua/pieces, a mod) run natively and as the script they are turned
into, in the game's own script runtime, over many numbers (tests/pc/mod_to_lua/run.c). Then faults put into the tool on purpose: each
has to be seen, by the pieces that are about it and with no word of any that is not.

  test_mod_to_lua.py [--keep DIR] [--m32] [--faults]     needs a clang; without one it is skipped (77)"""
import argparse, concurrent.futures, contextlib, copy, functools, glob, os, random, re, shutil, subprocess, sys, tempfile, traceback, zipfile
from unittest import mock

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
sys.path.insert(0, os.path.join(ROOT, "tools", "pc"))
import build_mod
import mod_to_lua
import mod_to_lua_c
import mod_to_lua_check as lua_check
import mod_to_lua_flow

HERE = os.path.join(ROOT, "tests", "pc", "mod_to_lua")
PIECES = os.path.join(HERE, "pieces")
RUNTIME = [*(f"src/pc/mods/{os.path.basename(path)}" for path in sorted(glob.glob(os.path.join(ROOT, "src", "pc", "mods", "lua_*.c")))), "src/pc/mods/json.c", "src/pc/platform/paths.c"]
SKIPPED = 77
PROGRAM = mod_to_lua_c.Program
Converter, Ranges, Pointers = mod_to_lua.Converter, mod_to_lua_flow.Ranges, mod_to_lua_flow.Pointers


def find_clang():
    found = build_mod.find_programs(os.environ.get("MEMORIES_MOD_CC"))
    return found[0] if found and found[1] else None


def flags_for(bits):
    """For this machine. Wrapping signed overflow, as the Android game's own mods have."""
    return [f"-m{bits}", "-O1", "-w", "-fwrapv", "-fno-strict-aliasing", "-fms-extensions", "-fsigned-char", "-ffp-contract=off", "-DMEMORIES_PC", "-D_LANGUAGE_C",
            "-DLANGUAGE_C", "-I", os.path.join(ROOT, "src"), "-I", os.path.join(ROOT, "tests", "pc"), "-fno-pie", *(["-msse2", "-mfpmath=sse"] if bits == 32 else [])]


def link(command, program):
    """clang compiling and linking in one go puts its objects in TMPDIR, and takes each % of that path for a character to draw
    by lot: a folder with one in its name is not found. So the objects go beside the program, by a path without folders."""
    return subprocess.run([*command, "-o", os.path.abspath(program)], capture_output=True, text=True, cwd=os.path.dirname(os.path.abspath(program)),
                          env={**os.environ, "TMPDIR": "."})


def build_objects(clang, out, bits, driver="run.c"):
    """run.c and the script runtime: what every program has. (the compiler, the objects)."""
    sources = [os.path.join(HERE, driver), *(os.path.join(ROOT, one) for one in RUNTIME), *sorted(glob.glob(os.path.join(ROOT, "src/pc/third_party/lua/*.c")))]

    def one(source):
        target = os.path.join(os.path.abspath(out), f"{bits}-{os.path.basename(os.path.dirname(source))}-{os.path.basename(source)}.o")
        done = subprocess.run([clang, *flags_for(bits), "-c", source, "-o", target], capture_output=True, text=True)
        return target, done.returncode, done.stderr
    with concurrent.futures.ThreadPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
        objects = list(pool.map(one, sources))
    for target, code, said in objects:
        if code:
            sys.exit(f"{target}\n{said}")
    return clang, [target for target, _, _ in objects]


def build_with(objects, folder, bits, *more):
    """The program: the .c files of a folder, with the rest."""
    program = os.path.join(folder, f"run{bits}")
    done = link([objects[0], *flags_for(bits), *more, *sorted(glob.glob(os.path.join(os.path.abspath(folder), "*.c"))), *objects[1], "-no-pie", "-s", "-lm"], program)
    if done.returncode:
        sys.exit(done.stderr)
    return program


def build(clang, out, bits):
    return shutil.move(build_with(build_objects(clang, out, bits), PIECES, bits), os.path.join(out, f"run{bits}"))


@functools.lru_cache(maxsize=None)
def program_of(source):
    return PROGRAM(source)


def read_once(source):
    """The C as clang reads it, once for all the conversions, without what the last one noted on it."""
    program = program_of(source)
    for unit in program.units:
        for symbol in {*unit.scope.values(), *unit.by_id.values()}:
            for root in (symbol.body, symbol.init):
                for node in mod_to_lua.walk(root) if root is not None else ():
                    node.range = None
                    node.d.pop("raw", None), node.d.pop("left", None)
    return program


def convert(folder, source=PIECES, once=True):
    """The pieces as a script: (its converter, the script)."""
    with mock.patch.object(mod_to_lua, "game_names", lambda: None), \
            mock.patch.object(mod_to_lua.c_side, "Program", read_once if once else PROGRAM):  # run.c lends other names than the game
        converter, text = mod_to_lua.translate(source)
    os.makedirs(folder, exist_ok=True)
    with open(os.path.join(folder, "main.lua"), "w", encoding="utf-8", newline="\n") as handle:
        handle.write(text)
    return converter, text


def run(program, folder, rounds, *more):
    done = subprocess.run([program, folder, str(rounds), *more], capture_output=True, text=True, timeout=120, errors="replace")
    return done.returncode, done.stdout + done.stderr


# --- faults put in on purpose ------------------------------------------------------------------------------------------------------
#
# Each: what is wrong, how to make it wrong, and the pieces (of run.c's files, by number) that have to notice. `anywhere`: others may too.

def helper(name, old, new):
    needs, text = mod_to_lua.HELPERS[name]
    assert old in text, (name, old)
    return mock.patch.dict(mod_to_lua.HELPERS, {name: (needs, text.replace(old, new))})


def method(owner, name, make):
    return mock.patch.object(owner, name, make(getattr(owner, name)))


def unwrapped(kind):
    """Numbers of one kind are never cut to their type."""
    def make(real):
        def narrow(self, expression, type_, bits=0):
            return expression if (type_.w, type_.s) == kind and not bits else real(self, expression, type_, bits)
        return narrow
    return method(Converter, "narrow", make)


def fallen(real):
    def leaves(self, nodes):
        return True
    return leaves


FAULTS = {
    "signed 32 bits do not wrap": (lambda: unwrapped((4, True)), {"numbers 0", "numbers 1", "numbers 2", "numbers 21"}),
    "unsigned 32 bits do not wrap": (lambda: unwrapped((4, False)), {"numbers 8", "numbers 9", "numbers 10", "numbers 21"}),
    "a u8 keeps all its bits": (lambda: unwrapped((1, False)), {"numbers 12", "numbers 24", "memory 6"}),
    "an s16 keeps all its bits": (lambda: unwrapped((2, True)), {"numbers 13", "numbers 24"}),
    "s8() takes the sign for a number": (lambda: helper("s8", "~ 0x80) - 0x80", "~ 0x80)"), {"numbers 13", "memory 0"}),
    "division rounds down": (lambda: helper("div", "q = q + 1", "q = q"), {"numbers 3", "numbers 5", "numbers 16", "numbers 22"}),
    "what is left over has the divisor's sign": (
        lambda: method(Converter, "operate", lambda real: lambda self, node, what, a, b, first, second, type_: mod_to_lua.op("%", a, b) if what == "%" and
                       type_.s else real(self, node, what, a, b, first, second, type_)), {"numbers 4", "numbers 5", "numbers 22"}),
    ">> of a negative number brings in zeros": (
        lambda: method(Converter, "operate", lambda real: lambda self, node, what, a, b, first, second, type_: real(
            self, node, what, a, b, (0, 1) if what == ">>" else first, second, type_)), {"numbers 7"}),
    "64 unsigned bits are compared as signed": (
        lambda: method(Converter, "compare", lambda real: lambda self, *given: signed(real(self, *given))), {"numbers 17"}),
    "a range is taken too small": (
        lambda: method(Ranges, "ev_of", lambda real: lambda self, node, state: (0, 100) if node.kind == "BinaryOperator" and node.d["opcode"] == "*" and
                       node.type.k == "int" else real(self, node, state)), {"numbers 2"}),
    "only the first turn of a loop counts for a range": (
        lambda: mock.patch.object(mod_to_lua_flow, "merge", lambda a, b: b if a is False else a), {"numbers 21"}),
    "x++ gives the new value": (
        lambda: method(Converter, "step", lambda real: lambda self, node, wanted: real(self, prefixed(node), wanted)), {"numbers 18"}),
    "0 is true": (  # the first loop that waits for one never ends
        lambda: method(Converter, "condition", lambda real: lambda self, node: truthful(self, real, node)), {"numbers 26"}),
    "structures are not copied": (
        lambda: mock.patch.object(Converter, "is_fresh", lambda self, node: True), {"memory 0", "memory 7"}),
    "an argument is the caller's own structure": (
        lambda: method(Converter, "by_value", lambda real: lambda self, node, param: self.value(node)), {"memory 0"}),
    "a variable whose address is taken is not shared": (
        lambda: method(Converter, "address", lambda real: lambda self, node, inner: boxed_copy(self, real, node, inner)), {"memory 3"}),
    "a pointer one place further": (lambda: helper("add", "p.at + n", "p.at + n + 1"), {"memory 2"}),
    "memmove from the front": (
        lambda: helper("move", "table.move(b, j, j + count - 1, i, a)", "for k = 0, count - 1 do a[i + k] = b[j + k] end"), {"memory 6"}),
    "memset leaves the last": (lambda: helper("fill", "local filled = 1", "local filled = 1 count = count - 1"), {"memory 6"}),
    "a field of the game's is read without its sign": (
        lambda: mock.patch.dict(mod_to_lua.WORDS, {(1, True): "u8"}), {"memory 8"}),
    "a field of bits starts one bit late": (
        lambda: method(Converter, "member", lambda real: lambda self, node: later_bit(real(self, node))), {"memory 10"}),
    "a stored pointer is read as a number of its own": (
        lambda: method(Converter, "size", lambda real: lambda self, type_: real(self, type_) + (type_.k == "rec")), {"memory 8", "memory 9", "memory 12"}),
    "a case never runs into the next": (lambda: method(Converter, "leaves", fallen), {"control 0"}),
    "a loop's last turn is left out": (
        lambda: method(Converter, "counted", lambda real: lambda self, node: shorter(real(self, node))), {"control 1", "control 3", "numbers 21"}),
    "a loop counts to where the end was": (
        lambda: mock.patch.object(Converter, "may_change", lambda self, calls, symbol: False), {"control 4"}),
    "a counter is forgotten after its loop": (
        lambda: method(Converter, "live", lambda real: lambda self, node, symbol, after, left, again: forgetful(self, real, node, symbol, after, left, again)),
        {"control 2"}),
    "what a call changed is read before it": (
        lambda: method(Converter, "several", lambda real: lambda self, makers: [make() for make in makers]), {"control 8"}),
    "&& works out both sides": (
        lambda: method(Converter, "both", lambda real: lambda self, node: both_sides(self, node)), {"numbers 18"}),
    "a setting keeps mod.json's default": (lambda: mock.patch.dict(os.environ, {"PIECES_OTHER": "7"}), {"control 7"}),
    "snprintf does not cut": (lambda: mock.patch.object(Converter, "cut", staticmethod(lambda text, keep: text.s)), {"texts 0"}),
    "strcmp is the other way round": (lambda: helper("strcmp", "if order ~= 0 then return order end", "if order ~= 0 then return -order end"), {"texts 1"}),
    "strtol stops one short": (lambda: helper("strtol", "skipped + count", "skipped + count - 1"), {"texts 4"}),
    "characters above 127 have no sign": (lambda: helper("str", "of[first] & 0xFF", "of[first] & 0x7F"), {"texts 2"}),
    "state is a local of the script's": (
        lambda: method(Converter, "reference", lambda real: lambda self, symbol: real(self, symbol).replace("yfm.state.", "KEPT_")), {"texts 6"}),
    "the holes of an initialiser are left out": (
        lambda: method(Converter, "initial", lambda real: lambda self, type_, node, *rest: real(self, type_, without_holes(type_, node), *rest)), {"review 0"}),
    "a field of bits has room for more": (
        lambda: method(Converter, "narrow", lambda real: lambda self, e, type_, bits=0: e if bits else real(self, e, type_)), {"review 1", "review 18"}),
    "a macro that does something is a number": (lambda: mock.patch.object(Converter, "is_plain", staticmethod(lambda node: True)), {"review 3"}),
    "a structure changed by a pointer is not seen to be": (lambda: mock.patch.object(Converter, "is_written", lambda self, record, writes: False), {"review 4"}),
    "signed and unsigned bytes are one kind": (
        lambda: both(mock.patch.object(Pointers, "typed", lambda self, space, cell, type_: None), mock.patch.object(mod_to_lua_flow, "alike", lambda a, b: True),
                     mock.patch.object(mod_to_lua, "alike", lambda a, b: True)), {"review 5"}),
    "a loop's test sees the body's names": (
        lambda: mock.patch.object(Converter, "closed", lambda self, body, always=False: self.inside(body)), {"review 7"}),
    "the left side is worked out first": (lambda: mock.patch.object(Converter, "busy", staticmethod(lambda node: False)), {"review 8"}),
    "a row of an array has its own end": (lambda: mock.patch.object(Pointers, "plain_rows", staticmethod(lambda node: False)), {"review 9"}),
    "bool is a small number": (
        lambda: method(Converter, "narrow", lambda real: lambda self, e, type_, bits=0: e if type_.name == "_Bool" else real(self, e, type_, bits)), {"review 11"}),
    "printf prints the whole number": (
        lambda: mock.patch.object(Converter, "printed_number", lambda self, node, one, width, signed: self.integer(one)), {"review 13"}),
    "a name of the C's is used again": (lambda: method(Converter, "temporary", lambda real: lambda self, word="value": reused(self, word)), {"review 14"}),
    "NULL is a text": (lambda: helper("bytes", "if not text then return nil end", 'text = text or ""'), {"review 15"}),
    "a call from inside a hook is the game's": (lambda: helper("call_hooked", "if running[name]", "if nil"), {"review 100"}),
    "an unknown limit ends the script": (lambda: helper("asked", "pcall(call, ...)", "true, call(...)"), {"review 19"}),
    # These three leave something out or do it twice: the tool finds that by itself, and the script ends at the todo.
    "a call that stands by itself is left out": (
        lambda: method(Converter, "effect", lambda real: lambda self, node, *more: self.value(mod_to_lua.peel(node)) and None if (
            mod_to_lua.peel(node).kind == "CallExpr" and self.function.name == "calls_alone") else real(self, node, *more)), {"review 22"}),
    "a place that a function gives is asked for twice": (lambda: mock.patch.object(Converter, "steady", lambda self, place: place), {"review 8"}),
    "a goto over a local of the tool's": (lambda: mock.patch.object(mod_to_lua, "beside_label", lambda node: False), {"control 5"}),
    "a float is what clang prints": (
        lambda: mock.patch.object(Converter, "of_FloatingLiteral", lambda self, node, low: mod_to_lua.E(repr(float(node.d["value"])), still=True)), {"review 23"}),
    "an event's change is dropped": (
        lambda: method(Converter, "event_writes", lambda real: lambda self, function: real(self, function) - {"b"}), {"event damage"}),
}


# The same for the pieces of traps/ and the mods of mods/ (small letters, then "mods/").
TRAP_FAULTS = {
    "what a hook is given is the mod's": (lambda: mock.patch.object(Pointers, "games_own", staticmethod(lambda node, cell: None)), "hook_only_fields"),
    "structures of one name are one": (lambda: mock.patch.object(mod_to_lua_c.Unit, "meaning", lambda self, text: ""), "same_names_two_files"),
    "a copy of the game's structure is zeros": (lambda: mock.patch.object(Ranges, "spoil_record", lambda self, record: None), "game_struct_through"),
    "what && said holds after a change": (lambda: mock.patch.object(mod_to_lua_flow, "changed_names", lambda node: set()), "refine_and"),
    "a text's lines lose their blanks": (
        lambda: method(mod_to_lua, "quoted", lambda real: lambda data: real(data).replace("\\n  ", "\\n\\z\n  ")), "indent"),
    "a file gets a text up to its 0": (lambda: mock.patch.object(mod_to_lua_flow.Texts, "length_of", lambda self, size, count, text: True), "write_forms"),
    "every text that is read gets a buffer for good": (lambda: helper("lent", "mine.next % 8 + 1", "mine.next + 1"), "mods/text_hash"),
    "pointers into the state stay with the old table": (lambda: mock.patch.object(Converter, "points_into_state", lambda self, space: False), "mods/state_menu"),
    "a phase is asked for, and what stands before it forgotten": (lambda: method(Converter, "phases", lambda real: lambda self, function: without_effects(self, real, function)),
                                                                 "mods/phase_effect"),
    "damage below 0": (lambda: mock.patch.object(Converter, "held", lambda self, node, function, all_of_it, event, name, letter: f"event.{letter}"), "mods/damage_odd"),
    "a field of a file is looked for by its name and a number": (lambda: helper("packed", "i > 0 and first + i or first", "first + i"), "fields_of_a_save"),
    "a file stops at the end of a field": (lambda: mock.patch.object(Pointers, "streamed", lambda self, node, value, total, what: None), "on_into_the_next_field"),
    "a limit stays when its structure changes": (lambda: mock.patch.object(mod_to_lua, "holds", lambda type_, record: False), "limit_whole_struct"),
}


def without_effects(self, real, function):
    with mock.patch.object(mod_to_lua, "effects", lambda node: []):
        return real(self, function)


def signed(found):
    found.s = re.sub(r"math\.ult\((.+), (.+)\)", r"(\1 < \2)", found.s)
    return found


def without_holes(type_, node):
    if node.kind == "InitListExpr" and type_.k == "array":
        node = copy.copy(node)
        node.inner = [one for one in node.inner if one.kind != "ImplicitValueInitExpr"]
    return node


def reused(self, word):
    self.temporaries += 1
    return f"{word}{self.temporaries}"


@contextlib.contextmanager
def both(*patches):
    with contextlib.ExitStack() as stack:
        for one in patches:
            stack.enter_context(one)
        yield


def prefixed(node):
    if node.d["opcode"] in ("++", "--") and node.d.get("isPostfix"):
        node = copy.copy(node)
        node.d = dict(node.d, isPostfix=False)
    return node


def truthful(self, real, node):
    found = real(self, node)
    if found.s.endswith(" ~= 0") and found.bind == mod_to_lua.COMPARE:
        return mod_to_lua.E(found.s[:-5], mod_to_lua.UNARY, True)
    return found


def boxed_copy(self, real, node, inner):
    found = real(self, node, inner)
    return mod_to_lua.E(re.sub(r"^ptr\(([xy]), 0\)$", r"ptr({[0] = \1[0]}, 0)", found.s))


def later_bit(place):
    if place.bits:
        place.first_bit += 1
    return place


def shorter(found):
    if found:
        symbol, first, last, by = found
        return symbol, first, mod_to_lua.op("-", last, mod_to_lua.number(int(by))), by
    return found


def forgetful(self, real, node, symbol, after, left, again):
    return real(self, node, symbol, False, False, again) if node.kind == "ForStmt" else real(self, node, symbol, after, left, again)


def both_sides(self, node):
    left, right = self.condition(node.inner[0]), self.condition(node.inner[1])
    return mod_to_lua.op("and" if node.d["opcode"] == "&&" else "or", left, right, truth=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--keep", help="the folder to work in, kept")
    parser.add_argument("--m32", action="store_true", help="a 32-bit program as well")
    parser.add_argument("--faults", action="store_true", help="put each fault into the tool as well, and see that the pieces notice it (some minutes): after a change to either")
    options = parser.parse_args()
    clang = find_clang()
    if not clang:
        print("no clang: skipped")
        return SKIPPED
    if os.name == "nt":  # run.c holds the game's memory below 2 GiB as only the other systems let it
        print("not on Windows: skipped")
        return SKIPPED
    work = options.keep or tempfile.mkdtemp(prefix="mod-to-lua-")
    os.makedirs(work, exist_ok=True)
    bad = []
    try:
        programs = [build(clang, work, 64)] + ([build(clang, work, 32)] if options.m32 else [])
        good = os.path.join(work, "good")
        converter, _ = convert(good)
        for gap in converter.report.gaps:
            bad.append(f"not converted: {gap[:3]}")
        for program in programs:
            code, said = run(program, good, 3000)
            print(f"{os.path.basename(program)}: {said.strip()}")
            if code:
                bad.append(f"{os.path.basename(program)}: the script is not the C")
        if converter.new_manifest()["settings"][1]["default"] != 3 or converter.new_manifest()["settings"][0]["default"] != 12:
            bad.append("the new mod.json has other defaults than the C")
        bad += idioms(os.path.join(work, "idioms"), (64, 32) if options.m32 else (64,))
        bad += whole_mods(os.path.join(work, "mods"), (64, 32) if options.m32 else (64,))
        bad += traps(os.path.join(work, "traps"), (64, 32) if options.m32 else (64,))
        bad += checker(os.path.join(work, "check"), [os.path.join(good, "main.lua"), *glob.glob(os.path.join(work, "mods", "*", "lua", "main.lua"))])
        bad += gaps(work)
        bad += models(work)
        bad += command_line(work)
        bad += comparison(os.path.join(work, "compare"))
        sys.path.insert(0, HERE)
        import random_c  # which imports this file
        os.makedirs(os.path.join(work, "random"))
        for seed, what, said in random_c.many(1, 4, (64,), os.path.join(work, "random"), min(4, os.cpu_count() or 1))[0]:
            bad.append(f"random_c.py's program {seed}: {what}\n{said}")
        if not bad and options.faults:
            bad += faults(programs[0], work)
    finally:
        if not options.keep:
            shutil.rmtree(work, ignore_errors=True)
    print("\n".join(bad) or "mod_to_lua: all good")
    return bool(bad)


# --- what cannot be converted ------------------------------------------------------------------------------------------------------

LEFT = """#include "pieces.h"
#include "pc/mods/modapi.h"
#include <stdlib.h>
#include <string.h>
static const MemoriesModHost *host;
static union { s32 whole; s16 half[2]; } both;
static int numbers[4];
static int by_size(const void *a, const void *b) { return *(const int *)a - *(const int *)b; }
static s32 left(s32 which, s32 a, s32 b)
{
    if (which == 1) both.half[0] = (s16)a;
    if (which == 2) {
        a += 1;
        return bsearch(&a, numbers, 4, sizeof(int), by_size) != NULL; //@ bsearch
    }
    if (which == 3) SomethingOfThePort(a); //@ SomethingOfThePort
    if (which == 4) return (s32)host->now_us(host); //@ clock
    if (which == 5) return ((s32 (*)(s32))gTest_aRecords[a & 3].next)(b); //@ address
    if (which == 6) return ModelService_Sounds(0, a, 0, 4); //@ yfm.model.sounds
    if (which == 7) return ({ s32 inside = a; inside * 2; }); //@ StmtExpr
    if (which == 8) __asm__("nop"); //@ GCCAsmStmt
    if (which == 9) return (s32)((__int128)a * b >> 40); //@ __int128
    if (which == 10) { s32 sized[(a & 7) + 1]; sized[0] = b; return sized[0]; } //@ worked out as it runs
    if (which == 11) { static u8 big[70000]; *(s32 *)&big[a & 0xFFF] = b; return big[a & 0xFFF]; } //@ 65,536
    if (which == 12) return __atomic_load_n(&numbers[1], 0); //@ Atomic
    if (which == 14) { a /= sizeof(s16); return a; } //! a line about long
    if (which == 13) return __builtin_clz((u32)a); //@ clz
    if (which == 15) srand((u32)a);
    return a + b;
}
static void pads(MemoriesModEvent *event) { event->b = 0; }
int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod)
{
    host = from;
    if (host->setting(host, "pads", 0)) host->subscribe(host, MEMORIES_EVENT_INPUT, 0, pads); //@ yfm.input.take
    return host->hook(host, (void *)SD_EnqueueCdFade, (void *)left, NULL) != 0;
}
"""


CAUSE = """#include "types.h"
#include "pc/mods/modapi.h"
#include <string.h>
struct task { struct task *next; int due;
    union { int amount; const char *text; } u;
};
static struct task pool[4], *first;
static void add(int n) { struct task *t = &pool[n & 3]; t->due = n; t->u.amount = n * 2; t->next = first; first = t; }
static int sum(void) { const struct task *t; int n = 0; for (t = first; t; t = t->next) { n += t->due; n -= t->u.amount; } return n; }
static void frame(void) { add(3); if (sum() > 9) first = first->next; }
int MemoriesModInit(const MemoriesModHost *host, MemoriesMod *mod) { (void)host; mod->api = MEMORIES_MOD_API, mod->frame = frame; return 1; }
"""


def checker(work, scripts):
    """mod_to_lua_check.py says of a script what the port's Lua says: of these whole, and with a word gone, twice or another in its place."""
    os.makedirs(work, exist_ok=True)
    clang, lua = find_clang(), sorted(glob.glob(os.path.join(ROOT, "src/pc/third_party/lua/*.c")))
    program = os.path.join(work, "load")
    done = link([clang, *flags_for(64), "-O0", os.path.join(HERE, "load.c"), *lua, "-no-pie", "-lm"], program)
    if done.returncode:
        return [f"load.c: {done.stderr[-400:]}"]
    r, given, said, bad = random.Random(1), [], [], []
    extra = ["end", "do", "local x = 1", "goto x", "::x::", "break", "return", "x", "=", "(", ")", "then", "...", "local function x() end", ";", "until x", "repeat"]
    for path in scripts:
        with open(path, encoding="utf-8") as handle:
            text = handle.read()
        found = [one.span() for one in lua_check.LEXEME.finditer(text) if one.lastgroup not in ("space", "comment", "c")]
        for turn in range(1 + 200 // len(scripts)):
            changed = text
            if turn:
                a, b = r.choice(found)
                changed = text[:a] + r.choice(["", text[a:b] + " " + text[a:b], " " + r.choice(extra) + " ", " " + r.choice(extra) + " " + text[a:b]]) + text[b:]
            given.append(changed.encode("utf-8"))
            try:
                lua_check.Script(changed)
                said.append("ok")
            except lua_check.LuaError as error:
                said.append(str(error))
    real = subprocess.run([program], input=b"".join(b"%d\n%s" % (len(one), one) for one in given), capture_output=True).stdout.decode("utf-8", "replace").split("\n")
    if len(real) != len(given) + 1:
        return [f"load.c told of {len(real) - 1} scripts of {len(given)}"]
    for number, (ours, its) in enumerate(zip(said, real)):
        if (ours == "ok") != (its == "ok"):
            bad.append(f"script {number}: the check says {ours}, and Lua {its}")
    print(f"the check of a script: {len(given)} scripts, {sum(one != 'ok' for one in real if one)} that Lua does not load, {len(bad)} told otherwise")
    return bad[:10]


def whole_mod(job):
    """A mod of mods/, converted whole and driven beside its C: what is wrong, or ""."""
    name, work, objects = job
    folder = os.path.join(work, name)
    os.makedirs(folder, exist_ok=True)
    shutil.copyfile(os.path.join(HERE, "mods", name + ".c"), os.path.join(folder, name + ".c"))
    shutil.copyfile(os.path.join(PIECES, "pieces.h"), os.path.join(folder, "pieces.h"))
    with open(os.path.join(folder, "mod.json"), "w", encoding="utf-8") as handle:
        handle.write('{"id": "%s", "library": "%s"}' % (name, name))
    try:
        converter, _ = convert(os.path.join(folder, "lua"), folder, once=False)
    except Exception:  # noqa: BLE001 - whatever it is, it is a mistake, and may hold what cannot be sent
        return f"{name}: {traceback.format_exc()[-900:]}"
    if converter.report.gaps:
        return f"{name}: not converted: {converter.report.gaps[0][:3]}, {len(converter.report.gaps)} in all"
    if name == "parser":  # it goes through more than 32 bits of a long, as the report says
        objects = {64: objects[64]}
        if not any("64 bits here and 32" in why for *_, why in converter.report.notes):
            return f"{name}: no line about long"
    for bits, some in objects.items():
        program = build_with(some, folder, bits, "-Drand=mod_rand", "-Dsrand=mod_srand")
        for seed in ("1", "2", "7"):
            code, said = run(program, os.path.join(folder, "lua"), 2000, seed)
            if code:
                return f"{name}, {bits} bits, seed {seed}: {said.strip()[-600:]}"
        os.remove(program)
    return ""


TRAP = """#include "pieces.h"
#include "pc/mods/modapi.h"
#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static const MemoriesModHost *hh;
#define LOG(...) hh->log(hh, __VA_ARGS__)
%s
static s32 every(s32 w, s32 a, s32 b) { (void)w; return t(a, b); }
const int piece_counts[] = {1, 0, 0, 0, 0};
#ifndef INIT
#define INIT
#endif
int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod) { hh = from; mod->api = MEMORIES_MOD_API; INIT; return hh->hook(hh, (void *)Color_HslToBgr555Pixel, (void *)every, NULL); }
"""


def trap(job):
    """One piece of traps/, a mod by itself: what is wrong, or ""."""
    name, wanted, text, work, objects = job
    folder = os.path.join(work, name)
    os.makedirs(folder)
    first, *others = re.split(r"^//@ (\w+\.\w+)\n", text, flags=re.M)
    for at in range(0, len(others), 2):
        body, _, after = others[at + 1].partition("//@@\n")
        first += after
        with open(os.path.join(folder, others[at]), "w", encoding="utf-8") as handle:
            handle.write('#include "pieces.h"\n#include <stdio.h>\n#include <string.h>\n' * others[at].endswith(".c") + body)
    with open(os.path.join(folder, "trap.c"), "w", encoding="utf-8") as handle:
        handle.write(TRAP.replace("%s", first))
    shutil.copyfile(os.path.join(PIECES, "pieces.h"), os.path.join(folder, "pieces.h"))
    with open(os.path.join(folder, "mod.json"), "w", encoding="utf-8") as handle:
        handle.write('{"id": "trap", "library": "trap"}')
    try:
        converter, _ = convert(os.path.join(folder, "lua"), folder, once=False)
        if wanted.startswith("!"):
            whys = [why for _, _, why, _ in converter.report.gaps]
            return "" if any(wanted[1:].strip() in why for why in whys) else f"{name}: should be left to do: {whys}"
        if converter.report.gaps:
            return f"{name}: not converted: {converter.report.gaps[0][:3]}"
        for bits in [int(wanted)] if wanted else objects:
            program = build_with(objects[bits], folder, bits)
            code, said = run(program, os.path.join(folder, "lua"), 300)
            if code:
                return f"{name}, {bits} bits: {said.strip()[:500]}"
    except (Exception, SystemExit):  # noqa: BLE001 - whatever it is, it is a mistake, and may hold what cannot be sent
        return f"{name}: {traceback.format_exc()[-900:]}"
    finally:
        shutil.rmtree(folder, ignore_errors=True)
    return ""


def trap_jobs(work, objects, only=()):
    jobs = []
    for path in sorted(glob.glob(os.path.join(HERE, "traps", "*.c"))):
        with open(path, encoding="utf-8") as handle:
            head, *parts = re.split(r"^//# (\w+)(.*)\n", handle.read(), flags=re.M)
        jobs += [(name, wanted.strip(), head + text, work, objects) for name, wanted, text in zip(parts[::3], parts[1::3], parts[2::3]) if not only or name in only]
    return jobs


def traps(work, widths=(64,), only=()):
    """traps/: what was wrong once, or might be: "//# name" begins each, with "64" where the 32-bit C is another, or "! words" where a todo has to say them.
    "//@ other.c" begins a second file of its, up to "//@@"."""
    os.makedirs(work, exist_ok=True)
    jobs = trap_jobs(work, {bits: build_objects(find_clang(), work, bits) for bits in widths}, only)
    with concurrent.futures.ProcessPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
        bad = [one for one in pool.map(trap, jobs) if one]
    print(f"traps: {len(jobs) - len(bad)} of {len(jobs)} as they should be")
    return bad


def idioms(work, widths=(64,)):
    """idioms/: small functions as people write them, each folder a mod with one hook that gets to all of them (run.c, as random_c.py's)."""
    bad, names = [], sorted(os.listdir(os.path.join(HERE, "idioms")))
    os.makedirs(work, exist_ok=True)
    objects = {bits: build_objects(find_clang(), work, bits) for bits in widths}
    for name in names:
        folder = os.path.join(work, name)
        shutil.copytree(os.path.join(HERE, "idioms", name), folder, dirs_exist_ok=True)
        shutil.copyfile(os.path.join(PIECES, "pieces.h"), os.path.join(folder, "pieces.h"))
        with open(os.path.join(folder, "mod.json"), "w", encoding="utf-8") as handle:
            handle.write('{"id": "%s", "library": "%s"}' % (name, name))
        converter, _ = convert(os.path.join(folder, "lua"), folder, once=False)
        bad += [f"idioms/{name}: not converted: {gap[:3]}" for gap in converter.report.gaps]
        for bits, some in objects.items():
            program = build_with(some, folder, bits)
            code, said = run(program, os.path.join(folder, "lua"), 1000)
            os.remove(program)
            if code:
                bad.append(f"idioms/{name}, {bits} bits: {said.strip()[:600]}")
    print(f"idioms: {len(names)} folders, {'the same' if not bad else 'wrong'}")
    return bad


def whole_mods(work, widths=(64,), names=None):
    names = names or sorted(os.path.splitext(os.path.basename(path))[0] for path in glob.glob(os.path.join(HERE, "mods", "*.c")))
    os.makedirs(work, exist_ok=True)
    objects = {bits: build_objects(find_clang(), work, bits, "drive.c") for bits in widths}
    with concurrent.futures.ProcessPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
        bad = [one for one in pool.map(whole_mod, [(name, work, objects) for name in names]) if one]
    print(f"whole mods: {len(names) - len(bad)} of {len(names)} the same over three runs of 2,000 frames")
    return bad


# The model service's calls (src/pc/models/model_service.h) come over whole, for yfm.model of API 4.
MODEL = """#include "pc/mods/modapi.h"
#include "pc/models/model_service.h"
#include <string.h>
int Cards_ModelId(int card);
static const MemoriesModHost *host;
static int self, model, turn, sx, sy;
static void frame(void)
{
    ModelPose pose; ModelBounds seen; ModelBody body; ModelAnimation now; ModelEffect effect;
    if (!ModelService_Begin(self, 0, 1)) return;
    if (!model) model = ModelService_Load(self, Cards_ModelId(35), 0);
    ModelService_Pose(&pose);
    pose.yaw = turn += 8;
    ModelService_Bounds(self, model, &pose, &seen), ModelService_Body(self, model, turn, &body);
    pose.y -= body.feet;
    if (ModelService_Draw(self, model, &pose, NULL) && ModelService_Project(self, 0, body.x, 0, body.z, &sx, &sy, NULL)) host->log(host, "%d %d", sx, seen.left);
    ModelService_Animation(self, model, &now);
    if (now.stopped && ModelService_RowFrames(self, model, -1) && ModelService_Effect(self, model, 0, 5, 6)) ModelService_Play(self, model, -1, turn, 1);
    if (ModelService_EffectState(self, model, &effect) && effect.hit) ModelService_EffectEnd(self), ModelService_Seek(self, model, 1, 0), ModelService_Speed(self, model, 60);
    {
        ModelPlace parts[8]; ModelSound sounds[64]; int i, n = ModelService_Parts(self, model, &pose, parts, 8);
        for (i = 0; i < n; i++) sx += parts[i].x;
        n = ModelService_Sounds(self, model, sounds, 64);
        for (i = 0; i < n; i++) sy += sounds[i].when / 16 + sounds[i].voice;
    }
    ModelService_End(self);
}
static void end(void) { ModelService_Free(self, model); }
int MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod)
{
    host = from, self = ModelService_Owner(from->id);
    mod->api = MEMORIES_MOD_API, mod->frame = frame, mod->shutdown = end;
    return 1;
}
"""


def models(work):
    """Whole, and with yfm.model's words."""
    source = os.path.join(work, "model")
    os.makedirs(source, exist_ok=True)
    with open(os.path.join(source, "model.c"), "w", encoding="utf-8") as handle:
        handle.write(MODEL)
    with open(os.path.join(source, "mod.json"), "w", encoding="utf-8") as handle:
        handle.write('{"id": "model", "library": "model"}')
    converter, lua = convert(os.path.join(work, "model-lua"), source)
    bad = [f"the model calls: {gap[:3]}" for gap in converter.report.gaps] + [f"the model calls: {why}" for *_, why in converter.report.notes if "as the mod is loaded" in why]
    return bad + [f"the model calls: no {word}" for word in ("yfm.version >= 4", "yfm.model.load(35", "yaw & 4095", "yfm.model.effect_end()", "yfm.model.has(model)", "model_free_all()", "yfm.model.sounds(", "yfm.model.parts(") if word not in lua]


def gaps(work):
    """Each thing that has no translation is a todo in its place, told by its line, and nothing else is."""
    source, bad = os.path.join(work, "left"), []
    os.makedirs(source, exist_ok=True)
    text = LEFT.replace('#include "pieces.h"', '#include "pieces.h"\nvoid SomethingOfThePort(s32 a);\nint ModelService_Sounds(int owner, int model, void *out, int most);')
    with open(os.path.join(source, "left.c"), "w", encoding="utf-8") as handle:
        handle.write(text)
    shutil.copyfile(os.path.join(PIECES, "pieces.h"), os.path.join(source, "pieces.h"))
    with open(os.path.join(source, "mod.json"), "w", encoding="utf-8") as handle:
        handle.write('{"id": "left", "library": "left"}')
    converter, lua = convert(os.path.join(work, "left-lua"), source)
    wanted = {number: line.split("//@ ")[1] for number, line in enumerate(text.split("\n"), 1) if "//@ " in line}
    found = {line: why for _, line, why, _ in converter.report.gaps}
    for line, word in wanted.items():
        if word not in found.get(line, ""):
            bad.append(f"line {line} should be left to do for \"{word}\": {found.get(line)}")
        elif f'todo("left.c:{line}: ' not in lua:
            bad.append(f"line {line} has no todo in the script")
    long = next(number for number, line in enumerate(text.split("\n"), 1) if "//! " in line)
    if not any("size_t" in why and f"left.c:{long}" in why for _, _, why in converter.report.notes):
        bad.append(f"no line of the report says that size_t is another in line {long}")
    bad += [f"line {line} is left to do: {why}" for line, why in found.items() if line not in wanted]
    said, whole, left = mod_to_lua.told(converter)
    if not any("srand is left out" in why for *_, why in converter.report.notes):
        bad.append("no line of the report says that srand is left out")
    if left != len(wanted) or f"{whole - left} of {whole} lines" not in said or "mod_compare.py" not in said:
        bad.append(f"the report counts {left} lines left, and they are {len(wanted)}")
    causes = []
    for name, text in (("union", CAUSE),):  # one line in a structure that leaves every place that uses it to do
        folder = os.path.join(work, name)
        os.makedirs(folder, exist_ok=True)
        with open(os.path.join(folder, "one.c"), "w", encoding="utf-8") as handle:
            handle.write(text)
        with open(os.path.join(folder, "mod.json"), "w", encoding="utf-8") as handle:
            handle.write('{"id": "one", "library": "one"}')
        causes = mod_to_lua.told(convert(os.path.join(work, name + "-lua"), folder)[0])[0].split("\n")[1:2]
    if not causes or "the union at one.c:5" not in causes[0] or not re.match(r"  \d+ of the \d+ places come from ", causes[0]):
        bad.append(f"the report does not begin with what makes most of the places: {causes}")
    manifest = converter.new_manifest()
    if manifest != {"id": "left", "script": "main.lua", "script_game": True}:
        bad.append(f"mod.json is {manifest}")
    print(f"what is left to do: {len(wanted)} places, {'as they should be' if not bad else 'wrong'}")
    return bad


def seen_by(name, program, work):
    """The pieces that notice a fault: (whether the run failed, which, what it printed)."""
    folder = os.path.join(work, re.sub(r"\W+", "-", name))
    with FAULTS[name][0]():
        convert(folder)
        code, said = run(program, folder, 300)
    return code, set(re.findall(r"^((?:numbers|memory|control|texts|review) \d+|event \w+)", said, re.M)), said


def command_line(work):
    """What the command does with files, and what it says: every case a folder of its own."""
    bad, number = [], 0
    script = os.path.join(ROOT, "tools", "pc", "mod_to_lua.py")
    plain = '#include "pc/mods/modapi.h"\nint MemoriesModInit(const MemoriesModHost *from, MemoriesMod *mod) { mod->api = MEMORIES_MOD_API; return 1; }\n'
    good = {"mod.json": '{"id": "m", "library": "m"}', "m.c": plain}

    def case(name, files, before, arguments, code, *words, kept=None, env=None):
        nonlocal number
        number += 1
        folder = os.path.join(work, "cli", str(number), "mod é")
        beside = os.path.dirname(folder)
        for base, some in ((folder, files), (os.path.join(beside, "out"), before)):
            for path, text in some.items():
                os.makedirs(os.path.dirname(os.path.join(base, path)), exist_ok=True)
                with open(os.path.join(base, path), "w", encoding="utf-8") as handle:
                    handle.write(text)
        done = subprocess.run([sys.executable, script, folder, *(one.replace("@", beside) for one in arguments)], capture_output=True,
                              env={**os.environ, "PYTHONIOENCODING": "utf-8", **(env or {})})
        said = (done.stdout + done.stderr).decode("utf-8", "replace")
        if (done.returncode != 0) != code or "Traceback" in said or not all(word in said for word in words):
            bad.append(f"the command, {name}: {done.returncode}: {said.strip()[-400:]}")
        for base, some in ((folder, files), (os.path.join(beside, "out"), before if kept is None else kept)):
            for path, text in some.items():
                with open(os.path.join(base, path), encoding="utf-8") as handle:
                    if handle.read() != text:
                        bad.append(f"the command, {name}: {path} was changed")
        return beside

    out = ("--out", "@/out")
    beside = case("as it should be", {**good, "art/icon.png": "p"}, {}, (*out, "--report", "@/told.txt"), False, "nothing is known to be left")
    if sorted(os.listdir(os.path.join(beside, "out"))) != ["art", "main.lua", "mod.json"] or not os.path.exists(os.path.join(beside, "told.txt")):
        bad.append(f"the command writes {os.listdir(os.path.join(beside, 'out'))}")
    case("a file of the mod's is there", {**good, "icon.png": "new"}, {"icon.png": "old"}, out, True, "icon.png", "--force")
    case("--force", {**good, "icon.png": "new"}, {"icon.png": "old"}, (*out, "--force"), False, kept={"icon.png": "new"})
    case("a report over a file", good, {"told.txt": "old"}, ("--out", "@/other", "--report", "@/out/told.txt"), True, "told.txt")
    case("a report over the C", good, {}, (*out, "--report", "@/mod é/m.c", "--force"), True, "--report")
    case("a report into no folder", good, {}, (*out, "--report", "@/none/told.txt"), True, "--report")
    case("a library and a script", {**good, "mod.json": '{"id": "m", "library": "m", "script": "main.lua"}', "main.lua": "-- mine"}, {}, out, True, "script")
    case("a comma too much", {**good, "mod.json": '{"id": "m", "library": "m",}'}, {}, out, True, "mod.json")
    case("a setting that is a text", {**good, "mod.json": '{"id": "m", "library": "m", "settings": [{"key": "k", "default": "abc"}]}'}, {}, out, False, "nothing is known to be left")
    case("only what was built", {"mod.json": '{"id": "m", "library": "bin/m.so"}', "bin/m.so": "x"}, {}, out, True, "the .c files are needed")
    case("C beside an object without its C", {**good, "m.c": "int more(int n) { return n + 1; }\n", "base.o": "x"}, {}, out, True, "no MemoriesModInit", "cannot be converted")
    case("a script and a program", {"mod.json": '{"id": "m", "script": "main.lua"}', "main.lua": "", "tool.exe": "x"}, {}, out, False, "works as it is")
    case("C in a folder below, and what was built", {**good, "more/x.c": "int x;", "m.so": "x"}, {}, out, False, "more/x.c")
    if os.name != "nt" and os.geteuid():
        shut = case("(a folder to shut)", good, {"old.txt": "x"}, ("--out", "@/other"), False)
        os.chmod(shut, 0o500)
        done = subprocess.run([sys.executable, script, os.path.join(shut, "mod é"), "--out", os.path.join(shut, "new")], capture_output=True)
        os.chmod(shut, 0o700)
        if not done.returncode or b"Traceback" in done.stderr or b"cannot be written" not in done.stderr:
            bad.append(f"the command, a folder that cannot be written: {done.stderr.decode('utf-8', 'replace')[-300:]}")
    case("a console without letters", good, {}, out, False, "nothing is known to be left", env={"LC_ALL": "C", "PYTHONIOENCODING": "ascii"})
    print(f"the command: {number} cases, {'as they should be' if not bad else 'wrong'}")
    return bad


def comparison(work):
    """mod_compare.py with games that are a program of ours (fake_game.py): what is another is found and named, and what was not compared is said."""
    os.makedirs(work)
    game = os.path.join(work, "memories-pc")
    with open(os.path.join(HERE, "fake_game.py"), encoding="utf-8") as handle, open(game, "w", encoding="utf-8") as out:
        out.write(handle.read().replace("#!/usr/bin/env python3", "#!" + sys.executable, 1))
    os.chmod(game, 0o755)

    def replay(name, start):
        with zipfile.ZipFile(os.path.join(work, name), "w") as archive:
            archive.writestr("replay.json", '{"format": 1, "start": {"kind": "%s"}, "recording": "recording.txt", "header": {"settings": {}}}' % start)
            archive.writestr("recording.txt", "yfm-recording 1\nstart boot\nI 1 0000 0000 0000 0000 0\nI 650 4000 4000 0000 0000 0\nI 660 0000 0000 0000 0000 0\nE 900 900\n")
    replay("boot.yfmreplay", "boot"), replay("state.yfmreplay", "state")
    cases = [("the same", "shows log", "shows log", ("--replay", "boot.yfmreplay"), 0, "the same in ", "The mod showed in 20 of"),
             ("no effect", "", "", ("--replay", "boot.yfmreplay"), 0, "the mod showed in none"),
             ("another from 700 on", "shows", "shows late", ("--replay", "boot.yfmreplay"), 1, "at frame 700", "the picture is another", "showed a frame later"),
             ("no line in the log", "shows log", "shows", ("--replay", "boot.yfmreplay"), 1, "logged 1 lines more", "here"),
             ("another memory", "shows", "shows memory", ("--replay", "boot.yfmreplay"), 1, "0x80000008", "is the same, 3 frames later too"),
             ("a script that ends", "shows", "shows ends", ("--replay", "boot.yfmreplay"), 1, "does not run any more", "main.lua:3: no"),
             ("a load that is forgotten", "shows", "shows loses", ("--replay", "boot.yfmreplay"), 1, "the picture is another"),
             ("a library for another game", "shows unbuilt", "shows", ("--replay", "boot.yfmreplay"), 1, "Is it built for this one?"),
             ("the same files", "shows saves", "shows saves", ("--replay", "boot.yfmreplay"), 0, "1 files of the mod's", "The last state was loaded at frame"),
             ("a file that is open until the end", "shows saves open", "shows saves", ("--replay", "boot.yfmreplay"), 0, "the same in "),
             ("a file with another byte", "shows saves", "shows saves byte", ("--replay", "boot.yfmreplay"), 1, "scores.sav is another, first at byte 3", "0x64", "0x58"),
             ("a file of the C mod's alone", "shows saves", "shows", ("--replay", "boot.yfmreplay"), 1, "only the C mod wrote the file scores.sav"),
             ("a file of the script's alone", "shows", "shows saves", ("--replay", "boot.yfmreplay"), 1, "only the script wrote the file scores.sav"),
             ("a state that is gone back to", "counts", "counts", ("--replay", "boot.yfmreplay"), 0, "the same in "),
             ("what a load does not bring back", "counts", "counts stale", ("--replay", "boot.yfmreplay"), 1, "the picture is another", "the last state was loaded at frame"),
             ("a replay from a state", "shows", "shows", ("--replay", "state.yfmreplay"), 1, "from boot"),
             ("at random", "shows", "shows", (), 0, "in the duel", "The mod showed in")]

    def one(case):
        name, c, lua, more, code, *words = case
        folder = os.path.join(work, re.sub(r"\W", "-", name))
        for side, does, key in (("c", c, "library"), ("lua", lua, "script")):
            os.makedirs(os.path.join(folder, side))
            with open(os.path.join(folder, side, "does"), "w", encoding="utf-8") as handle:
                handle.write(does)
            with open(os.path.join(folder, side, "mod.json"), "w", encoding="utf-8") as handle:
                handle.write('{"id": "%s", "%s": "x"}' % ("m" if key == "library" else "m-lua", key))  # two ids: its files go by the name in their folder
        done = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "pc", "mod_compare.py"), os.path.join(folder, "c"), os.path.join(folder, "lua"), "--game", game, "--disc", game,
                               "--headless", "--out", os.path.join(folder, "out"), *more], capture_output=True, text=True, cwd=work, timeout=120)
        said = done.stdout + done.stderr
        return "" if (done.returncode != 0) == bool(code) and all(word in said for word in words) else f"the comparison, {name}: {done.returncode}: {said.strip()[-500:]}"
    with concurrent.futures.ThreadPoolExecutor(min(3, os.cpu_count() or 1)) as pool:
        bad = [said for said in pool.map(one, cases) if said]
    print(f"the comparison: {len(cases)} cases, {'as they should be' if not bad else 'wrong'}")
    return bad


def faults(program, work):
    bad = []
    with concurrent.futures.ProcessPoolExecutor(min(4, os.cpu_count() or 1)) as pool:
        jobs = {name: pool.submit(seen_by, name, program, work) for name in FAULTS}
        for name, job in jobs.items():
            (code, seen, said), expected = job.result(), FAULTS[name][1]
            caught = code and expected <= seen
            print(f"  {'caught' if caught else 'MISSED'}: {name}: {', '.join(sorted(seen)) or said.strip()[:200]}")
            if not caught:
                bad.append(f"the fault \"{name}\" was not seen by {', '.join(sorted(expected - seen)) or 'any'}")
        folder = os.path.join(work, "trap faults")
        os.makedirs(folder)
        objects = {driver: {64: build_objects(find_clang(), folder, 64, driver)} for driver in ("run.c", "drive.c")}
        jobs = {name: pool.submit(trap_seen_by, name, folder, objects) for name in TRAP_FAULTS}
        for name, job in jobs.items():
            said = job.result()
            print(f"  {'caught' if said else 'MISSED'}: {name}: {' '.join(said.split())[:150]}")
            if not said:
                bad.append(f"the fault \"{name}\" was not seen by {TRAP_FAULTS[name][1]}")
    return bad


def trap_seen_by(name, work, objects):
    make, where = TRAP_FAULTS[name]
    kind, _, mod = where.rpartition("/")
    with make():
        return whole_mod((mod, work, objects["drive.c"])) if kind else trap(trap_jobs(work, objects["run.c"], (mod,))[0])


if __name__ == "__main__":
    raise SystemExit(main())
