Más cálculos usan todos los núcleos, Duna se instala con un comando y se puede probar en el navegador.

Los programas de la 0.14.3 funcionan igual, sin cambiar nada.

### Paralelismo

- **Pocos elementos caros también se reparten.** Si calcular cada elemento de un `map` lleva un bucle (otra tubería, un `fold` o una función que los tenga), se reparte desde tantos elementos como hilos: `range(48) |> map(h => simular(h))` usa todos los núcleos. Antes hacían falta miles de elementos.
- **Los resultados con slices o textos también se reparten**: `[]float`, `string` o un struct con un slice. Siguen en un solo hilo los `map` que dan enums y los que se asignan directo a un dato con elementos así.
- El resultado es el mismo con cualquier cantidad de hilos.

### Instalar

- **Con un comando**, sin permisos de administrador. Repetirlo actualiza Duna.
  - Linux (x86_64): `curl -fsSL https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.sh | sh`
  - Windows 10 y 11, en PowerShell: `irm https://raw.githubusercontent.com/xace-subnormal/duna-lang/main/install.ps1 | iex`

### En el navegador

- **[La página de Duna](https://xace-subnormal.github.io/duna-lang/)** trae el compilador de verdad, en WebAssembly: errores mientras se escribe, ejemplos en 2D y 3D, y cambios que se ven sin reiniciar el programa.
