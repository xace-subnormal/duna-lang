# Modelos de Blender para Duna

Cómo exportar desde Blender un modelo que Duna lea bien con `gltf`: un objeto
fijo (un árbol, una roca) o un personaje con esqueleto y animaciones. Los nombres de
las opciones son los del exportador glTF que trae Blender 5.0, con el que se probó: [`tests/engine/gltf/blender/exportar.py`](../tests/engine/gltf/blender/exportar.py)
arma una escena y la exporta como aquí se explica, y `make test` lee el resultado.

*(This guide is also [in English](blender.en.md).)*

## Antes de exportar

- **Escala: 1 unidad de Blender = 1 metro en Duna.** Un personaje humano mide 1,7–1,8;
  un árbol, 4 a 8. La física de Duna (gravedad, saltos) está en metros.
- **Aplica las transformaciones**: selecciona el objeto y usa *Object > Apply > All
  Transforms* (Ctrl+A). Duna lee bien un objeto con escala o giro sin aplicar, pero
  con todo aplicado la malla tiene sus medidas reales, que es lo que conviene para la
  física y para animar. En un personaje, aplícalas **antes** de ponerle el esqueleto.
- **Dónde está el suelo**: pon los pies (o la base del tronco) en z = 0 de Blender.
  Así el modelo queda parado sobre el suelo cuando lo pones en un lugar.
- **Hacia dónde mira**: el frente del personaje hacia la vista *Front* de Blender
  (numpad 1), o sea hacia −Y. En Duna mirará hacia +z, que es hacia donde mira
  `three.Camera` con yaw 0. Blender usa z hacia arriba y Duna, y: el exportador lo
  convierte solo (opción *+Y Up*, encendida de fábrica).
- **Texturas en PNG.** Duna lee PNG. El exportador no convierte: con *Images:
  Automatic* un PNG sale PNG y un JPEG sale JPEG. Si una textura es JPEG (pasa mucho con
  fotos y con modelos bajados de internet), ábrela en el editor de imágenes y usa
  *Image > Save As* con *File Format: PNG*; después exporta.
- **Materiales**: Duna usa del *Principled BSDF* el color base (o su textura), la
  emisión, el alfa (opaco, recorte o mezcla) y si es de dos caras. Lo demás
  (metalicidad, rugosidad, mapas de normales) se lee pero no se dibuja todavía.

## Exportar

*File > Export > glTF 2.0 (.glb/.gltf)*. En el panel de la derecha:

| Panel | Opción | Valor |
|---|---|---|
| (arriba) | *Format* | **glTF Binary (.glb)**: un solo archivo con todo |
| Include | *Selected Objects* | encendida si quieres exportar solo lo seleccionado |
| Transform | *+Y Up* | encendida (es lo de fábrica) |
| Data > Mesh | *Apply Modifiers* | encendida, para que salgan los modificadores (espejo, subdivisión) |
| Data > Material | *Images* | **Automatic**, con las texturas ya en PNG |
| Data > Armature | *Export Deformation Bones Only* | encendida en personajes: deja fuera los huesos de control |
| Data > Skinning | *Bone Influences* | 4 (lo de fábrica: Duna usa hasta 4 huesos por vértice) |
| Animation | *Animation Mode* | **Actions**: cada acción es una animación con su nombre |

Con *glTF Separate (.gltf + .bin + textures)* también funciona: salen varios archivos
que tienen que ir juntos, con las mismas rutas. `gltf.needs` dice cuáles son.

## Personajes con esqueleto

- Pon el esqueleto (*Armature*) y emparenta la malla con *Object > Parent > With
  Automatic Weights*. Duna dibuja esqueletos de hasta 256 huesos.
- **Una acción por animación**, con un nombre claro: `caminar`, `quieto`,
  `hachazo`. En el juego se buscan por nombre: `gltf.animation_named(m, "caminar")`.
  Se exportan la acción activa y las que están en una **pista de NLA**: en el editor
  de acciones, después de terminar cada una, usa *Push Down*. Una acción que no
  está en ninguno de los dos lados no sale, aunque tenga *Fake User* (probado).
  `dunac gltf` muestra cuáles salieron.
- Las animaciones que se repiten (caminar) tienen que terminar en la misma pose en
  que empiezan. La duración se cuenta desde el cuadro 0 hasta la última clave: con claves en los
  cuadros 1 y 25, a 24 por segundo, dura 25/24 = 1,04 s. Empieza en el cuadro 0 si
  quieres que dure justo lo que piensas.
- Pueden mover huesos o también objetos enteros (una puerta, una hélice): Duna
  anima nodos y huesos igual.

## Revisarlo

`dunac gltf` dice qué trae un modelo, sin escribir código:

```text
$ dunac gltf columna.glb
columna.glb: 0.30 × 2.00 × 0.30 m (x × y × z), it stands on y = 0
  1 parts, 1 materials, textures: ajedrez
  a skeleton of 2 joints: abajo, arriba
  1 animations: doblar (1.04 s)
```

Mira el tamaño (¿está en metros?), si está parado en y = 0, que las texturas estén y
los nombres de las animaciones. Si algo está mal, lo dice y sugiere qué hacer:

```text
$ dunac gltf caja.glb
caja.glb: the texture 'foto' is JPEG, and Duna reads PNG: convert it to PNG (in Blender: Image > Save As, File Format PNG) and export with Material > Images: Automatic
```

## Modelos de otros

Muchos modelos libres ya vienen en `.glb` listos para usar. Los de
[Kenney](https://kenney.nl) y [Quaternius](https://quaternius.com) son CC0 (de uso
libre, sin pedir permiso ni citar). Con Duna se probaron 474 modelos de Kenney (Nature
Kit, Survival Kit, Mini Characters, Blocky Characters) y KayKit: todos se leen, con sus
texturas, esqueletos y animaciones. Copia el `.glb` **con su carpeta `Textures/`**:
varios kits usan el mismo nombre (`Textures/colormap.png`) con imágenes distintas,
así que cada kit va en su propia carpeta. Y revisa el tamaño con `dunac gltf`: los
personajes de Mini Characters miden 0,67 m, y en un juego se agrandan con la matriz
del modelo.
