# 5. Structs and enums

With `type` you define your own types. There are two kinds: **structs** group
several named values, and **enums** say that a value is one of several possible
shapes.

## Structs

```duna
type Point { x: float, y: float }

type Person {
    name: string
    age:  int
}

init {
    let a = Point(1.0, 2.0)          // by position
    let b = Point(y: 5.0)            // by name; what is missing is zero
    let ana = Person("Ana", 30)
    print(a, b, a.x + b.y)
    print(ana.name, ana)
}
```

```output
Point(x: 1.0, y: 2.0) Point(x: 0.0, y: 5.0) 6.0
Ana Person(name: "Ana", age: 30)
```

Fields are separated by a comma or a newline.

## Structs aren't modified: they are copied with changes

Like every value in Duna, a struct doesn't change. To get a similar one with some
field different, use `with`:

```duna
type Person { name: string, age: int }

init {
    let ana = Person("Ana", 30)
    let older = ana with { age: ana.age + 1 }
    print(ana, older)
}
```

```output
Person(name: "Ana", age: 30) Person(name: "Ana", age: 31)
```

## Arithmetic with structs

If all the fields are numbers of the same type, the struct can be added,
subtracted, compared and multiplied by a number, field by field. It is very handy
for vectors:

```duna
type Vec2 { x: float, y: float }

fn length(v: Vec2) float = sqrt(v.x * v.x + v.y * v.y)

init {
    let pos = Vec2(1.0, 1.0)
    let vel = Vec2(3.0, 4.0)
    print(pos + vel * 2.0, -vel, length(vel), pos == Vec2(1.0, 1.0))
}
```

```output
Vec2(x: 7.0, y: 9.0) Vec2(x: -3.0, y: -4.0) 5.0 true
```

## Slices of structs

Structs can go in slices, and pipelines work with them like with any value:

```duna
type Product { name: string, price: float, stock: int }

init {
    let shop = [
        Product("coffee", 3.5, 10),
        Product("tea", 2.0, 0),
        Product("sugar", 1.25, 4),
    ]
    let available = shop |> filter(p => p.stock > 0) |> map(p => p.name)
    let value = shop |> map(p => p.price * float(p.stock)) |> sum
    print(available, value)
}
```

```output
["coffee", "sugar"] 40.0
```

A struct can also have fields that are other structs or slices:
`type Team { name: string, players: []Person }`.

## Enums

If the braces of a `type` don't start with `field:`, it is an enum: a list of
**variants**, each with its own data or none.

```duna
type Shape {
    Circle(r: float)
    Rect(width: float, height: float)
    Dot
}

fn area(s: Shape) float = match s {
    Circle(r) => 3.14159 * r * r
    Rect(w, h) => w * h
    Dot => 0.0
}

init {
    let shapes = [Circle(1.0), Rect(2.0, 3.0), Dot]
    print(shapes)
    print(shapes |> map(area))
}
```

```output
[Circle(r: 1.0), Rect(width: 2.0, height: 3.0), Dot]
[3.14159, 6.0, 0.0]
```

In each case of the `match`, the names in parentheses take the variant's fields:
in `Rect(w, h)`, `w` is the width and `h` the height. A `_` ignores a field.

The compiler checks that the `match` covers every variant. If you add a new shape
and forget a `match`, it tells you:

```duna-error
// expect: the match is missing cases of Shape: Dot
type Shape {
    Circle(r: float)
    Rect(width: float, height: float)
    Dot
}

fn area(s: Shape) float = match s {
    Circle(r) => 3.14159 * r * r
    Rect(w, h) => w * h
}

init {
    print(area(Dot))
}
```

That check is the reason to prefer an enum over, say, a string with the name of
the shape: the compiler finds the forgotten cases for you.

## Generic types

Like the functions of chapter 4, a struct or an enum can have **generic types** in
brackets. `Pair[A, B]` is a pair of two things of any type, and `Maybe[T]` is "a
value of type `T`, or nothing":

