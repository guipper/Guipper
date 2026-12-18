## Recuperar los shaders de IMPORT

La beta.9 omitía la biblioteca habitual al preparar el instalador. Esta versión incluye **288 shaders** además de los dos ejemplos de inicio. Hay dos formas de obtenerlos. Elegí una sola.

### Instalar Guipper beta.10

Guardá tu trabajo, cerrá Guipper y ejecutá **Guipper-0.1.0-beta.10-windows-x64.exe**. No hace falta quitar la versión anterior. Abrí la nueva desde Inicio y verificá la versión con F10. Guipper conserva tus preferencias, composiciones y shaders personales.

### Seguir con beta.9

1. Cerrá Guipper y extraé **Guipper-0.1.0-beta.10-shaders.zip**.
2. Presioná **Win + R**, pegá `%LOCALAPPDATA%\Guipper\data` y pulsá Enter.
3. Copiá ahí la carpeta **shaders** que extrajiste. Combiná las carpetas y elegí **Omitir** si Windows te pregunta por archivos existentes.
4. Volvé a abrir Guipper. El archivo de Transform debe quedar en `%LOCALAPPDATA%\Guipper\data\shaders\imageprocessing\transform.frag`.

### Probar la biblioteca

Abrí **IMPORT** con **4** y buscá `transform`. Conectale una imagen para probar escala, rotación y desplazamiento. También podés buscar `mixdisplace`, `kaleidoscope`, `mirrorquad`, `starnest` y `soul_torus`. Volvé a abrir las composiciones que usaban esos archivos desde su copia original.

Se incluyen 140 generadores, 103 efectos de imagen, 41 mezcladores y cuatro contribuciones. Se mantienen los nombres originales. Quedan fuera los archivos personales, las variantes experimentales y las contribuciones pendientes de revisión.

Se corrigió la compilación de once generadores. La publicación incluye las sumas SHA256 del instalador y del ZIP. La instalación y la desinstalación se comprueban en Windows Server 2022. El render con una GPU de Windows queda pendiente. La descarga es manual y Windows puede mostrar SmartScreen porque el instalador no tiene firma Authenticode.
