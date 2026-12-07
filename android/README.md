# Duna en Android

Dos apps: un **ejecutor** con `dunac jit` y gráficos, que abre programas `.duna`, y
un **IDE** (editor con CodeMirror en un WebView) que arma proyectos y los manda al
ejecutor. La idea de separar así el ejecutor y el editor viene de LÖVE, pero es
solo una inspiración: Duna no es compatible con la API de LÖVE ni con sus juegos.

Las apps se llaman `io.github.xace_subnormal.duna.ejecutor` y
`io.github.xace_subnormal.duna.ide` (su id en Android y en Google Play: no se puede
cambiar después de publicarlas). Las clases de Java siguen en `org.duna.ejecutor` y
`org.duna.ide`, que no se ven desde afuera; por eso los manifiestos nombran las
actividades y servicios completos y las funciones JNI son `Java_org_duna_...`.

Estado: el **ejecutor** y el **IDE** funcionan (probados en un Galaxy A04s, Android
14), con los errores marcados mientras se escribe.

## Herramientas

Todo vive fuera del repositorio, en `~/android-toolchain` (otra ruta con
`ANDROID_TOOLCHAIN`):

- `rootfs/`: un entorno glibc con JDK 21 y el SDK de Android (platform 36,
  build-tools 36.0.0, NDK 29.0.14206865). El NDK son binarios glibc; si el
  sistema es musl, `android/entorno.sh` los corre ahí adentro con `bwrap`.
- `fuentes/llvm-project/`: el código de LLVM 21.1.8 (`llvm`, `cmake` y
  `third-party` de la página de versiones de LLVM).
- `llvm-android/`: LLVM compilado para aarch64-android (lo arma `android/llvm.sh`).
- `sdl-android/`: SDL3 para Android y sus clases Java (lo arma `android/sdl.sh`).
- `node/`: Node.js (binarios oficiales para glibc), para empaquetar el editor del IDE.
- `firma/duna-prueba.jks`: la llave de prueba con que se firman los APK (se crea sola).

En el sistema hacen falta `cmake`, `ninja`, `bwrap`, `llvm-ar`, `llvm-nm` y un
`llvm-tblgen` de la **misma versión** que el código de LLVM.

## Compilar

```sh
android/llvm.sh                      # una vez: LLVM para Android (~40 min con 8 núcleos)
make -f android/Makefile             # build/android/dunac
android/apk-ejecutor.sh              # build/android/duna-ejecutor.apk (~17 MB)
android/apk-ide.sh                   # build/android/duna-ide.apk (~200 KB)
```

`android/bin/aarch64-clang` y `aarch64-clang++` son el clang del NDK apuntando a
Android 8 (API 26) a través del entorno. Los binarios usan páginas de 16 KB, como
pide Android 15.

## Probar por adb

```sh
adb push build/android/dunac /data/local/tmp/
adb push lib /data/local/tmp/duna-lib
adb push examples/hola.duna /data/local/tmp/
adb shell 'cd /data/local/tmp && DUNA_LIB=duna-lib ./dunac jit hola.duna'
```

`adb` está en el entorno: `android/entorno.sh adb devices`.

`android/prueba.sh` corre ahí los ejemplos y `tests/programas` y compara la salida.

## El ejecutor

`duna-ejecutor.apk` (id `io.github.xace_subnormal.duna.ejecutor`) trae la biblioteca estándar y los
ejemplos. El **lanzador** los muestra en una lista y también abre un `.duna` o un
`.zip` (el programa y sus módulos) que le manda otra app. Cada programa corre en la
actividad **Programa**, en un proceso propio (`:programa`) que termina al cerrarla:

- lo que imprime va a una consola, con una línea para escribirle (`Line`);
- al abrir una ventana, la consola se oculta y la pantalla gira según la forma del
  cuadro; el 2D va por SDL y sandstorm usa OpenGL ES 3.0;
- los dedos llegan como `Touches` (y el primero, también como `Mouse`);
  `examples/bastion_gpu` es un ejemplo con controles en pantalla.

El interruptor **Optimizar** elige entre que LLVM optimice el programa (tarda más en
arrancar y corre más rápido) o no (`dunac jit -O0`). En el A04s, Bastión en la GPU
abre su ventana a los 11 s optimizado y a los 3 s sin optimizar. Otra app puede pedir
un modo con el extra booleano `optimizar`; para probar por adb:

```sh
adb install -r build/android/duna-ejecutor.apk
adb push programa.duna /sdcard/Android/data/io.github.xace_subnormal.duna.ejecutor/files/
adb shell am start -n io.github.xace_subnormal.duna.ejecutor/org.duna.ejecutor.Lanzador \
    --es ruta /sdcard/Android/data/io.github.xace_subnormal.duna.ejecutor/files/programa.duna --ez optimizar false
```

