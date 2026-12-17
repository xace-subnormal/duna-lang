# Exporta con Blender los modelos de tests/engine/gltf/blender (columna.glb con un esqueleto
# y una animación, columna_separado.gltf con .bin y Texturas/, y caja_jpeg.glb con una
# textura JPEG), como los exportaría una persona. Uso:
#   blender -b --factory-startup -P exportar.py -- <carpeta>

# Arma una escena mínima en Blender y la exporta a glTF de varias formas.
import bpy, sys, os, math
out = sys.argv[sys.argv.index("--") + 1]
bpy.ops.wm.read_factory_settings(use_empty=True)

def imagen(nombre, fmt, ruta):
    img = bpy.data.images.new(nombre, 8, 8)
    img.pixels = [c for i in range(64) for c in ((1.0, 0.5, 0.1, 1.0) if (i + i // 8) % 2 else (0.1, 0.4, 1.0, 1.0))]
    img.filepath_raw = ruta
    img.file_format = fmt
    img.save()
    return img

def material(nombre, img):
    m = bpy.data.materials.new(nombre)
    m.use_nodes = True
    t = m.node_tree.nodes.new("ShaderNodeTexImage")
    t.image = img
    m.node_tree.links.new(t.outputs["Color"], m.node_tree.nodes["Principled BSDF"].inputs["Base Color"])
    return m

png = imagen("ajedrez", "PNG", os.path.join(out, "ajedrez.png"))
jpg = imagen("foto", "JPEG", os.path.join(out, "foto.jpg"))
jpg = bpy.data.images.load(os.path.join(out, "foto.jpg"))

# Una columna de 2 m con dos huesos que se dobla
bpy.ops.mesh.primitive_cube_add(size=1, location=(0, 0, 1))
col = bpy.context.object
col.name = "columna"
col.scale = (0.3, 0.3, 2.0)
bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
bpy.ops.object.mode_set(mode="EDIT")
bpy.ops.mesh.subdivide(number_cuts=6)
bpy.ops.object.mode_set(mode="OBJECT")
col.data.materials.append(material("piel", png))
bpy.ops.object.armature_add(location=(0, 0, 0))
arm = bpy.context.object
arm.name = "esqueleto"
bpy.ops.object.mode_set(mode="EDIT")
b0 = arm.data.edit_bones[0]; b0.name = "abajo"; b0.head = (0, 0, 0); b0.tail = (0, 0, 1)
b1 = arm.data.edit_bones.new("arriba"); b1.head = (0, 0, 1); b1.tail = (0, 0, 2); b1.parent = b0
bpy.ops.object.mode_set(mode="OBJECT")
col.select_set(True); arm.select_set(True); bpy.context.view_layer.objects.active = arm
bpy.ops.object.parent_set(type="ARMATURE_AUTO")
# animación "doblar": el hueso de arriba gira 90° en 1 s
arm.animation_data_create()
act = bpy.data.actions.new("doblar")
arm.animation_data.action = act
pb = arm.pose.bones["arriba"]; pb.rotation_mode = "XYZ"
for f, a in ((1, 0.0), (25, math.pi / 2)):
    pb.rotation_euler = (a, 0, 0); pb.keyframe_insert("rotation_euler", frame=f)
bpy.context.scene.render.fps = 24

# Una caja con escala sin aplicar (3 × 1 × 1) y textura JPEG, aparte
bpy.ops.mesh.primitive_cube_add(size=1, location=(3, 0, 0.5))
caja = bpy.context.object; caja.name = "caja"; caja.scale = (3, 1, 1)
caja.data.materials.append(material("madera", jpg))

def exportar(nombre, **opc):
    bpy.ops.export_scene.gltf(filepath=os.path.join(out, nombre), **opc)

for o in bpy.data.objects: o.select_set(o.name != "caja")
exportar("columna.glb", export_format="GLB", use_selection=True)
exportar("columna_separado.gltf", export_format="GLTF_SEPARATE", use_selection=True, export_texture_dir="Texturas")
for o in bpy.data.objects: o.select_set(o.name == "caja")
exportar("caja_jpeg.glb", export_format="GLB", use_selection=True)
exportar("caja_png.glb", export_format="GLB", use_selection=True, export_image_format="AUTO")
print("listo")

# El consejo del error: la imagen, guardada como PNG; y la escala aplicada
jpg.filepath_raw = os.path.join(out, "foto_convertida.png")
jpg.file_format = "PNG"
jpg.save()
for o in bpy.data.objects: o.select_set(o.name == "caja")
exportar("caja_convertida.glb", export_format="GLB", use_selection=True)
bpy.context.view_layer.objects.active = caja
bpy.ops.object.transform_apply(location=False, rotation=False, scale=True)
exportar("caja_aplicada.glb", export_format="GLB", use_selection=True)
print("listo 2")
