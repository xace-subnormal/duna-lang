# 14. Graphics

A game needs a window, the keyboard, the mouse and a way to draw 60 times per
second. In Duna all of that is **system data**, like `Key` and `Line` (chapter
11): the program doesn't call any C library or use `unsafe`.

At the end of the chapter you will see how to use the graphics card with
`sandstorm`.

To open a window you need **SDL3** installed: the runtime loads it only when it
opens the window, so compiling doesn't need it and neither do programs without a
window. On Void: `xbps-install SDL3`; on Debian and Ubuntu: `libsdl3-0`; on
MSYS2: `mingw-w64-ucrt-x86_64-sdl3`.

## A window

`window(title, width, height)` opens a window of that size in pixels. The runtime
enlarges it to the largest whole multiple that fits on the monitor, so a 160 × 100
game looks sharp, with big pixels. From then on there are new pieces of data:

| Data | Content |
|---|---|
| `Frame: FrameInfo` | published once per monitor frame: `{ number: int, dt: float }`; `dt` is the seconds since the previous one |
| `Screen: []i32` | **written by the program**: width × height colors, row by row |
| `Keys: []string` | the keys held down right now |
| `KeyNames: [string: string]` | what each key is called on the player's keyboard (`";"` is `"ñ"` on a Spanish one) |
| `Window: WindowState` | the state of the window: its real size, `fullscreen`, `focused` and the monitor (see BIBLIA.md) |
| `Mouse: MouseState` | `{ x, y, dx, dy: float, left, right, middle: bool, wheel: int }` |
| `Touches: []Touch` | the fingers on a touch screen, each `{ id: int, x, y: float }` |
| `Pads: []Pad` | the connected gamepads: sticks, triggers and the buttons held down (see BIBLIA.md) |

This program paints a gradient that moves over time and gets lighter near the
mouse:

```duna
use graphics

const width = 160
const height = 100

arena Scene {
    data T: float = 0.0
}

process advance
    on     changed(Frame)
    read   Frame
    update T
= {
    T = T + Frame.dt
}

process draw
    on    changed(T)
    read  T, Mouse
    write Screen
= {
    Screen = range(width * height) |> map(i => pixel(i % width, i / width, T, Mouse))
}

fn pixel(x: int, y: int, t: float, m: MouseState) i32 = {
    let wave = 0.5 + 0.5 * sin(float(x) / 20.0 + t * 2.0)
    let dx = float(x) - m.x
    let dy = float(y) - m.y
    let light = max(1.0 - sqrt(dx * dx + dy * dy) / 40.0, 0.0)
    graphics.rgbf(0.2 + 0.6 * light, 0.1 + 0.3 * wave + 0.5 * light, 0.4 + 0.4 * wave)
}

process quit
    on   each(Key)
    read Key
= {
    if Key == "esc" { exit() }
}

init {
    window("My first window", width, height)
    load Scene
    start advance
    start draw
    start quit
}
```

Look at the game loop: there isn't one. `Frame` changes once per monitor frame;
that wakes `advance`, which changes `T`; that wakes `draw`, which writes
`Screen`; and the runtime shows `Screen` when it changes. It is the same model of
data and processes as in chapters 7 and 8, with another source of events. Closing
the window ends the program.

If `Screen` doesn't have exactly width × height elements, the program fails with a
message saying how many it has and how many it should have.

## Drawing is computing

Each pixel is a pure function of its position and of the data: `pixel(x, y, t,
m)`. That is why `Screen` is computed with a `map`, and as we saw in chapter 9, a
big `map` is split among all the cores. You don't have to do anything for the
drawing to be parallel.

The math functions these examples use (`sqrt`, `max`, `sin`...) are those of
chapter 2.

The drawing being a pure function has another advantage: it can be tested without
a window. This program uses the font of [`lib/graphics`](../../lib/graphics.duna)
and, instead of sending the pixels to the screen, prints them with `#` and `.`:

