# GDB pretty printers

`covarray_printers.py` teaches gdb to print covarray's core types
readably instead of as raw `std::vector` internals:

```text
(gdb) print array
$1 = CoveringArray(N=12, k=3) = {[0] = 0 0 0, [1] = 1 0 0, ..., [9] = 1 0 0, ... = 2 more rows (set covarray-max-rows 0)}
(gdb) print spec
$2 = Spec(t=2, k=3, levels=3^1 2^2)
```

`CoveringArray` shows its first 10 rows; `set covarray-max-rows N` changes
that (0 shows all of them). `Spec` shows its levels in the text format's
notation, plus counts of forbidden tuples and seed rows if it has any.
Both libstdc++ and libc++ builds are supported.

## Loading

For one session:

```text
(gdb) source /path/to/covarray/tools/gdb/covarray_printers.py
```

For every session, add that same line to `~/.gdbinit`. In VS Code
(cpptools), add it to the launch configuration's `setupCommands`:

```json
{ "text": "source ${workspaceFolder}/tools/gdb/covarray_printers.py" }
```

The `GdbPrinters.*` CTest test checks the output above on every build
with gdb available, except sanitizer builds and MSVC, whose debug info gdb
can't read.
