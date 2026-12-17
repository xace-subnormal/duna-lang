# 12. Modules, standard library and packages

When a program grows, it is worth splitting it into files. Each file is a
**module**, and with `use` a file can use what another declares, always with the
module's name in front: `math.gcd(84, 36)`, `geometry.Point(1.0, 2.0)`. That way
you always see where each thing comes from, and two modules can have a function
with the same name without clashing.

## The standard library

`use name` loads a module of the standard library, which is then used with that
name:

| Module | Contents |
|---|---|
| `math` | `pi`, `tau`, `clamp`, `clamp_int`, `lerp`, `sign`, `radians`, `degrees`, `pow`, `pow_int`, `gcd`, `lcm`, `factorial`, `is_prime`, `mean` |
| `lists` | for slices of any type (generic): `all`, `any`, `count_if`, `position`, `index_of`, `has`, `reverse`, `take`, `skip`, `step_range` |
| `text` | `repeat`, `pad_left`, `pad_right`, `capitalize`, `count_of`, `reverse_text`, `words` |
| `graphics` | colors (`rgb`, `mix_color`...), images and text for drawing (chapter 14) |
| `three` | software 3D: vectors, camera, boxes and `draw3d` (chapter 14) |
| `sandstorm` | 3D on the graphics card: meshes, textures, shaders and matrices (chapter 14) |
| `regex` | regular expressions: `compile`, `matches`, `find`, `find_all`, `replace`, `split` |
| `redis`, `resp` | Redis client (replies arrive as events) and its protocol, RESP |
| `websocket` | WebSocket, client and server (messages arrive as events) |

```duna
use math
use lists
use text

init {
    print(math.gcd(84, 36), math.is_prime(97), math.pow_int(2, 10), math.clamp(7.5, 0.0, 5.0))
    let xs = [3, 8, 1, 9, 4]
    print(lists.any(xs, x => x > 8), lists.reverse(xs), lists.take(xs, 2))
    print(text.repeat("ab", 3), text.pad_left("7", 3, "0"), text.capitalize("élan"))
}
```

```output
12 true 1024 5.0
true [4, 9, 1, 8, 3] [3, 8]
ababab 007 Élan
```

The library is written in Duna, in the project's `lib/` folder (or wherever the
`DUNA_LIB` variable says). Reading it is a good way to see idiomatic code: almost
everything is tail recursion and pipelines.

### Regular expressions: regex

`use regex` finds and changes pieces of text with patterns. You compile the pattern
once and use it many times; it is best written as a raw text, between `` ` ``,
because in a normal text the braces of `\d{4}` would be interpolated:

```duna
use regex

init {
    let date = try regex.compile(`(\d{4})-(\d\d)-(\d\d)`)
    print(regex.matches(date, "2026-12-12"), regex.matches(date, "yesterday"))
    let text = "from 2026-12-12 to 2027-01-05"
    print(regex.find_all(date, text) |> map(m => m.groups[0]))
    print(regex.replace(date, text, `$3/$2/$1`))
}
```

```output
true false
["2026", "2027"]
from 12/12/2026 to 05/01/2027
```

`matches` asks for the whole text to match; `find` gives the first match
(`!regex.Match`, with its position and groups) and `find_all`, all of them. It never
backtracks: the time grows in line with the length of the text, whatever the
pattern. To ignore case, start the pattern with `(?i)`: `(?i)hello` finds `Hello`
and `HELLO`.

### Redis: replies as events

Redis and WebSocket are not in the library: they are packages in the Duna repository,
under `packages/`. How to add them to a project is further down, in
[Packages](#packages-other-peoples-modules).

The package `duna-redis` talks to a Redis server. Commands are sent with `send_bytes` over a
stream connection (`connect_stream`, which lets bytes through untouched) and each
reply arrives as an event in the data `redis.Reply`, one per wave, so you read them
with `on each`:

```
use "github.com/xace-subnormal/duna-redis"

process connect_to_redis
    on    start
    write redis.Conn
