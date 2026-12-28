# 9. Order and parallelism

In Duna you don't create threads or use locks. Since each process declares what
it reads and what it writes, the compiler knows which processes depend on which,
and runs at the same time those that don't step on each other. The result is
always the same, with one thread or with eight.

## A program with parallel work

One process generates a million samples, three processes compute different
statistics over them and a fifth reports them:

```duna
fn heavy(i: int) int = range(i % 100) |> fold(i, (a, k) => (a * 31 + k) % 1000003)

arena Stats {
    data Samples: []int = []
    data Sum:     int = 0
    data Largest: int = 0
    data Evens:   int = 0
}

process generate
    on    tick(10ms)
    write Samples
= {
    stop generate
    range(1000000) |> map(heavy)
}

process add_up
    on    changed(Samples)
    read  Samples
    write Sum
= Samples |> sum

process largest
    on    changed(Samples)
    read  Samples
    write Largest
= if len(Samples) == 0 { 0 } else { Samples |> max }

process evens
    on    changed(Samples)
    read  Samples
    write Evens
= Samples |> filter(x => x % 2 == 0) |> count

process report
    on   changed(Sum), changed(Largest), changed(Evens)
    read Sum, Largest, Evens
= if Sum > 0 {
    print("sum {Sum}, largest {Largest}, evens {Evens}")
}

init {
    load Stats
    start generate
    start add_up
    start largest
    start evens
    start report
}
```

```output
sum 500018580612, largest 1000001, evens 504846
```

`largest` checks that there are samples because, when the arena is loaded,
`Samples` counts as published and it is empty; the maximum of nothing doesn't
exist and would make the process fail. It is a typical case: always think about
the initial value of the data.

## The plan

`dunac plan` shows how the program is going to run:

```text
Execution plan: in each wave the levels run in order; processes of the same
level do not share written data and run in parallel.

level 0
  generate         on tick(10ms)             write Samples
                   ↳ runs alone: uses stop

level 1
  add_up           on changed(Samples)       read Samples  write Sum
  largest          on changed(Samples)       read Samples  write Largest
  evens            on changed(Samples)       read Samples  write Evens

level 2
  report           on changed(Sum), changed(Largest), changed(Evens) read Sum, Largest, Evens
```

Each wave (chapter 7) goes through the plan level by level, and at each level the
processes that wave activated run. The main rule is: **if a process writes data
that another reads, it goes in an earlier level**. Levels run in order, and within
a level the processes don't share written data, so they run at the same time in a
pool of threads. `add_up`, `largest` and `evens` read the same thing, but each
writes its own: they don't step on each other.

There is one exception: the **several writers** of chapter 8. If two processes
write the same data (for example, both with `update Balance`), the fact that one
reads what the other writes doesn't decide the order, because both do. They run
in the order they are declared, never at the same time, and if one of them is
activated by that data (`changed(Balance)` or `each(Balance)`), it goes after the
others, to see what they wrote. That is why in chapter 8's account `fine` goes in
the level after `pay`.

Some processes run alone, after the others of their level: those that use `load`,
`unload`, `start`, `stop`, `exit` or `unsafe`, because they change the whole
program.

## The rules of a wave

All together, to predict what happens in any wave:

1. **One wave, one event.** A single outside event starts it: the end of `init`, a
   line, the end of the input, a key, a message, a connection, a window frame or
   an instant of the ticks. The next event waits for the wave to finish.
