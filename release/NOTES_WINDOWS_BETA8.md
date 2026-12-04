Instalador Windows x64 con los últimos cambios de Guipper.

## Descargar y usar

1. Descargar **Guipper-0.1.0-beta.8-windows-x64.exe** desde los archivos de esta release y ejecutarlo. Incluye los recursos internos, ejemplos y DLLs de Guipper; no requiere Visual Studio.
2. Para enviar o recibir NDI, instalar también el [runtime oficial NDI 6](https://ndi.link/NDIRedistV6) y reiniciar Guipper.
3. Para trabajar entre dos computadoras, conectarlas a los puertos LAN del mismo router Gigabit. Activar **SETTINGS → NDI Output** en el emisor; en el receptor, crear una caja con **n** y elegir el equipo en **Señal NDI**.

## Cambios

- Selector NDI por nombre, búsqueda de señales y selección guardada en la composición.
- Preparación progresiva de CUE al abrirlo y al aplicar cambios; IMPORT actualiza su catálogo en segundo plano.
- Mejoras en actualización del grafo y observación de cambios de shaders.
- Recuperación del encuadre cuando una composición abre con todas las cajas fuera de la vista.
- Correcciones de guardado, navegación de grupos y salida a monitores incluidas desde la beta anterior.

## Validación y alcance

Compilado Release x64 en Windows Server 2022 con Visual Studio 2022 y openFrameworks 0.12.1. Se verifican dependencias, hashes, pruebas de empaquetado, instalación, contenido instalado y desinstalación.

Las pruebas gráficas con GPU real, la recepción NDI en Windows y audio/MIDI externos quedan pendientes. Esta es una **beta para prueba**, no una certificación para una sesión en vivo. El instalador no tiene firma Authenticode; Windows puede mostrar SmartScreen. Se publica SHA256 para verificar la descarga.

Esta descarga es manual: no modifica los canales de actualización automática existentes. No incluye composiciones personales ni colecciones de shaders externas al catálogo autorizado. Las versiones se instalan en carpetas separadas y conservan los datos del usuario.
