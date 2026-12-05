# Duna en Windows

Duna corre en Windows 10 y 11 (64 bits) de forma nativa: `dunac.exe` compila con
LLVM, igual que en Linux, y genera `.exe` normales que no necesitan nada instalado
para ejecutarse.

Para compilar `dunac` se usa **MSYS2**, que trae LLVM, el compilador de C y `make`.
Son unos 20 minutos, casi todos de descarga.

## 1. Instalar MSYS2

1. Descarga el instalador de <https://www.msys2.org> y ejecútalo. Deja la carpeta
   que propone (`C:\msys64`).
2. Al terminar, abre desde el menú Inicio **MSYS2 UCRT64** (el ícono amarillo).
   Todos los comandos de esta guía se escriben en esa ventana.
3. Actualiza MSYS2. Si se cierra la ventana, vuelve a abrir **MSYS2 UCRT64** y
   repite el comando hasta que diga que no hay nada que hacer:

   ```sh
   pacman -Syu
   ```

4. Instala lo que necesita Duna:

   ```sh
   pacman -S --needed make mingw-w64-ucrt-x86_64-gcc mingw-w64-ucrt-x86_64-llvm mingw-w64-ucrt-x86_64-llvm-tools mingw-w64-ucrt-x86_64-python mingw-w64-ucrt-x86_64-sdl3
   ```

   (Python solo hace falta para `make test`, y SDL3 para los programas con
   ventana, como `examples/bastion`. Para llevar uno de esos `.exe` a otra
   computadora, copia también `C:\msys64\ucrt64\bin\SDL3.dll` a su carpeta).

## 2. Compilar Duna

Descomprime el archivo de Duna, por ejemplo en `C:\duna`. En la ventana de MSYS2
las unidades se escriben `/c/`, `/d/`...:

```sh
cd /c/duna
make
./build/dunac run examples/hola.duna
```

Si ves `contador: 0` ... `contador: 5`, funciona. Para comprobar todo:

```sh
make test
```

## 3. Usarlo

Desde la ventana de **MSYS2 UCRT64**:

```sh
./build/dunac run programa.duna          # compila y ejecuta
./build/dunac build programa.duna        # genera programa.exe
```

Los `.exe` que genera `dunac build` funcionan en cualquier Windows 10 u 11, aunque
no tenga MSYS2: se pueden copiar o compartir tal cual.

Para usar `dunac` desde cualquier carpeta, instálalo:

```sh
make install PREFIX=/ucrt64
dunac run programa.duna
```

### Desde PowerShell o CMD

`dunac` necesita las herramientas de MSYS2 en el `PATH`. Agrega
`C:\msys64\ucrt64\bin` al `PATH` de Windows (Configuración → Sistema → Acerca de →
Configuración avanzada del sistema → Variables de entorno), abre una terminal nueva
y usa la ruta completa o la instalación del paso anterior:

```powershell
C:\duna\build\dunac.exe run programa.duna
```

### Editor

Para VS Code hay resaltado y diagnósticos en `editores/`. El servidor LSP es
`dunac lsp`.

## Diferencias con Linux

- **Fin de la entrada:** en la consola es **Ctrl-Z y Enter** (en Linux, Ctrl-D).
- **Teclado (`Tecla`):** funciona en la Terminal de Windows y en la consola
  clásica, con las flechas incluidas. La ventana de MSYS2 (mintty) no es una consola
  de Windows: para programas con `Tecla`, como `examples/pong.duna`, abre el `.exe`
  desde PowerShell o desde la Terminal de Windows.
- **Ticks:** Windows es menos preciso que Linux con los tiempos; un `tick(10ms)`
  puede variar en uno o dos milisegundos.
- **Red:** la primera vez que un programa usa `escuchar(...)`, el Firewall de
  Windows puede preguntar. Duna solo escucha en `127.0.0.1` (esta máquina), así que
  no hace falta permitir el acceso desde redes.
- **Antivirus:** Windows Defender a veces analiza cada `.exe` nuevo antes de
  ejecutarlo, y el primer `dunac run` puede tardar un par de segundos más.

## Problemas comunes

| Mensaje | Qué hacer |
|---|---|
| `make: command not found` | Falta el paso 1.4, o la ventana no es **MSYS2 UCRT64**. |
| `llvm-config: command not found` | Falta `mingw-w64-ucrt-x86_64-llvm-tools`, o la ventana es MSYS2 MSYS (la morada) en vez de UCRT64. |
| `falló el enlazado` | Falta `mingw-w64-ucrt-x86_64-gcc`. Si usas PowerShell, revisa el `PATH`. |
| Falta `libLLVM-23.dll` al abrir `dunac.exe` | `C:\msys64\ucrt64\bin` no está en el `PATH`. |
| Errores de compilación de C++ en `src/main.cpp` | Cambió la versión de LLVM de MSYS2: avísale al autor con el mensaje completo. |