2. **Ticks on a grid.** A `tick(10ms)` is due at exactly 10, 20, 30... ms, counted
   from the wave in which the process started. Processes that start in the same
   wave (for example, in `init`) share that starting point, so their ticks match
   exactly: a `tick(10ms)` and a `tick(20ms)` are due together every 20 ms and run
   in the **same** wave, and in parallel if they don't step on each other. Ticks of
   different instants are never put together. This doesn't depend on when the
   program wakes up, so it groups the same way every time. (Further down, in "When
   the program falls behind", you'll find where each grid starts and what happens
   if the program doesn't make it in time.)
3. **Levels in order.** The wave goes through the plan of `dunac plan` level by
   level, and at each level the activated processes run: first those that can go
   in parallel, then those that run alone, in declaration order.
4. **What activates a process.** `changed(X)`, that `X` is published with a value
   different from the one it had; `each(X)`, each published value, even if it
   repeats (it runs once per value); `when(cond)`, that the condition goes from
   false to true (if it was already true, it doesn't run again); `tick`, its own
   tick. A process isn't activated by what it publishes itself.
5. **It sees what earlier levels did.** A process works with the latest published
   values: what the earlier levels published in this same wave, and everything
   else as it was left in earlier waves.
6. **Once per pass.** Since a process that reads some data goes after the one that
   writes it, whatever activates a process almost always happens before its level,
   and each process runs at most once. The exception is `load`: it publishes all
   the data of the arena and can wake a process that comes earlier in the plan.
   Then the wave makes a **second pass** and that process runs in it. (The cycles
   of `unsafe process`, at the end of this chapter, also make more passes: the
   wave goes on until the cycle settles.) `dunac plan` warns about it:

   ```text
   level 1
     restart          on changed(Orders)        read Orders
                      ↳ runs alone: uses load
                      ↳ load Game wakes show, which comes earlier in the plan: it runs in a second pass of the wave
   ```

### Where the grid starts

A tick interval is always a whole number of `ms` or `s` (`tick(1.5ms)` doesn't
compile), so all due times fall on exact milliseconds. The starting point of each
process depends on where its `start` runs:

| `start` in... | The grid starts at... |
|---|---|
| `init` | the moment `init` started |
| a wave of an event (line, key, message, frame...) | the moment that event arrived |
| a tick wave | the **scheduled** instant of that tick, even if the wave runs late |

So everything that starts in `init` is aligned, and whatever a process with a
tick starts is aligned with it. What starts when a line arrives has its own grid:
it doesn't match the others except by chance. If you need two processes to be due
together, start them in the same wave.

### When the program falls behind

Sometimes a wave takes longer than planned: a heavy computation, a call to C that
waits (chapter 13), a busy machine. When the program is free again, several due
times may be pending. The rules:

- **Late waves run in order**, from the oldest to the newest, and ticks of the
  same instant stay together.
- **Each process runs only once** per delay, even if it missed several due times:
  a `tick(10ms)` stuck for 100 ms runs once, not ten times. Then it jumps to the
  next point on its grid that hasn't passed yet, so it stays aligned with the
  others.
- **A process that starts in a late tick** starts its grid at the scheduled
  instant of that tick, not at the real time. If the delay is larger than its
  interval, its first tick is already due and it runs right away.
- The window does the same with frames: a late frame is not made up.

With a `tick(10ms)` and a `tick(15ms)` started in `init`, and a third process that
blocks the program for 100 ms at 25 ms, the trace looks like this:

```text
── wave 5: tick block        (instant 25; blocks until ~125 ms)
── wave 6: tick a, b         (the 30, late: a and b run once each)
── wave 7: tick late         (started by block: its grid starts at 25)
...
── wave 10: tick b, late     (the 135: still aligned)
```

What **does** depend on the delay is how many due times are missed: with a longer
delay more are skipped, and a process that counts ticks counts fewer. If time
matters, don't count ticks: read `Time` (with `read Time`, the seconds since the
program started; chapter 11) or, with a window, the `dt` field of `Frame`
(chapter 14), which say how much time really went by.

**No death spiral.** In many engines, a slow frame leaves more frames pending,
catching up costs more and the delay grows without end. In Duna it doesn't
happen, because missed due times don't pile up: if a process with `tick(10ms)`
takes 30 ms each round, it runs one round after another (one every 30 ms, not
three) and the program doesn't sink. Between rounds, lines, keys and messages are
handled, and they never wait more than one wave. The price is that the process
runs fewer times than you asked: if that matters, make it lighter, or split the
work into pipelines that run in parallel.

With `DUNA_TRACE=1` (chapter 7) you can see each of these rules in action: the
cause of each wave, the processes that run, the `when` that don't run and why,
those that fail, and the second passes:

```text
── wave 4: Line c
   level 0  echo  changes: Orders
   level 1  restart  changes: Lives
   level 0  show  (pass 2)
```

## Deterministic

Running at the same time doesn't change the result:

- each process works on its own copies and publishes when it finishes, so nobody
  sees half-written data;
- what the processes of a level print is kept aside and shown in plan order.

The environment variable `DUNA_THREADS` sets the number of threads. With
`DUNA_THREADS=1` everything runs in sequence, and the output is identical. It is
the best way to convince yourself: try the program above with 1 and with 8
threads.

## Parallelism inside a process

`generate` computes a million values with `map`. When a `map` pipeline goes
through 10,000 elements or more, the runtime splits it into chunks among the
threads, and each result goes to its position: the slice is the same with any
number of threads. On the machine where this tutorial was written, the whole
program takes about 200 ms with one thread and about 50 ms with eight.

For it to be split, the pipeline's functions must have no effects (like
`print`). If each element is expensive (it has its own loop inside: another
pipeline or a `fold`), as many elements as threads is enough: `range(48) |>
map(h => simulate(h))` splits the 48 simulations, even if each returns a slice.