```duna
use graphics

fn row(t: graphics.Text, y: int) string = range(graphics.text_width(t.n, 1)) |> map(x => if graphics.in_text(t, x, y) { "#" } else { "." }) |> join("")

init {
    let t = graphics.text("Hello!", 0, 0, 1, graphics.white)
    print(range(graphics.text_height(1)) |> map(y => row(t, y)) |> join("\n"))
    let violet = graphics.mix_color(graphics.rgb(255, 0, 0), graphics.rgb(0, 0, 255), 0.5)
    print(graphics.red(violet), graphics.green(violet), graphics.blue(violet))
}
```

```output
#...#.#####.#.....#......###....#..
#...#.#.....#.....#.....#...#...#..
#...#.#.....#.....#.....#...#...#..
#####.####..#.....#.....#...#...#..
#...#.#.....#.....#.....#...#...#..
#...#.#.....#.....#.....#...#......
#...#.#####.#####.#####..###....#..
128 0 127
```

`graphics.text` returns a `graphics.Text`, which keeps the text already turned
into dots and its position, scale and color. Its field `t.n` is the number of
characters: that is why `graphics.text_width(t.n, 1)` gives the width in pixels of
the text, and `row` goes through that many columns.

## The graphics library

`use graphics` brings the basics for drawing in 2D:

- **Colors.** A color is an `i32` of the form `0xRRGGBB`. `graphics.rgb(r, g, b)`
  goes from 0 to 255 and `graphics.rgbf` from 0.0 to 1.0; `graphics.red`,
  `graphics.green` and `graphics.blue` take it apart. `graphics.mix_color(a, b, t)`,
  `graphics.scale_color(c, k)` and `graphics.add_color(a, b)` are for shadows,
  lights and transparencies.
- **Images.** `graphics.image(width, height, f)` creates a `graphics.Image` by
  calling `f(x, y)` for each pixel: that is how textures are generated with code.
  `sample(img, u, v)` reads the color at the coordinates `u` and `v` (from 0 to 1,
  and they repeat).
- **Text.** `graphics.text(s, x, y, scale, color)` prepares a text with a 5 × 7
  pixel font that has ñ, ¿ and ¡ (accented vowels come out without the accent).
  `graphics.in_text(t, x, y)` says whether the pixel `(x, y)` falls on a letter,
  and `graphics.over_text(t, x, y, background)` gives its color: the text's if it
  falls on it and `background` if not. `graphics.text_width(n, scale)` and
  `graphics.text_height(scale)` measure a text of `n` characters. Lowercase
  letters are drawn as capitals.

Prepare the texts **once per frame**, outside the `map`, and pass them to the
function of each pixel. If you prepare them inside, they are computed once per
pixel.

## Keyboard and mouse

There are two ways to read the keyboard, and they are for different things:

- `Keys` says what is held down **now**. It is what you use to move: while `"w"`
  is in the list, the character moves forward. The names are those of the key's
  physical position (on a French keyboard, the W key is also `"w"`), and the
  special ones are `"space"`, `"shift"`, `"ctrl"`, `"alt"`, `"esc"`,
  `"enter"` and the arrows.
- `Key` arrives **once per press**, with `on each(Key)`, just like in the
  terminal. It is what you use for actions: pause, jump, type. With a window open,
  the keys come from the window.

`Mouse` has the position in pixels of your `Screen` (not of the enlarged window),
how much it moved since the previous frame (`dx`, `dy`), the buttons and the
wheel. `capture_mouse(true)` hides the cursor and keeps it still, to look around
as in a first-person game: then only `dx` and `dy` matter.

`fullscreen(true)` asks for full screen, and `fullscreen(false)` goes back to the
window. The program learns the result from `Window.fullscreen`, which also changes if
the system takes it out. `Window` also has the real size, and `frame_size(width, height)`
changes that of your `Screen` with the window open, to fill a monitor of another shape
with no black bars (see BIBLIA.md).

## 3D with three

`use three` draws in 3D in software: you give it triangles, a camera and a
function that decides the color of each pixel, and it returns the pixels. Triangles
are easy to build from boxes: `three.box_triangles`. This scene is a box on a
floor, drawn in 48 × 20 characters:

