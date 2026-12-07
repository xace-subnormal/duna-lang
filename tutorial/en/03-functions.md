# 3. Functions

A function (`fn`) computes a result from its parameters. In Duna, functions are
**pure**: they don't print, and they don't read or change the program's data. They
only compute. That makes them easy to test and to reuse, and it lets the compiler
run them in parallel safely.

## Declaring functions

```duna
fn double(x: int) int = x * 2
fn area(width: float, height: float) float = width * height
fn greeting(name: string) = "hello, {name}"

init {
    print(double(21), area(2.0, 3.5), greeting("Ana"))
}
```

```output
42 7.0 hello, Ana
```

After the parameters comes the type of the result and, after the `=`, the
expression that computes it. In `greeting` the result type was left out: the
compiler infers it (`string`).

If the computation needs several steps, the body is a block:

```duna
fn final_price(price: float, amount: int) float = {
    let gross = price * float(amount)
    let discount = if amount >= 10 { gross * 0.1 } else { 0.0 }
    gross - discount
}

init {
    print(final_price(2.5, 4), final_price(2.5, 10))
}
```

```output
10.0 22.5
```

## Functions are pure

An `fn` can't print, end the program or touch data. The compiler checks it:

```duna-error
// expect: fn functions are pure: they cannot use print
fn double(x: int) int = {
    print("doubling", x)
    x * 2
}

init {
    print(double(2))
}
```

If you need to show something, the function returns the value and whoever calls
it prints it. In chapter 7 you will see that what has effects lives in processes.

## Constants

A fixed value used in several places, like the size of a board or a speed, is
declared with `const`, outside functions. It is used by its name, anywhere in the
program:

```duna
const side = 8
const squares = side * side
const name = "Duna"

fn on_board(x: int, y: int) bool = x >= 0 and x < side and y >= 0 and y < side

init {
    print(name, squares, on_board(3, 9))
}
```

```output
Duna 64 false
```

As with `let`, the type is inferred, or written: `const speed: float = 80.0`. A
constant can use other constants and call functions but, just like an `fn`, it
can't read data or have effects: it is always worth the same. It can't be a list
either, because its value is computed where it is used, and building the list
every time would be expensive; that is what data is for (chapter 7).

## Repeating: recursion

Duna has no `for` and no `while`. To repeat there are two tools: **pipelines**
over lists (chapter 4), which cover almost every case, and **recursion**: a
function that calls itself.

```duna
fn factorial(n: int) int = if n <= 1 { 1 } else { n * factorial(n - 1) }

init {
    print(factorial(5), factorial(20))
}
```

```output
120 2432902008176640000
```

Each call that waits for a result takes up a little stack, so a recursion
millions of levels deep can run out of it. The solution is **tail recursion**: if
the call to itself is the last thing the function does, Duna turns it into a
jump, like a loop, and uses no stack. The trick is to carry the partial result in
a parameter (an **accumulator**):

```duna
// Adds 1 + 2 + ... + n. The call to sum is the last thing: it uses no stack.
fn sum_to(n: int, acc: int) int = if n == 0 { acc } else { sum_to(n - 1, acc + n) }

init {
    print(sum_to(100, 0), sum_to(10000000, 0))
}
```

```output
5050 50000005000000
```

If a recursive function doesn't have its result type written, the compiler can't
infer it and asks you to write it.

## match

`match` picks a value depending on the case. It works with integers, strings,
`bool` and enums (chapter 5). With numbers and strings, an `else` is needed for
everything else:

```duna
fn name(n: int) string = match n {
    0 => "zero"
    1 => "one"
    2 => "two"
    else => "many"
}

fn is_vowel(c: string) bool = match lower(c) {
    "a" => true
    "e" => true
    "i" => true
    "o" => true
    "u" => true
    else => false
}

init {
    print(name(1), name(7), is_vowel("E"), is_vowel("z"))
}
```

```output
one many true false
```

## Anonymous functions and functions as parameters

A parameter can be a function: its type is written `fn(types) result`. When
calling, you pass it the name of an `fn` or an **anonymous function**, written
`x => expression`, or `(a, b) => expression` if it has several parameters:

```duna
fn apply_twice(f: fn(int) int, x: int) int = f(f(x))
fn add1(x: int) int = x + 1

init {
    let k = 10
    print(apply_twice(add1, 5))
    print(apply_twice(x => x * k, 3))
}
```

```output
7
300
```

The anonymous function `x => x * k` uses `k`, which comes from outside: it can
read the names around it. The compiler copies these functions into each call, so
there is no extra cost.

For that same reason, an `fn` that receives functions can only call itself with
tail recursion, passing the same functions it received: that way the copy becomes
a loop. Any other call to itself would have to be copied endlessly, and the
compiler rejects it.

```duna
fn until(done: fn(int) bool, step: fn(int) int, x: int) int =
    if done(x) { x } else { until(done, step, step(x)) }

init {
    print(until(x => x > 100, x => x * 3, 1))
}
```

```output
243
```

```duna-error
// expect: can only call itself as its last step
fn tally(f: fn(int) bool, n: int) int = if n == 0 { 0 } else { (if f(n) { 1 } else { 0 }) + tally(f, n - 1) }

init {
    print(tally(x => x % 2 == 0, 10))
}
```

## Exercises

1. Write `fn gcd(a: int, b: int) int` with Euclid's algorithm: the greatest common
   divisor of `a` and `b` is `a` if `b` is 0, and otherwise that of `b` and
   `a % b`. Is it tail recursion? Try `gcd(84, 36)`.
   ([solution](solutions/03-gcd.duna))
2. Write `fn day(n: int) string` that returns the name of the day of the week
   (1 is Monday) with `match`, and `"does not exist"` for other numbers.
   ([solution](solutions/03-day.duna))

Next: [Slices and pipelines](04-slices-and-pipelines.md).
