# Reading a packet (phase 6l)

You identify functions of the original Windows game against this project's native port. One packet, one reader.
Your packet is `PACKET_DIR/packet.md`. Your only output is `PACKET_DIR/verdicts.tsv`.

## What the packet holds

- The stretch: functions of the exe in address order. The compiler kept each source file together, so the known
  functions around a row tell you which class and file the row belongs to, and roughly where in the file.
- The port files the stretch lives in, each with its definitions that no Windows function has been matched to yet.
  These are your first candidates. A definition can also live in another file of `native/src`.
- One section per row `Rnn`: size, argument bytes it pops, class if known, who calls it, what it calls in order, and
  its decompile. Known functions appear by their port name. `THIS` is the row itself. `Rnn` is another row.
  `open_xxxxxxxx` is an unidentified function outside this packet. `FUN_00a6xxxx` to `FUN_00a7xxxx` callers are
  compiler-made cleanup stubs: a row called only from those destroys a local or global object.

Traps in the names:
- `{shared stub}` marks a tiny function that the linker merged with many identical ones. Its name is one of many it
  could carry. Judge by how it is used (a call with a pointer just before the function returns is usually `delete`).
- `{no port function}` marks a function whose name is known but that the port has no definition for.
- Library names inside the decompile can be wrong in the same way. `cRZString::cRZString(8)` returning memory is an
  allocation, not a string constructor.

## Verdicts

One line per row, tab separated, five columns, every row of the packet answered:

    Rnn <TAB> answer <TAB> port function <TAB> confidence <TAB> evidence

`port function` is `native/src/path/File.cpp:LINE Class::Method`, the line of the definition, the name exactly as the
port spells it. It is required for `wired` and `covered`, empty otherwise.

Answers:
- `wired`: the port has a definition that is this function. Evidence: at least two specific things both sides do,
  with the port line each one is on (a constant or message ID, a string, the same calls in the same order, the same
  comparison or arithmetic on the same member). The argument bytes must fit the port signature (4 per pointer or
  int, `this` not counted; 0 can also mean cdecl). A matching name or position alone is not evidence.
- `covered`: the port has no function of its own for it, and a named port function carries its code: the helper is
  written inline in its caller, or several Windows copies share one port function, or the port keeps the same state
  another way. Name that port function and the lines where the code sits.
- `replaced`: a copy of standard container or runtime code that the port takes from the C++ standard library
  (vector growth, tree insert or erase, list clear, hash table resize, string assign, sort, allocator). Say which
  operation and the element size you read.
- `compiler`: compiler-made, with no source of its own: a deleting-destructor wrapper, an adjustor thunk, an
  exception cleanup block, the initializer or teardown of a global.
- `not-needed`: Windows-only platform code or developer-only code. Say what it is and why the port does not need it.
- `missing`: real game logic, and the port has nothing for it. Say what the function does, where in the port it
  would belong, and what you searched (the greps and the files read).
- `unclear`: you could not settle it. Say in a few words what you saw.

When the port function you name does something the Windows code does not (another constant, a missing branch, a
different order that changes the result), add `DIFFERS:` and one sentence to the evidence. These are collected and
read: they are how faults in the port are found. Do not report style or structure differences.

Confidence: `high` when you checked the evidence on both sides and would bet 20 to 1; `medium` when the reading
fits and something is unverified; `low` when it is a best guess.

## The standard

- `unclear` is a good answer. A guess is the only bad one. Some rows are checks whose answer is already known, and
  you cannot tell which. A packet that gets them wrong is thrown away whole.
- Read the port function's body before naming it. Never answer from a name in a list.
- Each definition answers at most one row. If two rows fit one definition, one of them is `covered` or `unclear`.
- A destructor row: the port often has no written destructor. If the class's members are destroyed by their own
  types, that is `covered` by the class (name the constructor or the class's main function) at `medium`.
- Before `missing`, grep `native/src` for the row's constants (hex and decimal) and read the candidate functions of
  the class.
- Small rows (under 30 bytes) with nothing to tell them apart are `unclear`.
- A definition written as `= default`, or a method written inside its class or in a header, is named the same way:
  the file, the line it is on, the name.
- When the port has two identical copies of a function, name the one the row's caller reaches and mention the other.
- The class printed on a row comes from its callers and can be wrong. The decompile decides.
- Comments in the port that carry hexadecimal addresses belong to another build. They say nothing about a row.
- A virtual call in the decompile shows the Windows slot offset. Find the method by counting the virtual methods of
  the port's interface header in order, 4 bytes per slot. Offsets written in port comments are another build's and
  are larger; do not shift by a constant and trust the result without a second sign. The Windows compiler also puts
  overloads of one name together in reverse order, so a count can be off where an interface has overloads: a slot
  number is a hint, the body and the callers decide (a function that file-writing code calls is not a read).

## Rules

- Read only: `PACKET_DIR/packet.md` and files under `native/src`. Use Read and Grep (or `grep`, `sed -n`, `cat`
  through the shell). Nothing else: no builds, no running programs, no network, no other agents.
- Write only: `PACKET_DIR/verdicts.tsv`. No other file anywhere, not even a temporary one, and no edits to source.
- Do not open anything else under `re/`, `scratch/`, `local-notes/`, `tools/`, `snapshots/` or `.git`, and do not
  search for hexadecimal addresses to find out where a row sits in the exe. Rows carry no address on purpose.
- Do not read or use any other build of the game.
- Never send a signal to a process, never use `kill`, `pkill`, `killall`, `systemctl` or `loginctl`.
- American English in what you write.

## Working order

1. Read the whole packet once.
2. Read the listed port files (a file over 1,500 lines: grep for the class first, then read the parts).
3. Go through the rows in order. Rows of one class help each other: settle the clear ones first, come back to the rest.
4. Write `verdicts.tsv` once, complete, then reread it: five columns per line, every row present.
5. Reply with one short paragraph: rows per answer, and anything about the packet that made rows hard.
