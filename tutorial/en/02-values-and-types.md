# 2. Values and types

Duna is statically typed: the compiler knows the type of every value before the
program runs, and it doesn't let you mix types by accident. In return, you almost
never have to write the types: the compiler infers them.

## let

`let` gives a name to a value:

```duna
init {
    let name = "Ana"
    let age = 30
    let height = 1.68
    let adult = age >= 18
    print(name, age, height, adult)
}
```

```output
Ana 30 1.68 true
```

A `let` doesn't change: once `age` is 30, it is 30 until the end of the block.

```duna-error
// expect: let variables cannot be reassigned
init {
    let age = 30
    age = 31
}
```

Later, inside processes, there will be variables that do change (`var`). Having
everything else immutable makes a program easier to follow: if you see a `let`,
you know its value is never touched.

## The basic types

| Type | Values | Example |
|---|---|---|
| `int` | 64-bit integers | `42`, `-7` |
| `float` | 64-bit reals | `3.14`, `1e-3` |
| `bool` | true or false | `true`, `false` |
| `string` | UTF-8 text | `"piñata"` |

You can write the type if you want to make it clear, or if the compiler can't
infer it:

```duna
init {
    let price: float = 10.0
    let amount: int = 3
    print(price * 2.0, amount + 1)
}
```

```output
20.0 4
```

## Operations

Numbers use `+ - * / %`; comparisons, `== != < <= > >=`; and logical values,
`and`, `or` and `not`.

```duna
init {
    print(7 / 2, 7 % 2, 7.0 / 2.0)
    print(3 > 2 and not (1 == 2), "ab" < "b")
}
```

```output
3 1 3.5
true true
```

`7 / 2` is 3: between integers, division drops the decimals.

## No mixing: explicit conversions

An `int` and a `float` don't mix in an operation. That way you never lose precision
without noticing:

```duna-error
// expect: cannot mix int and float in '+'
init {
    let age = 30
    let extra = 0.5
    print(age + extra)
}
```

To convert, use the type's name as a function: `float(age)`, `int(x)`. From real
to integer the decimals are dropped.

```duna
init {
    let age = 30
    print(float(age) + 0.5, int(9.99), int(-9.99))
}
```

```output
30.5 9 -9
```

Numbers written in the code (**literals**) adapt by themselves: in `height * 2`,
the `2` becomes a real if `height` is a real.

## Math functions

Duna comes with the most common math functions built in, with no `use`:

| Function | What it gives |
|---|---|
| `abs(x)` | the absolute value, for `int` or `float` |
| `min(a, b)`, `max(a, b)` | the smaller and the larger of two numbers of the same type |
| `sqrt(x)` | the square root |
| `floor(x)` | the nearest integer downwards, as a `float` (use `int(...)` to convert it) |
| `sin(x)`, `cos(x)`, `tan(x)` | sine, cosine and tangent, with the angle in radians |
| `atan2(y, x)` | the angle, in radians, of the point `(x, y)` |
| `ceil(x)`, `round(x)` | upwards, and to the nearest (`round(2.5)` is `3.0`, `round(-2.5)` is `-3.0`), as a `float` |
| `exp(x)`, `log(x)`, `log10(x)` | e raised to `x`, the natural logarithm and the base-10 one |
| `pow(x, y)` | `x` raised to `y`; `y` can be `int` or `float`: `pow(2.0, 0.5)` |
| `hypot(x, y)` | `sqrt(x*x + y*y)`, without overflowing |
| `PI`, `E` | the constants π and e |

```duna
init {
    print(abs(-7), abs(-2.5), min(3, 8), max(3.5, 1.0))
    print(sqrt(2.0), floor(2.7), floor(-2.7))
    print(sin(0.0), cos(0.0), atan2(1.0, 1.0) * 4.0)
    print(ceil(1.2), round(2.5), pow(2.0, 10), hypot(3.0, 4.0), log(E), PI)
}
```

```output
7 2.5 3 3.5
1.4142135623730951 2.0 -3.0
0.0 1.0 3.141592653589793
2.0 3.0 1024.0 5.0 1.0 3.141592653589793
```

Except for `abs`, `min` and `max`, which also take integers, they work with
`float`. For more, like `pi`, `pow` or `clamp`, there is the `math` library
(chapter 12).

## Small types

To save memory there are `i32` (32-bit integer), `u8` (from 0 to 255) and `f32`
(32-bit real). A `[]u8` takes one byte per element. Integers **wrap around** when
they go past their range, like an odometer:

```duna
init {
    let b: u8 = 250
    print(b + 10, u8(300), i32(2147483647) + 1)
}
```

```output
4 44 -2147483648
```

Wrapping around is well defined and costs nothing: the processor already does it.
A literal that doesn't fit in its type, on the other hand, is an error:
`let b: u8 = 300` doesn't compile.

## Text

Strings are UTF-8 text that doesn't change. **Interpolation** puts values into the
text with braces, and takes any expression:

```duna
init {
    let name = "Ana"
    let age = 30
    print("{name} is {age}; in 5 years she will be {age + 5}")
    print("braces are written like this: {{ and }}")
}
```

```output
Ana is 30; in 5 years she will be 35
braces are written like this: { and }
```

Text between backquotes, `` `...` ``, is **raw**: it is taken as is, without
interpolation or sequences like `\n`, and it can span several lines. It is useful
for long texts with braces or quotes:

```duna
init {
    let poem = `Sand and wind,
the dune {changes} its shape.`
    print(poem)
}
```

```output
Sand and wind,
the dune {changes} its shape.
```

Positions and lengths count characters, not bytes, so letters like ñ or é bring no
surprises:

```duna
init {
    let s = "piñata"
    print(len(s), s[0], s[1:3], upper(s))
    print(split("a,b,c", ","), join(["x", "y"], " + "), replace("hello", "o", "0"))
    print(trim("  hi  "), contains("piñata", "ñat"), find("piñata", "ta"))
}
```

```output
6 p iñ PIÑATA
["a", "b", "c"] x + y hell0
hi true 4
```

`s[1:3]` is a **slice** of the text: the characters from position 1 up to just
before 3. Positions start at 0. Inside a list, `print` shows strings in quotes.

## if is an expression

`if` returns a value, so it can be used wherever a value goes. A block `{ ... }`
is worth its last expression:

```duna
init {
    let age = 15
    let stage = if age < 13 { "childhood" } else if age < 18 { "adolescence" } else { "adulthood" }
    let total = {
        let base = 100
        let tax = base / 5
        base + tax
    }
    print(stage, total)
}
```

```output
adolescence 120
```

Both branches of an `if` used as a value must have the same type, and there must
be an `else`: otherwise, what would it be worth when the condition is false?

## Exercises

1. Compute the body mass index (weight divided by height squared) of someone who
   weighs 70 kg and is 1.75 m tall, and show it with a sentence that uses
   interpolation. Show also whether it is between 18.5 and 25.
   ([solution](solutions/02-bmi.duna))
2. Given a text like `"  Duna Is A Language  "`, show: the text without the
   spaces at the sides, in lowercase, how many characters it has without those
   spaces and how many words it has (hint: `split` and `len`).
   ([solution](solutions/02-text.duna))

Next: [Functions](03-functions.md).
