# Madurez de Duna: qué falta para hacer proyectos reales

Diagnóstico y plan (2026-12-07). No trata del diseño del lenguaje, que está bastante
completo, sino de lo que un usuario necesita **alrededor** del lenguaje para
terminar un proyecto: biblioteca, formatos, sistema, red, herramientas y paquetes.

## Dónde está hoy

| Área | Estado | Comentario |
|---|---|---|
| Lenguaje y compilador | **maduro** | tipos, genéricos, módulos, procesos, oleadas, paralelismo automático; 510 pruebas; rinde como C (ver [bench/lenguajes](../bench/lenguajes/)) |
| Herramientas | **bueno** | `run`, `jit`, `build`, `check --json`, `fmt`, `lsp`, `plan`, recarga en caliente, IDE en Android |
| Gráficos, GPU, sonido | **bueno** | ventanas, 2D, 3D, sandstorm; dos juegos completos de ejemplo |
| Gestor de paquetes | **bueno, vacío** | `dunac pkg` al estilo de Go (versión mínima, lock, vendor), pero no existe ningún paquete publicado |
| Biblioteca estándar | **muy chica** | ~50 funciones de base y 6 módulos (`lists`, `text`, `math`, `graphics`, `three`, `sandstorm`), 829 líneas, casi todo para gráficos |
| Formatos de datos | **falta** | solo el formato propio de las arenas; no hay JSON, CSV, base64 ni hashes |
| Sistema | **parcial** | archivos sí; no hay fecha y hora, variables de entorno, ejecutar programas, esperar ni rutas |
| Red | **parcial** | TCP por líneas; no hay HTTP, TLS, URLs ni datos binarios por red |
| Pruebas y documentación | **falta** | no hay `dunac test` ni `dunac doc` |

**Huecos de base sorprendentes**, que un usuario nota el primer día:

- No se puede **ordenar** un slice (`sort`, `sort_by`). Es lo que más se nota.
- No hay **números al azar**. Los ejemplos escriben su propio generador.
- No hay **hora del reloj** (`Time` cuenta desde que arranca el programa) ni fechas.
- Falta media biblioteca de **matemática**: `exp`, `log`, `round`, `ceil` y `pow` con exponente `float` necesitaban `extern fn` (hecho: ahora son builtins).
- **Textos:** no hay recorrido por carácter UTF-8 ni formato de números (`"{x:.2}"`, relleno).

## Criterio de madurez: cuatro proyectos de referencia

Hablar de madurez en abstracto no sirve. La medida es que estos cuatro proyectos se
puedan escribir **solo con Duna y su biblioteca**, sin `extern fn` ni copiar código
de otro lado. Cada uno queda en `examples/` y se prueba en la integración continua:

1. **Herramienta de línea de comandos:** lee argumentos y opciones, procesa un CSV
   o un JSON, ordena, agrupa e imprime una tabla o escribe JSON. Se mide contra
   un script de Python equivalente.
2. **Servicio web:** un servidor HTTP con rutas que responde JSON y guarda en una
   arena, más un cliente que lo consulta. **Hecho:** `examples/servicio_web/`.
3. **Juego:** ya existe (Bastión, Cripta). Solo falta lo de base: azar, ordenar
   por distancia y guardar la partida con fecha.
4. **Procesamiento de datos:** lee un archivo grande, filtra, agrupa, calcula
   estadísticas y saca percentiles (necesita `sort`). Corre en paralelo solo.

## Qué va dónde

Las capas tienen que seguir la filosofía del lenguaje: las `fn` son puras y los
efectos van en procesos.

