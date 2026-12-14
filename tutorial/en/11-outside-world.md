# 11. The outside world

A program needs to receive things from outside: arguments, text, keys, network
messages, files. In Duna, all of that arrives as **system data**, written by the
runtime and read by processes like any other data.

| Data | Content | Typical use |
|---|---|---|
| `Args: []string` | the program's arguments | `read Args` |
| `Line: string` | each line of standard input | `on each(Line)` |
| `InputEnd: bool` | becomes `true` when the input ends | `on when(InputEnd)` |
| `Key: string` | each key, without waiting for Enter | `on each(Key)` |
| `Time: float` | seconds since the start | `read Time` |
| `Message: NetMessage` | each line received over the network | `on each(Message)` |
| `Connections: int` | connected network clients | `on changed(Connections)` |

Processes can't write them: only the runtime can.

Each time the runtime publishes one of these, a wave starts (chapter 7): each
line, each key and each message has its own, just like each tick.

There is one exception, which you will see in chapter 14: graphics data goes the
other way. `Screen` (the window's pixels), `Gpu` (what the graphics card has to
know) and `Drawing` (what it draws in each frame) are **written by the program**,
with `write`, and the runtime reads them to show them.

## Arguments

What comes after `--` in `dunac run` (or after the name of an executable made with
`dunac build`) arrives in `Args`:

```duna
// args: Ana 3
process greet
    on   tick(10ms)
    read Args
= {
    let name = if len(Args) > 0 { Args[0] } else { "world" }
    let times = if len(Args) > 1 { int(Args[1]) else 1 } else { 1 }
    print(range(times) |> map(i => "hello, {name}"))
    exit()
}

init {
    start greet
}
```

```output
["hello, Ana", "hello, Ana", "hello, Ana"]
```

This program was run with `dunac run greet.duna -- Ana 3`. It uses no arena of its
own: system data is always loaded.

## Reading standard input

`each(Line)` activates once per line, in order, and `when(InputEnd)` when there
are no more:

```duna
arena Tally {
    data Lines: int = 0
    data Words: int = 0
}

process count_words
    on     each(Line)
    read   Line
    update Lines, Words
= {
    Lines = Lines + 1
    Words = Words + (split(Line, " ") |> filter(w => len(w) > 0) |> count)
}

process total
    on   when(InputEnd)
    read InputEnd, Lines, Words
= print("{Lines} lines, {Words} words")

init {
    load Tally
    start count_words
    start total
}
```

```input
the camel crosses
the dune
  at sunset
```

```output
3 lines, 7 words
```

It is used like this: `dunac run count.duna < text.txt`, or typing lines and
ending with Ctrl-D. While there is input left to read, the program keeps running.

## Keys

`Key` gives each key as soon as it is pressed, without waiting for Enter: letters
like `"a"` or `"ñ"`, and names like `"enter"`, `"space"`, `"esc"`, `"up"`,
`"down"`, `"left"` and `"right"`. The terminal switches to a special mode while
the program runs and is restored when it ends.

```duna
arena Game {
    data X: int = 3
}

process move
    on     each(Key)
    read   Key
    update X
= {
    if Key == "q" { exit() }
    var dx = 0
    if Key == "d" or Key == "right" { dx = 1 }
    if Key == "a" or Key == "left" { dx = -1 }
    X = X + dx
    print(join(range(8) |> map(i => if i == X { "@" } else { "." }), ""))
}

init {
    load Game
    start move
}
```

```input
ddaq
```

```output
....@...
.....@..
....@...
```

A program can't read `Line` and `Key` at the same time: they are two ways of
reading the same input. For a complete game with keyboard, physics and drawing in
the terminal, look at `examples/pong.duna`. With a window (chapter 14), `Key`
brings the window's keys.

## Files

An arena can be saved to a file and loaded from one. It is the way to save a game,
a configuration or the state of a program:

```duna
type Player { name: string, points: int }

arena Match {
    data Level:   int = 1
    data Players: []Player = []
}

init {
    load Match
    Level = 3
    Players = [Player("Ana", 120), Player("Luis", 80)]
    unload Match to "match.txt"
    load Match
    print("freshly loaded:", Level, Players)
    load Match from "match.txt"
    print("from the file:", Level, Players)
    load Match from "missing.txt"
    print("no file:", Level, Players)
}
```

```output
freshly loaded: 1 []
from the file: 3 [Player(name: "Ana", points: 120), Player(name: "Luis", points: 80)]
no file: 1 []
```

- `unload Match to "match.txt"` saves the data and frees the arena.
- `load Match` loads it again, with the initial values.
- `load Match from "match.txt"` loads it and takes from the file whatever data it
  finds; the missing ones, or all of them if the file doesn't exist, take their
  initial value.

The file is text with the same syntax as Duna, so it can be read and edited by
hand:

```text
// duna: guardado 1
Level = 3
Players = [Player(name: "Ana", points: 120), Player(name: "Luis", points: 80)]
```

Two guarantees: a malformed file makes the load fail without changing anything in
the arena, and saving first writes to a temporary file and then renames it, so a
power cut halfway never leaves the file broken.

### When the program changes

A saved file has to keep working even if the program changes. That is why:

- **Data goes by name.** If you add a piece of data to the arena, when loading an
  old file it takes its initial value; if you remove one, its line is ignored.
- **So do the fields of a struct.** If `Player` gains a field `lives`, the players
  of an old file load it as zero (`0`, `""`, `false`, `[]`); if it loses one, it
  is ignored. The order of the fields doesn't matter.
