# 1. First steps

In this chapter you install `dunac`, run your first program and meet the tools you
will use in the rest of the tutorial.

## Installing

**The quickest way to start** is the JIT build of `dunac`. On Linux:

```sh
curl -fsSL https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.sh | sh
```

And on Windows, in PowerShell:

```powershell
irm https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.ps1 | iex
```

That lets you run programs with `dunac jit program.duna`, with nothing else to
install. You can also download it by hand from the [releases
page](https://github.com/xace-subnormal/duna-lang/releases). Duna is a **compiled** language: `dunac` turns programs
into machine code with LLVM, and normally into an executable. The JIT build does
the same in memory and runs the code right away, so it doesn't need a C compiler.

To build `dunac` from source, Duna needs LLVM 21 or 23 (with its development
files), a C++17 compiler and a C compiler. On Windows, follow [the Windows
guide](../../docs/windows.md) (in Spanish), which installs everything with MSYS2
(LLVM 23); on an Android phone, [the Termux guide](../../docs/termux.md). On Void
Linux:

```sh
sudo xbps-install llvm21 llvm21-devel clang make
```

From the project folder:

```sh
make                              # builds build/dunac and the runtime
make install PREFIX=~/.local      # installs dunac in ~/.local/bin
```

Check that `~/.local/bin` is in your `PATH` and that `dunac` answers.

## The first program

Create `hello.duna`:

```duna
init {
    print("hello, Duna")
}
```

```output
hello, Duna
```

And run it:

```sh
dunac run hello.duna
```

`dunac run` compiles the program to native code and runs it in one step. With the
JIT build, use `dunac jit hello.duna`: same result.

`init` is the block where a program starts. Duna has no `main`: later you will see
that `init` only prepares the program, and that the logic lives in
**processes**. For now, in chapters 1 to 6, we use `init` as a convenient place to
try things out.

## print

`print` shows its arguments separated by a space and ends with a newline. It takes
any value: numbers, text, lists...

```duna
init {
    print("two plus two is", 2 + 2)
    print(10, 2.5, true, [1, 2, 3])
}
```

```output
two plus two is 4
10 2.5 true [1, 2, 3]
```

## Comments and statements

Comments start with `//` and run to the end of the line. Each statement goes on
its own line; to put two on one line, separate them with `;`.

```duna
// This is a comment.
init {
    print("one"); print("two")    // two statements on one line
}
```

```output
one
two
```

## When something is wrong

The compiler checks the program before running it. If you misspell a name, it
tells you, with the line and a suggestion:

```duna-error
// expect: did you mean 'print'?
init {
    prnt("hello")
}
```

If `hello.duna` has that error on line 2, the full answer looks like this:

```text
error: there is no function 'prnt'
 --> hello.duna:2:5
  |
2 |     prnt("hello")
  |     ^
  = help: did you mean 'print'?

1 error
```

Get used to reading the whole message: it almost always says what to do.

Messages come out in Spanish if your system is in Spanish, and otherwise in
English, the language of the language: Duna's words (`print`, `init`, `let`...)
and those of its library are in English. To choose by hand, use `--lang=en` or
`--lang=es`, or the `DUNA_LANG` variable:

```sh
dunac check --lang=es hello.duna     # error: no existe la función 'prnt'
```

## The tools

| Command | What it does |
|---|---|
| `dunac run prog.duna` | compiles and runs |
| `dunac jit prog.duna` | the same, compiling in memory, without linking an executable |
| `dunac run --live prog.duna` | the same, and when you save a change it continues with the new code without losing the state (experimental, chapter 14) |
| `dunac build prog.duna -o prog` | builds an executable you can copy and run without `dunac` |
| `dunac check prog.duna` | only checks for errors and warnings, without compiling (the fastest) |
| `dunac fmt -w prog.duna` | fixes the file's indentation (4 spaces per level) |
| `dunac plan prog.duna` | shows the order in which processes run (chapter 9) |
| `dunac ir prog.duna` | shows the LLVM intermediate code the compiler generates; with `--opt`, already optimized (for the curious) |
| `--lang=en` or `--lang=es` | the language of the messages (by default, your system's) |

For your editor there is syntax highlighting in `editores/` (Vim and VS Code) and a
language server, `dunac lsp`, that shows errors while you type.

## Exercises

1. Write a program that prints your name on one line and, on the next, the
   result of `365 * 24` preceded by the text `hours in a year:`.
   ([solution](solutions/01-introduction.duna))
2. Write `Print` (with a capital letter) on purpose instead of `print` and read
   what the compiler answers. What does it suggest?

Next: [Values and types](02-values-and-types.md).
