# Playtesting de Duna

Gracias por probar Duna. Lo que más sirve no es que todo funcione, sino saber
**dónde te confundiste, qué te sorprendió y qué rompiste**. No hay preguntas tontas:
si algo te costó, es un problema del lenguaje o de la documentación, no tuyo.

Instalación en Windows: [WINDOWS.md](WINDOWS.md).

## Qué hacer

Unas 3 o 4 horas, en el orden que quieras:

1. **El tutorial** ([tutorial/README.md](tutorial/README.md)), al menos hasta el
   capítulo 10. Haz los ejercicios **antes** de mirar las soluciones, y anota cuánto
   tardaste en cada uno.
2. **Un programa tuyo.** Algo pequeño que te interese: un juego en la terminal, un
   contador de palabras, una simulación, un chat... Sin seguir un ejemplo.
3. **Intenta romperlo.** Programas raros, valores extremos, errores a propósito,
   archivos enormes, muchos procesos. Si `dunac` se cuelga, se cae o dice algo
   incomprensible, es oro.

## Qué anotar

Mientras programas, deja un archivo de notas abierto y escribe en el momento, aunque
sea una línea:

- 🤔 **Confusión:** «no entendí por qué `X` necesita `update` y no `write`».
- 😖 **Mensaje de error malo:** pega el código y el mensaje, y di qué esperabas.
- 💥 **Fallo:** `dunac` o el programa se cae, se cuelga o da un resultado incorrecto.
- 🧱 **Me faltó algo:** «quise hacer X y no encontré cómo».
- ✨ **Me gustó:** también sirve saber qué conservar.

## Cómo reportar un fallo

Lo ideal es el programa más corto que lo reproduce. Copia esto:

```
Qué hice:      (el comando, por ejemplo dunac run prueba.duna)
Qué esperaba:
Qué pasó:      (la salida completa, copiada)
Programa:      (el .duna, o adjúntalo)
Sistema:       Windows 10/11, terminal (PowerShell, Terminal de Windows, MSYS2)
```

## Preguntas para el final

Cuando termines, responde en pocas líneas:

1. ¿Qué fue lo más difícil de entender? ¿Lo entendiste al final?
2. ¿Los procesos, `changed`/`each`/`when` y las arenas te parecieron naturales o
   forzados? ¿Qué cambiarías?
3. ¿Hubo algún mensaje de error que te ayudara de verdad? ¿Y alguno que te hiciera
   perder tiempo?
4. ¿Echaste de menos los bucles (`for`, `while`)? ¿Las tuberías los reemplazaron
   bien?
5. ¿Para qué tipo de programa usarías Duna? ¿Para cuál nunca?
6. Del 1 al 10, ¿qué tan probable es que lo vuelvas a usar? ¿Por qué?

## Windows en particular

Duna se hizo en Linux y el port a Windows es nuevo, así que esto también cuenta:

- Que el teclado (`examples/pong.duna`, capítulo 11) responda bien, flechas
  incluidas, en la Terminal de Windows o PowerShell.
- Que leer líneas de la consola (escribir y terminar con Ctrl-Z y Enter) funcione,
  con tildes y ñ.
- Que los programas con `tick` no vayan a tirones.
- Cualquier diferencia con lo que dice el tutorial.
