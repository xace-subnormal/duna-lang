Versión de arreglos: los programas de la 0.14.0 compilan y funcionan igual.

### Ventana

- **La ventana se repinta al cambiar de tamaño.** Si la imagen estaba quieta (el programa no volvía a escribir `Screen` ni `Drawing`), al achicar y agrandar la ventana lo que se había perdido no volvía. Ahora se repite el último cuadro cuando la ventana cambia de tamaño, se descubre o se restaura, tanto dibujando por píxeles como con la GPU.

### Editores

- **Kate** (y KWrite, KDevelop): resaltado de sintaxis en `editors/kate/duna.xml` y configuración de `dunac lsp` en `editors/kate/lspclient.json`. Cómo instalarlos, en BIBLIA.md.
