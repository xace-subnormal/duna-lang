Versión de arreglos: los programas de la 0.14.1 compilan y funcionan igual. Conviene actualizar si un programa guarda diccionarios en structs.

### Compilador

- **Un diccionario dentro de un struct ya no corrompe la memoria.** Si un struct tenía un campo `[K: V]` y `V` era un struct o un enum de un módulo que se cargaba después (por ejemplo, `type Mundo { piezas: [int: piezas.Pieza] }` en el programa principal), el compilador calculaba mal el tamaño de las entradas. Cambiar o agregar claves daba valores sin sentido, sin ningún aviso. No hace falta cambiar los programas: basta con volver a compilarlos.
