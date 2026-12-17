# Duna en Android, con Termux

[Termux](https://termux.dev) es una terminal de Linux para Android, con sus propios
paquetes. Trae clang y LLVM, que es lo que necesita `dunac`, así que Duna se
compila y se usa ahí como en un computador. Sirve para hacer el tutorial y escribir
programas de consola desde el teléfono.

**Estado:** preparado pero sin probar en un teléfono. Si algo falla, anota el
mensaje completo (ver al final).

## Qué funciona y qué no

| Funciona | No funciona (todavía) |
|---|---|
| `dunac run`, `check`, `build`, `fmt`, `plan` | ventanas (`window`, `Screen`), sandstorm y Bastión: Android no tiene SDL3 ni OpenGL 3.3 |
| capítulos 1 a 13 del tutorial: consola, procesos, paralelismo, archivos, `Key` y `Line` | `make threads` (necesita ThreadSanitizer y Valgrind) |
| la red local (`listen`, capítulo 11) y `--live` | `make windows` |

## Instalar

1. Instala Termux desde [F-Droid](https://f-droid.org/packages/com.termux/) o desde
   [GitHub](https://github.com/termux/termux-app/releases). La versión de Google
   Play está atrasada y no recibe paquetes nuevos.
2. Abre Termux y escribe:

   ```sh
   pkg update
   pkg install clang llvm make python unzip
   ```

   `dunac` necesita LLVM 21 o más nuevo; `llvm-config --version` dice cuál quedó.
3. Copia el zip de Duna a la carpeta Descargas del teléfono y, en Termux:

   ```sh
   termux-setup-storage        # da permiso para leer Descargas (pregunta una vez)
   cp ~/storage/downloads/duna-*.zip ~
   cd ~ && unzip duna-*.zip && cd duna
   make
   make test
   make install PREFIX=$PREFIX # deja dunac en el PATH
   ```

   `make` tarda unos minutos. En `make test`, las pruebas de ventanas y de la GPU se
   omiten solas («se omite»); todo lo demás debería decir `bien`.

## Para usarlo cómodo

- **Mensajes en español.** Termux suele estar en inglés, aunque el teléfono esté en
  español. Para tener los errores en español:

  ```sh
  echo 'export DUNA_LANG=es' >> ~/.bashrc
  ```
- **Un editor.** `micro` es el más fácil (se usa como un editor normal, con
  Ctrl+S para guardar):

  ```sh
  pkg install micro
  micro hola.duna
  ```

  Si prefieres Vim, el resaltado de Duna está en `editors/vim` (copia sus carpetas
  a `~/.vim/`).
- **Teclas.** Termux muestra una fila con Esc, Ctrl, Tab y las flechas encima del
  teclado; sirven para `examples/pong.duna` y los programas que leen `Key`.

## Si algo falla

Anota el mensaje completo y esto:

```sh
uname -m                  # la arquitectura (casi siempre aarch64)
llvm-config --version
getprop ro.build.version.release   # la versión de Android
```

Los fallos más probables:

- **`make` no encuentra las bibliotecas de LLVM:** prueba `pkg install libllvm-static`
  y vuelve a correr `make`.
- **`make test` falla en un programa que imprime decimales:** compara la salida.
  Si solo cambia el último dígito, es la biblioteca matemática de Android, que
  redondea `sin` y `cos` un poco distinto que la de Linux; no es un error de Duna.
