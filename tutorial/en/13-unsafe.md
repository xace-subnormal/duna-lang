# 13. unsafe and C

Duna's rules protect you: there are no cycles between processes, indexes are
checked, there are no pointers. Sometimes you need to skip a rule, for performance
or to use a C library. That is what `unsafe` is for: an explicit permission,
written in the code and limited to a block or a process.

You don't need it for graphics: the window, the keyboard and the mouse are system
data (chapter 14).

The golden rule: **everything that isn't inside `unsafe` keeps the language's
guarantees**. If something strange happens with memory, you start by searching for
that word.

## C functions

`extern fn` declares a C function. The parameters and the result can be numbers,
`bool` or pointers. Calling it requires `unsafe`, because the compiler can't know
what it does:

```duna
extern fn exp(x: float) float
extern fn pow(base: float, exp: float) float

fn exponential(x: float) float = unsafe { exp(x) }

init {
    print(exponential(0.0), unsafe { pow(2.0, 10.0) })
}
```

```output
1.0 1024.0
```

```duna-error
// expect: 'exp' is an extern function (written in C): calling it requires unsafe
extern fn exp(x: float) float

init {
    print(exp(0.0))
}
```

The functions of libc and libm are already available. For another library, link it
with `-l`: `dunac build program.duna -lsqlite3 -o program`.

A call to C happens inside the wave of the process that makes it (chapter 7), and
the wave doesn't end until the function returns. If the function takes long,
because it waits for the network, reads a big file or sleeps with `sleep`, the
whole program waits with it: no other processes run and no ticks, keys or new lines
are handled. Lines, keys and messages that arrive in the meantime aren't lost: they
are handled afterwards, each in its own wave. Ticks, on the other hand, don't pile
up: a `tick(10ms)` stuck for 100 ms doesn't run ten times in a row when it comes
back, but only once, and it keeps its pace (the details are in "When the program
falls behind", in chapter 9). To read from outside without blocking the program
there is the system data of chapter 11.

## Without checks

Inside `unsafe { ... }` indexes and divisions by zero aren't checked. It is faster,
and it is up to you that the index is valid:

```duna
fn fast_sum(xs: []float) float =
    range(len(xs)) |> map(i => unsafe { xs[i] }) |> sum

init {
    print(fast_sum([1.5, 2.5, 3.0]))
}
```

```output
7.0
```

In practice, LLVM usually removes by itself the checks it can prove unnecessary,
as in this case. Use this only if you measured that it is needed.

## Pointers

Inside `unsafe` there are raw pointers, `*T`, as in C:

```duna
extern fn malloc(n: int) *u8
extern fn free(p: *u8)

init {
    unsafe {
        let buf: *int = malloc(4 * 8)
        buf[0] = 10
        buf[1] = 20
        buf[2] = buf[0] + buf[1]
        buf[3] = (buf + 2)[0] * 2
        print(as_slice(buf, 4))
        free(buf)
    }
}
```

```output
[10, 20, 30, 60]
```

- `malloc` returns a `*u8`, which converts to any `*T`, like `void*` in C.
- `p[i]` reads or writes; `p + n` moves forward `n` elements.
- `ptr(xs)` gives the address of a slice's first element, and `as_slice(p, n)`
  looks at `n` elements as a slice.
- `is_null(p)` says whether the pointer is null.

Pointers can be in variables and parameters, but never in data, fields or slices:
that way they don't outlive the activation of the process that created them, and
they can't be left pointing into an unloaded arena. To keep an object from a C
library (an open database, for example) there is `extern type Base`: a type that can
only be stored, compared and passed to `extern` functions. `Base()` is the null one.

## Cycles on purpose: unsafe process

In chapter 9 you saw that a cycle between processes is an error. But some
computations are precisely a cycle: improve an estimate, measure the error,
improve again. If one of the processes of the cycle is an `unsafe process`, the
cycle is cut there: that process runs first, with the previous value of what it
receives, and the runtime repeats until the data stops changing. All those rounds
happen within one wave: no outside event is handled until the cycle settles.

Newton's method for the square root of 2:

```duna
arena Computation {
    data Estimate: float = 1.0
    data Error:    float = 1.0
    data Rounds:   int = 0
}

// improve → Estimate → measure → Error → improve: a cycle on purpose.
unsafe process improve
    on     changed(Error)
    update Estimate, Rounds
= if Error > 0.000000001 {
    Estimate = (Estimate + 2.0 / Estimate) / 2.0
    Rounds = Rounds + 1
}

process measure
    on    changed(Estimate)
    write Error
= abs(Estimate * Estimate - 2.0)

process report
    on   changed(Rounds)
    read Estimate, Rounds
= print("round {Rounds}: {Estimate}")

init {
    load Computation
    start improve
    start measure
    start report
}
```

```output
round 1: 1.5
round 2: 1.4166666666666665
round 3: 1.4142156862745097
round 4: 1.4142135623746899
```

When the error drops below the threshold, `improve` stops changing the data, the
cycle settles and the program ends. If a cycle never settles, the runtime stops it
with an error instead of hanging.

A process that uses `unsafe` runs alone, never in parallel with others: since
nobody knows what memory it touches, it is the only way to keep the rest of the
program deterministic.

## Exercises

1. Declare `extern fn hypot(x: float, y: float) float` (from libm) and write a
   function that returns the distance between the points `(x1, y1)` and
   `(x2, y2)`. Try it with `(0, 0)`–`(3, 4)` and `(1, 1)`–`(4, 5)`.
   ([solution](solutions/13-distance.duna))
2. With an `unsafe process`, compute the cube root of 10 with Newton's method: the
   next estimate is `(2 * e + 10 / (e * e)) / 3`.
   ([solution](solutions/13-cube-root.duna))

Next: [Graphics](14-graphics.md).
