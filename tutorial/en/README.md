# Duna: from zero to expert

A tour of Duna in 16 chapters, from the first `print` to a program that runs in
parallel, saves its state to files and recovers from failures, by way of a window
with 2D and 3D graphics, up to a 3D game packaged to share.

It is meant for people who know the basics of programming (variables, functions,
conditionals) in any language. You don't need to know anything about memory,
threads or compilers: the tutorial explains what Duna needs from those.

*(Este tutorial también está [en español](../README.md).)*

## How to read it

Each chapter explains one idea with short, complete programs. Copy them to a file
and run them:

```sh
dunac run program.duna
```

When a program is followed by an **output** block, that is exactly what it
prints. The blocks marked as errors show what the compiler answers to a program
with a problem: reading them is part of learning the language.

Every program in the tutorial is checked by `make test`: if the language changes
and an example stops working, the test suite fails.

Each chapter ends with exercises. Their solutions are in
[`solutions/`](solutions/), one per file (those of chapter 16, next to the game, in
[`game3d/`](game3d/)); try them before looking.

## Chapters

**Part 1: the language.** What you can do inside `init`, without processes.

1. [First steps](01-first-steps.md): installing, the first program and the tools
2. [Values and types](02-values-and-types.md): `let`, numbers, text and conversions
3. [Functions](03-functions.md): `fn`, recursion, `match` and functions as parameters
4. [Slices and pipelines](04-slices-and-pipelines.md): lists of values and `|>`
5. [Structs and enums](05-structs-and-enums.md): your own types, generics and tuples
6. [Errors as values](06-errors.md): `!T`, `try` and `else`

**Part 2: programs that react.** Data that changes and processes that respond.

7. [Arenas, data and processes](07-arenas-and-processes.md): the shape of a Duna program
8. [Events](08-events.md): `changed`, `each`, `when`, `start`, `next` and several writers
9. [Order and parallelism](09-order-and-parallelism.md): how the compiler decides what runs at the same time
10. [Failures and supervisor](10-failures.md): what happens when a process fails

**Part 3: real programs.**

11. [The outside world](11-outside-world.md): arguments, input, keys, files, network and sound
12. [Modules, standard library and packages](12-modules.md): `use`, `private` and `dunac pkg`
13. [unsafe and C](13-unsafe.md): the emergency exit
14. [Graphics](14-graphics.md): a window, keyboard and mouse, 2D and 3D, and the graphics card
15. [Final project: the game of life](15-final-project.md): everything together
16. [A 3D game: the woodcutter](16-a-3d-game.md): models, physics, animations, sound and packaging

## Reference

- [`BIBLIA.md`](../../BIBLIA.md): the complete reference of the language and of `dunac` (in Spanish).
- [`docs/diseno.md`](../../docs/diseno.md): the philosophy and the original design (in Spanish).
- [`examples/`](../../examples/): longer programs, like a terminal pong, a network chat and
  Bastión, a 3D shooter.
