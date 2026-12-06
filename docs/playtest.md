# Playtesting de Duna

Gracias por probar Duna. Lo que más sirve no es que todo funcione, sino saber
**dónde te confundiste, qué te sorprendió y qué rompiste**. No hay preguntas tontas:
si algo te costó, es un problema del lenguaje o de la documentación, no tuyo.

**Instalación:** en Linux, ver la sección «Instalación» del [README](../README.md);
en Windows, [WINDOWS.md](windows.md) (para los gráficos hace falta SDL3, que ya
está en la lista de `pacman` de esa guía); en Android, las dos apps de
[android/README.md](../android/README.md).

El lenguaje se escribe en inglés (`Screen`, `Keys`, `window`, `use graphics`,
`"left"`...); el tutorial y esta guía están en español. Los mensajes de error salen
en español si el sistema está en español, y si no, en inglés; con `--lang=es` o
`--lang=en` se elige a mano. Si el idioma que te sale no es el que esperabas, o un
mensaje se lee raro en alguno de los dos, anótalo. La referencia completa, para
consultar dudas, es [BIBLIA.md](../BIBLIA.md).

## Qué hacer

Unas 4 o 5 horas, en el orden que quieras:

1. **El tutorial** ([tutorial/README.md](../tutorial/README.md)), al menos hasta el
   capítulo 10. Haz los ejercicios **antes** de mirar las soluciones, y anota cuánto
   tardaste en cada uno.
2. **Un programa tuyo.** Algo pequeño que te interese: un juego en la terminal, un
   contador de palabras, una simulación, un chat... Sin seguir un ejemplo.
3. **Gráficos.** Lee el capítulo 14 del tutorial y juega:
   - `dunac run tutorial/ejemplos/atrapa.duna`: un juego mínimo (WASD, Esc sale).
   - `dunac run examples/bastion/bastion.duna`: Bastión, estilo Quake. WASD y
     ratón; clic o Ctrl dispara; espacio salta; shift corre; Esc pausa (y suelta
     el ratón); R empieza de nuevo; X, en pausa, sale. Llega al portal de la
     cripta. Arriba a la izquierda dice cuántos cuadros por segundo (cps) va.
   - `dunac run examples/sandstorm/cubos.duna`: 400 cubos que flotan en un agua
     transparente, dibujados por la tarjeta gráfica. WASD se mueve, las flechas
     giran. Arriba dice los cps.
   - Después, hazle un cambio a Atrapa o a Bastión (otra velocidad, otro color,
     una caja más en `nivel.duna`) o escribe tu propio programa con ventana.
4. **Intenta romperlo.** Programas raros, valores extremos, errores a propósito,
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

Abre un *issue* en el repositorio de GitHub (uno por problema), o mándalo como te
lo haya pedido quien te invitó. Lo ideal es el programa más corto que lo reproduce. Copia esto:

```
Qué hice:      (el comando, por ejemplo dunac run prueba.duna)
Qué esperaba:
Qué pasó:      (la salida completa, copiada)
Programa:      (el .duna, o adjúntalo)
Sistema:       Linux (cuál), Windows 10/11 (y qué terminal), o el teléfono
               y su versión de Android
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
6. Con gráficos: ¿te resultó natural que la pantalla sea un dato que escribe un
   proceso (en vez de llamar a funciones de dibujo)? ¿Qué te faltó para hacer el
   juego que te gustaría?
7. Del 1 al 10, ¿qué tan probable es que lo vuelvas a usar? ¿Por qué?

## Android en particular

Con las dos apps instaladas (el ejecutor «Duna» y «Duna IDE»):

- En el IDE: crea un proyecto, escribe un programa y córrelo con ▶. ¿Se entienden
  los errores que marca mientras escribes (subrayado, el punto rojo y la barra de
  abajo)? ¿Se puede escribir código cómodo con el teclado del teléfono y la barra
  de símbolos?
- El tutorial dentro del IDE (☰ → Tutorial): ¿se lee bien en el teléfono? Prueba
  el botón «▶ Probar» en varios capítulos.
- «Copiar un ejemplo…» → `bastion_gpu`, y córrelo: los controles en pantalla
  (palanca a la izquierda, arrastrar a la derecha para mirar, botones de disparo,
  salto y pausa). ¿Se juega bien? ¿Cuántos cps marca?
- El modo «rápido» y el «optimizado» (el botón de arriba): cuánto tarda en
  arrancar cada uno y si se nota la diferencia al jugar.
- Anota el modelo del teléfono y la versión de Android.

## Windows en particular

Duna se hizo en Linux y el port a Windows es nuevo, así que esto también cuenta.
**Los gráficos en Windows no se probaron nunca** (ni siquiera en una máquina
virtual): lo que pase ahí es lo más valioso de este playtest.

- Si la ventana abre. Si no, copia el mensaje completo.
- Si se ve nítida y del tamaño correcto, y qué pasa al agrandarla, achicarla o
  pasarla a otro monitor.
- En Bastión: los cps que marca, si el ratón gira bien y si al pausar (Esc) lo
  suelta. Y si se siente bien de jugar: muy fácil, muy difícil, mareador.
- Si `examples/sandstorm/cubos.duna` abre y se ve como debería: cubos de ladrillo
  sobre un piso verde y un cielo azul. Si falla, copia el mensaje completo, y
  también cuál es tu tarjeta gráfica.
- Si las teclas responden igual en tu distribución de teclado: con
  `dunac run examples/ventana.duna`, cada tecla que pulsas se muestra en la
  terminal; prueba la ñ y los signos.

Y en la terminal, sin ventana:

- Que el teclado (`examples/pong.duna`, capítulo 11) responda bien, flechas
  incluidas, en la Terminal de Windows o PowerShell.
- Que leer líneas de la consola (escribir y terminar con Ctrl-Z y Enter) funcione,
  con tildes y ñ.
- Que los programas con `tick` no vayan a tirones.
- Cualquier diferencia con lo que dice el tutorial.

`dunac run --live` (recarga en caliente, capítulo 14) todavía no funciona en
Windows: es esperable que diga eso.