```duna
use three
use graphics

const width = 48
const height = 20

// How much light each point gets: it depends on the angle between its face and the light.
fn shade(f: three.Fragment) i32 = if f.tri < 0 { graphics.black } else {
    let light = three.normalize(three.v3(-0.8, 0.5, -0.6))
    let k = 0.15 + 0.85 * max(three.dot(f.normal, light), 0.0)
    graphics.rgbf(k, k, k)
}

fn character(c: i32) string = {
    let tones = " .:-=+*#%@"
    tones[min(graphics.red(c) * len(tones) / 256, len(tones) - 1)]
}

fn row(px: []i32, y: int) string = range(width) |> map(x => character(px[y * width + x])) |> join("")

init {
    let box = three.Box(three.v3(-1.0, 0.0, -1.0), three.v3(1.0, 2.0, 1.0), 1, 1.0)
    let floor_box = three.Box(three.v3(-4.0, -0.2, -4.0), three.v3(4.0, 0.0, 4.0), 1, 1.0)
    let cam = three.Camera(three.v3(3.0, 3.0, -4.5), -0.6, -0.4, 1.2)
    let px = three.draw3d(three.box_triangles([box, floor_box]), cam, width, height, shade)
    print(range(height) |> map(y => row(px, y)) |> join("\n"))
}
```

```output
                                                
                    +++++++++                   
               +++++++++++++++++.               
               ******++++++++....               
               ************......               
               ************......               
               ************......               
               ************......               
            ++++***********.....++++++          
         +++++++***********.....+++++++++++     
      ++++++++++***********.....++++++++++++++++
   +++++++++++++***********.....++++++++++++++++
++++++++++++++++***********.....++++++++++++++++
++++++++++++++++***********.....++++++++++++++++
++++++++++++++++**********.....+++++++++++++++++
+++++++++++++++++++*******....++++++++++++++++++
+++++++++++++++++++++*****...+++++++++++++++++++
++++++++++++++++++++++++**.+++++++++++++++++++++
++++++++++++++++++++++++++++++++++++++++++++++++
++++++++++++++++++++++++++++++++++++++++++++++++
```

The pieces:

- A `three.Box` goes from the corner `lo` to `hi`; the third field is its material
  (a number your shader interprets however it wants) and the fourth, every how many
  meters the texture repeats.
- The `three.Camera` has a position, `yaw` (turning sideways), `pitch` (looking up
  or down) and the horizontal field of view, in radians.
- The shader receives a `three.Fragment`: which triangle is seen at that pixel
  (`tri`, or -1 if there is none), its `material`, the point in the world
  (`pos`), the face's `normal`, the distance (`depth`) and the texture
  coordinates (`u`, `v`).

`three.draw3d` clips the triangles that cross the camera, discards back faces,
splits the screen into blocks and, at each pixel, keeps the closest triangle. It is
all `map`, so it runs on all cores. With that you can do quite a lot:
[`examples/bastion/`](../../examples/bastion/) is a Quake-style shooter with
textures, lights with shadows, enemies and a HUD.

## 3D on the graphics card: sandstorm

`three` draws with the processor: each pixel is computed by a function of yours,
split among the cores. It is simple and can be tested without a window, but the
cost grows with the number of pixels, which is why Bastion uses a low resolution.

`use sandstorm` draws with the **graphics card** (the GPU), which is made for it:
the window is shown at its real resolution and with thousands of triangles.
`sandstorm` is used together with `three` and `graphics`: the camera
(`three.Camera`) and the meshes come from `three`, and the colors and textures
(`graphics.rgb`, `graphics.image`) from `graphics`. That is why the example below
has all three `use`. Your program is still just Duna, and the idea is the same as
with `Screen`: you don't call drawing functions, you write data. There are two:

- **`Gpu`**: what the card has to know. The **meshes** (the shapes, made of
  triangles), the **textures** (the images stuck on them) and the **shaders** (the
  programs that decide the color of each pixel). It is written rarely, for example
  in `init`.
- **`Drawing`**: what is drawn in this frame. A background color and a list of
  **draws**; each draw is "this mesh, with this texture and this shader, in this
  position".

A spinning cube:

