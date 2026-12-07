# 8. Events

A process is activated by a **trigger**. You already know `tick` and `changed`; in
this chapter you will see all of them, and the difference between reacting to a
state and reacting to each event.

| Trigger | Activates |
|---|---|
| `tick(100ms)`, `tick(1s)` | periodically |
| `changed(Data)` | when the data changes value |
| `each(Data)` | once for each published value, in order, even if it repeats |
| `when(condition)` | when the condition goes from false to true |
| `start` | once, each time the process starts |
| `next` | all the time: again as soon as its wave ends |

`changed`, `tick` and `start` can be combined, separated by commas: `on
changed(A), changed(B)` activates when either of the two changes. `each`, `when`
and `next` go alone.

## changed or each

`changed` is for **state**: it cares about the current value. If the data is
published with the same value, it doesn't activate; and if it changes several
times in the same wave (chapter 7) before the process runs, it runs once with the
last value.

`each` is for **events**: it cares about every published value, even if it
repeats. The values wait in a queue until the process handles them.

```duna
arena Till {
    data Payment: int = 0
    data Step:    int = 0
}

process charge
    on     tick(10ms)
    update Step
    write  Payment
= {
    let payments = [5, 5, 20]
    Payment = payments[Step]
    Step = Step + 1
    if Step == len(payments) { stop charge }
}

process state
    on   changed(Payment)
    read Payment
= print("changed sees", Payment)

process events
    on   each(Payment)
    read Payment
= print("    each sees", Payment)

init {
    load Till
    start charge
    start state
    start events
}
```

```output
changed sees 0
    each sees 0
changed sees 5
    each sees 5
    each sees 5
changed sees 20
    each sees 20
```

The second payment of 5 is a new payment, but the data didn't change value:
`each` sees it and `changed` doesn't. If each payment has to be added to the
till, the process that adds them has to use `each`, or it would lose payments.
When `charge` finishes its list, it stops itself with `stop charge`; with no ticks
and nothing pending, the program ends by itself.

## when

`when(condition)` activates when the condition becomes true, not while it is
true:

```duna
arena Tank {
    data Level: int = 0
}

process fill
    on     tick(10ms)
    update Level
= if Level < 6 { Level + 1 } else { Level }

process alarm
    on   when(Level >= 4)
    read Level
= print("alarm! level", Level)

process done
    on   when(Level == 6)
    read Level
= {
    print("full")
    exit()
}

init {
    load Tank
    start fill
    start alarm
    start done
}
```

```output
alarm! level 4
full
```

The level goes through 4, 5 and 6, and the condition `Level >= 4` is true in all
three, but `alarm` runs only once: when the condition went from false to true.

The condition is looked at again only when some of the data it reads changes.
That is why a condition without data, like `when(true)`, never activates the
process, and the compiler warns about it: "the when condition reads no data, so
'p' will never activate". For a process to run repeatedly, use `tick`.

## A process doesn't wake itself up

`fill` writes `Level` and `alarm`'s condition reads it, but what happens with a
process that writes the same data that activates it? In Duna, a process isn't
reactivated by its own writes: `update X` with `on changed(X)` doesn't make an
infinite loop.

## Several writers

Two processes can write the same data. They never run at the same time: within a
wave they run in a fixed order, the order of their declaration in the file, and
each one sees what the previous one wrote.

```duna
arena Account {
    data Purchase: int = 0
    data Balance:  int = 100
    data Step:     int = 0
}

process buy
    on     tick(10ms)
    update Step
    write  Purchase
= {
    let purchases = [30, 50, 40]
    Purchase = purchases[Step]
    Step = Step + 1
    if Step == len(purchases) { stop buy }
}

// First writer of Balance: subtracts each purchase.
process pay
    on     each(Purchase)
    update Balance
= Balance - Purchase

// Second writer: if the balance goes negative, it charges a fine.
process fine
    on     changed(Balance)
    update Balance
= if Balance < 0 { Balance - 5 } else { Balance }

process show
    on   changed(Step)
    read Step, Balance
= print("purchase {Step}: balance {Balance}")

init {
    load Account
    start buy
    start pay
    start fine
    start show
}
```

```output
purchase 0: balance 100
purchase 1: balance 70
purchase 2: balance 20
purchase 3: balance -25
```

The third purchase leaves the balance at -20, and `fine` subtracts 5 more. `fine`
is activated by `changed(Balance)`, the data it writes itself; since `pay` also
writes it, the compiler makes `fine` run after it, to see what it wrote.

## start and next

The last two don't wait for anything from outside. `start` runs **once each time
the process starts**, in the same wave as the `start` that started it: it is
useful to prepare the initial state. `next` runs **all the time**: as soon as its
wave ends, it is activated again in a wave of its own, without waiting for the
clock. It is for simulations that must go as fast as possible:

```duna
// A falling ball, simulated at full speed: one 10 ms physics step per
// wave, without waiting for the clock.
arena World {
    data Height: float = 0.0
    data Vel:    float = 0.0
    data Steps:  int = 0
}

process drop
    on    start
    write Height, Vel, Steps
= {
    print("dropped from 20 m")
    Height = 20.0
    Vel = 0.0
    Steps = 0
}

process fall
    on     next
    update Height, Vel, Steps
= {
    Vel = Vel - 9.8 * 0.01
    Height = Height + Vel * 0.01
    Steps = Steps + 1
    if Height <= 0.0 {
        print("hits the ground after {Steps} steps ({float(Steps) * 0.01} s simulated)")
        stop fall
    }
}

init {
    load World
    start drop
    start fall
}
```

```output
dropped from 20 m
hits the ground after 202 steps (2.02 s simulated)
```

With `tick(10ms)` the fall would take 2 real seconds; with `next`, as long as the
computer takes to do 202 steps. Between one wave and the next, the runtime handles
whatever arrived (keys, lines, network), so a simulation with `next` doesn't block
the input; it does use a whole core while it runs. It stops, like any process,
with `stop`.

If `drop` starts again (`stop drop` and then `start drop`), its `start` runs once
more and the ball goes back to 20 m: that is how a simulation is restarted without
loading the arena again.

## Exercises

1. Simulate a traffic light: a piece of data `Light` that goes through `"green"`,
   `"yellow"` and `"red"` on each tick, and a process with `when(Light == "red")`
   that counts how many times it turned red. End after 7 light changes.
   ([solution](solutions/08-traffic-light.duna))
2. In the till example, add a piece of data `Total` that adds up all the payments.
   With which trigger does the process that adds them have to be activated for the
   total to be 30? Try it with the other one too.
   ([solution](solutions/08-total.duna))

Next: [Order and parallelism](09-order-and-parallelism.md).