```duna
type Pair[A, B] { first: A, second: B }
type Maybe[T] { Some(value: T), Nothing }

fn occurrences(names: []string, n: string) Maybe[int] = {
    let i = range(len(names)) |> filter(k => names[k] == n) |> count
    if i > 0 { Some(i) } else { Nothing }
}

fn or_else[T](m: Maybe[T], other: T) T = match m {
    Some(v) => v,
    Nothing => other
}

init {
    let p = Pair("Ana", 30)
    let q: Pair[float, bool] = Pair(1.5, true)
    print(p, p.second + 1, q.first)
    let names = ["Ana", "Luis", "Ana"]
    print(occurrences(names, "Ana"), occurrences(names, "Eva"))
    print(or_else(occurrences(names, "Eva"), 0), or_else(Some("yes"), "no"))
}
```

```output
Pair(first: "Ana", second: 30) 31 1.5
Some(value: 2) Nothing
0 yes
```

- When creating a value, the types are inferred from the arguments:
  `Pair("Ana", 30)` is a `Pair[string, int]`. If the arguments aren't enough, they
  come from the expected type: in `let q: Pair[float, bool] = Pair(1.5, true)`, or
  from the result of `occurrences`, which says that `Nothing` is a `Maybe[int]`.
- When naming the type, you write its types: `Maybe[int]`, `[]Pair[string, int]`.
  A plain `Pair` is not a complete type.
- A generic function can receive them, like `or_else`, and it infers `T` from the
  argument: with a `Maybe[string]`, `T` is `string`.
- As with functions, each combination of types is a separate version, at no extra
  cost. A `Pair[string, int]` and a `Pair[int, string]` are different types.

## Tuples

Sometimes a struct is too much: a function wants to return two numbers and
nothing else. That is what **tuples** are for: several values together, in
parentheses, without declaring a type. Their type is written the same way,
`(int, int)`, and their elements are read by position, from 0:

```duna
fn divmod(a: int, b: int) (int, int) = (a / b, a % b)

fn extremes(xs: []int) (int, int) = fold(xs, (xs[0], xs[0]), (acc, x) => (min(acc.0, x), max(acc.1, x)))

init {
    let t = divmod(17, 5)
    print(t, t.0, t.1)
    let (quotient, remainder) = divmod(20, 6)
    print("20 = 6 * {quotient} + {remainder}")
    let (lowest, _) = extremes([4, 9, 1, 7])
    print(lowest, extremes([4, 9, 1, 7]))
    let grades: [](string, int) = [("Ana", 8), ("Luis", 6)]
    print(grades |> map(g => g.0) |> join(", "), (1, "a") == (1, "a"))
}
```

```output
(3, 2) 3 2
20 = 6 * 3 + 2
1 (1, 9)
Ana, Luis true
```

- `let (a, b) = t` takes all the elements at once; `_` ignores one.
- They have from 2 to 8 elements, of any type. `(1,)` is not a tuple.
- They are values like structs: they are compared with `==`, they go in slices and
  data, and they can be dictionary keys if their elements are `int` or `string`
  (`[(int, int): string]`, a grid by coordinates).
- When to use each: if the values have names that matter (`name`, `grade`), a
  struct reads better. A tuple is for passing things around: the result of a
  function, the accumulator of a `fold`.

## Exercises

1. Define `type Student { name: string, grade: int }` and a slice with five
   students. Show the names of those who passed (grade 6 or more), the average of
   the grades and the student with the best grade (hint: `fold`).
   ([solution](solutions/05-students.duna))
2. Define an enum `Currency` with the variants `Peso`, `Dollar` and `Euro`, and a
   function that converts an amount in that currency to pesos (make up the
   rates). Add up a slice of amounts in different currencies.
   ([solution](solutions/05-currencies.duna))

Next: [Errors as values](06-errors.md).
