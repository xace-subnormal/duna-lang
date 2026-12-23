# 16. A 3D game: the woodcutter

In this chapter we build, step by step, a small 3D game: a woodcutter walks on an
island and chops pines down, with sound and music. At the end we package it so that
someone else can play it without installing Duna.

The models and the sounds are not made with code: they are by other people, as in
almost every game. They are by [Kenney](https://kenney.nl) and by nene (OpenGameArt),
under the **CC0** license: they can be used, changed and published without asking.
The credits are in [`game3d/assets/CREDITS.txt`](game3d/assets/CREDITS.txt).

Each step is a complete program in [`game3d/`](game3d/) that you can run and see:

| Step | Program | What it adds |
|---|---|---|
| 1 | [`1-ground.duna`](game3d/1-ground.duna) | loading models and drawing them: the island, the rocks and the pines |
| 2 | [`2-character.duna`](game3d/2-character.duna) | a woodcutter that walks with WASD, with physics and animations |
| 3 | [`3-trees.duna`](game3d/3-trees.duna) | solid trees and rocks, and an axe in the hand |
| 4 | [`4-chop.duna`](game3d/4-chop.duna) | chopping, falling trees and a scoreboard |
| 5 | [`5-sound.duna`](game3d/5-sound.duna) | sounds and music |
| 6 | [`duna.toml`](game3d/duna.toml) | packaging the game |

```sh
cd tutorial/en/game3d
dunac run 1-ground.duna
```

It uses chapter 14 (the window, `Keys`, `Screen`, `Gpu` and `Drawing`) and introduces
the modules that a game like this needs: `gltf` (3D models), `physics` and
`collide` (collisions), `geom` (positions and turns), and `audio`, `wav` and `qoa`
(sound). The chapter shows every part that changes in each step.

Those modules are not in the standard library: they are a **package** (chapter 12),
the engine `duna-engine`. The `duna.toml` in this folder already asks for it, and with
`[replace]` it uses the copy that comes in the repository:

```text
[deps]
"github.com/xace-subnormal/duna-engine" = "v0.1.0"

[replace]
"github.com/xace-subnormal/duna-engine" = "../../../packages/engine"
```

In a game of your own, in another folder, you do not need `[replace]`:
`dunac pkg add github.com/xace-subnormal/duna-engine` downloads it.

## Testing without playing

Each step runs with `dunac run` and is played with the keyboard. To check a change
quickly, without playing by hand, there are three environment variables:

- `DUNA_FRAMES=N` ends the program after frame `N` (there are about 60 frames per
  second).
- `DUNA_KEYS` presses made-up keys: `from-to:key`, both frames included, separated
  by `;`, and several keys at once with `+`. The names are those of `Keys` (chapter
  14): `"w"`, `"e"`, `"space"`, `"esc"`.
- `DUNA_CAPTURE=file.ppm` saves the last frame as an image, at the real size of the
  window (which may be bigger than `width × height`). PPM is a simple format that GIMP
  and most image viewers open.

```sh
DUNA_FRAMES=300 DUNA_KEYS="20-140:w;150-152:e;190-192:e;230-232:e" DUNA_CAPTURE=final.ppm dunac run 5-sound.duna
```

walks forward from frame 20 to 140, chops three times and saves frame 300 in
`final.ppm`: with the finished game, the scoreboard says `FELLED: 1 OF 8`. It works
from step 1 on (`DUNA_FRAMES=60 DUNA_CAPTURE=island.ppm dunac run 1-ground.duna`).

## The assets

```text
game3d/
  1-ground.duna ... 5-sound.duna
  duna.toml
  assets/
    forest/       tree.glb, tree-tall.glb, tree-trunk.glb, tree-log.glb, rock-a.glb,
                  tool-axe.glb, patch-grass-large.glb and Textures/colormap.png
    character/    character-male-a.glb and Textures/colormap.png
    sounds/       chop.wav, creak.wav, step.wav
    music.qoa
```

The models are in **glTF** (`.glb`), the format that Blender and almost every 3D
program export. A `.glb` can carry the image of its texture inside or, like these,
use a separate one: that is why each folder has its `Textures/`, which must be copied
together with the models. (The two `colormap.png` are different: each Kenney pack
goes in its own folder.)

Before using a model it is worth looking at it with `dunac gltf`, which tells its
size in meters, whether it stands on the ground, which bones it has and which
animations:

```text
$ dunac gltf assets/forest/tree.glb assets/character/character-male-a.glb
assets/forest/tree.glb: 0.55 × 1.41 × 0.53 m (x × y × z), it stands on y = 0
  1 parts, 1 materials, textures: Textures/colormap.png
  no skeleton
  no animations
assets/character/character-male-a.glb: 0.77 × 0.67 × 0.34 m (x × y × z), it stands on y = 0
  2 parts, 1 materials, textures: Textures/colormap.png
  a skeleton of 7 joints: root, leg-left, leg-right, torso, arm-left, arm-right, head
  32 animations: static (0.10 s), idle (1.33 s), walk (0.67 s), sprint (0.50 s), ...
```

The character is 0.67 m tall and the pine 1.41 m: they are toys. In the game we make
them 2.7 times bigger, so that the woodcutter is 1.8 m tall. We will use three of its
animations: `idle` (standing still), `walk` and `attack-melee-right` (a hit with the
right hand). If a model has a problem (its texture is missing, the texture is JPEG
instead of PNG), `dunac gltf` says so and explains what to do. To make your own
models in Blender, [`docs/blender.en.md`](../../docs/blender.en.md) tells how to
export them.

The sounds are WAV, which Duna reads with `wav`. The music is **QOA**, a compressed
format: in WAV it would be five times bigger. Turning a WAV into QOA needs no code:

```text
$ dunac qoa music.wav
music.qoa: 70.0 s, mono, 22050 Hz, 610 KB (the WAV had 3015 KB)
```

With `--mono` it mixes the two channels of a stereo WAV into one (half the size), and
with `-o` it chooses the name of the file. A sound in OGG or MP3 is turned into WAV
first, for example with Audacity or `ffmpeg -i sound.ogg sound.wav`.

## Step 1: the island

[`1-ground.duna`](game3d/1-ground.duna) loads the models and draws the island with
its rocks and its pines, seen from a camera that does not move. Here it is whole, in
parts and in order (in Duna the order of the declarations does not matter, but this
reads better). It starts with the libraries and the size of the window:

```duna-fragment
use "github.com/xace-subnormal/duna-engine/gltf"
use three
use graphics
use sandstorm

const width: int = 480
const height: int = 270
```

### Finding the files

`read_bytes("assets/forest/tree.glb")` looks for the path from the **current
folder**, the one your terminal was in when you ran the program: from another folder
the game would find nothing. `program_path(path)` gives the path **next to the
program**: with `dunac run`, in the folder of the `.duna`; with an executable, in the
folder of the executable. So the game finds its files wherever you run it from, and
also when we package it in step 6.

### Loading

The models go in a list, and a constant says the position of each one:

```duna-fragment
const grass: int = 0
const rock: int = 1
const tree: int = 2
const stump: int = 3
const person: int = 4
const axe: int = 5
const files: []string = [
    "assets/forest/patch-grass-large.glb",
    "assets/forest/rock-a.glb",
    "assets/forest/tree.glb",
    "assets/forest/tree-trunk.glb",
    "assets/character/character-male-a.glb",
    "assets/forest/tool-axe.glb",
]
```

Step 1 draws only the first three, but it loads them all: that way the list does not
change from one step to the next. As `dunac gltf` showed, they are small:

```duna-fragment
// Kenney's models are small (the character is 0.67 m tall): they are made 2.7 times bigger.
const size: float = 2.7
const island_size: float = 25.0
```

Reading files is an effect, so a process does it at the start:

```duna-fragment
process setup
    on    start
    write R, Gpu
= {
    let models = files |> map(n => {
        let src = try read_bytes(program_path(n))
        try gltf.open(n, src, gltf.needs(n, src) |> map(f => (f, try read_bytes(program_path(f)))))
    })
    let r = try gltf.resources(models)
    R = r
    Gpu = r.gpu
}
```

For each file:

- `gltf.needs(n, src)` tells which other files the model asks for (here, its texture,
  `assets/forest/Textures/colormap.png`), with the path next to the model. The
  process reads them too, as pairs `(name, bytes)`.
- `gltf.open(n, src, others)` builds the model (a `gltf.Model`) with those files and
  checks its textures.

Then `gltf.resources(models)` puts all the meshes and textures together in a single
`GpuResources`, `r.gpu`, which goes to `Gpu` as in chapter 14. It also keeps the
models and where each one ended up in `Gpu`; that goes to the arena, for drawing:

```duna-fragment
arena Assets {
    data R: gltf.Resources = gltf.no_resources
}
```

`gltf.no_resources` is what there is before loading: no models.

If something fails, `try` stops the process (chapter 10) with a message that says
which file and what happened. For example, if a pine is missing:

```text
runtime error (process 'setup'): line 50: could not read '.../game3d/assets/forest/tree.glb': No such file or directory; the process stops
```

### Drawing

```duna-fragment
process draw
    on    changed(R)
    read  R
    write Drawing
= {
    let cam = gltf.camera(view, float(width) / float(height))
    let island = gltf.draw_model(R, grass, gltf.place(three.V3(0.0, 0.0, 0.0), 0.0, island_size), cam)
    let stones = fold(rocks, [], (ds, p) => ds + gltf.draw_model(R, rock, gltf.place(p, 0.0, size), cam))
    let forest = fold(trees, [], (ds, p) => ds + gltf.draw_model(R, tree, gltf.place(p, 0.0, size), cam))
    Drawing = Canvas(graphics.rgb(150, 200, 240), island + stones + forest)
}
```

- `gltf.camera(camera, width / height)` turns a `three.Camera` (chapter 14) into the
  matrix that `gltf` uses, like `sandstorm.camera_matrix`.
- `gltf.place(position, turn, size)` says where a model goes: at which place, how much
  turned around the vertical (in radians; with 0 it looks towards +z) and how many
  times bigger.
- `gltf.draw_model(R, k, place, camera)` gives the draws (`[]Draw`) of model `k`.
  Draws are lists, so they are joined with `+`, and `fold` joins those of all the
  rocks and all the pines.

The island is a patch of grass made 25 times bigger. The positions of the pines and
the rocks, and the camera, are constants:

```duna-fragment
const trees: []three.V3 = [
    three.V3(4.0, 0.0, 6.0), three.V3(-5.0, 0.0, 4.0), three.V3(7.0, 0.0, -3.0), three.V3(-3.0, 0.0, -6.0),
    three.V3(0.0, 0.0, 10.0), three.V3(-9.0, 0.0, -1.0), three.V3(9.0, 0.0, 5.0), three.V3(3.0, 0.0, -9.0),
]
const rocks: []three.V3 = [three.V3(-12.0, 0.0, 0.0), three.V3(8.0, 0.0, -9.0), three.V3(2.0, 0.0, 12.0)]
```

```duna-fragment
// The camera: at (0, 12, -22), looking towards +z and a bit down.
const view: three.Camera = three.Camera(three.V3(0.0, 12.0, -22.0), 0.0, -0.45, 1.2)
```

`draw` runs on `changed(R)`: when the models finish loading. `Drawing` stays on the
screen until someone writes it again. What is left is quitting with Esc, as in
chapter 14, and the `init`:

```duna-fragment
process quit
    on   each(Key)
    read Key
= {
    if Key == "esc" { exit() }
}
```

```duna-fragment
init {
    window("The woodcutter", width, height)
    load Assets
    start setup
    start quit
    start draw
}
```

Run it: you see the island, with eight pines and three rocks. Try changing `size` or
the turn of the pines.

## Step 2: the woodcutter walks

In [`2-character.duna`](game3d/2-character.duna) the woodcutter walks on the island
with WASD, moves its legs and the camera follows it.

### The state

At the top, the `use` of `geom` and `physics` are added, also from `duna-engine`, and
some constants:

```duna-fragment
const start_pos: three.V3 = three.V3(0.0, 1.0, 0.0)
const radius: float = 0.3      // the woodcutter is a capsule with a radius of 0.3 m
const body_height: float = 1.8 // and 1.8 m tall
const speed: float = 4.0       // meters per second
```

```duna-fragment
type Woodcutter {
    c: physics.Character
    facing: float // where it looks: 0 is +z
    t: float      // seconds since the start: the clock of the animations
}
```

```duna-fragment
arena Game {
    data PhysWorld: physics.World = physics.world(three.V3(0.0, -9.8, 0.0))
    data W: Woodcutter = Woodcutter(physics.character(start_pos), 0.0, 0.0)
}
```

`physics.World` is the physical world: the **gravity** (9.8 m/s² downwards), the
**level** (the triangles of the ground, which do not move) and the **bodies** (in
step 3). A `physics.Character` is a character: its position `pos` (the center), its
velocity `vel` and whether it stands on the ground, `on_ground`.
`physics.character(start_pos)` puts it still at `start_pos`, one meter above the
center of the island.

### The ground

For the woodcutter to stand on the island, its triangles are the level. `setup` adds
them, and now it also updates `PhysWorld`:

```duna-fragment
process setup
    on     start
    update PhysWorld
    write  R, Gpu
= {
    let models = files |> map(n => {
        let src = try read_bytes(program_path(n))
        try gltf.open(n, src, gltf.needs(n, src) |> map(f => (f, try read_bytes(program_path(f)))))
    })
    let r = try gltf.resources(models)
    R = r
    Gpu = r.gpu
    PhysWorld = physics.with_level(PhysWorld, gltf.collision_mesh(models[grass], gltf.place(three.V3(0.0, 0.0, 0.0), 0.0, island_size)))
}
```

`gltf.collision_mesh(model, place)` gives the triangles of the model put at that
place, the same one that `draw` uses for the island.

### Walking

The keys are read as in `catch.duna` (chapter 14):

```duna-fragment
fn pressed(keys: []string, k: string) bool = len(keys |> filter(x => x == k)) > 0

fn axis(keys: []string, plus: string, minus: string) float =
    (if pressed(keys, plus) { 1.0 } else { 0.0 }) - (if pressed(keys, minus) { 1.0 } else { 0.0 })

// Where it wants to go with WASD: w is +z, into the screen.
fn direction(keys: []string) three.V3 = geom.normalize_or_zero(three.V3(axis(keys, "d", "a"), 0.0, axis(keys, "w", "s")))
```

`geom.normalize_or_zero` leaves the direction with length 1 (diagonally, without it,
it would go faster), or at zero if no key is pressed. Walking is a pure function:

```duna-fragment
fn walk(w: Woodcutter, mundo: physics.World, keys: []string, dt: float) Woodcutter = {
    let wants = direction(keys)
    let v = wants * speed
    let c = physics.move_character(mundo, w.c with { vel: three.V3(v.x, w.c.vel.y, v.z) }, radius, body_height, dt, 0.8)
    let facing = if three.length(wants) > 0.0 { atan2(wants.x, wants.z) } else { w.facing }
    // if it falls off the island, back to the center
    Woodcutter(if c.pos.y < -10.0 { physics.character(start_pos) } else { c }, facing, w.t + dt)
}
```

- `wants * speed` multiplies a struct by a number, field by field (chapter 5).
- The horizontal velocity comes from the keys; the vertical one, `w.c.vel.y`, is
  kept: it is the one of the gravity.
- `physics.move_character(world, character, radius, height, dt, slope)` moves the
  character, which is a capsule of that radius and that height, for `dt` seconds: it
  adds the gravity, stops it on the ground, slides it along walls and lets it climb
  ramps of up to `0.8` radians (about 45°).
- `atan2(x, z)` is the angle of the direction it walks in: it looks there. Standing
  still, it keeps looking where it was looking.

The process that uses it is short:

```duna-fragment
process play
    on     changed(Frame)
    read   Frame, Keys, PhysWorld
    update W
= {
    W = walk(W, PhysWorld, Keys, min(Frame.dt, 0.05))
}
```

`min(Frame.dt, 0.05)`: if a frame takes long (while loading, for example), the
woodcutter does not make a jump so big that it goes through the ground.

### The camera and the animations

```duna-fragment
fn camera_of(w: Woodcutter) three.Camera = three.Camera(w.c.pos + three.V3(0.0, 5.0, -8.0), 0.0, -0.45, 1.2)
```

The camera goes 5 m higher and 8 m behind the woodcutter, looking towards +z and a
bit down.

```duna-fragment
fn pose(m: gltf.Model, w: Woodcutter) []geom.Transform =
    if three.length(three.V3(w.c.vel.x, 0.0, w.c.vel.z)) > 0.5 { gltf.animate(m, "walk", w.t) }
    else { gltf.animate(m, "idle", w.t) }
```

An animated model has a skeleton: the **bones** that move the mesh.
`gltf.animate(m, name, t)` gives the **pose** (where each bone is, a
`[]geom.Transform`) at second `t` of an animation, which repeats: with the clock
`w.t` the legs never stop. If it moves, it walks; if not, the animation of standing
still.

```duna-fragment
fn draw_woodcutter(r: gltf.Resources, w: Woodcutter, cam: geom.Mat4) []Draw = {
    let m = gltf.model_of(r, person)
    let p = pose(m, w)
    let place = gltf.place(w.c.pos - three.V3(0.0, body_height / 2.0, 0.0), w.facing, size)
    gltf.draw_model_posed(r, person, p, place, cam)
}
```

- `gltf.model_of(r, k)` is model `k` (an empty one if it is not loaded yet).
- The position of the character is the center of the capsule, but the model has its
  origin at the feet: that is why half the height is subtracted.
- `geom.Mat4` is the type of what `gltf.place` and `gltf.camera` give: a matrix. As
  in chapter 14, you do not need to understand it to use it.
- `gltf.draw_model_posed` is like `draw_model`, with a pose.

`draw` now runs on `changed(W)`, every frame, looks with the woodcutter's camera and
adds its draws:

```duna-fragment
process draw
    on    changed(W)
    read  W, R
    write Drawing
= {
    let cam = gltf.camera(camera_of(W), float(width) / float(height))
    let island = gltf.draw_model(R, grass, gltf.place(three.V3(0.0, 0.0, 0.0), 0.0, island_size), cam)
    let stones = fold(rocks, [], (ds, p) => ds + gltf.draw_model(R, rock, gltf.place(p, 0.0, size), cam))
    let forest = fold(trees, [], (ds, p) => ds + gltf.draw_model(R, tree, gltf.place(p, 0.0, size), cam))
    Drawing = Canvas(graphics.rgb(150, 200, 240), island + stones + forest + draw_woodcutter(R, W, cam))
}
```

The constant `view` is no longer needed. `init` loads the new arena and starts
`play`:

```duna-fragment
init {
    window("The woodcutter", width, height)
    load Assets
    load Game
    start setup
    start play
    start quit
    start draw
}
```

Run it and walk: the woodcutter stands on the island and, if it walks off, it falls
and comes back to the center. But it walks through the pines.

## Step 3: solid trees and an axe

In [`3-trees.duna`](game3d/3-trees.duna) the pines and the rocks are **bodies** of
the physical world, and `move_character` does not let the woodcutter walk through
them. At the top, the `use` of `collide` is added, and:

```duna-fragment
// An obstacle that does not move: a capsule standing at p.
fn obstacle(p: three.V3, r: float, h: float) physics.Body = physics.static_body(collide.capsule(r, h, p + three.V3(0.0, h / 2.0, 0.0)))
```

`collide.capsule(r, h, center)` is a capsule (a cylinder with round ends) of radius
`r` and height `h`; the center is `h / 2` above `p`, so that it stands on the ground.
`physics.static_body` makes it a body that does not move. `setup` adds one per pine
and one per rock: these three lines replace the last one of `setup` (the one with
`physics.with_level`):

```duna-fragment
    let ground = physics.with_level(PhysWorld, gltf.collision_mesh(models[grass], gltf.place(three.V3(0.0, 0.0, 0.0), 0.0, island_size)))
    let with_trees = fold(trees, ground, (m, p) => physics.add_body(m, obstacle(p, 0.4, 4.0)))
    PhysWorld = fold(rocks, with_trees, (m, p) => physics.add_body(m, obstacle(p, 0.7, 1.0)))
```

A simple shape is enough for colliding: the trunk is a capsule with a radius of
0.4 m, even if the branches look wider.

The axe goes in the hand. `dunac gltf` showed the bones of the character, and
`arm-right` is the right arm, which moves with the animations:

```duna-fragment
fn draw_woodcutter(r: gltf.Resources, w: Woodcutter, cam: geom.Mat4) []Draw = {
    let m = gltf.model_of(r, person)
    let p = pose(m, w)
    let place = gltf.place(w.c.pos - three.V3(0.0, body_height / 2.0, 0.0), w.facing, size)
    // the axe goes in the right hand: the node arm-right, moved to the hand and turned
    let hand = gltf.on_node(m, p, place, "arm-right", gltf.lean(three.V3(0.25, 0.0, -0.06), 0.0, PI / 2.0, 1.5))
    gltf.draw_model_posed(r, person, p, place, cam) + gltf.draw_model(r, axe, hand, cam)
}
```

- `gltf.on_node(model, pose, place, bone, offset)` gives where that bone is, with the
  model in that pose and at that place, and then moved by `offset`.
- `gltf.lean(position, turn, tilt, size)` is like `place`, but it also tilts
  forward. Here it moves the axe 0.25 along the arm, to the hand; it tilts it 90°
  (`PI / 2`), so that the handle points forward; and it makes it 1.5 times bigger.

The offset is measured **along the axes of the bone** and in the measures of the
model, before making it 2.7 times bigger. In this character, the x of `arm-right`
goes along the arm, from the shoulder to the hand (the hand is about 0.25 away), y
goes up and z forward: -0.06 moves it a bit backwards. With another model the axes
may be others, and those numbers are found by trying. `dunac run --live` (chapter 14)
helps: you change a number, save, and see it.

## Step 4: chopping

[`4-chop.duna`](game3d/4-chop.duna) adds the swings of the axe. The woodcutter has
one more field, and each pine has its state:

```duna-fragment
type Woodcutter {
    c: physics.Character
    facing: float // where it looks: 0 is +z
    t: float      // seconds since the start: the clock of the animations
    swing: float  // seconds since a swing started (-1: not swinging)
}

type Tree {
    base: three.V3
    hits: int
    falling: float // seconds since it started to fall (-1: standing)
    toward: float  // where it falls
}
```

In the arena `Game`, `W` starts without a swing and each pine standing and without
hits:

```duna-fragment
    data W: Woodcutter = Woodcutter(physics.character(start_pos), 0.0, 0.0, -1.0)
    data Trees: []Tree = trees |> map(p => Tree(p, 0, -1.0, 0.0))
```

And one more constant, next to `speed`:

```duna-fragment
const hits_to_fell: int = 3
```

### The swing

The E key arrives through `Key`, once per press (chapter 14):

```duna-fragment
process controls
    on     each(Key)
    read   Key
    update W, Trees
= {
    if Key == "esc" { exit() }
    if Key == "e" and W.swing < 0.0 {
        W = W with { swing: 0.0 }
        let i = in_reach(Trees, W)
        if i >= 0 { Trees = Trees with [i: strike(Trees[i], W)] }
    }
}
```

`controls` replaces `quit` (delete it): it also ends with Esc. If the woodcutter is
not already swinging, it starts a swing, and if there is a pine in reach, it hits
it. `Trees with [i: ...]` is the list with pine `i` changed (chapter 4). Which pine
is in reach is decided by pure functions:

```duna-fragment
fn ahead(w: Woodcutter) three.V3 = three.V3(sin(w.facing), 0.0, cos(w.facing))

// Whether the axe reaches p: closer than 2 m, and in front of the woodcutter.
fn reaches(w: Woodcutter, p: three.V3) bool = {
    let d = three.V3(p.x - w.c.pos.x, 0.0, p.z - w.c.pos.z)
    three.length(d) < 2.0 and three.dot(geom.normalize_or_zero(d), ahead(w)) > 0.5
}

// The standing tree that the axe reaches (-1 if there is none).
fn in_reach(trees: []Tree, w: Woodcutter) int =
    fold(range(len(trees)), -1, (chosen, i) => if trees[i].falling < 0.0 and reaches(w, trees[i].base) { i } else { chosen })
```

The `three.dot` of two directions of length 1 is 1 if they point the same way, 0 if
they are at a right angle and -1 if they are opposite: above 0.5, the pine is in
front (less than 60° from where the woodcutter looks).

```duna-fragment
// One more hit. With the last one, the tree starts to fall away from the woodcutter.
fn strike(a: Tree, w: Woodcutter) Tree = {
    let hits = a.hits + 1
    let d = a.base - w.c.pos
    if hits < hits_to_fell { a with { hits: hits } } else { Tree(a.base, hits, 0.0, atan2(d.x, d.z)) }
}
```

While swinging, the woodcutter does not walk, and the swing ends after 0.6 s:

```duna-fragment
fn walk(w: Woodcutter, mundo: physics.World, keys: []string, dt: float) Woodcutter = {
    let swinging = w.swing >= 0.0
    let wants = if swinging { three.V3(0.0, 0.0, 0.0) } else { direction(keys) }
    let v = wants * speed
    let c = physics.move_character(mundo, w.c with { vel: three.V3(v.x, w.c.vel.y, v.z) }, radius, body_height, dt, 0.8)
    let facing = if three.length(wants) > 0.0 { atan2(wants.x, wants.z) } else { w.facing }
    let swing = if swinging and w.swing + dt < 0.6 { w.swing + dt } else { -1.0 }
    // if it falls off the island, back to the center
    Woodcutter(if c.pos.y < -10.0 { physics.character(start_pos) } else { c }, facing, w.t + dt, swing)
}
```

And the animation of the hit plays only once, with `gltf.animate_once` (when it ends
it stays in its last pose, instead of repeating):

```duna-fragment
fn pose(m: gltf.Model, w: Woodcutter) []geom.Transform =
    if w.swing >= 0.0 { gltf.animate_once(m, "attack-melee-right", w.swing) }
    else if three.length(three.V3(w.c.vel.x, 0.0, w.c.vel.z)) > 0.5 { gltf.animate(m, "walk", w.t) }
    else { gltf.animate(m, "idle", w.t) }
```

### The pine falls

`play` moves forward the clock of the pines that are falling:

```duna-fragment
process play
    on     changed(Frame)
    read   Frame, Keys, PhysWorld
    update W, Trees
= {
    let dt = min(Frame.dt, 0.05)
    W = walk(W, PhysWorld, Keys, dt)
    Trees = Trees |> map(a => if a.falling >= 0.0 { a with { falling: a.falling + dt } } else { a })
}
```

And the fall is drawn with `gltf.lean`: the pine turns on its base, tilted towards
`toward`, and a stump stays where it was:

```duna-fragment
fn draw_tree(r: gltf.Resources, a: Tree, cam: geom.Mat4) []Draw =
    if a.falling < 0.0 {
        gltf.draw_model(r, tree, gltf.place(a.base, 0.0, size), cam)
    } else {
        // it falls faster and faster, until it lies down (PI / 2) in one second
        let k = min(a.falling, 1.0)
        gltf.draw_model(r, tree, gltf.lean(a.base, a.toward, k * k * PI / 2.0, size), cam)
            + gltf.draw_model(r, stump, gltf.place(a.base, 0.0, size), cam)
    }
```

The fallen pine does not collide with anything: the capsule of step 3 stays in its
place, and now it is the stump's. `draw` draws the pines of `Trees` with that
function:

```duna-fragment
process draw
    on    changed(W)
    read  W, Trees, R
    write Drawing
= {
    let cam = gltf.camera(camera_of(W), float(width) / float(height))
    let island = gltf.draw_model(R, grass, gltf.place(three.V3(0.0, 0.0, 0.0), 0.0, island_size), cam)
    let stones = fold(rocks, [], (ds, p) => ds + gltf.draw_model(R, rock, gltf.place(p, 0.0, size), cam))
    let forest = fold(Trees, [], (ds, a) => ds + draw_tree(R, a, cam))
    Drawing = Canvas(graphics.rgb(150, 200, 240), island + stones + forest + draw_woodcutter(R, W, cam))
}
```

### The scoreboard

As in chapter 14, the text goes in `Screen`, with a transparent background, on top of
the 3D:

```duna-fragment
process scoreboard
    on    start, changed(Trees)
    read  Trees
    write Screen
= {
    let felled = len(Trees |> filter(a => a.falling >= 0.0))
    let t = graphics.text("FELLED: {felled} OF {len(Trees)}    WASD: WALK    E: CHOP", 6, 6, 1, graphics.white)
    Screen = range(width * height) |> map(i => graphics.over_text(t, i % width, i / width, sandstorm.transparent))
}
```

In `init`, `start controls` instead of `start quit`, and `start scoreboard`:

```duna-fragment
init {
    window("The woodcutter", width, height)
    load Assets
    load Game
    start setup
    start play
    start controls
    start draw
    start scoreboard
}
```

Run it, walk up to a pine and press E three times.

## Step 5: sound and music

`play_sound` (chapter 11) is fine for a beep, but a game needs several sounds at
once, long music and knowing when each one ends. That is what the **mixer** is for,
and it is handled with data, like the graphics card:

| Data | What it is | Like |
|---|---|---|
| `Sounds` | the loaded sounds (`[]AudioClip`) | `Gpu` |
| `Mixer` | what plays now: the voices and the music | `Drawing` |
| `Playing` | how each voice goes; the runtime writes it | `Frame` |

`Sounds`, `Mixer` and `Playing` are system data, like `Gpu`: they are not declared.

[`5-sound.duna`](game3d/5-sound.duna) adds the `use` of `audio`, `wav` and `qoa`, and
two data to the arena `Game`: the effects that are playing and the music.

```duna-fragment
    data Effects: audio.Effects = audio.effects()
    data Music: qoa.Music = qoa.no_music
```

`qoa.no_music` is music that does not play: the one there is before loading the real
one. Then it loads the sounds and the music in `setup`, which now also writes
`Sounds` and `Music`:

```duna-fragment
process setup
    on     start
    update PhysWorld
    write  R, Gpu, Sounds, Music
```

and, at the end of its body:

```duna-fragment
    Sounds = ["chop", "creak"] |> map(n => try wav.decode(try read_bytes(program_path("assets/sounds/{n}.wav"))))
    let m = try qoa.music(1, try read_bytes(program_path("assets/music.qoa")))
    Music = qoa.music_volume(m with { looping: true, ahead: 1.0 }, 0.4, 0.0)
```

`wav.decode` turns the bytes of a WAV into an `AudioClip`: `Sounds[0]` is the chop and
`Sounds[1]` the creak, and two constants save remembering the numbers:

```duna-fragment
// The sounds, by their position in Sounds
const chop: int = 0
const creak: int = 1
```

The music is not decoded whole: `qoa.music(1, bytes)` prepares it to be decoded bit by
bit while it plays, with the number 1 to recognize it in `Playing`. It repeats
(`looping`), keeps one second ready in advance (`ahead`) and plays at 40 %
(`music_volume(m, volume, pan)`).

An **effect** is a sound that plays once: a chop, a creak. `audio.play(effects,
sound, volume)` adds one, and `audio.tidy(effects, Playing)` removes those that
ended (it needs `Playing` to know which ones did). `controls` adds them when the axe
hits a pine: the chop, and the creak if the pine starts to fall.

```duna-fragment
process controls
    on     each(Key)
    read   Key, Playing
    update W, Trees, Effects
= {
    if Key == "esc" { exit() }
    if Key == "e" and W.swing < 0.0 {
        W = W with { swing: 0.0 }
        let i = in_reach(Trees, W)
        if i >= 0 {
            let a = strike(Trees[i], W)
            Trees = Trees with [i: a]
            let fx = audio.play(audio.tidy(Effects, Playing), chop, 1.0)
            Effects = if a.falling >= 0.0 { audio.play(fx, creak, 0.8) } else { fx }
        }
    }
}
```

And a new process, which `init` starts with `start sound`, writes `Mixer` every
frame:

```duna-fragment
process sound
    on     changed(Frame)
    read   Playing, Effects
    update Music
    write  Mixer
= {
    Music = qoa.feed(Music, Playing)
    Mixer = Mix(Effects.voices, [Music.stream])
}
```

`Mix(voices, streams)` is what plays. The **voices** are sounds from `Sounds`:
`Effects.voices` is the list of the voices of the effects. A **stream** is audio that
arrives in pieces: `Music.stream` is the one of the music. `qoa.feed` looks in
`Playing` at how much the stream has left and, if it is little, gives it the next
piece.

If the computer has no sound, the game warns once and goes on, silently.

## Step 6: packaging

Someone else does not need to install Duna to play: `dunac dist` builds a folder with
everything. The files that the game reads are declared in
[`duna.toml`](game3d/duna.toml), next to the program:

```toml
[package]
name = "woodcutter"

[dist]
# The files that the game reads with program_path: they go next to the executable.
files = "assets"
```

`files` is a list separated by spaces (`"assets music.qoa"`); a folder goes whole.
To leave something out there is `exclude = ".gitkeep *.blend"`.

```text
$ dunac dist 5-sound.duna
woodcutter-linux: ready to distribute (copy the whole folder)
```

```text
woodcutter-linux/
  woodcutter       the game
  libSDL3.so.0     the library of the window and the sound
  assets/          the models, the sounds, the music and CREDITS.txt
  LICENSES/        the licenses of Duna and of SDL3
```

Compress the folder and share it; whoever receives it runs `woodcutter` (on Windows,
`woodcutter.exe`). Since the game looks for its files with `program_path`, it works
from any folder.

- On Windows, `dunac dist` builds `woodcutter-windows`, with `SDL3.dll`.
- `libSDL3.so.0` (or `SDL3.dll`) is a copy of the SDL3 your system has; the game looks
  for it in its own folder first, so whoever plays does not need it installed.
- On Linux, the executable uses the C library of the system where it was built: one
  built on a distribution with musl (Alpine, Void musl) only works on others with
  musl. For it to work on most, build it with `dunac dist --glibc`, prepared once
  with `make glibc`. The details are in the [bible](../../BIBLIA.md#distribuir-un-programa) (in Spanish).
- The assets are CC0, so they can be shared. With assets under another license, check
  what it asks for (for example, giving credit).

## Exercises

Start from step 5 in each one.

1. Make the footsteps heard: every 0.35 s while it walks on the ground, play
   `assets/sounds/step.wav`, softer than the chop. Hint: compare `floor(t / 0.35)`
   before and after `walk`; another process, besides `controls`, can update `Effects`
   (chapter 8: several writers). ([solution](game3d/exercise-steps.duna))
2. Add tall pines (`assets/forest/tree-tall.glb`): make the pines at odd positions in
   `trees` tall, and make them take five hits instead of three.
   ([solution](game3d/exercise-pines.duna))
3. Make the woodcutter jump with the space bar (`"space"` in `Keys`), only when it
   stands on the ground, with the animation `jump` while it is in the air. Hint: a
   vertical velocity of 5 m/s. ([solution](game3d/exercise-jump.duna))
4. Make each fallen pine leave a log (`assets/forest/tree-log.glb`) that the
   woodcutter picks up with the R key, adding wood to the scoreboard. (No solution.)

Back to the [index](README.md).
