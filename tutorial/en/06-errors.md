# 6. Errors as values

Some operations can fail: turning `"abc"` into a number, taking the square root of
a negative, reading a badly written file. In Duna, a function that can fail says
so in its type, and the compiler doesn't let you forget the error case.

## !T: a value or an error

The type `!T` means "a `T`, or an error". A function that returns `!T` fails with
`error("message")`:

```duna
fn root(x: float) !float =
    if x < 0.0 { error("there is no root of {x}") } else { sqrt(x) }

init {
    print(root(9.0) else 0.0, root(-4.0) else 0.0)
}
```

```output
3.0 0.0
```

## else: a fallback value

`expression else fallback` uses the fallback if the expression fails. The
functions that read numbers from a text, `int(s)` and `float(s)`, return `!int`
and `!float`, because the text may not be a number:

```duna
init {
    print(int("42") else -1, int("forty") else -1, float("2.5") else 0.0)
}
```

```output
42 -1 2.5
```

## An error can't be ignored

A `!T` can't be used as if it were a `T`: you have to decide what to do if it
fails.

```duna-error
// expect: 'int' can return an error (!int) and it must be handled
init {
    let n = int("42")
    print(n + 1)
}
```

Nor can a `!T` be stored in a variable or in data. That way, an error can't stay
hidden in the program's state, waiting for someone to find it.

## try: passing the error up

Inside a function that returns `!T`, `try` says "if this fails, I fail too, with
the same error". It is useful to chain steps that can fail:

```duna
type Product { name: string, price: float, stock: int }

// "coffee;3.5;10" → Product. Fails if a field is missing or a number is not valid.
fn parse(line: string) !Product = {
    let fields = split(line, ";")
    if len(fields) != 3 { error("expected 3 fields in \"{line}\"") }
    Product(fields[0], try float(fields[1]), try int(fields[2]))
}

init {
    let lines = ["coffee;3.5;10", "tea;two;5", "sugar;1.25"]
    let empty = Product("?", 0.0, 0)
    print(lines |> map(l => parse(l) else empty))
}
```

```output
[Product(name: "coffee", price: 3.5, stock: 10), Product(name: "?", price: 0.0, stock: 0), Product(name: "?", price: 0.0, stock: 0)]
```

`if ... { error(...) }` without `else` ends the function with that error if the
condition holds; otherwise, it goes on with the next line.

## match: the value or the error

Sometimes a fallback value is not enough: you want to do one thing if it worked
and another if it failed, and know why it failed. `match` on a `!T` has two
cases: `ok(v)`, with the value, and `error(e)`, with the error message (a
`string`):

```duna
fn describe(text: string) string = match int(text) {
    ok(n) => "twice is {n * 2}"
    error(e) => "no good: {e}"
}

init {
    print(describe("21"))
    print(describe("twenty"))
}
```

```output
twice is 42
no good: "twenty" is not a whole number
```

Both cases are required (or `else`). With `_`, or without parentheses, the value
is ignored: `match int(s) { ok(_) => true, error => false }`.

## When nobody handles the error

If you use `try` in `init` and the operation fails, the program ends with the
error's message and exit code 101:

```duna
fn root(x: float) !float =
    if x < 0.0 { error("there is no root of {x}") } else { sqrt(x) }

init {
    print(try root(-1.0))
}
```

```output

runtime error: line 2: there is no root of -1.0
```

In a process, on the other hand, an error makes only that activation of the
process fail, and the program decides what to do: you will see it in chapter 10.

## Dictionaries: looking up something that may not be there

A **dictionary** associates keys with values, like an inventory: for each product,
its quantity. Its type is written `[string: int]` (`string` keys, `int` values),
and a dictionary is written with `key: value` pairs in brackets:

```duna
init {
    let stock = ["bread": 3, "milk": 2, "rice": 5]
    print(stock, len(stock))
    print(stock["bread"] else 0, stock["salt"] else 0)
    print(contains(stock, "milk"), contains(stock, "salt"))
}
```

```output
["bread": 3, "milk": 2, "rice": 5] 3
3 0
true false
```

Looking up a key can fail: maybe it isn't there. That is why `stock["bread"]` is
not an `int` but an `!int`, and it is handled like any error in this chapter, with
`else` or with `try`. If you only want to know whether it is there, use
`contains`.

The dictionary is always printed with its keys **in order**, not in the order you
wrote them: numbers from smallest to largest and texts in alphabetical order.
Thanks to that, a program that prints or walks through a dictionary does the same
thing every time it runs.

Like structs, a dictionary isn't modified: `with` builds a copy with some keys
changed or added, and `remove` a copy without a key. `keys` and `values` give its
keys and its values as slices. And when walking through it with a pipeline, each
element is an **entry** with two fields, `key` and `value`:

```duna
init {
    let stock = ["bread": 3, "milk": 2]
    let updated = stock with ["bread": 4, "salt": 1]
    print(updated, remove(updated, "milk"))
    print(keys(updated), values(updated) |> sum)
    print(updated |> filter(e => e.value > 1) |> map(e => "{e.key}: {e.value}"))
}
```

```output
["bread": 4, "milk": 2, "salt": 1] ["bread": 4, "salt": 1]
["bread", "milk", "salt"] 7
["bread: 4", "milk: 2"]
```

An empty dictionary is written `[:]`, and like `[]`, it takes its type from the
context (`fold([:], (m, w) => m with [w: 1])` builds a `[string: int]` if `w` is
a `string`); if nothing tells, annotate it: `let m: [string: int] = [:]`. Keys can be `int`
or `string` (or tuples of them, chapter 5); values, of any type, even structs.

## Exercises

1. Write `fn divide(a: int, b: int) !int` that fails with a clear message if `b`
   is 0. Show `divide(10, 2)` and `divide(1, 0)`, using `else` for the second one.
   ([solution](solutions/06-divide.duna))
2. Given the text `"10, 20, x, 40, , 60"`, add up the valid numbers and ignore
   those that aren't (hint: `split`, `trim` and `int(...) else 0`). Show also how
   many couldn't be read.
   ([solution](solutions/06-sum-text.duna))
3. Count how many times each word of a text appears, in a `[string: int]`, and
   show the one that repeats the most (hint: `fold` takes a dictionary as its
   initial value, and `m[w] else 0` gives 0 for a new word).
   ([solution](solutions/06-words.duna))

Next: [Arenas, data and processes](07-arenas-and-processes.md).
