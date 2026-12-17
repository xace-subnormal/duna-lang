Esta versión trae **un motor 3D escrito en Duna**, paquetes para Redis, WebSocket y SQLite, `dunac dist` para compartir un programa, y bucles que arman listas y textos sin volver a copiarlos.

### Qué cambia en tus programas

Esta versión rompe algunas cosas. Al actualizar, revisa:

- **`http` ya no está en la biblioteca:** es un paquete, `duna-http`. `use http` pasa a `use "github.com/xace-subnormal/duna-http"`, después de `dunac pkg add github.com/xace-subnormal/duna-http` (ver «Paquetes» en la BIBLIA). `http_listen`, `respond`, `http_get` y las demás funciones incluidas no cambian.
- **`else` y la tubería:** `a else b |> f` ahora es `(a else b) |> f`. Antes la tubería se aplicaba solo a `b`; para eso, escribe `a else (b |> f)`.
- **Los errores de la biblioteca están en inglés**, también cuando `dunac` habla español. Importa si comparas su texto.
- **Nombres nuevos:** la carpeta `editores/` es `editors/`, `examples/servicio_web` es `examples/web_service`, `android/ejecutor` es `android/runner`; las variables para firmar los APK son `DUNA_SIGN_KEY` y `DUNA_SIGN_PASSWORD`. `make hilos` y `--filtro` siguen andando, y ahora también se llaman `make threads` y `--filter`.

### Juegos

- **Motor 3D** (el paquete `duna-engine`): modelos glTF con esqueleto y animaciones, colisiones, cuerpos rígidos, un personaje que camina, WAV, música QOA y sonido en 3D.
- **En el runtime:** mandos (`Pads`, `rumble`) y un mezclador de sonido que se maneja con datos (`Sounds`, `Mixer`, `Playing`). Sin dispositivo de sonido, el programa avisa y sigue.
- **Capítulo 16 del tutorial:** un juego 3D paso a paso, en español e inglés, y `examples/forest`.
- **`dunac gltf`** revisa un modelo y **`dunac qoa`** convierte un WAV.

### Biblioteca y paquetes

- Módulos nuevos: **`regex`** (en tiempo lineal), **`zlib`** y **`png`**, en Duna puro; SHA-1 en `hash`.
- Paquetes nuevos: **`duna-redis`**, **`duna-websocket`** (cliente y servidor) y **`duna-sqlite`**, además de `duna-engine`, `duna-http` y `duna-png-c` (un ejemplo de paquete con C). Se agregan con `dunac pkg add github.com/xace-subnormal/duna-redis`.
- Conexiones de flujo: `listen_stream` y `connect_stream`, para protocolos con su propio formato.
- `dunac pkg` no mezcla versiones mayores sin avisar.

### Lenguaje

- `match` sobre un `!T`: `ok(v)` y `error(e)`. Un `!T` también puede ser parámetro.
- `[]` y `[:]` toman su tipo del contexto en más lugares, también dentro de una tupla.
- `xs with [i: v]` para slices, enums como clave de diccionario, y constantes que son slices o diccionarios.
- `extern type`: un objeto de C que se puede guardar en un dato.

### Herramientas

- **`dunac dist`** arma una carpeta con el programa, sus archivos y SDL3, lista para compartir.
- `dunac build --asan` busca errores de memoria.

### Más rápido

- `acc + [x]` y `texto + t` en un bucle de cola ya no copian todo en cada vuelta: con 80 000 elementos repartidos en dos listas, de 9,3 s a 0,002 s.

### Arreglos

- El código de C ya no se llama desde varios hilos a la vez cuando la función llega por parámetro o hay recursión mutua.
- Una tubería que llama a `window` o `capture_mouse` ya no se reparte entre hilos.
- En Windows, un proceso de fondo (`background`) podía quedar colgado para siempre: a veces su hilo no llegaba a empezar.
- Un tamaño que desborda y una pila desbordada dan un error de Duna.
- Las pruebas corren también con AddressSanitizer y UndefinedBehaviorSanitizer.
