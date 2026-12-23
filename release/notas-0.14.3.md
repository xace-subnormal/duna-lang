Pantalla completa, la ventana como dato y juegos que andan en casi cualquier Linux.

Los programas de la 0.14.2 funcionan igual, con dos cuidados: `fullscreen`, `frame_size`, `Window`, `WindowState` y `KeyNames` ahora son nombres del lenguaje (si un programa ya los usaba para algo propio, hay que cambiarlos), y en `Keys` un shift, ctrl o alt da dos nombres en vez de uno (ver Teclado).

### Ventana

- **`fullscreen(true)`** pone la ventana en pantalla completa, y `fullscreen(false)` la devuelve a su tamaño. Antes de `window(...)`, ya se abre así.
- **`Window`**, un dato nuevo, dice cómo está la ventana: tamaño real, pantalla completa, foco, minimizada, escala del sistema, monitor y dónde se ve el dibujo. Se usa con `on changed(Window)`.
- **`frame_size(ancho, alto)`** cambia el tamaño de lo que dibuja el programa con la ventana abierta: sirve para llenar un monitor de cualquier forma sin franjas negras.

### Teclado

- **`KeyNames`**, un dato nuevo, dice cómo se llama cada tecla en el teclado de quien juega: `KeyNames[";"]` es `"ñ"` en uno español. Las teclas muertas, como la del acento, quedan con el nombre inglés.
- `Keys` conoce el teclado numérico (`"kp_0"`, `"kp_plus"`...), `"numlock"`, `"capslock"`, `"insert"` y la tecla `"<"` de los teclados ISO.
- `Keys` distingue los lados: además de `"shift"`, `"ctrl"` y `"alt"` trae `"left_shift"`, `"right_shift"`, etc.
- `Key` recibe lo que escribe el teclado numérico y la tecla `<`, que antes se perdían.

### Distribuir

- **`dunac dist --glibc`** arma, desde cualquier Linux x86-64 (también con musl, como Alpine o Void musl), un ejecutable para las distribuciones con glibc 2.31 o más nueva. Se prepara una vez con `make glibc`, en el código fuente de Duna. No sirve para programas que usan bibliotecas de C.
- **`exclude`** en `[dist]` deja archivos afuera: `exclude = ".gitkeep *_test.duna"`.

### Pruebas

- `DUNA_VIRTUAL_PAD` acepta rangos de cuadros, como `DUNA_KEYS`: `"20-22:down;40-42:a"`.
