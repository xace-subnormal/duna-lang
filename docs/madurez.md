# Madurez de Duna: qué hay y qué falta

Estado al 2026-12-17, antes de la versión 0.13. No trata del diseño del lenguaje, sino
de lo que necesita **alrededor** quien quiere terminar un proyecto: biblioteca,
formatos, sistema, red, herramientas y paquetes. La primera versión de este documento
(2026-12-07) era un plan por fases; casi todo está hecho, y lo que no, quedó abajo.

## Dónde está hoy

| Área | Estado | Comentario |
|---|---|---|
| Lenguaje y compilador | **maduro** | tipos (también recursivos), genéricos, módulos, procesos, oleadas, paralelismo automático; rinde cerca de C en cálculo (ver [bench/lenguajes](../bench/lenguajes/)) |
| Herramientas | **bueno** | `run`, `jit`, `build`, `dist`, `check --json`, `test`, `fmt`, `lsp`, `plan`, recarga en caliente (experimental), IDE en Android. Falta `doc` |
| Biblioteca estándar | **bueno** | lo general, en Duna puro: `json`, `csv`, `base64`, `hex`, `hash`, `zlib`, `png`, `regex`, `random`, `time`, `path`, `text`, `lists`, `math` y los gráficos (`graphics`, `three`, `sandstorm`); ordenar, agrupar y la matemática vienen incluidas |
| Sistema | **bueno** | archivos, carpetas, `Now`, `Env`, `exec` (en Windows todavía no), `after` |
| Red | **bueno** | TCP por líneas, binario y de flujo, servidor y cliente HTTP, TLS como cliente. El servidor no habla HTTPS |
| Gráficos, GPU, sonido | **bueno** | ventanas, 2D, 3D, sandstorm, mezclador, mandos; un motor 3D como paquete y un juego completo en el tutorial |
| Gestor de paquetes | **bueno, sin paquetes publicados** | `dunac pkg` al estilo de Go (versión mínima, lock, vendor). Los paquetes del proyecto (`http`, `engine`, `redis`, `websocket`, `sqlite`, `png_c`) están en `packages/`, y se usan con `[replace]` |
| Estabilidad | **falta** | no está escrito qué se promete no romper; las versiones 0.x rompen programas, y lo dicen sus notas |

## Qué va dónde

Las `fn` son puras y los efectos van en procesos; la biblioteca sigue la misma regla.

| Capa | Qué contiene | Cómo se hace |
|---|---|---|
| **Base** (en el compilador y el runtime) | lo que necesita el runtime o es un efecto: ordenar, reloj, entorno, archivos, ejecutar programas, red | funciones incluidas o datos del sistema, como `Time` y `Args` |
| **Biblioteca estándar** (`lib/`) | lo puro, portable y de uso general | módulos de Duna, sin C, que se instalan con `dunac` |
| **Paquetes** (`packages/`) | lo que es para un tipo de programa (un motor de juegos, Redis) o depende de una biblioteca de C (SQLite) | `dunac pkg`, con versiones propias |

## Cuatro proyectos de referencia

La medida es que se puedan escribir solo con Duna, su biblioteca y sus paquetes, sin
copiar código de otro lado:

1. **Herramienta de línea de comandos:** lee argumentos y un archivo, filtra, agrupa,
   ordena e imprime una tabla. `examples/registros.duna` hace lo del medio, pero con un
   texto puesto en el programa. **Falta** el ejemplo con opciones y un archivo.
2. **Servicio web:** un servidor HTTP con rutas que responde JSON y guarda en una
   arena, más su cliente: `examples/web_service/`.
3. **Juego:** `examples/forest/` y el del capítulo 16 del tutorial, en 3D, con
   física, sonido y empaquetado para compartir; `examples/bastion/`, sin modelos.
4. **Procesamiento de datos:** las piezas están (`sort`, `group_by`, `csv`,
   reducciones en paralelo). **Falta** el ejemplo completo con un archivo grande,
   percentiles y su comparación con Python.

## Qué falta

**Para que otros lo usen**

- Publicar los paquetes en repositorios propios, para usarlos sin `[replace]`.
- `dunac doc`: la documentación de un módulo a partir de sus comentarios. La de la
  biblioteca se escribe a mano en la BIBLIA.
- `dunac new <plantilla>`: un proyecto con `duna.toml`, una prueba y un README.
- La política de estabilidad para la 1.0: qué no se rompe (sintaxis, biblioteca,
  formato de las arenas guardadas) y cómo se marca lo experimental.

**Del lenguaje y la biblioteca**

- **Leer JSON directo a un struct**, generado por el compilador, como el guardado de
  las arenas: `let n: Nota = try json.decode(texto)` y `json.encode(n)`. Hay que
  decidir cómo va un enum en JSON, y si hace falta la sintaxis `f[T](...)`.
- **Convertir floats a texto más rápido:** `str(x)` y `print` buscan el texto más
  corto con `snprintf` y `strtod` (~1,7 µs por número en musl). Un algoritmo como Ryu
  lo haría unas 10 veces más rápido; es lo que más pesa en `json.format`.
- **Una fuente de azar del sistema:** las semillas salen de la hora, que no sirve para
  claves ni para las máscaras de `websocket` (ver [friccion.md](friccion.md), 14).
- Las fricciones sin resolver de [friccion.md](friccion.md): la 5 y de la 7 a la 16.

**De la red**

- Si llegan peticiones mientras otra de la misma conexión espera su `respond`, el
  servidor HTTP las guarda sin límite.
- `send_bytes` espera a que la otra punta lea: un cliente que no lee frena la oleada.

**Por plataforma**

- Probar en macOS y FreeBSD, y en un Windows real (la consola interactiva, `dunac.exe`
  y los gráficos): hoy Windows se prueba con wine.
- `exec` y la recarga en caliente en Windows.
- `dunac test` no acepta `--target`, así que esos bloques del tutorial se comprueban
  en Linux y no en Windows.
- `tests/programas/fondo_copias` se cuelga a veces con wine (unas 2 de 40 vueltas; en
  Linux, 0 de 60). Falta ver en un Windows real si es del runtime o de wine.