= {
    let c = try connect_stream("127.0.0.1", 6379)
    send_bytes(c, redis.command(["INCR", "visits"]))
    c
}

process reply
    on   each(redis.Reply)
    read redis.Reply
= if redis.Reply.n > 0 { print("visit number", redis.as_int(redis.Reply.value) else 0) }

init {
    load redis.Client
    start redis.receive
    start connect_to_redis
    start reply
}
```

(Reply `n = 0` is the initial value, which `each` sees when the arena loads.) The
module brings its own arena (`redis.Client`) and process (`redis.receive`,
which joins the pieces arriving from the network); the program loads and starts
them like its own. A Redis error stops nothing: it arrives as the value
`resp.Err(...)` of that reply. What doesn't use the network (building commands,
reading replies from some bytes) lives in `use "github.com/xace-subnormal/duna-redis/resp"`. More in the BIBLIA, under
"redis y resp".

### WebSocket: a chat

The package `duna-websocket` speaks WebSocket, the protocol browsers use to keep a connection
open with a server. Like `redis`, it brings an arena and processes: messages arrive
as events in `websocket.Incoming` and are sent by writing a slice to
`websocket.Send`, so forwarding a message to everyone is a `map`:

```
use "github.com/xace-subnormal/duna-websocket"

arena Room {
    data People: []int = []
}

process chat
    on     each(websocket.Incoming)
    read   websocket.Incoming
    update People
    write  websocket.Send
= match websocket.Incoming {
    Open(c, _) => {
        People = People + [c]
    }
    Text(c, s) => {
        websocket.Send = People |> map(p => websocket.text(p, "{c}: {s}"))
    }
    else => {}
}

process open_port
    on    start
    write websocket.Serve
= {
    listen_stream(8001)
    true
}

init {
    load websocket.Sockets
    load Room
    start websocket.receive
    start websocket.dial
    start websocket.transmit
    start chat
    start open_port
}
```

`examples/websocket/chat.duna` is this chat in full, with the page for the
browser. A client connects with `connect_stream` and writes `websocket.Connect`.
More in the BIBLIA, under "websocket".

## Your own modules

`use "file.duna"` loads a file of yours; the path is relative to the file that
uses it, and the module is named like the file, without folder or `.duna`. A
module can declare types, functions, constants, arenas and processes, but not
`init`: `init` belongs to the main program.

This is [`examples/geometry.duna`](examples/geometry.duna):

```duna-fragment
type Point { x: float, y: float }

fn distance(a: Point, b: Point) float = {
    let dx = b.x - a.x
    let dy = b.y - a.y
    sqrt(dx * dx + dy * dy)
}

fn perimeter(points: []Point) float =
    range(len(points)) |> map(i => distance(points[i], points[(i + 1) % len(points)])) |> sum
```

And [`examples/shapes.duna`](examples/shapes.duna) uses it:

```duna-fragment
use "geometry.duna"
use math

init {
    let triangle = [geometry.Point(0.0, 0.0), geometry.Point(3.0, 0.0), geometry.Point(3.0, 4.0)]
    print("perimeter:", geometry.perimeter(triangle))
    print("circumference of radius 1:", 2.0 * math.pi)
}
```

```text
$ dunac run shapes.duna
perimeter: 12.0
circumference of radius 1: 6.283185307179586
```

Inside `geometry.duna`, `perimeter` calls `distance` without a prefix: a module
uses its own names as they are. The prefix is for what comes from another file. If
you forget it, the compiler suggests it:

```duna-error
// expect: did you mean 'math.gcd'?
use math

init {
    print(gcd(84, 36))
}
```

With `as` you give a module another name, shorter or so it doesn't clash with one
of yours:

```duna
use math as m

