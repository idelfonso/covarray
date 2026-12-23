"""GDB pretty printers for covarray's core types.

    (gdb) print array
    $1 = CoveringArray(N=4, k=3) = {[0] = 0 0 0, [1] = 0 1 1, [2] = 1 0 1, [3] = 1 1 0}
    (gdb) print spec
    $2 = Spec(t=2, k=3, levels=2^3)

Load it from a session or from ~/.gdbinit (see tools/gdb/README.md):

    source /path/to/covarray/tools/gdb/covarray_printers.py

`set covarray-max-rows N` changes how many rows `print` shows (default
10; 0 shows every row). Works with libstdc++ and libc++ vectors.
"""

import gdb
import gdb.printing


class _MaxRows(gdb.Parameter):
    """How many rows of a covarray::CoveringArray `print` shows (0: all)."""

    set_doc = "Set how many covering array rows `print` shows (0: all)."
    show_doc = "Show how many covering array rows `print` shows."

    def __init__(self):
        super().__init__("covarray-max-rows", gdb.COMMAND_DATA, gdb.PARAM_ZUINTEGER)
        self.value = 10


_max_rows = _MaxRows()


# Where each standard library keeps a std::vector's [begin, end) pointers.
_VECTOR_LAYOUTS = (
    ("_M_impl", "_M_start", "_M_finish"),  # libstdc++
    ("__layout_", "__begin_", "__end_"),  # libc++, LLVM 23 and later
    (None, "__begin_", "__end_"),  # libc++, earlier
)


def _vector_bounds(vector):
    """The [begin, end) pointers of a std::vector, libstdc++ or libc++."""
    for holder, begin, end in _VECTOR_LAYOUTS:
        try:
            members = vector[holder] if holder else vector
            return members[begin], members[end]
        except gdb.error:
            continue
    raise gdb.error("covarray printers: unrecognized std::vector layout")


def _vector_values(vector):
    begin, end = _vector_bounds(vector)
    return [int((begin + i).dereference()) for i in range(int(end - begin))]


def _level_spec(levels):
    """Levels in the text format's notation: [3, 3, 2] -> "3^2 2^1"."""
    groups = []
    for level in levels:
        if groups and groups[-1][0] == level:
            groups[-1][1] += 1
        else:
            groups.append([level, 1])
    return " ".join(f"{level}^{count}" for level, count in groups)


class CoveringArrayPrinter:
    """covarray::CoveringArray: its size, then its first rows."""

    def __init__(self, value):
        self.value = value
        self.rows = int(value["rows_"])
        self.columns = int(value["columns_"])

    def to_string(self):
        return f"CoveringArray(N={self.rows}, k={self.columns})"

    def children(self):
        begin, _ = _vector_bounds(self.value["data_"])
        shown = self.rows if _max_rows.value == 0 else min(self.rows, _max_rows.value)
        for row in range(shown):
            start = begin + row * self.columns
            cells = (int((start + c).dereference()) for c in range(self.columns))
            yield f"[{row}]", " ".join(str(cell) for cell in cells)
        if shown < self.rows:
            yield "...", f"{self.rows - shown} more rows (set covarray-max-rows 0)"


class SpecPrinter:
    """covarray::Spec: strength, column count and levels."""

    def __init__(self, value):
        self.value = value

    def to_string(self):
        levels = _vector_values(self.value["levels_"])
        text = f"Spec(t={int(self.value['strength_'])}, k={len(levels)}, levels={_level_spec(levels)}"
        forbidden = _vector_bounds(self.value["forbidden_tuples_"])
        seeds = _vector_bounds(self.value["seed_rows_"])
        if forbidden[1] != forbidden[0]:
            text += f", {int(forbidden[1] - forbidden[0])} forbidden tuples"
        if seeds[1] != seeds[0]:
            text += f", {int(seeds[1] - seeds[0])} seed rows"
        return text + ")"


def build_pretty_printer():
    printer = gdb.printing.RegexpCollectionPrettyPrinter("covarray")
    printer.add_printer(
        "CoveringArray", "^covarray::CoveringArray$", CoveringArrayPrinter
    )
    printer.add_printer("Spec", "^covarray::Spec$", SpecPrinter)
    return printer


gdb.printing.register_pretty_printer(
    gdb.current_objfile(), build_pretty_printer(), replace=True
)
