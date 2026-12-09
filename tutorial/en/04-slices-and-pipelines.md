# 4. Slices and pipelines

A **slice** is a list of values of the same type: `[]int`, `[]string`,
`[]float`... **Pipelines** (`|>`) walk through them and transform them. Together
they replace the loops of other languages.

## Slices

```duna
init {
    let grades = [7, 4, 9, 10, 6]
    print(grades, len(grades), grades[0], grades[len(grades) - 1])
    print(grades[1:3], grades[3:], grades[:2])
    print(grades + [8], [1, 2] == [1, 2])
}
```

```output
[7, 4, 9, 10, 6] 5 7 6
[4, 9] [10, 6] [7, 4]
[7, 4, 9, 10, 6, 8] true
```

- `len(xs)` is the number of elements: here, 5.
- `xs[i]` takes one element; positions start at 0. With 5 elements, positions go
  from 0 to 4, so the last one is `xs[len(xs) - 1]`, that is `grades[4]`, which
  is 6.
- `xs[a:b]` is a slice of the slice, from `a` up to just before `b`. It copies
  nothing: it looks at a part of the same slice.
- `xs + ys` joins two slices into a new one.
- `xs with [i: v]` is a copy of `xs` with position `i` changed to `v`
  (`grades with [0: 10]` gives `[10, 4, 9, 10, 6]`); several can change at once:
  `xs with [0: 1, 2: 3]`. Since `xs` doesn't change, the position must exist.

Reading outside the slice doesn't corrupt memory: the program stops with a
message that says the line, the position and the size.

```duna
init {
    let grades = [7, 4, 9]
    print(grades[5])
}
```

```output

runtime error: line 3: index 5 out of range (the slice has 3 elements)
```

An empty slice has no elements to infer its type from, so it takes it from where
it is: the type the function returns, a parameter's type, the other branch of an
`if`, the other side of `==` or `+`, or what the `fold` function does with the
accumulator (`fold([], (acc, x) => acc + [x])`). If nothing tells, write it:
`let empty: []int = []`.

Slices can be nested: `[][]int` is a slice of slices, like a table whose rows have
different lengths. `chunks(xs, n)` cuts a slice into pieces of `n` (the last one
shorter) without copying anything:

```duna
init {
    let table = [[1, 2, 3], [], [4]]
    print(table[0][2], len(table), table |> map(row => sum(row)))
    print(chunks([1, 2, 3, 4, 5], 2), sort([[2], [1, 9], [1]]))
}
```

```output
3 3 [6, 0, 4]
[[1, 2], [3, 4], [5]] [[1], [1, 9], [2]]
```

## Pipelines

`x |> f(a)` is another way of writing `f(x, a)`. Read from left to right, a
pipeline describes the steps a value goes through:

```duna
init {
    let grades = [7, 4, 9, 10, 6]
    let passed = grades |> filter(n => n >= 6)
    print(passed)
    print(passed |> count, passed |> sum, grades |> max, grades |> min)
    print(grades |> map(n => n * 10))
}
```

```output
[7, 9, 10, 6]
4 32 10 4
[70, 40, 90, 100, 60]
```

| Sources | Transformations | Endings |
|---|---|---|
| a slice | `map(f)`: changes each element | `sum`, `count`, `min`, `max` |
| `range(n)`: 0, 1, ..., n-1 | `filter(f)`: keeps those that pass | `fold(initial, f)`: combines them all |
| `range(a, b)`: a, ..., b-1 | | or keep the result: it is a slice |
| `zip(xs, ys)`: pairs | | |

`range` replaces the `for` of other languages:

```duna
init {
    print(range(5), range(1, 11) |> filter(n => n % 2 == 0) |> sum)
    let squares = range(1, 6) |> map(i => i * i)
    print(squares)
}
```

```output
[0, 1, 2, 3, 4] 30
[1, 4, 9, 16, 25]
```

## fold

`fold` walks through the elements carrying a value that keeps being updated. It
takes the initial value and a function `(accumulated, element) => new accumulated`:

```duna
init {
    let xs = [3, 1, 4, 1, 5]
    print(xs |> fold(1, (acc, x) => acc * x))
    print(xs |> fold("", (text, x) => text + str(x)))
}
```

```output
60
31415
```

`str(x)` turns any value into text, with the same format as `print`.

## zip

`zip` walks two slices at once and gives pairs. The function given to `map`
receives the two values of each pair:

```duna
init {
    let prices = [2.5, 10.0, 4.0]
    let amounts = [4, 1, 3]
    let total = zip(prices, amounts) |> map((p, a) => p * float(a)) |> sum
    print(total)
}
```

```output
32.0
```

If the slices have different lengths, `zip` stops at the shorter one.

## No cost

A pipeline looks like it creates a new slice at each step, but it doesn't: the
compiler **fuses** the whole pipeline into a single pass, without intermediate
lists, and LLVM usually vectorizes it. `dunac ir --opt program.duna` shows the
code it generates, if you are curious.

## Generic functions

A function that reverses an `[]int` works just as well for a `[]string`: only the
type changes. Instead of writing it twice, you write it once with a **generic
type**, in brackets after the name:

```duna
fn backwards[T](xs: []T) []T = range(len(xs)) |> map(i => xs[len(xs) - 1 - i])
fn last[T](xs: []T) T = xs[len(xs) - 1]

init {
    print(backwards([1, 2, 3]), backwards(["a", "b"]))
    print(last([2.5, 7.0]), last(["sun", "moon"]))
}
```

```output
[3, 2, 1] ["b", "a"]
7.0 moon
```

`T` means "some type". You don't need to say which: the compiler infers it from
the arguments (with `[1, 2, 3]`, `T` is `int`) and builds a version of the
function for each type that is used. That is why it costs nothing: it is as if you
had written it for each type.

Some rules:

- Each generic type has to appear in a parameter (one that isn't a function), so
  it can be inferred. There can be several: `fn pair[A, B](a: A, b: B) ...`.
- Everything the body does with `T` has to work for the type being used. If a
  function compares with `>` and you use it with a type that can't be compared,
  the error says so, for example with a struct (chapter 5): "'largest' does not
  work with T = Point".
- A generic function can't be passed by name to `map`; use an anonymous function:
  `map(x => last(x))`.

The `lists` library (chapter 12) is made this way: `lists.reverse`, `lists.take`
or `lists.has` work for slices of any type.

## Exercises

1. Given the temperatures of a week `[18.5, 21.0, 19.5, 25.0, 23.5, 17.0, 20.0]`,
   show the highest, the lowest, the average and how many days went above 20
   degrees.
   ([solution](solutions/04-temperatures.duna))
2. Show the prime numbers below 50. Write `fn is_prime(n: int) bool` with tail
   recursion or with a pipeline (hint: `n` is prime if it is greater than 1 and no
   `d` in `range(2, n)` divides it).
   ([solution](solutions/04-primes.duna))

Next: [Structs and enums](05-structs-and-enums.md).