```duna
use sandstorm
use three
use graphics

const width = 320
const height = 200

fn checkers(x: int, y: int) i32 = if (x / 8 + y / 8) % 2 == 0 { graphics.rgb(230, 180, 60) } else { graphics.rgb(120, 60, 30) }

arena Scene {
    data Angle: float = 0.0
}

process spin
    on     changed(Frame)
    read   Frame
    update Angle
= {
    Angle = Angle + Frame.dt
}

process draw
    on    changed(Angle)
    read  Angle
    write Drawing
= {
    let cam = sandstorm.camera_matrix(three.Camera(three.v3(0.0, 1.5, -3.0), 0.0, -0.4, 1.2), float(width) / float(height))
    let model = sandstorm.rotation_y(Angle)
    Drawing = Canvas(graphics.rgb(30, 40, 70), [sandstorm.basic_draw(0, 0, 0, cam, model, three.v3(0.3, 1.0, -0.5), graphics.white)])
}

process quit
    on   each(Key)
    read Key
= {
    if Key == "esc" { exit() }
}

init {
    window("A cube on the GPU", width, height)
    Gpu = GpuResources([sandstorm.cube_mesh()], [sandstorm.texture_of(graphics.image(32, 32, checkers), false)], [sandstorm.basic_shader()])
    load Scene
    start spin
    start draw
    start quit
}
```

The pieces:

- `GpuResources(meshes, textures, shaders)` are three lists. Here, a cube, a
  checkerboard texture made with `graphics.image` and the shader that comes with
  the library, with a texture and a light.
- `sandstorm.basic_draw(0, 0, 0, ...)` uses shader 0, mesh 0 and texture 0: draws
  refer to what is in `Gpu` by its **position** in each list. Then come the
  camera, the **model** (where the object is and how it is turned), where the light
  comes from and a color that tints the texture.
- Positions and rotations are **matrices**, lists of 16 numbers. You don't need to
  understand them to use them: `sandstorm.camera_matrix` comes from a
  `three.Camera`, and `sandstorm.translation_matrix`, `sandstorm.rotation_y` and
  `sandstorm.scale_matrix` move, turn and enlarge. `sandstorm.matrix_mul(a, b)`
  combines two: first `b`, then `a`.
- `width` and `height` are still the size of `Screen`, but the card draws with
  all the pixels of the window. If you also write `Screen`, it is drawn on top, and
  the `sandstorm.transparent` pixels let the 3D show through: that is how the
  score is made.

For bigger meshes, `sandstorm.mesh_of_boxes` builds a single mesh out of many
`three` boxes, like Bastion's levels.
[`examples/cubes.duna`](examples/cubes.duna) moves the camera with WASD among 400
cubes and shows the frames per second with `Screen`.

### Transparency and copies

A color can be **transparent**: `sandstorm.with_transparency(c, 0.5)` is the color
`c` at half, and `sandstorm.transparent`, invisible. If the tint of
`sandstorm.basic_draw` is transparent, so is the object: it is useful for glass,
water or a ghost. The card first draws everything opaque and then the transparent
things, in list order; if two transparent objects cover each other, put the farther
one first. For fire or sparks, which add their light to what is behind, change the
blending: `basic_draw(...) with { blend: sandstorm.blend_add }`.

To draw **the same mesh many times**, like a forest, a crowd or particles, you
don't need one draw per object: `sandstorm.instanced_draw` draws all the copies at
once, and the card spreads them among its thousands of cores. Each
`sandstorm.Instance` has its position, its rotation, its scale and its color:

```duna-fragment
// Each cube goes up and down with a wave, and spins.
fn cube(i: int, t: float) sandstorm.Instance = {
    let x = float(i % 20 - 10) * 2.0
    let z = float(i / 20) * 2.0
    let y = -0.3 + 0.5 * sin(t * 1.5 + x * 0.4 + z * 0.3)
    sandstorm.Instance(three.v3(x, y, z), t * 0.5 + float(i), three.v3(1.0, 1.0, 1.0), graphics.rgb(255, 230 - i / 2, 200 + i % 50))
}
```

```duna-fragment
    let cubes = sandstorm.instanced_draw(0, 0, 0, cam, sandstorm.identity_matrix(), range(400) |> map(i => cube(i, G.t)), light, graphics.white)
    let water_m = sandstorm.matrix_mul(sandstorm.translation_matrix(three.v3(0.0, -0.4, 15.0)), sandstorm.scale_matrix(three.v3(44.0, 0.05, 50.0)))
    let water = sandstorm.basic_draw(0, 0, 1, cam, water_m, light, sandstorm.with_transparency(graphics.rgb(60, 130, 210), 0.55))
    Drawing = Canvas(graphics.rgb(40, 50, 80), [ground, cubes, water])
```

