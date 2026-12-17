# Blender models for Duna

How to export from Blender a model that Duna reads well with `gltf`: a fixed object
(a tree, a rock) or a character with a skeleton and animations. The option names are
those of the glTF exporter that comes with Blender 5.0, which was used to test this:
[`tests/engine/gltf/blender/exportar.py`](../tests/engine/gltf/blender/exportar.py) builds a
scene and exports it as explained here, and `make test` reads the result.

*(Esta guía también está [en español](blender.md).)*

## Before exporting

- **Scale: 1 Blender unit = 1 meter in Duna.** A human character is 1.7–1.8 tall; a
  tree, 4 to 8. Duna's physics (gravity, jumps) is in meters.
- **Apply the transforms**: select the object and use *Object > Apply > All
  Transforms* (Ctrl+A). Duna reads an object with unapplied scale or rotation fine,
  but with everything applied the mesh has its real size, which is what you want for
  physics and animation. In a character, apply them **before** adding the skeleton.
- **Where the ground is**: put the feet (or the base of the trunk) at Blender's z = 0.
  Then the model stands on the ground when you place it somewhere.
- **Where it looks**: the front of the character towards Blender's *Front* view
  (numpad 1), that is, towards −Y. In Duna it will look towards +z, which is where a
  `three.Camera` with yaw 0 looks. Blender has z up and Duna, y: the exporter converts
  it (the *+Y Up* option, on by default).
- **PNG textures.** Duna reads PNG. The exporter does not convert: with *Images:
  Automatic* a PNG stays PNG and a JPEG stays JPEG. If a texture is JPEG (common with
  photos and downloaded models), open it in the image editor and use *Image > Save As*
  with *File Format: PNG*; then export.
- **Materials**: Duna uses the base color of the *Principled BSDF* (or its texture),
  the emission, the alpha (opaque, cutout or blend) and whether it is double sided.
  The rest (metallic, roughness, normal maps) is read but not drawn yet.

## Exporting

*File > Export > glTF 2.0 (.glb/.gltf)*. In the panel on the right:

| Panel | Option | Value |
|---|---|---|
| (top) | *Format* | **glTF Binary (.glb)**: a single file with everything |
| Include | *Selected Objects* | on if you want to export only what is selected |
| Transform | *+Y Up* | on (the default) |
| Data > Mesh | *Apply Modifiers* | on, so that modifiers (mirror, subdivision) are exported |
| Data > Material | *Images* | **Automatic**, with the textures already in PNG |
| Data > Armature | *Export Deformation Bones Only* | on for characters: leaves out the control bones |
| Data > Skinning | *Bone Influences* | 4 (the default: Duna uses up to 4 bones per vertex) |
| Animation | *Animation Mode* | **Actions**: each action is an animation with its name |

*glTF Separate (.gltf + .bin + textures)* works too: you get several files that must
stay together, with the same paths. `gltf.needs` says which ones.

## Characters with a skeleton

- Add the skeleton (*Armature*) and parent the mesh with *Object > Parent > With
  Automatic Weights*. Duna draws skeletons of up to 256 bones.
- **One action per animation**, with a clear name: `walk`, `idle`, `chop`. The game
  finds them by name: `gltf.animation_named(m, "walk")`. The active action and the
  ones on an **NLA track** are exported: in the action editor, after finishing each
  one, use *Push Down*. An action that is in neither place is not exported, even with
  a *Fake User* (tested). `dunac gltf` shows which ones made it.
- Animations that repeat (walking) must end in the same pose they start with. The
  length is counted from frame 0 to the last key: with keys on frames 1 and 25, at 24
  per second, it lasts 25/24 = 1.04 s. Start at frame 0 if you want it to last exactly
  what you think.
- They can move bones or whole objects (a door, a propeller): Duna animates nodes and
  bones the same way.

## Checking it

`dunac gltf` says what a model has, without writing code:

```text
$ dunac gltf columna.glb
columna.glb: 0.30 × 2.00 × 0.30 m (x × y × z), it stands on y = 0
  1 parts, 1 materials, textures: ajedrez
  a skeleton of 2 joints: abajo, arriba
  1 animations: doblar (1.04 s)
```

Look at the size (is it in meters?), whether it stands on y = 0, that the textures are
there, and the names of the animations. If something is wrong, it says so and
suggests what to do:

```text
$ dunac gltf caja.glb
caja.glb: the texture 'foto' is JPEG, and Duna reads PNG: convert it to PNG (in Blender: Image > Save As, File Format PNG) and export with Material > Images: Automatic
```

## Models made by others

Many free models already come as `.glb`, ready to use. Those by
[Kenney](https://kenney.nl) and [Quaternius](https://quaternius.com) are CC0 (free to
use, without asking or crediting). 474 models by Kenney (Nature Kit, Survival Kit,
Mini Characters, Blocky Characters) and KayKit were tested with Duna: all of them load,
with their textures, skeletons and animations. Copy the `.glb` **with its `Textures/`
folder**: several kits use the same name (`Textures/colormap.png`) for different
images, so each kit goes in its own folder. And check the size with `dunac gltf`: the
Mini Characters are 0.67 m tall, and a game makes them bigger with the model matrix.