`libmain.so` es dunac como biblioteca con el runtime adentro; exporta solo lo que
busca Java (`ejecutor/exporta.map`), así el enlazador descarta lo que no se usa de LLVM.

## El IDE

`duna-ide.apk` (id `io.github.xace_subnormal.duna.ide`) es un editor para escribir en el teléfono:
un WebView con CodeMirror 6, empaquetado en un solo archivo con esbuild (funciona sin
internet). El código está en `ide/`:

- `ide/web/`: la página (`index.html`, `estilo.css`), el resaltado de Duna
  (`src/duna.js`, las mismas palabras que `editores/vim`) y la interfaz
  (`src/editor.js`): proyectos, pestañas, una barra con los símbolos que cuestan en
  el teclado del teléfono (`{ } |> =>`...), deshacer, buscar y tamaño de letra.
  Las versiones de CodeMirror están fijas en `package-lock.json`; `apk-ide.sh` las
  instala con `npm ci` en `build/android/ide-npm`.
- `ide/java/`: la actividad `Editor` (el WebView y el puente `Duna` con los
  archivos) y `Archivos`, que presta el `.zip` del proyecto al ejecutor.

El panel ☰ también abre el **tutorial** «Duna: de cero a experto» (`tutorial/*.md`,
mostrado con `marked`): el código sale resaltado y cada programa tiene **▶ Probar**,
que lo copia al proyecto `tutorial` y lo abre en el editor.

Cada proyecto es una carpeta en el almacenamiento de la app, con sus `.duna` (puede
tener subcarpetas); la ★ marca desde qué archivo se corre. Se pueden copiar los
ejemplos (con las carpetas vecinas que usan, como `bastion_gpu` con `bastion`) y
compartir un proyecto como `.zip`. **▶** guarda, arma el `.zip` y se lo manda al
ejecutor con el archivo principal y el modo (rápido u optimizado, el botón de al
lado).

**Errores mientras se escribe.** Al dejar de escribir, el IDE le manda el proyecto al
servicio `Revisor` del ejecutor (proceso `:revisor`), que lo revisa con el mismo
dunac, sin compilarlo (`dunac check --json`), y devuelve los errores y avisos de
todos los archivos. El editor los subraya, los marca en el margen, muestra el de la
línea del cursor sobre los símbolos y los cuenta arriba (tocar la cuenta los lista
y lleva a cada uno). Solo se revisa lo que el archivo ★ usa. El servicio pide el
permiso `io.github.xace_subnormal.duna.permiso.REVISAR`, de nivel *signature*: solo lo usan apps firmadas
con la misma llave (las dos lo declaran, así no importa cuál se instala primero).

## Paquetes en el IDE

En el menú ⋯ de un proyecto, **Paquetes…** agrega, actualiza y quita paquetes
(`use "github.com/ana/json"`, ver la BIBLIA), como `dunac pkg`, pero sin git:
`ide/java/org/duna/ide/Paquetes.java` lee las versiones con el protocolo HTTP de git
(`/info/refs`, cualquier servidor) y baja cada una como `.tar.gz` (de github.com,
gitlab.com o codeberg.org) a `files/paquetes/`. Escribe `duna.toml`, `duna.lock`
(con el mismo hash que `dunac`: el de los archivos) y siempre `vendor/`, que viaja
con el proyecto al ejecutor y al revisor; el ejecutor no descarga nada. `[replace]`
no se puede usar en el IDE.

`android/prueba-paquetes.sh` prueba `Paquetes.java` en la PC contra `dunac` (los
paquetes, de repositorios git locales con `git archive`): que `dunac` acepte el
`duna.lock` y el `vendor/` del IDE y que un tarball dé el mismo hash que un `git clone`.

## Versión, íconos y firma

La versión de las dos apps está en `config.sh` (`VERSION`, `VERSION_CODIGO`); los
íconos son vectores adaptables en `ejecutor/res` e `ide/res` (dunas de noche, con ▶
o con `< >`).

Sin más, los APK se firman con una **llave de prueba** que se crea sola en
`~/android-toolchain/firma`: sirve para instalar en un teléfono propio, no para
publicar. Para un release, una vez:

```sh
android/firma-release.sh ~/duna-release.jks     # pide la contraseña
```

y para cada release:

```sh
android/release.sh ~/duna-release.jks     # pide la contraseña sin mostrarla
```

que arma los dos APK, comprueba que lleven la misma firma y los deja en
`build/android/release/` con sus sumas SHA-256. (También se puede firmar a mano:
`DUNA_FIRMA=... DUNA_FIRMA_CLAVE=... android/apk-ide.sh`.)

Las dos apps van con la misma llave (el IDE usa el revisor del ejecutor con un
permiso de firma). Un teléfono con las versiones de prueba instaladas tiene que
desinstalarlas antes de instalar las de release: Android no acepta una
actualización firmada con otra llave.