That is 400 cubes floating in transparent water: three draws in total. The whole
program is [`examples/cubes.duna`](examples/cubes.duna).

### Your own shaders

A shader is two short programs that run on the card: one places each vertex on
the screen and the other gives the color of each pixel. They are written in
**GLSL**, the language of OpenGL, inside a text between backquotes `` `...` ``,
which can span several lines (chapter 2). This one paints each face according to
where it faces:

```duna-fragment
fn colors() Shader = Shader(`
layout(location = 0) in vec3 pos;
layout(location = 1) in vec3 normal;
uniform mat4 camera;
uniform mat4 model;
out vec3 n;

void main() {
    n = mat3(model) * normal;
    gl_Position = camera * model * vec4(pos, 1.0);
}
`, `
in vec3 n;
out vec4 color;

void main() {
    color = vec4(normalize(n) * 0.5 + 0.5, 1.0);
}
`, ["camera", "model"])
```

The list at the end says in which order the values of each draw arrive. If
`colors()` is the second shader in `Gpu`, a draw that uses it is
`Draw(shader: 1, mesh: 0, values: cam + model)`: shader 1, mesh 0 and the 16
numbers of the camera followed by the 16 of the model (`+` joins two lists). Fields
that aren't named are zero, and zero is always the simplest: no textures, opaque, a
single copy. [`examples/cubes_gpu.duna`](examples/cubes_gpu.duna) draws a cube with
each shader. The meshes of `three` carry in each vertex the position
(`location = 0`), the normal (`1`), the texture coordinates (`2`), the second
pair of coordinates (`3`) and the material (`4`).

Duna's compiler doesn't check the GLSL: the card compiles it when the program
writes `Gpu`. If it has an error, the program goes on, shows OpenGL's message and
doesn't draw what uses that shader. With `--live` you can fix it and save.

### Drawing into textures

So far everything is drawn straight into the window. Sometimes it is better to draw
into a **texture** first and use it afterwards: for an effect over the whole image
(an old monitor, a blur), a mirror, a security camera seen on a screen inside the
game, or to draw at a low resolution and enlarge.

A texture without pixels is a **target**: the card can draw into it.
`sandstorm.target_texture(80, 50, false)` makes one of 80 × 50 sharp pixels. What
is drawn into a target goes in the system data **`Passes`**, a list of **passes**:
each `Pass` says which texture it draws into, with which background and which
draws, just like `Drawing`. Passes are drawn before `Drawing`, so its draws can
already use that texture:

```duna-fragment
    Passes = [Pass(1, graphics.rgb(30, 30, 30), [cube])]
    Drawing = Canvas(graphics.black, [Draw(shader: 1, mesh: 1, textures: [1])])
```

The cube is drawn into texture 1, and the window shows that texture from edge to
edge with `sandstorm.screen_mesh()`, a mesh that covers everything, and a shader
made with `sandstorm.screen_shader`. Its fragment shader receives `coord`, where
the pixel is (from 0, 0 at the top left to 1, 1), and reads the texture with
`texture`:

```duna-fragment
void main() {
    vec3 c = texture(texture0, coord).rgb;
    float brightness = dot(c, vec3(0.3, 0.6, 0.1));
    float line = 0.7 + 0.3 * sin(coord.y * 50.0 * 6.2832);
    color = vec4(vec3(0.2, 1.0, 0.3) * brightness * line, 1.0);
}
```

Since the texture is 80 × 50, the cube shows big pixels, and the shader paints it
green with lines, like an old monitor. The whole program is
[`examples/monitor_gpu.duna`](examples/monitor_gpu.duna), and
[`examples/sandstorm/retro.duna`](../../examples/sandstorm/retro.duna) uses two
passes: a camera from above that is seen on a monitor inside the scene. A draw
cannot use the texture it is drawing into: the program stops and says so.

## How to organize a game

