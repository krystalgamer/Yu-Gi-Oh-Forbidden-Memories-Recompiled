"""What mod_to_lua.py has to know of the whole mod before it writes a line: which pointers may meet and whether what they point to is the
game's memory (Pointers), which char arrays are only ever used as whole texts (Texts), and how big each number can get (Ranges)."""
from __future__ import annotations

import os
import re

from mod_to_lua_c import Symbol

HOST, MOD, EVENT = "MemoriesModHost", "MemoriesMod", "MemoriesModEvent"
ALLOCATE = {"malloc", "calloc"}
# The arguments that the host fills in, in the C API's order without the host itself.
HOST_OUT = {"overlay_size": (0, 1, 2), "overlay_picture": (0, 1, 2, 3, 4), "mouse": (0, 1, 2), "pointer": (0, 1, 2), "load_image": (1, 2),
            "hook": (2,)}
CTYPE = {"isdigit", "isupper", "islower", "isalpha", "isalnum", "isxdigit", "isspace", "ispunct", "isprint", "toupper", "tolower"}
LIBC = {
    "abs", "acos", "asin", "atan", "atan2", "atan2f", "atoi", "bsearch", "calloc", "ceil", "ceilf", "cos", "cosf", "exp", "expf", "fabs",
    "fabsf", "fclose", "fgets", "floor", "floorf", "fmod", "fmodf", "fread", "free", "fseek", "ftell", "fwrite", "labs", "log", "log10", "logf",
    "malloc", "memchr", "memcmp", "memcpy", "memmove", "memset", "popcount", "popcountl", "popcountll", "pow", "powf", "qsort", "rand", "realloc", "sin", "sinf", "snprintf", "sqrt",
    "sqrtf", "srand", "strcat", "strchr", "strcmp", "strcpy", "strlen", "strncat", "strncmp", "strncpy", "strrchr", "strstr", "strtod",
    "strtol", "strtoul", "tan", "tanf", "vsnprintf", "va_start", "va_end"} | CTYPE
TEXT_READ = {"strlen": (0,), "strcmp": (0, 1), "strncmp": (0, 1), "atoi": (0,), "strstr": (1,)}
WRAPPERS = {"ParenExpr", "ConstantExpr", "ExprWithCleanups", "MaterializeTemporaryExpr"}
SAME = {"NoOp", "BitCast", "AddressSpaceConversion", "FunctionToPointerDecay", "BuiltinFnToFnPtr"}


def is_cast(node):
    return node.kind in ("ImplicitCastExpr", "CStyleCastExpr")


def peel(node):
    """Without its parentheses."""
    while node.kind in WRAPPERS:
        node = node.inner[0]
    return node


def bare(node):
    """Without parentheses and the casts of a pointer to a pointer."""
    node = peel(node)
    while is_cast(node) and node.d["castKind"] in SAME:
        node = peel(node.inner[0])
    return node


def points_to(type_, name):
    return type_ is not None and type_.k == "ptr" and type_.to.k == "rec" and type_.to.rec.name == name


def named(node):
    """The symbol that an expression is, through its casts: a function or a variable that is read. None for more than a name."""
    node = bare(node)
    if is_cast(node) and node.d["castKind"] == "LValueToRValue":
        node = bare(node.inner[0])
    if node.kind == "UnaryOperator" and node.d["opcode"] in ("&", "*") and bare(node.inner[0]).kind == "DeclRefExpr":
        symbol = named(node.inner[0])
        return symbol if symbol and symbol.kind == "function" else None
    if node.kind != "DeclRefExpr":
        return None
    symbol = node.unit.symbol(node)
    return symbol if isinstance(symbol, Symbol) else None


def field_of(node):
    return node.unit.fields.get(node.d.get("referencedMemberDecl"))


def callee(node):
    """What a CallExpr calls: ("host", name), ("own", symbol), ("libc", name), ("game", name) or ("pointer", the expression)."""
    called = bare(node.inner[0])
    member = bare(called.inner[0]) if is_cast(called) and called.d["castKind"] == "LValueToRValue" else called
    if member.kind == "MemberExpr":
        field = field_of(member)
        if field and field.rec.name == HOST:
            return "host", field.name
    symbol = named(node.inner[0])
    if symbol and symbol.kind == "function":
        if symbol.own:
            return "own", symbol
        name = symbol.name.replace("__builtin_", "")
        return ("libc", name) if name in LIBC else ("game", symbol.name)
    return "pointer", called


def arguments(node):
    """A call's arguments, without the host that every call of the API carries."""
    return [one for one in node.inner[1:] if not points_to(one.type, HOST)]


def constant(node):
    return node.range[0] if node.range and node.range[0] == node.range[1] else None


def given_fields(type_, node):
    """What an initialiser gives a structure: (the field's number, the field, its value). clang lists a value for every field that has a name, and
    of a union the one that it says."""
    fields = type_.rec.fields
    if type_.rec.union:
        field = node.unit.fields.get(node.d.get("field", {}).get("id"))
        return [(fields.index(field), field, node.inner[0])] if field in fields and node.inner else []
    return [(index, field, one) for (index, field), one in
            zip([pair for pair in enumerate(fields) if pair[1].name or not pair[1].bits], node.inner)]


def walk(node):
    left = [node]
    while left:
        node = left.pop()
        yield node
        if node.inner:
            left.extend(reversed(node.inner))


# --- pointers -----------------------------------------------------------------


class Group:
    """One class of a union-find; what is said of a member is said of all."""
    __slots__ = ("up", "facts", "target", "shape", "function", "kind")

    def __init__(self, kind):
        self.up, self.kind, self.facts, self.target, self.shape, self.function = None, kind, set(), None, None, None

    def find(self):
        one = self
        while one.up:
            one = one.up
        return one

    def has(self, *facts):
        return any(fact in self.find().facts for fact in facts)

    def add(self, *facts):
        self.find().facts.update(facts)


class Target:
    """Where a pointer points: the memory, and what is in it."""
    __slots__ = ("space", "cell")

    def __init__(self, space=None, cell=None):
        self.space, self.cell = space or Group("space"), cell or Group("cell")


def unify(a, b):
    a, b = a.find(), b.find()
    if a is b:
        return
    b.up = a
    a.facts |= b.facts
    if a.kind != "cell":
        return
    for name in ("target", "shape", "function"):
        ours, theirs = getattr(a, name), getattr(b, name)
        if ours is None:
            setattr(a, name, theirs)
        elif theirs is not None:
            if name == "target":
                unify(ours.space, theirs.space)
                unify(ours.cell, theirs.cell)
            elif name == "shape":
                unify(ours, theirs)
            else:
                for one, other in zip([ours[1], *ours[0]], [theirs[1], *theirs[0]]):
                    unify(one, other)


def pointer(cell):
    """The pointer kept in a cell: (its target, its shape)."""
    cell = cell.find()
    if cell.target is None:
        cell.target = Target()
    if cell.shape is None:
        cell.shape = Group("shape")
    return cell.target, cell.shape


def join(a, b):
    if a and b:
        unify(a[0].space, b[0].space)
        unify(a[0].cell, b[0].cell)
        unify(a[1], b[1])


def is_pointer(type_):
    return type_ is not None and type_.k == "ptr"