| Capa | Qué contiene | Cómo se hace |
|---|---|---|
| **Base** (en el compilador y el runtime) | lo que necesita el runtime o un efecto: ordenar (rápido y en paralelo), azar del sistema, reloj, entorno, esperar, ejecutar programas, bytes por red | builtins o datos del sistema, como `Time` y `Args` |
| **Biblioteca estándar** (`lib/`, escrita en Duna) | lo puro y portable: JSON, CSV, base64, hex, hashes, fechas (calendario), URLs, formato de texto, estadística, PRNG con semilla | módulos `.duna` que se instalan con `dunac`, con pruebas propias |
| **Paquetes oficiales** (repositorios aparte) | lo que depende de bibliotecas de C o cambia más rápido: SQLite, TLS/HTTPS, compresión, imágenes PNG/JPEG | `dunac pkg`, `extern fn`, versionados por separado |

Así los efectos son nuevos datos del sistema y no rompen la pureza:

- **`Now: float`** es la hora del reloj, que se lee con `read Now`.
- **`Random`** es una semilla del sistema que se lee al arrancar. Dentro de las
  `fn`, el azar es un generador puro con semilla:
  `let (x, s2) = random.next(s)`.
- **`Env: [string: string]`** son las variables de entorno.
- **Ejecutar un programa** es un efecto del mismo tipo que `connect`: devuelve
  `!Resultado` y el proceso que lo usa corre solo.

## Plan por fases

Cada fase termina con algo que un usuario puede usar. Las estimaciones son en
sesiones de trabajo como las de este proyecto.

### Fase 1: lo básico que falta (2–3 sesiones)

- `sort(xs)`, `sort_by(xs, f)` y `sort_desc`, estables. Con slices grandes van
  en paralelo, como las reducciones. También `unique`, `group_by`, `min_by`,
  `max_by`, `sum_by` y `chunks`.
- Matemática: `exp`, `log`, `log10`, `pow` con exponente `float`, `round`, `ceil`,
  `hypot`, `PI` y `E` como builtins (sin `extern`).
- Datos del sistema `Now` y `Env`, y un trigger `after(2s)` que se activa una vez
  (hoy solo existe `tick`, que se repite).
- Azar: el módulo `random` con un PCG puro con semilla, `random.int(s, a, b)`,
  `random.float`, `random.shuffle` y `random.pick`, más la semilla del sistema.
- Textos: `chars(s)` por UTF-8, `bytes(s)`, `from_bytes`, `parse_int` con base,
  formato de números (`fmt.fixed(x, 2)`, relleno) y `lines(s)`.
- **`dunac test`:** busca los bloques `test "nombre" { assert(...) }` (o los
  archivos `*_test.duna`) y los corre en paralelo con un informe. Sin esto,
  nadie puede probar sus propios paquetes.

### Fase 2: formatos de datos (2–3 sesiones)

- **`json`**: leer a un valor dinámico (`enum Json { Null, Bool, Num, Str, Arr, Obj }`)
  y, lo más útil, **leer y escribir directo a un struct** con los nombres de los
  campos, como el guardado de arenas que ya existe. Rápido: el parser en el
  runtime, en C, y la conversión a structs generada por el compilador.
- `csv` (con comillas y encabezados, a `[]Struct`), `base64`, `hex`, `url`
  (partir una URL y codificar).
- Hashes: `crc32`, `fnv`, `sha256` en Duna puro, y `sha1`/`md5` para
  compatibilidad.
- `time`: fechas y calendario (de `Now` a `Fecha`, ISO 8601, sumar días,
  diferencias, día de la semana), en UTC y con desfase fijo; las zonas horarias,
  más adelante.

### Fase 3: sistema y red (2–3 sesiones)

- `exec(programa, args)` devuelve `!Salida { codigo, stdout, stderr }`, y
  `exec_async` publica el resultado en un dato.
- Rutas: `path.join`, `path.ext`, `path.base`, `path.dir`; `remove_file`,
  `rename`, `file_info` (tamaño y fecha).
- **HTTP sobre el TCP que ya existe:** un servidor con rutas (cada petición como
  evento `on each(Request)` y `respond(id, estado, cuerpo)`) y un cliente
  `http.get`/`http.post` sin TLS. Es lo que más proyectos destraba.
- Red binaria (`send_bytes`, mensajes por longitud) para juegos en red.
- **Paquete oficial `tls`** (con libtls o mbedTLS por `extern fn`) que agregue
  `https` al cliente HTTP.

