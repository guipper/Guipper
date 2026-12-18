## Actualizar desde beta.8

1. Guardá tu composición y cerrá Guipper.
2. Descargá **Guipper-0.1.0-beta.9-windows-x64.exe** en los archivos de esta publicación y ejecutalo. No hace falta desinstalar la versión anterior.
3. Abrí Guipper desde Inicio y comprobá en **F10** que diga **0.1.0-beta.9**. Si tenías un acceso directo a beta.8, puede seguir abriendo la versión anterior.

Las versiones se instalan en carpetas separadas y comparten el perfil. El instalador conserva las composiciones, las preferencias y los shaders personalizados. Si ya tenías una copia personal con el mismo nombre, Guipper seguirá usando tu copia.

## Cuatro efectos para probar en vivo

Abrí **IMPORT** con **4**, buscá el nombre del efecto y conectale una imagen, una cámara o la salida de otra caja.

- **asciishader** convierte la imagen en caracteres. Ajustá tamaño, contraste, trazo y color.
- **edges** dibuja contornos de neón con grosor, sensibilidad y halo regulables.
- **lighting3D** agrega relieve, reflejos metálicos, luz en movimiento y cromo líquido.
- **feedbacklimitdisplace4** genera estelas con rotación, deformación y tinte independiente.

Usá `amount` en ASCII o `effect_mix` en los otros tres para mezclar con la imagen original. Los controles funcionan con las asignaciones habituales de Guipper.

## Actualizaciones y verificación

Esta publicación incluye un instalador manual. F10 consulta un canal firmado independiente de la lista de GitHub. Desde beta.9, si no hay notas de una actualización, **F10 → Versiones en GitHub** abre esa lista.

El proceso de publicación comprueba la instalación, el contenido instalado y la desinstalación en Windows Server 2022. Se adjuntan el informe y `SHA256SUMS.txt`. El instalador carece de firma Authenticode y Windows puede mostrar SmartScreen.

Quedan pendientes las pruebas en Windows con GPU, audio, cámaras, MIDI y NDI entre equipos. Para usar NDI se requiere el [runtime NDI 6](https://ndi.link/NDIRedistV6) por separado.