The same goes for integer reductions: `sum`, `count`, `min` and `max`, and the
`fold`s that only add (or multiply, or take the minimum or maximum of) something
that doesn't depend on the accumulator, like `fold(0, (a, i) => a + cost(i))`. Each
chunk reduces its own part and at the end they are combined; with integers the
order doesn't change the result. With `float` it does (rounding depends on the
order), so those reductions always go in order: the output is the same with any
number of threads.

## Data by columns: soa

A `[]Particle` stores each whole particle, one after another. If a pipeline only
uses the position, it still has to step over the other fields. With `soa`, the
data is stored by columns, one array per field, and pipelines read only the
columns they use:

```duna
type Particle { x: float, v: float }

arena World {
    data Ps: soa []Particle = []
}

process move
    on     tick(10ms)
    update Ps
= {
    Ps = Ps |> map(p => p with { x: p.x + p.v })
    if Ps[0].x >= 3.0 {
        print(Ps |> map(p => p.x) |> sum)
        exit()
    }
}

init {
    load World
    Ps = range(100000) |> map(i => Particle(0.0, 1.0))
    start move
}
```

```output
300000.0
```

The fields of `soa` data must be numbers or `bool`. It is a performance tool: the
program is written the same way, only how the data is stored in memory changes.

## Cycles

If `a` writes what `b` reads, and `b` writes what `a` reads, there is no possible
order. The compiler rejects it and explains the cycle:

```duna-error
// expect: there is a cycle between processes
arena Ball {
    data There: int = 0
    data Back:  int = 0
}

process a
    on    changed(Back)
    read  Back
    write There
= Back + 1

process b
    on    changed(There)
    read  There
    write Back
= There + 1

init {
    load Ball
    start a
    start b
}
```

Sometimes a cycle is just what you want, as in a method that approaches a solution
step by step. That is what `unsafe process` is for (chapter 13).

## Background work

Everything above happens inside a wave, and the next wave waits for it to finish.
If a process takes long (generating a level, counting millions of things, loading
a big file), meanwhile no keys, lines or ticks are handled.

With `background` in the header, the process computes on its own thread and the
rest of the program goes on. It reads a copy of its data, taken when it was
activated, and what it computes is published later, in a wave of its own, all at
once:

```duna
// Counts the primes up to each number of the input, in the background.
fn divisible(n: int, d: int) bool = if d * d > n { false } else if n % d == 0 { true } else { divisible(n, d + 1) }
fn is_prime(n: int) bool = n > 1 and not divisible(n, 2)
fn primes_up_to(n: int) int = range(n + 1) |> filter(is_prime) |> count

arena Counts {
    data Result: string = ""
}

process count_primes
    on    each(Line)
    read  Line
    write Result
    background
= {
    let n = int(trim(Line)) else 0
    "{n}: {primes_up_to(n)} primes"
}

process show
    on   each(Result)
    read Result
= if len(Result) > 0 { print(Result) }

init {
    load Counts
    start count_primes
    start show
}
```

```input
10
1000
100000
```

```output
10: 4 primes
1000: 168 primes
100000: 9592 primes
```

With `each`, each line is a job, and those that arrive while it computes wait
their turn in the queue: the results come out in order. With `changed`, on the
other hand, the requests that arrive while it computes are merged and when it
finishes only the last one is computed, which is what you want for, say, a level
requested several times.

A background process has to be the only one writing its data, and it can't use
`start`, `stop`, `load`, `unload`, `exit`, the network or the window: that is left
to the process that reacts to its result, like `show`. `dunac plan` marks it, and
`DUNA_TRACE=1` shows when it is launched and when it publishes.

In which wave the result arrives depends on the machine. With
`DUNA_BACKGROUND=wait` (or `DUNA_THREADS=1`) each job runs when launched and is
published in the next wave: that way the program is deterministic again, which is
what you want for tests.

## Exercises

1. Add to this chapter's program a process `smallest` and another `average`. Look
   with `dunac plan` at which level they end up, and check with `DUNA_THREADS=1`
   and `DUNA_THREADS=8` that the output doesn't change.
   ([solution](solutions/09-stats.duna))
2. Make `report` write a piece of data `Summary: string` and have a sixth process
   print it. How many levels does the plan have now?
   ([solution](solutions/09-summary.duna))

Next: [Failures and supervisor](10-failures.md).