### Fase 4: ecosistema (continuo)

- **`dunac doc`:** genera la documentación de un módulo o paquete a partir de los
  comentarios `///`, en Markdown o HTML. La biblioteca estándar se documenta
  así y deja de vivir solo en la BIBLIA.
- **`dunac new <plantilla>`** (`cli`, `web`, `juego`, `paquete`): un proyecto
  con `duna.toml`, prueba y README.
- Organización de paquetes oficiales en GitHub (cuando decidas publicarla), con
  `sqlite`, `tls`, `png`, `zlib` y `toml`. Una lista curada `paquetes.md`
  reemplaza a un registro central por ahora; con `pkg` al estilo de Go no hace
  falta servidor.
- **Política de estabilidad para 1.0:** qué se promete no romper (sintaxis,
  biblioteca estándar, formato de guardado, que ya está versionado) y cómo se
  marca lo experimental (como hoy con MLIR).
- Los cuatro proyectos de referencia en `examples/`, probados en la integración
  continua.

## Pendientes del lenguaje que salieron al hacer la biblioteca

- ~~**Slices anidados (`[][]T`)**~~: hechos, con `chunks(xs, n)`. Falta
  `csv.rows() ![][]string` y pasar a ellos lo que hoy usa un struct con un campo
  slice (`csv.Row { fields }`).
- ~~**Tipos recursivos a través de slices y diccionarios**~~: hechos, y `json`
  ya es un enum recursivo (`json.Json`).
- **Varios slices que crecen a la vez:** `acc + [x]` crece en su lugar solo si es
  lo último que se reservó. Un `fold` o una recursión de cola con *un* acumulador
  slice o texto son lineales, pero con dos o más alternados se copia: con
  `(pares, impares)` y 80 000 elementos, 13,5 s contra 0,004 s con uno solo. Hace
  falta capacidad propia por slice. Grande y riesgoso (cambia la representación de
  los slices en el codegen, el runtime, MLIR y soa): una etapa propia antes de 1.0.
  Mientras, se esquiva con `group_by` o dos `filter`.
- **Leer JSON directo a un struct**, generado por el compilador, como el guardado
  de las arenas: `let n: Nota = try json.decode(texto)` y `json.encode(n)`.
  Mediano (una o dos sesiones): un lector de JSON en el runtime guiado por el
  descriptor del tipo (como `rd_value`), la escritura en el codegen, y decidir cómo
  va un enum en JSON. Falta también la sintaxis `f[T](...)` si se quiere
  `json.decode[Nota](texto)`.
- **Convertir floats a texto más rápido:** `str(x)` y `print` buscan el texto más
  corto con `snprintf`/`strtod` (búsqueda binaria, ~1,7 µs por número en musl). Un
  algoritmo como Ryu lo haría unas 10 veces más rápido; es lo que más pesa en
  `json.format` con muchos floats.
- **`dunac test` no acepta `--target`:** corre los tests con el `dunac` que compila,
  así que `tests/windows.sh` comprueba esos bloques del tutorial en Linux, no en
  Windows.
- **`tests/programas/fondo_copias` se cuelga a veces con wine** (unas 2 de 40
  vueltas, ya antes de la 0.12; en Linux, 0 de 60). Falta ver en un Windows real
  si es del runtime (procesos de fondo) o de wine.

## Prioridad

Si hay que elegir, el orden según cuántos proyectos destraba cada cosa:

1. **`sort` y compañía**: lo necesitan todos los proyectos.
2. **`dunac test`**: sin pruebas no hay paquetes de terceros.
3. **JSON**: es el formato de intercambio de casi todo.
4. **Azar y reloj**: juegos, simulaciones y registros.
5. **HTTP**: servicios y clientes.
6. **`dunac doc`** y la lista de paquetes: para que lo anterior se descubra.

Las fases 1 y 2 juntas (unas 5 sesiones) cubren los proyectos 1, 3 y 4. La
fase 3 agrega el 2.