- **A change of type isn't guessed.** If `points` goes from `int` to `string`, or
  you remove a variant of an enum the file uses, the load fails with the file's
  line: better a clear error than a made-up value.
- **The first line says the format version.** A program doesn't load a file of a
  newer version than it understands, and it says so. A file without that line is
  read as one of version 1.

Names are written without the module prefix: a file of an arena from `geo.duna`
has `Points = ...`, not `geo.Points = ...`, so it keeps working if you use the
module under another name.

### Your own files

Saving an arena is for the program's state. For any other file (a level made in
another program, a report, an image) there are the file functions:

```duna
init {
    make_dir("notes")
    write_file("notes/shopping.txt", "bread\n")
    append_file("notes/shopping.txt", "milk\n")
    let text = read_file("notes/shopping.txt") else ""
    print(split(trim(text), "\n"))
    print(list_dir("notes") else [], file_exists("notes/other.txt"))
    print(read_file("notes/other.txt") else "(not there)")
}
```

```output
["bread", "milk"]
["shopping.txt"] false
(not there)
```

| Function | Does |
|---|---|
| `read_file(path)` | reads the whole file as text (`!string`) |
| `read_bytes(path)` | reads it byte by byte (`![]u8`), for formats that aren't text |
| `write_file(path, text)`, `write_bytes(path, bytes)` | replaces it, never leaving it half written |
| `append_file(path, text)` | adds at the end |
| `file_exists(path)` | `true` if it exists |
| `list_dir(path)` | the names in a folder, sorted (`![]string`) |
| `make_dir(path)` | creates the folder (and the ones above that are missing) |
| `program_path(path)` | the path next to the program, instead of in the current folder: for the files that come with a program (chapter 16) |

Reading can fail like any error of chapter 6: with `else` you give a fallback
value. Writing into a folder that doesn't exist makes the process fail, which is
why the example creates it first with `make_dir`. Like `print`, these are effects:
they go in `init` or in processes, not in an `fn`.

## Why arenas

Now you can see what grouping data in arenas is for: each arena is a **lifetime**.
A game would have an `Engine` arena that lives the whole program, a `Match` that
lasts one match and a `Level` that is reloaded from its file on each level. When
an arena is unloaded all its memory is freed at once, without a garbage collector.

Values don't point between arenas: if you store in `Engine` something that came
from `Level`, it is copied. That is why any arena can be unloaded at any moment
without leaving anything broken. A process that uses an unloaded arena is paused
until it is loaded again.

## Network

`listen(port)` opens a TCP port on this machine. Each line that arrives is a
`Message` with the `client` number and the `text`; `send(client, text)` answers
one and `broadcast(text)` all of them. An echo server:

```duna
process echo
    on   each(Message)
    read Message
= {
    if Message.text == "quit" { exit() }
    send(Message.client, "echo: {Message.text}")
}

init {
    listen(9000)
    start echo
}
```

Try it with `nc 127.0.0.1 9000` from another terminal. `examples/chat.duna` is a
complete chat.

`listen` only accepts connections from this same machine. For other computers to
connect, `listen_public(port)`; you should check what arrives, because anyone on
the network can write. And to connect to another, `connect(host, port)`: it
returns the connection's number (or an error, if nobody is there), and its lines
arrive through the same `Message`. A client that asks a web server for something:

```duna
process ask
    on start
= {
    let c = connect("example.com", 80) else -1
    if c < 0 {
        print("no network")
        exit(1)
    }
    send(c, "HEAD / HTTP/1.0\nHost: example.com\n")
}

process answer
    on   each(Message)
    read Message
= print(Message.text)

process done
    on   changed(Connections)
    read Connections
= if Connections == 0 { exit() }

init {
    start ask
    start answer
    start done
}
```

`disconnect(n)` closes a connection, and `Connections` counts the open ones. There
is no `https`: that needs a C library, as in chapter 13.

## Sound

`play_sound(samples)` plays a sound: an `[]f32` of samples between -1 and 1, at
44,100 per second. A tone is a sine wave, computed with a pipeline:

```duna
const hz = 44100

// A sine wave: f turns per second, for 'seconds'.
fn tone(f: float, seconds: float) []f32 =
    range(int(seconds * float(hz))) |> map(i => f32(0.3 * sin(6.2831853 * f * float(i) / float(hz))))

process play
    on   each(Key)
    read Key
= match Key {
    "a" => play_sound(tone(440.0, 0.3)),
    "s" => play_sound(tone(494.0, 0.3)),
    "d" => play_sound(tone(523.0, 0.3)),
    "esc" => exit(),
    else => {}
}

init {
    print("play a, s or d (esc to quit)")
    start play
}
```

Up to 16 sounds can be mixed at once. `stop_sounds()` cuts them off, and
`load_sound("noise.wav")` reads a `.wav` and turns it into samples (`![]f32`),
ready for `play_sound`. Sound uses SDL3, like the window of chapter 14, but it
doesn't need a window. While something is playing, the program doesn't end.

## Exercises

1. Read numbers from the input, one per line, and at the end show how many there
   were, their sum and their average. Lines that aren't numbers are ignored.
   ([solution](solutions/11-average.duna))
2. Make a program that saves in `counter.txt` how many times it was run: when it
   starts it loads the arena from the file, adds 1 and saves it again.
   ([solution](solutions/11-runs.duna))

Next: [Modules, standard library and packages](12-modules.md).
