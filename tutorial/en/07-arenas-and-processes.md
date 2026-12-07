# 7. Arenas, data and processes

Until now everything happened inside `init`. A real Duna program has another
shape: **data** that changes and **processes** that react when it changes. This
chapter is the most important in the tutorial: everything else builds on it.

## The idea

Think of a spreadsheet. There are cells with values, and cells with formulas that
recompute by themselves when a cell they depend on changes. Nobody writes "first
compute this, then that": the order comes from the dependencies.

A Duna program works the same way:

- **data** are the cells: named values that the program keeps;
- **processes** are the formulas: they say what activates them, what data they
  read and what data they write;
- the compiler looks at those declarations and decides the order, and what can
  run at the same time.

## A counter

```duna
arena State {
    data Counter: int = 0
}

process count_up
    on     tick(10ms)
    update Counter
= Counter + 1

process show
    on   changed(Counter)
    read Counter
= {
    print("counter:", Counter)
    if Counter >= 3 { exit() }
}

init {
    load State
    start count_up
    start show
}
```

```output
counter: 0
counter: 1
counter: 2
counter: 3
```

Let's go part by part.

**`arena State { ... }`** groups data. An arena is a group of data that is born
and dies together: it is loaded whole and freed whole (in chapter 11 you will see
why that matters). Each `data` has a name, a type and a mandatory initial value,
so a piece of data is never without a value. By convention, data names start with
a capital letter.

**`process count_up`** declares a process:

- `on tick(10ms)`: the **trigger**, what activates it. Here, every 10
  milliseconds.
- `update Counter`: reads and writes `Counter`.
- `= Counter + 1`: the body. Its value is stored in the data it writes.

**`process show`** is activated by `changed(Counter)`: every time `Counter`
changes. It reads it and prints it. When it reaches 3, `exit()` ends the program.

**`init`** loads the arena (`load`) and starts the processes (`start`). Nothing
else: `init` doesn't hold the program's logic, it only prepares it. When the arena
is loaded, its data counts as just published, which is why `show` sees the
initial 0.

## Reading and writing: what a process declares

A process can only touch the data it declares:

| Declaration | Meaning |
|---|---|
| `read A, B` | reads that data |
| `write A` | writes `A` without reading it |
| `update A` | reads and writes `A` |

The data of a trigger (`changed(A)`) can also be read. The compiler checks every
access:

```duna-error
// expect: does not declare that it reads 'Total'
arena State {
    data Counter: int = 0
    data Total:   int = 0
}

process show
    on   changed(Counter)
    read Counter
= print(Counter, Total)

init {
    load State
    start show
}
```

It looks like red tape, but it is what lets the compiler order the processes and
run in parallel those that don't step on each other (chapter 9). Besides, reading
just the header of a process you know everything it can touch.

## Writing several pieces of data

If a process writes more than one piece of data, the body assigns them by name.
Inside a process there are **variables that change**, `var`, and `if` without
`else` to do something only when a condition holds:

```duna
arena Bank {
    data Balance:   int = 100
    data Movements: int = 0
}

process move
    on     tick(10ms)
    update Balance, Movements
= {
    var amount = 25
    if Movements % 2 == 1 { amount = -10 }
    Balance = Balance + amount
    Movements = Movements + 1
}

process report
    on   changed(Movements)
    read Balance, Movements
= {
    print("movement {Movements}: balance {Balance}")
    if Movements == 4 { exit() }
}

init {
    load Bank
    start move
    start report
}
```

```output
movement 0: balance 100
movement 1: balance 125
movement 2: balance 115
movement 3: balance 140
movement 4: balance 130
```

Inside a process, when you read data you already wrote, you see your own new
value. Other processes, on the other hand, see nothing until the process
**finishes**: then it publishes all its changes together. That is why `report`
never sees a new `Balance` with an old `Movements`. This is called **atomic
publication**, and you will find it all through the rest of the tutorial.

## Waves: how a program moves forward

Processes don't run all the time: they run in **waves**. The runtime waits for
something to happen outside (a tick, and later a line, a key or a network
message) and then a wave starts:

1. the processes that event activated run;
2. if they published changes, the processes that react to those changes
   (`changed`) run, and so on in a chain;
3. when no activated process is left, the wave ends and the runtime waits for the
   next event.

Each outside event has **its own wave**: a tick and a line, or two lines, are
never put together in one, even if they arrive almost at the same time. And the
next event isn't handled until the previous wave has finished. The only exception
is ticks that are due at the same instant, like two `tick(10ms)` that started
together: those share a wave (chapter 9).

In the bank example, each tick starts a wave: `move` runs, publishes `Balance`
and `Movements`, that activates `report`, which prints, and the wave ends. That is
why one line is printed per movement, without skipping any. When `init` finishes
there is a first wave, the one of the freshly loaded data: it is the one that
shows movement 0.

Within a wave, a process that reads some data always runs after the one that
writes it, so it sees the new value. In chapter 9 you will see how the compiler
builds that order and which processes of a wave run at the same time.

To see a program's waves while it runs, use the environment variable
`DUNA_TRACE=1`. For each wave, the program shows what started it, which processes
ran and what data each one changed, and below, what each process printed. With
the bank:

```text
$ DUNA_TRACE=1 dunac run bank.duna
── wave 1: init
   level 1  report
movement 0: balance 100
── wave 2: tick move
   level 0  move  changes: Balance, Movements
   level 1  report
movement 1: balance 125
...
```

The trace goes to standard error, so it doesn't mix with the program's output if
you redirect it to a file. The level of each process is its place in the wave's
order: you will see it in chapter 9.

## init can also set values

After loading an arena, `init` can give its data values other than the initial
ones:

```duna
arena Config {
    data Name:  string = "no name"
    data Times: int = 1
}

process greet
    on   changed(Times)
    read Name, Times
= {
    print(range(Times) |> map(i => "hello, {Name}"))
    exit()
}

init {
    load Config
    Name = "Ana"
    Times = 2
    start greet
}
```

```output
["hello, Ana", "hello, Ana"]
```

`init` can't use a piece of data before loading its arena: the compiler checks
it.

## When a program ends

A program ends with `exit()` (or `exit(code)`), or by itself, when there is
nothing left to do: no pending process, no active `tick` and no input to read. A
process can be stopped with `stop name`, from `init` or from another process.

## Exercises

1. Make a countdown timer: a piece of data `Left` that starts at 5, a process that
   lowers it every 10 ms and another that shows it; when it reaches 0 it prints
   `liftoff!` and ends.
   ([solution](solutions/07-countdown.duna))
2. Add to this chapter's counter a piece of data `Evens` that counts how many even
   values `Counter` took, updated by a third process that reacts to
   `changed(Counter)`. Show both at the end.
   ([solution](solutions/07-evens.duna))

Next: [Events](08-events.md).
