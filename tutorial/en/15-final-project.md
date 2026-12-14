# 15. Final project: the game of life

The final project brings the whole tutorial together in a program of about a
hundred lines: John Conway's **game of life**. It is a board of live or dead cells
that evolves by generations with two rules:

- a live cell stays alive if it has 2 or 3 live neighbors;
- a dead cell is born if it has exactly 3 live neighbors.

The whole program is in [`project/life.duna`](project/life.duna). Here we go
through it part by part.

## How it is used

The initial pattern comes through standard input: `#` is a live cell and `.` a
dead one. [`project/life.input`](project/life.input) has a **glider**, a figure
that moves diagonally:

```text
.#......
..#.....
###.....
........
........
........
```

```text
$ dunac run life.duna -- 4 < life.input
generation 0: 5 alive
.#......
..#.....
###.....
...
generation 4: 5 alive
........
..#.....
...#....
.###....
........
........
```

Four generations later, the glider has the same shape, one square further down and
one further right. The whole output is in [`project/life.txt`](project/life.txt).

## The rules: pure functions (chapters 3 and 4)

All the game's logic is pure functions. Conway's rule reads almost the same as in
English:

```duna-fragment
fn rule(alive: bool, neighbors: int) bool =
    if alive { neighbors == 2 or neighbors == 3 } else { neighbors == 3 }
```

The board is a `[]bool` of `width * height` cells, row after row: the cell
`(x, y)` is at position `y * width + x`. To count the neighbors, the 9 cells of a
3×3 square are visited and the center one is discarded. Adding `height` or
`width` before `%` makes the board wrap around at the edges, as if it were a
doughnut:

```duna-fragment
fn alive_at(cells: []bool, width: int, height: int, x: int, y: int) int = {
    let i = (y + height) % height * width + (x + width) % width
    if cells[i] { 1 } else { 0 }
}
```

```duna-fragment
fn neighbors(cells: []bool, width: int, height: int, i: int) int = {
    let x = i % width
    let y = i / width
    range(9) |> filter(k => k != 4) |> map(k => alive_at(cells, width, height, x + k % 3 - 1, y + k / 3 - 1)) |> sum
}
```

And the next generation is a `map` over all the cells:

```duna-fragment
fn next_gen(cells: []bool, width: int, height: int) []bool =
    range(len(cells)) |> map(i => rule(cells[i], neighbors(cells, width, height, i)))
```

That `map` is the heavy part of the program, and you don't have to do anything for
it to run in parallel: since each cell is computed on its own and the result is a
`[]bool`, the runtime splits it among the threads when the board has 10,000 cells
or more (chapter 9).

## The state: an arena (chapter 7)

```duna-fragment
arena World {
    data Rows:       []string = []
    data Cells:      []bool = []
    data Width:      int = 0
    data Height:     int = 0
    data Generation: int = 0
}
```

## The processes: a pipeline of events (chapters 8 and 11)

The program is four processes, and each one does a single thing.

`read_pattern` gathers the lines of the pattern with `each(Line)`, so as not to
lose any:

```duna-fragment
process read_pattern
    on     each(Line)
    read   Line
    update Rows
= if len(trim(Line)) > 0 { Rows + [trim(Line)] } else { Rows }
```

`prepare` builds the board when the input runs out. It writes three pieces of
data, and thanks to atomic publication nobody sees a new `Width` with old
`Cells`:

```duna-fragment
process prepare
    on    when(InputEnd)
    read  InputEnd, Rows
    write Cells, Width, Height
= {
    Width = len(Rows[0])
    Height = len(Rows)
    Cells = build(Rows)
}
```

`advance` computes one generation per tick. While there is no board, it does
nothing:

```duna-fragment
process advance
    on     tick(10ms)
    read   Width, Height
    update Cells, Generation
= if len(Cells) > 0 {
    Cells = next_gen(Cells, Width, Height)
    Generation = Generation + 1
}
```

`draw` reacts to `changed(Cells)` and ends the program when it reaches the
generation asked for in the arguments:

```duna-fragment
process draw
    on   changed(Cells)
    read Cells, Width, Height, Generation, Args
= if len(Cells) > 0 {
    let alive = Cells |> filter(c => c) |> count
    print("generation {Generation}: {alive} alive")
    print(join(range(Height) |> map(y => row(Cells, Width, y)), "\n"))
    let last = if len(Args) > 0 { int(Args[0]) else 4 } else { 4 }
    if Generation >= last { exit() }
}
```

And `init`, as always, only prepares:

```duna-fragment
init {
    load World
    start read_pattern
    start prepare
    start advance
    start draw
}
```

Run `dunac plan life.duna` to see the order the compiler chose: `draw` always goes
after `advance` and `prepare`, because it reads what they write.

Can there be a race between `prepare` and `advance`? Both write `Cells`, but they
never run at the same time: `prepare` writes `Width` and `Height`, which
`advance` reads, so it always goes in an earlier level. There is one more doubt: if
the end of the input and a tick arrived together, `advance` would compute
generation 1 in the same wave in which the board was built, and `draw` would never
show generation 0. That doesn't happen either, because each outside event has its
own wave (chapter 7): each line, the end of the input and each tick. In the wave of
the end of the input only `prepare` and, after it, `draw` are activated;
`advance` waits for the next tick. That is why the output is the same with any
number of threads and even if the input arrives slowly.

You can check it with the wave trace (chapter 7):

```text
$ DUNA_TRACE=1 dunac run life.duna -- 1 < life.input
...
── wave 7: Line ........
   level 0  read_pattern  changes: Rows
── wave 8: InputEnd
   level 1  prepare  changes: Cells, Width, Height
   level 3  draw
generation 0: 5 alive
...
── wave 9: tick advance
   level 2  advance  changes: Cells, Generation
...
```

## A detail: the empty pattern

If the input is empty, `Rows[0]` doesn't exist and `prepare` fails with an index
out of range. With the default supervisor, the process stops, nothing is published,
and the program ends by itself with code 101 and a message that gives the line. A
good first exercise is to turn that panic into a clear message.

## Exercises

These have no solution in `solutions/`: they are the beginning of your own
project.

1. If the input is empty, make the program say `"the pattern is empty"` and end
   with `exit(1)`. Check also that all the rows have the same length.
2. Add an arena `Saved` with the board's data, and make it save itself at the end
   with `unload Saved to "life.saved"`; when starting, if there is no input, make
   it continue from that file with `load Saved from "life.saved"` (chapter 11).
   Don't use `life.txt`: it is the expected output that `make test` checks.
3. Generate a random 300×300 board (with a script or by hand) and measure how long
   it takes with `DUNA_THREADS=1` and with `DUNA_THREADS=8`. For the time to be
   dominated by the computation and not the waiting, lower the tick to `1ms`. Does
   the output change?
4. Make it possible to pause with the space key and quit with `q` (chapter 11).
   Remember that `Line` and `Key` can't be read at the same time: the pattern will
   have to come from a file, with `load ... from`, or from the arguments.

## What now?

You now know the whole language and its library. To go on:

- `examples/` has bigger programs: a pong in the terminal, a network chat, a
  particle simulation and, with a window, `ventana.duna` and Bastion (`bastion/`),
  a 3D shooter. (Their comments are in Spanish.)
- `lib/` is the standard library, written in Duna.
- `BIBLIA.md`, at the root of the project, is the complete reference of the
  language (in Spanish).
- `tests/errores/` shows, one per file, each error the compiler detects.

Next: [A 3D game: the woodcutter](16-a-3d-game.md).