init {
    print(m.pi > 3.0, m.clamp_int(15, 0, 10))
}
```

```output
true 10
```

Some rules:

- Each file uses only the modules it names in its own `use`. If `shapes.duna` uses
  `geometry.duna`, and `geometry.duna` uses `math`, `shapes.duna` needs its own
  `use math` to write `math.pi`.
- Everything a module declares can be used from outside, except what is marked
  `private` (we'll see it right away): types (`geometry.Point`), functions,
  constants, enum variants, and also its data, arenas and processes
  (`read clock.Laps`, `load clock.Clock`, `start clock.spin`).
- In a `match`, variants can be written without the prefix: the type of the value
  already says which module they come from.
- Built-in functions (`print`, `len`, `sqrt`...) and system data (`Key`,
  `Screen`...) take no prefix, in any file.
- Each file is loaded only once, even if several use it.
- Errors point to the file where they happen, not the one that did the `use`.

## What is private: private

A module usually has internal pieces: helper functions, constants, data used only
by its own processes. With `private` in front, a declaration can only be used
inside its file:

```duna-fragment
private const LIMIT = 10
private fn double(x: int) int = x * 2

fn public_fn(x: int) int = double(x) + LIMIT

arena State {
    data Visible: int = 0
    private data Hidden: int = 1
}
```

`private` goes before `type`, `arena`, `fn`, `const`, `extern` and `process`, and
inside an arena, before a `data`. A private arena has all its data private, and a
private enum, all its variants. From another file, using `box.double` is an error:

```text
error: 'box.double' is private to its module
  = help: what is declared private can only be used inside its file
```

That way you can change the private parts of a module without breaking the
programs that use it: they only depend on the public parts. A value of a private
type can leave the module (if a public function returns it), but from outside its
type can't be named and one can't be created. And since modules have no `init`, a
private process has to be started with `start` by another process of its own
module.

## Packages: other people's modules

A module that someone else wrote, published in a git repository, is a
**package**. It is named by the repository's address, without `https://`, and is
used just like a module, with its name in front:

```text
use "github.com/ana/json"

init {
    print(json.parse("[1, 2]"))
}
```

A package's versions are its repository's tags: `v1.0.0`, `v1.2.3`... What a
project uses is written down in a **`duna.toml`** file, in the project's folder,
and `dunac pkg` manages it:

```sh
dunac pkg init                        # creates duna.toml
dunac pkg add github.com/ana/json     # adds the latest version
dunac run program.duna
```

```text
[package]
name = "my_game"
version = "v0.1.0"

[deps]
"github.com/ana/json" = "v1.2.0"
```

`dunac pkg add` downloads the package only once, to a folder shared by all your
projects, and writes down in **`duna.lock`** the exact version and a fingerprint
of its files. If somebody changed that version later (by moving the tag, for
example), the fingerprint would no longer match and `dunac pkg` wouldn't use it.
Compiling neither downloads anything nor checks the fingerprints: if another
computer is missing a package, `dunac pkg sync` downloads it, and
`dunac pkg verify` checks that nobody touched the files in the shared folder.

| Command | Does |
|---|---|
| `dunac pkg add path@v1.2.3` | adds a given version |
| `dunac pkg update` | moves packages to their latest version, without jumping from `v1` to `v2` |
| `dunac pkg remove path` | removes it |
| `dunac pkg list` | shows the packages, also those your packages ask for and the `[replace]` ones |
| `dunac pkg vendor` | copies the packages into `vendor/`, inside the project |

A package can also use other packages. If two ask for different versions of the
same one, the higher one is used: a new version of the same series (`v1.x`) has to
keep working for whoever asked for an older one. If they ask for different series
(`v1` and `v2`), they are not mixed without a warning: it is an error until you
choose one with `dunac pkg add path@v2.0.0`, and then `dunac pkg` warns you which
package asked for the other one.

To publish your own package: a repository with a `duna.toml` whose `name` says the
name of the module, a file `<name>.duna` with what is used, and a tag `v1.0.0`. In
the Android IDE, packages are added from the project's ⋯ menu, in **Packages…**.

### Packages that use C: sqlite

A package can call a C library (chapter 13) and declare it in its `duna.toml`,
with `libs = "sqlite3"`: whoever uses it has nothing else to do. One like
that is `duna-sqlite`, to keep data in an SQLite database (the library has to be
installed, with its development files):