With graphics it is easy to end up with everything mixed in one huge process. What
works well in Duna is to split it into three parts:

1. **The state** in an arena: everything that changes from one frame to the next.
2. **The logic** in pure functions: the next state from the current state, the keys
   and `dt`, and the pixels from the state.
3. **The processes**, short, which only connect the system data with those
   functions.

[`examples/catch_logic.duna`](examples/catch_logic.duna) is a minimal game made
this way: you move a square with WASD and catch a dot. The simulation is a pure
function:

```duna-fragment
fn move(g: Game, keys: []string, dt: float) Game = {
    let x = min(max(g.x + axis(keys, "d", "a") * speed * dt, 0.0), float(width - 8))
    let y = min(max(g.y + axis(keys, "s", "w") * speed * dt, 0.0), float(height - 8))
    let caught = abs(x + 4.0 - float(g.ox)) < 6.0 and abs(y + 4.0 - float(g.oy)) < 6.0
    if caught { Game(x, y, g.points + 1, dot_x(g.points + 1), dot_y(g.points + 1)) } else { g with { x: x, y: y } }
}
```

And [`examples/catch.duna`](examples/catch.duna), the program with a window, has
nothing more than three short processes: `play` and `draw`, which are these, and
`quit`, which ends with Esc as in the chapter's first example:

```duna-fragment
process play
    on     changed(Frame)
    read   Frame, Keys
    update G
= {
    G = logic.move(G, Keys, Frame.dt)
}

process draw
    on    changed(G)
    read  G
    write Screen
= {
    Screen = logic.frame(G)
}
```

The reward is that the game can be tested without a window:
[`examples/catch_test.duna`](examples/catch_test.duna) plays 60 frames with
made-up keys and checks the result.

```duna-fragment
fn held_keys(k: int) []string = if k < 22 { ["a", "w"] } else if k < 38 { ["a"] } else { [] }

init {
    let g = range(60) |> fold(logic.initial_game(), (g, k) => logic.move(g, held_keys(k), 1.0 / 60.0))
```

```text
$ dunac run catch_test.duna
x 25, y 16, points 1, next dot at 63, 41
16000 pixels; the center of the player is yellow: true
```

## Changing the game while it runs (experimental)

Tuning a game means trying a lot: a bit more speed, another color. Closing,
compiling and getting back to the same place every time is tiring. With `--live`,
`dunac` watches your files and, when you save one, goes on with the new code
**without losing the state**:

```text
$ dunac run --live catch.duna
[live] watching 3 files: save one to reload (experimental)
[live] recompiling...
[live] reloaded
```

Change `speed` in `catch_logic.duna`, save, and the square stays where it was,
with the same points, but faster. It works because of what we separated in the
previous section: the state lives in the arenas and the logic keeps nothing, so one
can be changed without touching the other.

What you should know:

- The arenas that processes write are kept; the others are recomputed. That is why
  changing `initial_game()` has no effect: `G` already exists.
- If you change a `type`, fields are matched by name: a new one starts at zero and
  a removed one is discarded.
- The window closes and opens again, because `init` runs again.
- If the new code has errors, `dunac` shows them and the previous version keeps
  running.

It is an experimental feature: it may change, and for now it doesn't work on
Windows.

## Exercises

1. Without a window: write `fn pixel(x: int, y: int) string` that returns `"#"` if
   the point is at a distance between 6 and 9 from the center of a 24 × 12 area,
   and `"."` if not. Print the area. Since terminal characters are twice as tall as
   they are wide, multiply the vertical distance by 2.
   ([solution](solutions/14-ring.duna))
2. Add to the 3D scene a second, smaller box, on top of the first, and move the
   camera to see it from the other side. ([solution](solutions/14-tower.duna))
3. With sandstorm: add to the spinning cube a floor made with
   `sandstorm.mesh_of_boxes` and a second texture, and a score with `Screen` that
   says how many turns it made. (No solution.)
4. With a window: add to Catch a time limit of 30 seconds shown in the score, and
   make the square stop moving when it runs out. Try it first with
   `catch_test.duna`, without a window, and then play with `--live` to tune the
   time. (No solution: there are many ways.)

Next: [Final project: the game of life](15-final-project.md).
