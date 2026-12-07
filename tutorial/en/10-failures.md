# 10. Failures and supervisor

A process can fail: because of an `error(...)`, a `try` on something that failed,
or a **panic**, like an index out of range or a division by zero. In Duna, a
failure stops that process's activation, never the whole program without warning,
and `init` decides what to do next.

## A failure publishes nothing

Remember chapter 7's atomic publication: a process publishes its changes when it
finishes. If it fails before that, **it publishes nothing**: the other processes
keep seeing the data as it was. What does remain is what it already printed and
the `start` or `stop` it already did.

```duna
fn take_out(stock: int, n: int) !int =
    if n > stock { error("not enough stock for {n}") } else { stock - n }

arena Warehouse {
    data Order:   int = 0
    data Stock:   int = 10
    data Shipped: int = 0
    data Step:    int = 0
}

process receive
    on     tick(10ms)
    update Step
    write  Order
= {
    let orders = [3, 50, 4]
    Order = orders[Step]
    Step = Step + 1
    if Step == len(orders) { stop receive }
}

process ship
    on     each(Order)
    update Stock, Shipped
= if Order > 0 {
    Shipped = Shipped + 1
    Stock = try take_out(Stock, Order)
    print("shipped {Order}: {Stock} left")
}

process report
    on   changed(Step)
    read Step, Stock, Shipped
= if Step == 3 {
    print("stock {Stock}, shipped {Shipped}")
}

init {
    load Warehouse
    start receive
    start ship on error continue
    start report
}
```

```output
shipped 3: 7 left
runtime error (process 'ship'): line 2: not enough stock for 50; the process keeps running
shipped 4: 3 left
stock 3, shipped 2
```

Look at `Shipped`: the order of 50 incremented it before failing, but since the
activation failed, that change wasn't published. In the end there are 2 shipped,
the ones that really went out. There is nothing to undo by hand.

## The supervisor

`init` says what to do with each process that fails, when it starts it:

| In init | If the process fails |
|---|---|
| `start p` | it stops; the program goes on and, when it ends, exits with code 101 |
| `start p on error continue` | it stays active: its next activation runs normally |
| `start p on error exit` | the program ends |

Which one to choose?

- `stop` (the default) if a failure means a programming error: better to stop that
  process than to go on with doubtful data.
- `continue` if the process handles things that can come in wrong from outside,
  like a badly written line or a network message, and it must go on with the next
  ones.
- `exit` if the program makes no sense without that process.

It is the same idea as Erlang's supervisors. There it works because processes
don't share memory; in Duna, because a process that fails leaves nothing half
done.

## Panics

Errors nobody expects, like reading outside a slice, also make the activation
fail, with the process and the line:

```duna
arena List {
    data Position: int = 0
}

process read_next
    on     tick(10ms)
    update Position
= {
    let xs = [10, 20, 30]
    print("position {Position}: {xs[Position]}")
    Position = Position + 1
}

init {
    load List
    start read_next
}
```

```output
position 0: 10
position 1: 20
position 2: 30
runtime error (process 'read_next'): line 10: index 3 out of range (the slice has 3 elements); the process stops
```

With the default policy, `read_next` stops. Since it was the only process with a
`tick`, the program ends, with code 101 to signal that something failed.

## Careful with continue and tick

A process with `tick` and `on error continue` that always fails for the same
reason will fail on every tick, forever. And since its writes are discarded when
it fails, a counter that should cut off the retries doesn't move either. If a
failure can repeat, keep the retry state in a process that doesn't fail, or use
`stop`.

## Exercises

1. Change `start ship on error continue` to `start ship` in the warehouse example.
   Which orders are shipped now? With what code does the program end? (Look at
   `echo $?` after running it.)
   ([solution](solutions/10-stop.duna))
2. A process receives with `each` a list of texts (`"10"`, `"x"`, `"25"`...) and
   adds up those that are numbers. Make it fail with `try` on an invalid text and,
   thanks to the supervisor, have the sum skip only that one.
   ([solution](solutions/10-safe-sum.duna))

Next: [The outside world](11-outside-world.md).