```text
dunac pkg add github.com/xace-subnormal/duna-sqlite
```

The examples in the Duna repository use the copy in `packages/`, with `[replace]`,
which points to a folder instead of downloading. It is also handy to try a change to a
package before publishing it:

```text
[replace]
"github.com/xace-subnormal/duna-sqlite" = "../duna/packages/sqlite"
```

The important thing with a database is **never building the SQL out of the
data**: if a name comes from the user and is pasted into the text, a name like
`x'); drop table people; --` changes what the statement does. That is why
statements carry `?` and the values go separately, in a list:

```text
use "github.com/xace-subnormal/duna-sqlite"

init {
    let db = sqlite.open(":memory:") else sqlite.Db(path: "")
    let _ = sqlite.script(db, "create table people(name text, grade real)") else 0
    let _ = sqlite.exec(db, "insert into people values (?, ?)", [sqlite.Text("Ana"), sqlite.Real(7.5)]) else 0
    let rs = sqlite.query(db, "select name from people where grade > ?", [sqlite.Real(5.0)]) else sqlite.Rows([], [])
    print(rs.rows |> map(r => sqlite.as_text(r[0]) else ""))     // ["Ana"]
    let closed = sqlite.close(db)
}
```

Each value is an `sqlite.Value` (`Null`, `Int`, `Real`, `Text` or `Blob`), and
`sqlite.as_text`, `as_int`... read it, with an error if it is of another kind. The
open database is just another value (`sqlite.Db`), so it can live in an arena's
data and be used from several processes; since they call C, those processes run
alone. `examples/agenda/` is a complete address book in about 60 lines.

Another example in the repository, `packages/png_c`, reads PNG images (with zlib,
another C library) into a `graphics.Image`, the same one `graphics`, `three` and
`sandstorm` use (chapter 14):

```text
use "github.com/xace-subnormal/duna-png-c"

let img = try png_c.decode(try read_bytes("grass.png"))
```

`examples/png_cube/` puts an image on the faces of a spinning cube. It is there to show
how to wrap a C library: in a program of yours, `use png`, from the standard library,
does the same without C or packages.

## Tests: dunac test

A `test "name" { ... }` block checks that your code does what it should. Inside, you
write as in `init` (you can use `let`, call your `fn` and print), plus
`assert(condition)` or `assert(condition, "message")`. A test does not load arenas or
start processes: it tests the `fn` and the values.

```duna
fn average(xs: []float) float = sum(xs) / float(len(xs))

test "average of three" {
    assert(average([1.0, 2.0, 6.0]) == 3.0)
}

test "average of one" {
    assert(average([5.0]) == 4.0, "a single number")
}
```

`dunac test file.duna` runs them, each in its own process and several at a time, and
shows a report. When an `assert` on a comparison fails, it shows both values:

```output
ok    average of three (0 ms)
FAIL  average of one (0 ms)
      assert failed: line 8: assert(average([5.0]) == 4.0): expected 4.0, got 5.0 (a single number)
1 passed, 1 failed
```

`dunac run` and `dunac build` do not compile the tests, so they can live next to the
code, also inside a module (`dunac test mymodule.duna`). If you prefer to keep them
apart, put them in a file ending in `_test.duna`, which uses the module and does not
need `init`. `dunac test folder` looks in the folder (and its subfolders) for every
file with tests. With `--filter text` it runs only the tests whose name contains it,
and `-j 2` limits how many run at a time.

## Exercises

1. Write a module `temperatures.duna` with functions to convert between Celsius and
   Fahrenheit, and a program that uses it to show a table from 0 to 100 degrees
   Celsius in steps of 20.
   ([solution](solutions/12-temperatures.duna) and its
   [module](solutions/modules/temperatures.duna))
2. Read `lib/text.duna` and explain how `reverse_text` works. Then write
   `is_palindrome(s: string) bool` using it (ignoring case).
   ([solution](solutions/12-palindrome.duna))

Next: [unsafe and C](13-unsafe.md).