class Pointers:
    """Two kinds of facts. Of a memory (space): "game" when a real address into it is needed, "bytes" when it is read as another type.
    Of a pointer (shape): "whole" for one to a variable or a structure by itself, "array" for one to an array's start, "element" for one into
    the middle of either, "field" for one to a plain field, "row" for one to a row of an array of rows, "moved" when C does arithmetic on it,
    "indexed" when it is used as an array. Of what is in a memory (cell): each type that it is declared, read or written as; two of them, be it only
    signed and unsigned, are "bytes"."""

    def __init__(self, program):
        self.program, self.fields, self.links, self.symbols, self.nodes = program, {}, [], {}, {}
        self.seen, self.shapes, self.rows = [], [], []
        self.hooked = []  # (what is put in a game function's place, or is called for it, and the cell it is known by)
        self.because = []  # (a memory, the node, why it has to be laid out as C has it)
        for function in program.functions():
            self.function = function
            self.visit(function.body)
        self.function = None
        for unit in program.units:
            for symbol in unit.scope.values():
                if symbol.own and symbol.kind == "variable" and symbol.init is not None:
                    self.initial(symbol, symbol.init)
        for space, cell, shape, node in self.shapes:
            if shape.has("field") and shape.has("moved", "indexed"):
                space.add("bytes")  # from one field into the next
            if shape.has("row") and shape.has("moved", "indexed") and not self.within_row(shape):
                if any(sort[0] == "rec" for sort in self.sorts(cell)) or not self.plain_rows(node):
                    facts = [fact for fact in shape.find().facts if isinstance(fact, tuple)]  # it stays in Lua, where a row has an end that is seen
                    self.rows.append((node, max((n for what, n in facts if what == "step"), default=0) > min((n for what, n in facts if what == "left"), default=0)))
                else:
                    space.add("bytes")  # C goes on from one row into the next
        for node, cell in self.hooked:  # the game calls the one and is called by the other: what is pointed to is the game's, both ways
            self.games_own(node, cell)
        for space, cell in self.seen:
            if len(self.sorts(cell)) > 1:
                space.add("bytes")
        changed = True
        while changed:  # a pointer in the game's memory points into the game's memory
            changed = False
            for space, cell in self.links:
                target = cell.find().target
                if space.has("game", "bytes") and target and not target.space.has("game"):
                    target.space.add("game")
                    changed = True

    @staticmethod
    def games_own(node, cell):
        """The pointers that a function in a game function's place takes and gives are addresses in the game."""
        type_ = bare(node).type
        known = cell.find().function
        if type_.k == "ptr":
            type_ = type_.to
        if type_.k != "func" or not known:
            return
        for one, place in [*zip(type_.args, known[0]), (type_.to, known[1])]:
            if is_pointer(one):
                pointer(place)[0].space.add("game")

    @staticmethod
    def within_row(shape):
        """Whether what is reached through the pointer is known, and is all of the row it points into."""
        facts = shape.find().facts
        reach, left = ([fact[1] for fact in facts if isinstance(fact, tuple) and fact[0] == what] for what in ("reach", "left"))
        return not shape.has("moved", "far") and max(reach, default=0) < min(left, default=0)

    @staticmethod
    def sorts(cell):
        return {fact[1] for fact in cell.find().facts if isinstance(fact, tuple)}

    @staticmethod
    def plain_rows(node):
        """Whether the array that a row is of stands by itself, not in a structure."""
        node = bare(node)
        while node.kind == "ArraySubscriptExpr" or is_cast(node) and node.d["castKind"] == "ArrayToPointerDecay":
            node = bare(node.inner[0])
        return node.kind == "DeclRefExpr"

    def typed(self, space, cell, type_):
        """What is there is of this type."""
        type_ = type_.element
        sort = {"int": ("int", type_.w, type_.s, type_.name == "_Bool"), "float": ("float", type_.w), "ptr": ("ptr", type_.g32),
                "rec": ("rec", type_.rec.key if type_.rec else "")}.get(type_.k)
        if sort:
            cell.add(("is", sort))
            self.seen.append((space, cell))

    # What a place is: its memory and its cell.
    def of_symbol(self, symbol):
        if symbol not in self.symbols:
            space, cell = Group("space"), Group("cell")
            self.symbols[symbol] = space, cell
            if symbol.kind == "function":
                space.add("own function" if symbol.own else "game function")
                result, params = Group("cell"), []
                for index in range(len(symbol.type.args)):
                    params.append(self.of_symbol(symbol.params[index])[1] if index < len(symbol.params) else Group("cell"))
                cell.function = params, result
            elif not symbol.own:
                space.add("game")
            if symbol.type.element.k == "ptr":
                self.links.append((space, cell))
            self.typed(space, cell, symbol.type)
        return self.symbols[symbol]

    def of_field(self, field):
        key = field.rec.key, field.rec.fields.index(field)
        if key not in self.fields:
            self.fields[key] = Group("cell")
        return self.fields[key]

    def initial(self, symbol, node):
        space, cell = self.of_symbol(symbol)
        self.fill(symbol.type, cell, node)

    def fill(self, type_, cell, node):
        """What an initialiser puts into a place of this type."""
        if node.kind == "InitListExpr":
            if type_.k == "array":
                for one in node.inner:
                    self.fill(type_.to, cell, one)
            elif type_.k == "rec":
                for _, field, one in given_fields(type_, node):
                    self.fill(field.type, self.of_field(field), one)
            return
        value = self.value(node)
        if type_.k == "ptr":
            join(pointer(cell), value)

    def place(self, node):
        """An lvalue: (its memory, its cell)."""
        found = self.place_of(node)
        self.nodes[node] = found
        if node.type is not None and node.type.element.k == "ptr":
            self.links.append(found)
        if node.type is not None:
            self.typed(*found, node.type)
        return found

    def place_of(self, node):
        kind = node.kind
        if kind in WRAPPERS:
            return self.place(node.inner[0])
        if kind == "DeclRefExpr":
            symbol = node.unit.symbol(node)
            return self.of_symbol(symbol) if isinstance(symbol, Symbol) else (Group("space"), Group("cell"))
        if kind == "MemberExpr":
            field = field_of(node)
            if node.d.get("isArrow"):
                value = self.value(node.inner[0])
                space = value[0].space if value else Group("space")
            else:
                space, _ = self.place(node.inner[0])
            if field is None:
                return space, Group("cell")
            if field.rec.union:
                space.add("bytes")
                self.because.append((space, node, f"the union {field.rec.name + ' ' if field.rec.name else ''}at {place_of_record(field.rec)}"))
            return space, self.of_field(field)
        if kind == "ArraySubscriptExpr":
            value, _ = self.value(node.inner[0]), self.value(node.inner[1])
            if not value:
                return Group("space"), Group("cell")
            index = fold(node.inner[1])
            value[1].add("indexed", "far" if index is None or index < 0 else ("reach", index))
            return value[0].space, value[0].cell
        if kind == "UnaryOperator" and node.d["opcode"] == "*":
            value = self.value(node.inner[0])
            if not value:
                return Group("space"), Group("cell")
            return value[0].space, value[0].cell
        if kind == "UnaryOperator" and node.d["opcode"] == "__extension__":
            return self.place(node.inner[0])
        if kind in ("StringLiteral", "PredefinedExpr", "CompoundLiteralExpr"):
            space, cell = Group("space"), Group("cell")
            for one in node.inner:
                self.fill(node.type, cell, one)
            return space, cell
        self.value(node)  # a structure that a call gives
        return Group("space"), Group("cell")

    def visit(self, node):
        if node.kind == "VarDecl":
            symbol = node.unit.by_id[node.d["id"]]
            if isinstance(symbol, Symbol) and symbol.init is not None:
                self.initial(symbol, symbol.init)
            return
        if node.kind == "ReturnStmt":
            if node.inner:
                value = self.value(node.inner[0])
                if self.function.type.to.k == "ptr":
                    join(pointer(self.of_symbol(self.function)[1].function[1]), value)
            return
        if node.kind.endswith("Stmt") or node.kind in ("CompoundStmt", None):
            for one in node.inner:
                if one.kind is not None:
                    self.visit(one)
            return
        if node.kind.endswith("Decl"):
            return
        self.value(node)

    def value(self, node):
        found = self.value_of(node)
        self.nodes[node] = found
        return found

    def value_of(self, node):
        kind = node.kind
        if kind in WRAPPERS:
            return self.value(node.inner[0])
        if is_cast(node):
            return self.cast(node)
        if kind == "UnaryOperator":
            what, inner = node.d["opcode"], node.inner[0]
            if what == "&":
                return self.address(inner)
            if what == "*":
                self.place(node)
                return None
            if what in ("++", "--"):
                _, cell = self.place(inner)
                if is_pointer(inner.type):
                    found = pointer(cell)
                    found[1].add("moved")
                    return found
                return None
            return self.value(inner)
        if kind == "BinaryOperator":
            left, right = node.inner
            what = node.d["opcode"]
            if what == "=":
                _, cell = self.place(left)
                value = self.value(right)
                if is_pointer(node.type):
                    join(pointer(cell), value)
                    return pointer(cell)
                return None
            a, b = self.value(left), self.value(right)
            if what == ",":
                return b
            if what in ("==", "!=", "<", ">", "<=", ">=", "-") and is_pointer(left.type) and is_pointer(right.type):
                join(a, b)
                if what not in ("==", "!=") and a:
                    a[1].add("moved")
                return None
            if what in ("+", "-") and is_pointer(node.type):
                found = a or b
                step = fold(right if a else left)
                if found:
                    found[1].add("moved", *([("step", step)] if step and what == "+" else []))
                return found
            return None
        if kind == "CompoundAssignOperator":
            _, cell = self.place(node.inner[0])
            self.value(node.inner[1])
            if is_pointer(node.type):
                pointer(cell)[1].add("moved")
                return pointer(cell)
            return None
        if kind == "ConditionalOperator":
            self.value(node.inner[0])
            a, b = self.value(node.inner[1]), self.value(node.inner[2])
            join(a, b)
            return a or b
        if kind == "CallExpr":
            return self.call(node)
        if kind == "InitListExpr":
            self.fill(node.type, Group("cell"), node)
            return None
        if kind in ("DeclRefExpr", "MemberExpr", "ArraySubscriptExpr", "CompoundLiteralExpr"):
            self.place(node)
            return None
        if kind == "UnaryExprOrTypeTraitExpr":
            return None
        for one in node.inner:
            self.value(one)
        return None

    def address(self, inner):
        space, cell = self.place(inner)
        shape, inside = Group("shape"), peel(inner)
        if inside.type.element.k == "rec" or in_structure(inside):
            space.add("pointed")  # an assignment has to change the structure that is there
        if inside.type.k == "func":
            shape.add("function")
        elif inside.type.k == "array":
            shape.add("array")
        elif inside.kind == "DeclRefExpr":
            shape.add("whole")
        elif inside.kind == "UnaryOperator":  # &*p
            return self.nodes.get(inside.inner[0]) or (Target(space, cell), shape)
        elif inside.kind == "ArraySubscriptExpr" and inside.type.k == "rec":
            shape.add("whole")
        elif inside.type.k == "rec":
            shape.add("whole")
        else:
            shape.add("element")
            if inside.kind == "MemberExpr":
                shape.add("field")
            if inside.kind == "ArraySubscriptExpr" and is_row(inside.inner[0]):
                from_ = fold(inside.inner[1])
                shape.add("row", ("left", 1 if from_ is None else bare(inside.inner[0]).inner[0].type.n - from_))
        self.shapes.append((space, cell, shape, inside))
        return Target(space, cell), shape

    def cast(self, node):
        what, inner = node.d["castKind"], node.inner[0]
        if what == "LValueToRValue":
            _, cell = self.place(inner)
            return pointer(cell) if is_pointer(node.type) else None
        if what == "ArrayToPointerDecay":
            space, cell = self.place(inner)
            shape = Group("shape")
            shape.add("array")
            if peel(inner).kind == "StringLiteral":
                space.add("literal")
            up, here = node.parent, node
            while up is not None and up.kind in WRAPPERS:
                up, here = up.parent, up
            if in_structure(inner) and not (up is not None and up.kind == "ArraySubscriptExpr" and up.inner[0] is here):
                space.add("pointed")
            if is_row(node) and not (up is not None and up.kind == "ArraySubscriptExpr" and up.inner[0] is here):
                shape.add("row", ("left", inner.type.n))
            self.shapes.append((space, cell, shape, inner))
            return Target(space, cell), shape
        if what == "FunctionToPointerDecay" or what == "BuiltinFnToFnPtr":
            space, cell = self.place(inner)
            shape = Group("shape")
            shape.add("function")
            return Target(space, cell), shape
        if what == "NullToPointer":
            self.value(inner)
            return Target(), Group("shape")
        value = self.value(inner)
        if what == "IntegralToPointer":
            found = Target(), Group("shape")
            found[0].space.add("game")
            self.because.append((found[0].space, node, "a number made a pointer"))
            return found
        if what == "PointerToIntegral" and value:
            value[0].space.add("game")
            self.because.append((value[0].space, node, "a pointer made a number"))
            return None
        if what == "BitCast" and value and is_pointer(node.type) and is_pointer(inner.type):
            ours, theirs = node.type.to, inner.type.to
            if peel(inner).kind != "CallExpr" and not alike(ours, theirs):
                value[0].space.add("bytes")
                self.because.append((value[0].space, node, "a pointer made one to another type"))
        return value if is_pointer(node.type) else None

    def streamed(self, node, value, total, what):
        """What so many bytes of a file go through: one number, several, or, where they go on from a field into the ones behind it, C's own layout."""
        each = under(node).size() if under(node).k in ("int", "float") else 0
        if total is not None and total <= each:
            return
        value[1].add("indexed", "far" if total is None or not each else ("reach", (total - 1) // each))
        inside = bare(node)
        place = inside.inner[0] if is_address(node) or is_cast(inside) and inside.d["castKind"] == "ArrayToPointerDecay" else None
        if place is not None and is_address(node) and bare(place).kind == "ArraySubscriptExpr":
            place = bare(bare(place).inner[0])
            place = place.inner[0] if is_cast(place) and place.d["castKind"] == "ArrayToPointerDecay" else None
        if place is None or not in_structure(place):
            return
        if total is None if bare(place).type.k != "array" else total is not None and total > bare(place).type.size():
            value[0].space.add("bytes")
            self.because.append((value[0].space, node, f"{what} of more than one field of a structure"))

    def reach_game(self, value):
        if value:
            value[0].space.add("game")

    def call(self, node):
        kind, what = callee(node)
        args = arguments(node)
        if kind == "host":
            for index, one in enumerate(args):
                if index in HOST_OUT.get(what, ()) and bare(one).kind == "UnaryOperator" and bare(one).d["opcode"] == "&":
                    self.place(bare(one).inner[0])
                    if what == "hook":
                        kept = pointer(self.nodes[bare(one).inner[0]][1])
                        join(kept, (Target(), Group("shape")))
                        self.hooked.append((bare(one).inner[0], kept[0].cell))
                    continue
                value = self.value(one)
                if what == "hook" and index == 1 and value:
                    self.hooked.append((one, value[0].cell))
                if what in ("draw_image", "free_image") and index == 0 and value:
                    value[0].space.add("picture")
                if what == "disc_read" and index == 2 and value:
                    self.streamed(one, value, None, what)
            if what == "register_state":
                symbol = named_place(args[0])
                if symbol:
                    self.of_symbol(symbol)[0].add("state")
            if is_pointer(node.type):
                found = Target(), Group("shape")
                if what in ("load_image", "alloc_image"):
                    found[0].space.add("picture")
                return found
            return None
        if kind == "own":
            space, cell = self.of_symbol(what)
            for one in node.inner[1 + len(what.params):]:  # those of a function with `...`
                self.value(one)
            for param, one in zip(cell.function[0], [None if points_to(a.type, HOST) else a for a in node.inner[1:]]):
                if one is None:
                    continue
                value = self.value(one)
                if is_pointer(one.type) and not is_read_text(one.type):  # a text that is only read may be handed over as a copy
                    join(pointer(param), value)
            return pointer(cell.function[1]) if is_pointer(node.type) else None
        if kind == "libc":
            values = [self.value(one) if not (what in ("strtol", "strtoul", "strtod") and index == 1 and is_address(one))
                      else self.place(bare(one).inner[0]) and None for index, one in enumerate(args)]
            if what in ("strtol", "strtoul", "strtod") and is_address(args[1]):
                ended = pointer(self.nodes[bare(args[1]).inner[0]][1])
                join(ended, values[0])
                ended[1].add("element")
            if what in ("memcpy", "memmove", "memcmp") and values[0] and values[1]:
                if not alike(under(args[0]), under(args[1])):
                    values[0][0].space.add("bytes")
                    values[1][0].space.add("bytes")
                    self.because += [(value[0].space, node, f"{what} between two kinds of things") for value in values[:2]]
                unify(values[0][0].cell, values[1][0].cell)
            for index, one in enumerate(args[:2]) if what in ("memcpy", "memmove", "memset", "memcmp", "qsort") else ():
                if values[index] and is_pointer(bare(one).type) and not (what != "qsort" and one_thing(args[2], under(one))):
                    size, each = fold(args[2]), under(one).size()
                    values[index][1].add("indexed", "far" if size is None or not each or what == "qsort" else ("reach", (size - 1) // each))  # several, from there on
            if what in ("fread", "fwrite") and values[0]:
                size, count = fold(args[1]), fold(args[2])
                self.streamed(args[0], values[0], size * count if size is not None and count is not None else None, what)
            if what == "qsort" and values[0] and values[3]:  # the function gets pointers to the array's elements
                compare = values[3][0].cell.find().function
                for param in compare[0] if compare else ():
                    target, shape = pointer(param)
                    unify(target.space, values[0][0].space)
                    unify(target.cell, values[0][0].cell)
                    shape.add("whole")
            if what in ("memcpy", "memmove", "memset", "strcpy", "strcat", "strncpy", "fgets"):
                return values[0]
            if what in ("strchr", "strrchr", "strstr", "memchr") and values[0]:
                values[0][1].add("element")
                return values[0]
            return (Target(), Group("shape")) if is_pointer(node.type) else None
        if kind == "game":
            if what.startswith("ModelService_"):  # yfm.model's: what they read and fill is the mod's own
                for one in args:
                    if bare(one).kind == "UnaryOperator" and bare(one).d["opcode"] == "&":
                        self.place(bare(one).inner[0])
                    value = self.value(one)
                    if what == "ModelService_ReadRecord" and one is args[-1] and value:
                        self.streamed(one, value, None, what)
                return None
            for one in args:
                value = self.value(one)
                if not is_read_text(one.type):  # one that is only read gets a copy
                    self.reach_game(value)
                    if value and is_pointer(one.type):
                        self.because.append((value[0].space, node, f"its address given to {what}"))
            if is_pointer(node.type):
                found = Target(), Group("shape")
                self.reach_game(found)
                return found
            return None
        found = self.value(node.inner[0])
        values = [self.value(one) for one in args]
        if found:
            found[1].add("called")
            cell = found[0].cell.find()
            if cell.function is None:
                cell.function = [Group("cell") for _ in args], Group("cell")
            offset = len(cell.function[0]) - len(args)
            for param, one, value in zip(cell.function[0][max(offset, 0):], args, values):
                if is_pointer(one.type):
                    join(pointer(param), value)
            if is_pointer(node.type):
                return pointer(cell.function[1])
        return (Target(), Group("shape")) if is_pointer(node.type) else None

    # --- the answers

    def is_game(self, value):
        """Whether a pointer is a real address."""
        return bool(value) and value[0].space.has("game", "bytes")

    def flat(self, symbol):
        """Why a variable of the mod's own has to be in memory of its own (yfm.game.buffer), or "" when it is Lua's."""
        space = self.of_symbol(symbol)[0]
        if not symbol.own or symbol.kind == "function":
            return ""
        return "its bytes are read as another type" if space.has("bytes") else "its address goes to the game" if space.has("game") else ""


def place_of_record(record):
    """The file and line of a structure's definition."""
    found = re.match(r"(.*):(\d+):\d+$", record.key)
    return f"{os.path.basename(found[1])}:{found[2]}" if found else "the C's own headers"


def is_address(node):
    return bare(node).kind == "UnaryOperator" and bare(node).d["opcode"] == "&"


def in_structure(node):
    """Whether a place is a part of a structure."""
    node = bare(node)
    while node.kind == "ArraySubscriptExpr":
        node = bare(node.inner[0])
        if is_cast(node):
            node = bare(node.inner[0])
    return node.kind == "MemberExpr"


def is_row(node):
    """Whether an array that becomes a pointer is itself one of an array."""
    node = peel(node)
    if not is_cast(node) or node.d["castKind"] != "ArrayToPointerDecay":
        return False
    inner = bare(node.inner[0])
    return inner.kind == "ArraySubscriptExpr" and inner.type.k == "array"


def constant_zero(node):
    return peel(node).kind == "IntegerLiteral" and peel(node).d["value"] == "0"


def named_place(node):
    node = bare(node)
    while node.kind == "UnaryOperator" and node.d["opcode"] == "&" or is_cast(node) and node.d["castKind"] == "ArrayToPointerDecay":
        node = bare(node.inner[0])
    symbol = node.unit.symbol(node) if node.kind == "DeclRefExpr" else None
    return symbol if isinstance(symbol, Symbol) else None


def under(node):
    """The type that a pointer has before C makes it a void *."""
    return bare(node).type.element if bare(node).type.k == "array" else bare(node).type.to


def one_thing(size, type_):
    """Whether a number of bytes is written as the size of one thing of a type."""
    size = peel(size)
    while is_cast(size):
        size = peel(size.inner[0])
    return size.kind == "UnaryExprOrTypeTraitExpr" and type_.k in ("rec", "int", "float") and size_of(size) == type_.size()


def alike(a, b):
    """Whether a pointer to one may be used as a pointer to the other with no byte read as something else."""
    a, b = a.element, b.element
    if "void" in (a.k, b.k) or a.k == "func" and b.k == "func":
        return True
    if a.k != b.k:
        return False
    if a.k == "int":
        return (a.w, a.s, a.name == "_Bool") == (b.w, b.s, b.name == "_Bool")
    return a.rec is b.rec if a.k == "rec" else a.w == b.w if a.k == "float" else True


# --- whole texts ----------------------------------------------------------------


def by_pointer(program):
    """The mod's functions that are used for more than calling them by their name."""
    found = set()
    trees = [function.body for function in program.functions()]
    trees += [symbol.init for unit in program.units for symbol in unit.scope.values() if symbol.own and symbol.kind == "variable" and symbol.init is not None]
    for tree in trees:
        for node in walk(tree):
            if node.kind != "DeclRefExpr" or not isinstance(node.unit.symbol(node), Symbol):
                continue
            symbol, up, here = node.unit.symbol(node), node.parent, node
            while up is not None and (up.kind in WRAPPERS or is_cast(up)):
                up, here = up.parent, up
            if symbol.kind == "function" and symbol.own and not (up is not None and up.kind == "CallExpr" and up.inner[0] is here):
                found.add(symbol)
    return found


class Texts:
    """The char arrays and pointers that can be Lua strings: filled only by snprintf and the like, read only as a whole or at their start."""

    def __init__(self, program, pointers):
        self.program, self.pointers = program, pointers
        self.keys, self.bad, self.flows = {}, set(), []
        for function in program.functions():
            self.function = function
            self.see(function.body, None)
            if function.type.to.k == "ptr" and is_text(function.type.to):
                self.keys.setdefault(("result", function), "pointer")
        for unit in program.units:
            for symbol in unit.scope.values():
                if symbol.own and symbol.kind == "variable" and symbol.init is not None:
                    self.start(symbol.type, symbol, symbol.init)
        hooked = set()
        for key in list(self.keys):
            if isinstance(key, Symbol) and key.param and pointers.is_game(pointer(pointers.of_symbol(key)[1])):
                hooked.add(key)
            if isinstance(key, Symbol) and pointers.flat(key):
                self.bad.add(key)
        self.bad |= hooked
        for symbol in by_pointer(program):  # a call by a pointer knows nothing of what the function would rather have: its texts are arrays
            self.bad |= {one for one in symbol.params if is_text(one.type)} | {("result", symbol)}
        changed = True
        while changed:
            changed = False
            for source, destination, passed, reads in self.flows:
                good = self.ok(destination)
                if source == "address":
                    wrong = destination if good and not passed else None
                elif good and not passed and (not self.ok(source) or self.keys.get(source) == "array"):
                    wrong = destination
                elif not good and self.ok(source) and (self.keys.get(source) == "array" or not reads):
                    wrong = source
                else:
                    continue
                if wrong is not None and wrong not in self.bad:
                    self.bad.add(wrong)
                    changed = True

    def ok(self, key):
        return key is not None and key in self.keys and key not in self.bad

    def key(self, node):
        """What a char array or pointer is known by: a variable, a structure's field, an array's elements."""
        node = bare(node)
        if node.kind == "DeclRefExpr":
            symbol = node.unit.symbol(node)
            return symbol if isinstance(symbol, Symbol) and symbol.own and symbol.kind == "variable" else None
        if node.kind == "MemberExpr":
            field = field_of(node)
            if field is None or self.pointers.nodes.get(node, (Group("space"),))[0].has("game", "bytes"):
                return None
            return "field", field.rec.key, field.rec.fields.index(field)
        if node.kind == "ArraySubscriptExpr" or node.kind == "UnaryOperator" and node.d["opcode"] == "*":
            found = self.pointers.nodes.get(node)
            return ("cell", found[1].find()) if found and isinstance(found[1], Group) and not found[0].has("game", "bytes") else None
        return None

    def elements(self, key):
        """What the texts in an array are known by: the same for the array and for every pointer to it."""
        if isinstance(key, Symbol):
            return "cell", self.pointers.of_symbol(key)[1].find()
        if key is None or key[0] == "cell":
            return key
        found = self.pointers.fields.get(key[1:]) if key[0] == "field" else None
        return ("cell", found.find()) if found else None

    def note(self, node, type_):
        key = self.key(node)
        if key is not None and is_text(type_):
            self.keys.setdefault(key, "array" if type_.k == "array" else "pointer")
        return key

    def start(self, type_, key, node):
        if node.kind == "InitListExpr" and type_.k == "array" and not is_text(type_):
            for one in node.inner:
                self.start(type_.to, self.elements(key), one)
        elif node.kind == "InitListExpr" and type_.k == "rec":
            for index, field, one in given_fields(type_, node):
                self.start(field.type, ("field", type_.rec.key, index), one)
        elif is_text(type_):
            self.keys.setdefault(key, "array" if type_.k == "array" else "pointer")
            if type_.k == "array" and node.kind == "StringLiteral" or type_.k == "array" and node.kind == "ImplicitValueInitExpr":
                return
            if type_.k == "array":
                self.bad.add(key)
            self.see(node, ("to", key, False, type_.to.const))
        else:
            self.see(node, None)

    def see(self, node, use):
        """`use`: "text" where only the text counts, ("to", key, whether it is an argument) where it goes elsewhere, None otherwise."""
        kind = node.kind
        if kind is None or kind.endswith("Attr") or kind == "EnumDecl":  # an enum's numbers are known before it runs, and what they are made of has no types
            return
        if kind in WRAPPERS or is_cast(node) and node.d["castKind"] in ("NoOp", "BitCast"):
            if is_cast(node) and node.d["castKind"] == "BitCast" and use:
                use = None if not (is_text(node.type) or node.type.to.k == "void") else use
            return self.see(node.inner[0], use)
        if is_cast(node) and node.d["castKind"] in ("LValueToRValue", "ArrayToPointerDecay") and is_text(node.type) and \
                (node.d["castKind"] == "LValueToRValue" or is_text(node.inner[0].type)):
            inner = bare(node.inner[0])
            if inner.kind == "StringLiteral":
                if "\\0" in inner.d["value"]:  # it goes on after its end
                    self.from_elsewhere(use)
                return
            key = self.note(inner, inner.type)
            self.parts(inner)
            if key is None:
                self.from_elsewhere(use)
            elif use is None:
                self.bad.add(key)
            elif use != "text":
                self.flows.append((key, *use[1:]))
            return
        if is_cast(node) and node.d["castKind"] == "ArrayToPointerDecay" and bare(node.inner[0]).type.k == "array" and \
                bare(node.inner[0]).type.to.k == "array":  # a pointer to its rows: what is done to them is done to their bytes
            key, row = self.key(node.inner[0]), bare(node.inner[0]).type
            while key is not None and row.k == "array":
                self.bad.add(key)
                key, row = self.elements(key), row.to
        if is_cast(node) and node.d["castKind"] == "LValueToRValue" and self.first(node.inner[0]) is not None:
            return self.first_parts(node.inner[0])
        if is_cast(node) and node.d["castKind"] == "PointerToBoolean":
            return self.see(node.inner[0], "text")
        if kind == "BinaryOperator":
            left, right = node.inner
            what = node.d["opcode"]
            if what == "=" and is_text(left.type):
                key = self.note(left, left.type)
                self.parts(bare(left))
                return self.see(right, ("to", key, False, left.type.to.const) if key is not None else None)
            if what == "=" and self.first(left, True) is not None and constant_zero(bare_number(right)):
                self.first_parts(left)
                return
            if what in ("==", "!=") and is_text(left.type):
                null = any(is_cast(bare_null(one)) and bare_null(one).d["castKind"] == "NullToPointer" for one in (left, right))
                self.see(left, "text" if null else None)
                return self.see(right, "text" if null else None)
            if what == ",":
                self.see(left, None)
                return self.see(right, use)
        if kind in ("UnaryOperator", "CompoundAssignOperator") and node.d["opcode"] not in ("&", "*") and is_text(node.type):
            key = self.note(node.inner[0], bare(node.inner[0]).type)
            if key is not None:
                self.bad.add(key)
        if kind == "UnaryOperator" and node.d["opcode"] == "&":
            inner = bare(node.inner[0])
            key = self.note(inner, inner.type)
            if key is not None and is_text(inner.type):
                self.bad.add(key)
            whole = self.key(inner)
            if whole is not None and inner.type.element.k == "int" and inner.type.k == "array":
                self.bad.add(whole)
        if kind == "ConditionalOperator" and is_text(node.type):
            self.see(node.inner[0], None)
            self.see(node.inner[1], use)
            return self.see(node.inner[2], use)
        if kind == "VarDecl":
            symbol = node.unit.by_id.get(node.d["id"])
            if isinstance(symbol, Symbol) and symbol.init is not None:
                self.start(symbol.type, symbol, symbol.init)
            return
        if kind == "ReturnStmt" and node.inner and is_text(node.inner[0].type):
            key = "result", self.function
            self.keys.setdefault(key, "pointer")
            return self.see(node.inner[0], ("to", key, False, self.function.type.to.to.const))
        if kind == "CallExpr":
            return self.call(node, use)
        if kind == "CompoundLiteralExpr" and node.type.k == "array" and not is_text(node.type) and self.pointers.nodes.get(node):
            return self.start(node.type, ("cell", self.pointers.nodes[node][1].find()), node.inner[0])
        if kind in ("MemberExpr", "ArraySubscriptExpr") and is_text(node.type) and node.type.k == "array" and self.key(node) is not None:
            self.bad.add(self.note(node, node.type))
        null = is_cast(node) and node.d["castKind"] == "NullToPointer"
        if not null:
            self.from_elsewhere(use)
        for one in node.inner:
            self.see(one, None)

    def from_elsewhere(self, use):
        """A pointer that is no whole text goes to `use`."""
        if use and use != "text":
            self.flows.append(("address", *use[1:]))

    def parts(self, node):
        """What stands inside a place: its indices and pointers."""
        for one in node.inner:
            self.see_place(one)

    def see_place(self, node):
        inner = bare(node)
        if inner.kind in ("DeclRefExpr", "MemberExpr", "ArraySubscriptExpr"):
            return self.parts(inner)
        if is_cast(inner) and inner.d["castKind"] in ("LValueToRValue", "ArrayToPointerDecay") and not is_text(inner.type):
            return self.see_place(inner.inner[0])
        self.see(node, None)

    def first(self, node, write=False):
        """The text whose characters node is one of, when a string can answer for it: a pointer's any, an array's first."""
        node = bare(node)
        if node.kind == "UnaryOperator" and node.d["opcode"] == "*":
            base, index = node.inner[0], None
        elif node.kind == "ArraySubscriptExpr":
            base, index = node.inner
        else:
            return None
        base = bare(base)
        if not is_cast(base) or not is_text(base.type) or base.d["castKind"] not in ("LValueToRValue", "ArrayToPointerDecay"):
            return None
        place = bare(base.inner[0])
        key = self.note(place, place.type) if place.kind != "StringLiteral" else None
        if key is None or (place.type.k == "ptr" if write else False):
            return None
        if place.type.k == "array" and not write and not (index is None or constant_zero(index)):
            return None
        return key

    def first_parts(self, node):
        node = bare(node)
        self.parts(bare(bare(node.inner[0]).inner[0]))
        if node.kind == "ArraySubscriptExpr":
            self.see(node.inner[1], None)

    def length_of(self, size, count, text):
        """Whether fwrite's count is that text's own length: strlen of it, or what snprintf gave as it wrote it. With any other, what stands behind the text's
        0 goes into the file as well."""
        if fold(size) != 1 or not is_cast(text) or text.d["castKind"] not in ("LValueToRValue", "ArrayToPointerDecay"):
            return False
        key = self.key(text.inner[0])

        def gives(node):
            node = peel(node)
            while is_cast(node) and node.d["castKind"] in ("IntegralCast", "NoOp"):
                node = peel(node.inner[0])
            if node.kind != "CallExpr" or key is None or callee(node) not in (("libc", "strlen"), ("libc", "snprintf")):
                return False
            given = bare(arguments(node)[0])
            return is_cast(given) and given.d["castKind"] in ("LValueToRValue", "ArrayToPointerDecay") and self.key(given.inner[0]) == key
        if gives(count):
            return True
        symbol = named(peel(count).inner[0] if is_cast(peel(count)) and peel(count).d["castKind"] == "IntegralCast" else count)
        if symbol is None or not symbol.local or symbol.param:
            return False
        written = [symbol.init] if symbol.init is not None else []
        for one in walk(symbol.function.body):
            if changed_here(one) is symbol:
                written.append(one.inner[1] if one.kind == "BinaryOperator" else one)
            if one.kind == "UnaryOperator" and one.d["opcode"] == "&" and named_place(one) is symbol:
                return False
        return bool(written) and all(gives(one) for one in written)

    def call(self, node, use):
        kind, what = callee(node)
        args = arguments(node)
        if kind == "own":
            if is_text(node.type) and use != "text":
                key = "result", what
                self.keys.setdefault(key, "pointer")
                if use:
                    self.flows.append((key, *use[1:]))
            for param, one in zip(what.params, node.inner[1:]):
                if points_to(one.type, HOST):
                    continue
                if is_text(param.type):
                    self.keys.setdefault(param, "pointer")
                    self.see(one, ("to", param, True, param.type.to.const))
                else:
                    self.see(one, None)
            for one in node.inner[1 + len(what.params):]:
                self.see(one, "text" if is_text(bare(one).type) or is_text(one.type) else None)
            return
        if kind == "pointer":
            self.see(node.inner[0], None)
        if kind not in ("own", "host") and is_text(node.type):
            self.from_elsewhere(use)
        written = kind == "libc" and what in ("snprintf", "vsnprintf", "strcpy", "strncpy", "strcat", "strncat")
        for index, one in enumerate(args):
            place = bare(one)
            if written and index == 0 and is_cast(place) and place.d["castKind"] == "ArrayToPointerDecay":
                target = bare(place.inner[0])
                key = self.note(target, target.type)
                if key is not None and what == "strncpy" and fold(args[2]) != target.type.n - 1:
                    self.bad.add(key)  # what it does not write is seen after it
                self.parts(bare(place.inner[0]))
                continue
            reads = kind == "host" or kind == "libc" and (index in TEXT_READ.get(what, ()) or written and index > 0 or what == "fwrite" and index == 0 and
                                                             self.length_of(args[1], args[2], bare(one)))
            text = reads and is_text(bare(one).type if bare(one).type.k != "array" else one.type)
            if kind == "host" and what == "card_tag" and index == 2:
                text = False
            self.see(one, "text" if text else None)


def fold(node):
    """The value of a constant expression, None for another."""
    node = peel(node)
    while is_cast(node) and node.d["castKind"] in ("IntegralCast", "NoOp"):
        node = peel(node.inner[0])
    if node.kind == "IntegerLiteral":
        return int(node.d["value"])
    if node.kind == "UnaryExprOrTypeTraitExpr":
        return size_of(node)
    if node.kind == "DeclRefExpr" and isinstance(node.unit.symbol(node), tuple):
        return node.unit.symbol(node)[1]
    if node.kind == "BinaryOperator" and node.d["opcode"] in ("+", "-", "*"):
        a, b = map(fold, node.inner)
        return operate(node.d["opcode"], (a, a), (b, b))[0] if a is not None and b is not None else None
    return None


def bare_number(node):
    node = peel(node)
    while is_cast(node) and node.d["castKind"] == "IntegralCast":
        node = peel(node.inner[0])
    if node.kind == "CharacterLiteral" and node.d["value"] == 0:
        node.d = dict(node.d, kind="IntegerLiteral", value="0")
        node.kind = "IntegerLiteral"
    return node


def bare_null(node):
    node = peel(node)
    while is_cast(node) and node.d["castKind"] in SAME:
        node = peel(node.inner[0])
    return node


def is_text(type_):
    """char * or an array of char, not of unsigned ones: those are bytes."""
    return type_ is not None and type_.k in ("ptr", "array") and type_.to.k == "int" and type_.to.name == "char"


def is_read_text(type_):
    return is_text(type_) and type_.k == "ptr" and type_.to.const


# --- how big a number gets ---------------------------------------------------------

FAR = 1 << 70
# What the host tells of the window: no picture is a million pixels wide, and the menus' scale goes with it.
HOST_RANGES = {"overlay_size": (0, 1 << 16), "overlay_picture": (-(1 << 16), 1 << 16), "pointer": (-(1 << 16), 1 << 16)}


def union(a, b):
    return b if a is None else a if b is None else (min(a[0], b[0]), max(a[1], b[1]))


class Ranges:
    """An interval for every whole number of the mod: node.range after C's conversion, node.raw() before it."""

    def __init__(self, program, pointers):
        self.program, self.pointers = program, pointers
        self.known, self.changed, self.rounds, self.exact = {}, False, 0, {}
        self.read, self.stale = {}, set(program.functions())  # what each function asked for, and the ones to go through again
        self.function = None
        self.taken = set()
        for function in program.functions():
            for node in walk(function.body):
                self.take(node)
        for unit in program.units:
            for symbol in unit.scope.values():
                if symbol.own and symbol.kind == "variable":
                    self.known[symbol] = (0, 0)
                    if symbol.init is not None:
                        for node in walk(symbol.init):
                            self.take(node)
        for node, place in pointers.nodes.items():  # a structure that is somewhere in the game may be copied from there: its fields hold anything
            if node.type is not None and node.type.element.k == "rec" and place and isinstance(place[0], Group) and place[0].has("game", "bytes", "state"):
                self.spoil_record(node.type.element.rec)
        self.final = False
        for self.rounds in range(1, 40):
            self.changed = False
            self.once()
            if not self.changed:
                break
        else:
            self.known = {key: None for key in self.known}
            self.stale = set(program.functions())
            self.wild = True
        self.final, self.stale = True, set(program.functions())
        self.once()

    def take(self, node):
        """A function whose address is taken may be called with anything."""
        if node.kind == "UnaryOperator" and node.d["opcode"] == "&" and named(node):
            self.taken.add(named(node))
        if node.kind == "ImplicitCastExpr" and node.d["castKind"] == "FunctionToPointerDecay":
            symbol = named(node)
            up = node.parent
            if symbol and symbol.own and not (up is not None and up.kind == "CallExpr" and up.inner[0] is node):
                self.taken.add(symbol)

    wild = False

    def once(self):
        self.function = None
        for unit in self.program.units:
            for symbol in unit.scope.values():
                if symbol.own and symbol.kind == "variable" and symbol.init is not None:
                    self.initial(symbol.type, symbol, symbol.init, {})
        for function in self.program.functions():
            if function not in self.stale:
                continue
            self.stale.discard(function)
            state = {}
            self.function, self.breaks, self.continues = function, [], []
            self.jumps = any(one.kind in ("GotoStmt", "LabelStmt") for one in walk(function.body))
            for param in function.params:
                if param.type.k == "int":
                    full = function in self.taken or function.name == "MemoriesModInit"
                    given = param.type.range if full else self.known_of(param)
                    self.set_local(param, given, state)
                    if param in self.boxed():  # a pointer to it reads what it was given by the cell
                        self.learn(("cell", self.pointers.of_symbol(param)[1].find()), given, param.type)
            self.run(function.body, state)

    # What is known of a place that is not a local of its own.
    def learn(self, key, value, type_):
        if value is None:
            return
        old = self.known.get(key)
        new = union(old, value)
        if new != old:
            if self.rounds > 6:
                new = widen(old, new, type_.range, self.rounds)
            self.known[key] = new
            self.changed = True
            self.stale |= self.read.get(key, set())

    def known_of(self, key):
        self.read.setdefault(key, set()).add(self.function)
        return self.known.get(key)

    def look(self, key, type_):
        if self.wild:
            return type_.range
        return union(self.known_of(key), (0, 0))  # every place starts as zeros

    def is_tracked(self, symbol):
        """A local that nothing but its name reaches."""
        if symbol not in self.exact:
            shaped = self.pointers.of_symbol(symbol)[0]
            self.exact[symbol] = symbol.local and symbol.type.k == "int" and symbol not in self.boxed() and not shaped.has("game", "bytes")
        return self.exact[symbol]

    def boxed(self):
        if not hasattr(self, "_boxed"):
            self._boxed = set()
            for function in self.program.functions():
                for node in walk(function.body):
                    if node.kind == "UnaryOperator" and node.d["opcode"] == "&" and bare(node.inner[0]).kind == "DeclRefExpr":
                        symbol = node.unit.symbol(bare(node.inner[0]))
                        if isinstance(symbol, Symbol):
                            self._boxed.add(symbol)
        return self._boxed

    def set_local(self, symbol, value, state):
        state[symbol] = value

    def place_key(self, node):
        """(key, type) of an lvalue, None when anything may be there."""
        node = bare(node)
        if node.kind == "DeclRefExpr":
            symbol = node.unit.symbol(node)
            if not isinstance(symbol, Symbol) or not symbol.own or symbol in self.boxed() or self.pointers.of_symbol(symbol)[0].has("game", "bytes", "state"):
                return None
            return symbol
        found = self.pointers.nodes.get(node)
        if not found or found[0].has("game", "bytes", "state") or not isinstance(found[0], Group):
            return None
        if node.kind == "MemberExpr":
            field = field_of(node)
            return ("field", field.rec.key, field.rec.fields.index(field)) if field and not field.rec.union and field.rec.name not in (EVENT, HOST) else None
        return "cell", found[1].find()

    def spoil(self, value, type_):
        """Something else writes through a pointer: what it points to may be anything."""
        if not value:
            return
        target = type_.to.element if type_.k == "ptr" else type_.element
        if target.k == "rec":
            self.spoil_record(target.rec)
        else:
            self.learn(("cell", value[0].cell.find()), (-FAR, FAR), target if target.k == "int" else ANY)

    def spoil_record(self, record):
        for index, field in enumerate(record.fields):
            element = field.type.element
            if element.k == "rec":
                self.spoil_record(element.rec)
            elif element.k == "int":
                self.learn(("field", record.key, index), element.range, element)
                self.learn(("cell", self.pointers.of_field(field).find()), element.range, element)

    # --- expressions

    def keep(self, node, value):
        if self.final and value is not None:
            node.range = union(node.range, value)
        return value

    def ev(self, node, state):
        value = self.ev_of(node, state)
        if node.kind == "DeclRefExpr":
            return value
        if node.type is not None and node.type.k == "int" and node.kind not in ("MemberExpr", "ArraySubscriptExpr"):
            if value is None:
                value = node.type.range
            low, high = node.type.range
            fits = low <= value[0] and value[1] <= high
            if self.final and not fits:
                node.d["raw"] = union(node.d.get("raw"), value)
            return self.keep(node, value if fits else node.type.range)
        return None

    def touch(self, node, state):
        """The parts of an lvalue."""
        node = peel(node)
        if node.kind == "MemberExpr":
            (self.ev if node.d.get("isArrow") else self.touch)(node.inner[0], state)
        elif node.kind == "ArraySubscriptExpr":
            self.ev(node.inner[0], state)
            self.ev(node.inner[1], state)
        elif node.kind == "UnaryOperator":
            self.ev(node.inner[0], state)
        elif node.kind != "DeclRefExpr":
            self.ev(node, state)

    def load(self, node, state):
        key = self.place_key(node)
        type_ = bare(node).type
        if type_.k != "int":
            return None
        field = field_of(bare(node)) if bare(node).kind == "MemberExpr" else None
        if field is not None and field.bits:
            return bit_range(field)
        if key is None or type_.name == "char":  # texts are filled in many ways
            return type_.range
        if isinstance(key, Symbol) and self.is_tracked(key):
            return state.get(key, type_.range)
        if isinstance(key, Symbol) and key.param:
            return type_.range
        if isinstance(key, tuple) and key[0] == "field" and type_.k == "int":
            return union(self.look(key, type_), self.look(("cell", self.pointers.nodes[bare(node)][1].find()), type_)) or (0, 0)
        return self.look(key, type_) or (0, 0)

    def store(self, node, value, state):
        node = bare(node)
        if node.type.k != "int":
            return
        key = self.place_key(node)
        low, high = limits(node)
        value = value if value and low <= value[0] and value[1] <= high else (low, high)
        if isinstance(key, Symbol) and self.is_tracked(key):
            state[key] = value
        elif key is not None:
            self.learn(key, value, node.type)
            if isinstance(key, tuple) and key[0] == "field":  # a pointer to it reads it by the cell
                self.learn(("cell", self.pointers.nodes[node][1].find()), value, node.type)
            elif isinstance(key, tuple):
                self.learn_through(key[1], value, node.type)
        else:  # nothing is known of it by its name, and a pointer to it reads it by the cell
            symbol = node.unit.symbol(node) if node.kind == "DeclRefExpr" else None
            found = self.pointers.of_symbol(symbol) if isinstance(symbol, Symbol) else self.pointers.nodes.get(node)
            if found and isinstance(found[1], Group):
                self.learn(("cell", found[1].find()), value, node.type)

    def learn_through(self, cell, value, type_):
        for key, group in list(self.pointers.fields.items()):
            if group.find() is cell:
                self.learn(("field", *key), value, type_)
        for symbol, (_, group) in list(self.pointers.symbols.items()):
            if group.find() is cell and symbol.type.k == "int":
                self.learn(symbol, value, type_)

    def ev_of(self, node, state):
        kind = node.kind
        if kind in WRAPPERS:
            return self.ev(node.inner[0], state)
        if kind == "IntegerLiteral":
            value = int(node.d["value"])
            return value, value
        if kind == "CharacterLiteral":
            value = character_value(node)
            return value, value
        if kind == "DeclRefExpr":
            symbol = node.unit.symbol(node)
            if isinstance(symbol, tuple):
                return self.keep(node, (symbol[1], symbol[1]))
            return None
        if kind == "UnaryExprOrTypeTraitExpr":
            size = size_of(node)
            return (size, size) if size is not None else None
        if is_cast(node):
            what, inner = node.d["castKind"], node.inner[0]
            if what == "LValueToRValue":
                self.touch(inner, state)
                return self.load(inner, state)
            if what == "ArrayToPointerDecay":
                self.touch(inner, state)
                return None
            value = self.ev(inner, state)
            if what in ("IntegralToBoolean", "PointerToBoolean", "FloatingToBoolean"):
                return 0, 1
            return value if what in ("IntegralCast", "NoOp") else None
        if kind == "UnaryOperator":
            what, inner = node.d["opcode"], node.inner[0]
            if what in ("++", "--"):
                self.touch(inner, state)
                old = self.load(inner, state)
                if old is None:
                    return None
                step = 1 if what == "++" else -1
                new = old[0] + step, old[1] + step
                limit = limits(inner)
                if self.final and not (limit[0] <= new[0] and new[1] <= limit[1]):
                    node.d["raw"] = union(node.d.get("raw"), new)
                self.store(inner, new, state)
                return old if node.d.get("isPostfix") else new if limit[0] <= new[0] and new[1] <= limit[1] else limit
            if what in ("&", "*"):
                self.touch(inner if what == "&" else node, state)
                return None
            value = self.ev(inner, state)
            if value is None or what == "!":
                return (0, 1) if what == "!" else None
            return {"-": (-value[1], -value[0]), "+": value, "~": (~value[1], ~value[0])}.get(what)
        if kind == "BinaryOperator":
            return self.binary(node, state)
        if kind == "CompoundAssignOperator":
            left, right = node.inner
            self.touch(left, state)
            old, value = self.load(left, state), self.ev(right, state)
            if left.type.k != "int" or right.type.k != "int":
                self.store(left, None, state)
                return None
            within = node.unit.type_of(node.d["computeResultType"]["qualType"])
            before = node.unit.type_of(node.d["computeLHSType"]["qualType"])
            if within.k != "int":
                self.store(left, None, state)
                return None
            raw = operate(node.d["opcode"][:-1], clip(old, before), value or right.type.range)
            if self.final:
                node.d["left"] = union(node.d.get("left"), clip(old, before))
                node.d["raw"] = union(node.d.get("raw"), raw or (-FAR, FAR))
            new = self.kept_in(left, clip(clip(raw or within.range, within), left.type))
            self.store(left, new, state)
            return new
        if kind == "ConditionalOperator":
            condition, yes, no = node.inner
            self.ev(condition, state)
            a, b = dict(state), dict(state)
            value, other = None, None
            if refine(self, condition, a, True):
                value = self.ev(yes, a)
            if refine(self, condition, b, False):
                other = self.ev(no, b)
            merge_into(state, a, b)
            return union(value, other)
        if kind == "CallExpr":
            return self.call(node, state)
        if kind == "CompoundLiteralExpr" and node.type.k == "array":
            place = self.pointers.nodes.get(node)
            self.initial(node.type, ("cell", place[1].find()) if place else None, node.inner[0], state)
            return None
        if kind == "InitListExpr":
            self.initial(node.type, None, node, state)
            return None
        if kind in ("MemberExpr", "ArraySubscriptExpr"):
            self.touch(node, state)
            return None
        for one in node.inner:
            self.ev(one, state)
        return None

    @staticmethod
    def kept_in(left, value):
        """What an assignment gives: what the place has room for, which is a field's bits."""
        low, high = limits(left)
        return value if low <= value[0] and value[1] <= high else (low, high)

    def binary(self, node, state):
        what, (left, right) = node.d["opcode"], node.inner
        if what == "=":
            self.touch(left, state)
            value = self.ev(right, state)
            self.store(left, value, state)
            return self.kept_in(left, clip(value, node.type)) if value and node.type.k == "int" else None
        if what in ("&&", "||"):
            self.ev(left, state)
            other = dict(state)
            if refine(self, left, other, what == "&&"):
                self.ev(right, other)
                merge_into(state, dict(state), other)
            return 0, 1
        a, b = self.ev(left, state), self.ev(right, state)
        if what == ",":
            return b
        if what in ("==", "!=", "<", ">", "<=", ">="):
            return 0, 1
        if what == "-" and is_pointer(left.type) and is_pointer(right.type):
            return -(1 << 31), (1 << 31) - 1  # nothing in the game's memory or the mod's is longer
        return operate(what, a, b) if a and b else None

    def call(self, node, state):
        kind, what = callee(node)
        args = arguments(node)
        values = []
        for index, one in enumerate(node.inner[1:]):
            out = is_address(one)
            if out:
                self.touch(bare(one).inner[0], state)
                if kind != "own":
                    self.store_any(bare(one).inner[0], state, HOST_RANGES.get(what) if kind == "host" else None)
            else:
                values.append(self.ev(one, state))
                continue
            values.append(None)
        if kind == "own":
            for param, value in zip(what.params, values):
                if param.type.k == "int":
                    self.learn(param, clip(value, param.type), param.type)
            return self.known_of(("result", what)) or (0, 0) if node.type.k == "int" else None
        writes = kind != "host" or what in ("disc_read", "card_tag", "link_recv", "link_why") or what in HOST_OUT
        reads = kind == "libc" and what in ("strlen", "strcmp", "strncmp", "strchr", "strstr", "strrchr", "free", "atoi", "fwrite", "memcmp",
                                            "strtol", "strtoul", "strtod") or what == "memset" and constant_zero(args[1])
        if kind == "libc" and what in ("memcpy", "memmove"):  # between two of the mod's own the cells are one
            reads = not self.pointers.is_game(self.pointers.nodes.get(args[1]))
        for one in args if writes and not reads else ():
            if is_pointer(one.type):
                self.spoil(self.pointers.nodes.get(one), bare(one).type if bare(one).type.k == "ptr" else one.type)
        if kind == "host":
            return {"pad": (0, 0xFFFF), "log_enabled": (0, 1), "applied": (1, 1), "text_width": (0, 1 << 24),
                    "text_width_px": (0, 1 << 24)}.get(what)
        if kind == "libc":
            if what in ("strlen", "fread", "fwrite"):
                return 0, 1 << 31
            if what in ("strcmp", "strncmp"):
                return -1, 1
            if what in CTYPE and what[:2] == "is":
                return 0, 1
            if what in CTYPE:
                return (values[0][0] - 32, values[0][1] + 32) if values[0] else None
            if what.startswith("popcount"):
                return 0, 64
            return (0, 32767) if what == "rand" else None
        if kind == "game" and what == "Menu_Height":
            return 0, 1 << 16
        return None

    def store_any(self, node, state, known=None):
        node = bare(node)
        if node.type.k == "int":
            self.store(node, known or node.type.range, state)

    def value_again(self, node, state):
        """What was just worked out for an argument."""
        saved, self.final = self.final, False
        try:
            return self.ev(node, dict(state))
        finally:
            self.final = saved

    # --- statements: `state` after it, or False when nothing goes on from there

    def initial(self, type_, key, node, state):
        if node.kind == "ImplicitValueInitExpr":
            return
        if node.kind == "InitListExpr":
            if type_.k == "array":
                for one in node.inner:
                    self.initial(type_.to, key, one, state)
            elif type_.k == "rec":
                for index, field, one in given_fields(type_, node):
                    self.initial(field.type, ("field", type_.rec.key, index), one, state)
            elif node.inner:
                self.initial(type_, key, node.inner[0], state)
            return
        value = self.ev(node, state)
        if type_.k == "int":
            if isinstance(key, Symbol) and key.type.k == "array":
                self.learn(("cell", self.pointers.of_symbol(key)[1].find()), clip(value or type_.range, type_), type_)
            elif isinstance(key, Symbol) and self.is_tracked(key):
                state[key] = clip(value or type_.range, type_)
            elif key is not None:
                self.learn(key, clip(value or type_.range, type_), type_)
                if isinstance(key, Symbol) and key in self.boxed():
                    self.learn(("cell", self.pointers.of_symbol(key)[1].find()), clip(value or type_.range, type_), type_)
                if isinstance(key, tuple):
                    self.learn(("cell", self.pointers.fields[key[1:]].find() if key[1:] in self.pointers.fields else None),
                               clip(value or type_.range, type_), type_)

    def run(self, node, state):
        kind = node.kind
        if kind == "CompoundStmt":
            for one in node.inner:
                if state is False and one.kind not in ("LabelStmt", "CaseStmt", "DefaultStmt"):
                    if not any(inner.kind in ("LabelStmt", "CaseStmt", "DefaultStmt") for inner in walk(one)):
                        continue
                    state = Anything()  # a label inside it: something comes there
                state = self.run(one, state)
            return state
        if kind == "DeclStmt":
            for one in node.inner:
                if one.kind == "VarDecl":
                    symbol = node.unit.by_id[one.d["id"]]
                    if symbol.init is not None:
                        self.initial(symbol.type, symbol, symbol.init, state)
                    elif symbol.type.k == "int" and not symbol.static:
                        state[symbol] = (0, 0)  # C leaves it to chance; Lua starts it at 0
                    if symbol.static:
                        self.learn(symbol, (0, 0), symbol.type if symbol.type.k == "int" else ANY)
            return state
        if kind == "ReturnStmt":
            if node.inner:
                value = self.ev(node.inner[0], state)
                if value:
                    self.learn(("result", self.function), value, node.inner[0].type)
            return False
        if kind == "IfStmt":
            condition = node.inner[0]
            self.ev(condition, state)
            a, b = dict(state), dict(state)
            a = self.run(node.inner[1], a) if refine(self, condition, a, True) else False
            live = refine(self, condition, b, False)
            b = (self.run(node.inner[2], b) if len(node.inner) > 2 else b) if live else False
            return merge(a, b)
        if kind in ("WhileStmt", "DoStmt", "ForStmt"):
            return self.loop(node, state)
        if kind == "SwitchStmt":
            return self.switch(node, state)
        if kind == "BreakStmt":
            self.breaks[-1].append(state)
            return False
        if kind == "ContinueStmt":
            self.continues[-1].append(state)
            return False
        if kind == "GotoStmt":
            return False
        if kind == "LabelStmt":
            return self.run(node.inner[0], Anything())
        if kind in ("CaseStmt", "DefaultStmt"):
            return self.run(node.inner[-1], state)
        if kind == "NullStmt" or kind is None:
            return state
        if kind.endswith("Stmt"):
            for one in node.inner:
                state = self.run(one, state)
            return state
        self.ev(node, state)
        return state

    def loop(self, node, state):
        step = None
        if node.kind == "ForStmt":
            start, _, condition, step, body = node.inner
            if start.kind is not None:
                state = self.run(start, state) if start.kind == "DeclStmt" else (self.ev(start, state), state)[1]
            condition = condition if condition.kind is not None else None
            step = step if step.kind is not None else None
        elif node.kind == "WhileStmt":
            condition, body = node.inner
        else:
            body, condition = node.inner
        entry, ways_out = state, []
        for turn in range(60):
            self.breaks.append([])
            self.continues.append([])
            inside, ways_out = dict(entry) if not isinstance(entry, Anything) else entry, []
            if node.kind != "DoStmt" and condition is not None:
                self.ev(condition, inside)
                left = copy_state(inside)
                if refine(self, condition, left, False):
                    ways_out.append(left)
                if not refine(self, condition, inside, True):
                    inside = False
            after = self.run(body, inside) if inside is not False else False
            ways_out += self.breaks.pop()
            for one in self.continues.pop():
                after = merge(after, one)
            if after is not False:
                if node.kind == "DoStmt":
                    self.ev(condition, after)
                    left = copy_state(after)
                    if refine(self, condition, left, False):
                        ways_out.append(left)
                    if not refine(self, condition, after, True):
                        after = False
                elif step is not None:
                    self.ev(step, after)
            new = merge(entry, after) if after is not False else entry
            if new == entry:
                break
            if turn > 2:
                new = type(new)({key: widen(entry.get(key), value, key.type.range, turn) if value != entry.get(key) else value
                                 for key, value in new.items()})
            entry = new
        result = False
        for one in ways_out:
            result = merge(result, one)
        return result

    def switch(self, node, state):
        self.ev(node.inner[0], state)
        self.breaks.append([])
        body, inside, default = node.inner[1], False, False
        for one in body.inner:
            if one.kind in ("CaseStmt", "DefaultStmt"):
                inside = merge(inside, copy_state(state))
                default = default or one.kind == "DefaultStmt" or any(inner.kind == "DefaultStmt" for inner in walk(one))
            if inside is not False:
                inside = self.run(one, inside)
        for one in self.breaks.pop():
            inside = merge(inside, one)
        return inside if default else merge(inside, state)


def limits(node):
    """What fits in an lvalue: its type, or its field's bits."""
    field = field_of(bare(node)) if bare(node).kind == "MemberExpr" else None
    return bit_range(field) if field is not None and field.bits else node.type.range


def bit_range(field):
    if field.type.name == "_Bool":
        return 0, 1
    return (-(1 << field.bits - 1), (1 << field.bits - 1) - 1) if field.type.s else (0, (1 << field.bits) - 1)


def character_value(node):
    """A character constant is an int: clang gives its 32 bits without a sign."""
    value = node.d["value"] & 0xFFFFFFFF
    return value - (1 << 32) if value >> 31 else value


class Anything(dict):
    """After a label: every local may be anything."""

    def get(self, key, default=None):
        return key.type.range if isinstance(key, Symbol) else default

    def __setitem__(self, key, value):
        """Nothing is kept: a loop would never find the same state twice."""


ANY = type("", (), {"range": (-FAR, FAR)})


def copy_state(state):
    return type(state)(state)


def merge(a, b):
    if a is False:
        return b
    if b is False:
        return a
    if isinstance(a, Anything) or isinstance(b, Anything):
        return Anything()
    return {key: union(a[key], b[key]) for key in a if key in b}


def merge_into(state, a, b):
    for key in list(state):
        state[key] = union(a.get(key), b.get(key))


def widen(old, new, limit, turn):
    """The next of a few round numbers past the old end, then the type's own."""
    steps = [0, 255, 4095, 65535, 1 << 20, 1 << 26]
    low, high = new
    if old is None or low < old[0]:
        low = max(limit[0], next((-one for one in steps if -one <= low), limit[0])) if turn < 14 else limit[0]
    if old is None or high > old[1]:
        high = min(limit[1], next((one for one in steps if one >= high), limit[1])) if turn < 14 else limit[1]
    return low, high


def clip(value, type_):
    low, high = type_.range
    return value if value and low <= value[0] and value[1] <= high else type_.range


def size_of(node):
    given = node.d.get("argType")
    type_ = node.unit.type_of(given["qualType"]) if given else peel(node.inner[0]).type
    return type_.size() if node.d.get("name") == "sizeof" and (type_.k != "rec" or type_.rec.known) else None


def operate(what, a, b):
    if a is None or b is None:
        return None
    if what == "+":
        return a[0] + b[0], a[1] + b[1]
    if what == "-":
        return a[0] - b[1], a[1] - b[0]
    if what == "*":
        ends = [x * y for x in a for y in b]
        return min(ends), max(ends)
    if what == "/":
        if b[0] <= 0 <= b[1]:
            most = max(abs(a[0]), abs(a[1]))
            return -most, most
        ends = [cut(x, y) for x in a for y in b]
        return min(ends), max(ends)
    if what == "%":
        most = max(abs(b[0]), abs(b[1])) - 1
        return max(-most, min(a[0], 0)), min(most, max(a[1], 0))
    if what == "&":
        if a[0] >= 0 and b[0] >= 0:
            return 0, min(a[1], b[1])
        if a[0] >= 0 or b[0] >= 0:
            return 0, a[1] if a[0] >= 0 else b[1]
    if what in ("|", "^", "&"):
        bits = max(one.bit_length() for one in (*a, *b))
        low = 0 if a[0] >= 0 and b[0] >= 0 else -(1 << bits)
        return low, (1 << bits) - 1
    if what == "<<" and 0 <= b[0] and b[1] < 64:
        ends = [x << y for x in a for y in b]
        return min(ends), max(ends)
    if what == ">>" and 0 <= b[0] and b[1] < 64:
        ends = [x >> y for x in a for y in b]
        return min(ends), max(ends)
    return None


def cut(a, b):
    whole = abs(a) // abs(b)
    return whole if (a < 0) == (b < 0) else -whole


OPPOSITE = {"<": ">=", ">=": "<", ">": "<=", "<=": ">", "==": "!=", "!=": "=="}
TURNED = {"<": ">", ">": "<", "<=": ">=", ">=": "<=", "==": "==", "!=": "!="}


def refine(ranges, node, state, truth):
    """Narrows `state` by a condition that came out as `truth`; False when it cannot have."""
    node = peel(node)
    if state is False:
        return False
    if is_cast(node) and node.d["castKind"] == "IntegralToBoolean":
        return refine(ranges, node.inner[0], state, truth)
    if node.kind == "UnaryOperator" and node.d["opcode"] == "!":
        return refine(ranges, node.inner[0], state, not truth)
    if node.kind == "BinaryOperator" and node.d["opcode"] in ("&&", "||"):
        if (node.d["opcode"] == "&&") == truth:
            stale = changed_names(node.inner[1])  # what the left side said of these is over
            asked = {one.unit.symbol(one) for one in walk(node.inner[0]) if one.kind == "DeclRefExpr"} if stale else set()
            return (bool(stale & asked) or refine(ranges, node.inner[0], state, truth)) and refine(ranges, node.inner[1], state, truth)
        return True
    what, left, right = "!=", node, None
    if node.kind == "BinaryOperator" and node.d["opcode"] in OPPOSITE:
        what, (left, right) = node.d["opcode"], node.inner
    if left.type is None or left.type.k != "int" or right is not None and right.type.k != "int":
        return True
    if any(one.kind in ("CallExpr", "CompoundAssignOperator") or one.kind == "UnaryOperator" and one.d["opcode"] in ("++", "--") or
           one.kind == "BinaryOperator" and one.d["opcode"] == "=" for one in walk(node)):
        return True  # it was worked out once already, and may give another number now
    what = what if truth else OPPOSITE[what]
    a = ranges.value_again(left, state)
    b = ranges.value_again(right, state) if right is not None else (0, 0)
    for side, mine, other, how in ((left, a, b, what), (right, b, a, TURNED[what])):
        if side is None:
            continue
        low, high = mine
        if how == "<":
            high = min(high, other[1] - 1)
        elif how == "<=":
            high = min(high, other[1])
        elif how == ">":
            low = max(low, other[0] + 1)
        elif how == ">=":
            low = max(low, other[0])
        elif how == "==":
            low, high = max(low, other[0]), min(high, other[1])
        elif other[0] == other[1]:
            low, high = low + (low == other[0]), high - (high == other[0])
        if low > high:
            return False
        symbol = tracked(ranges, side)
        if symbol is not None and state.get(symbol) is not None:
            old = state.get(symbol)
            if old[0] <= low and high <= old[1] and not isinstance(state, Anything):
                state[symbol] = (low, high)
    return True


def changed_here(node):
    """The variable that an assignment, a ++ or a -- gives another value by its name."""
    if node.kind == "CompoundAssignOperator" or node.kind == "UnaryOperator" and node.d["opcode"] in ("++", "--") or \
            node.kind == "BinaryOperator" and node.d["opcode"] == "=":
        target = bare(node.inner[0])
        return target.unit.symbol(target) if target.kind == "DeclRefExpr" else None
    return None


def changed_names(node):
    return {changed_here(one) for one in walk(node)} - {None}


def tracked(ranges, node):
    """The local a side of a comparison is, when C's conversions of it changed nothing."""
    node = peel(node)
    while is_cast(node) and node.d["castKind"] in ("IntegralCast", "NoOp"):
        if node.d["castKind"] == "IntegralCast":
            inner = peel(node.inner[0])
            if inner.type.k != "int" or node.type.range[0] > inner.type.range[0] or node.type.range[1] < inner.type.range[1]:
                return None
        node = peel(node.inner[0])
    if is_cast(node) and node.d["castKind"] == "LValueToRValue" and bare(node.inner[0]).kind == "DeclRefExpr":
        symbol = node.unit.symbol(bare(node.inner[0]))
        if isinstance(symbol, Symbol) and ranges.is_tracked(symbol):
            return symbol
    return None
