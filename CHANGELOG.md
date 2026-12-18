# Changelog

Cambios visibles para quienes usan Guipper, separados del historial técnico de Git.
Cada cambio se anota primero en **Sin publicar** y se mueve a su versión al publicarla.
Las notas de GitHub Releases deben resumir la misma entrada. Las pruebas y sus
límites se registran por separado en `mds/PRUEBA_*.md`.

## Sin publicar

## [0.1.0-beta.10](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.10) — 2026-12-18

- El instalador Windows x64 incluye 288 shaders en IMPORT, entre ellos Transform, Kaleidoscope, Mix, Mirrorquad, Star Nest y Soul Torus. La beta.9 incluía solamente cuatro efectos y dos ejemplos.
- Hay un ZIP para agregar la misma biblioteca a beta.9 sin reinstalar. Se mantienen las rutas originales y las copias personales.
- Se corrigió la compilación de once variantes de generadores, entre ellos Tunel, P5D y ParticulasCubos.

## [0.1.0-beta.9](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.9) — 2026-12-18

- El instalador de Windows x64 incluye cuatro efectos en IMPORT. ASCII convierte la imagen en caracteres, Edges dibuja contornos de neón, Lighting3D agrega relieve y reflejos, y FeedbackLimitDisplace4 genera estelas con movimiento y tinte.
- F10 ofrece **Versiones en GitHub** cuando el canal de actualización no tiene notas para mostrar. Se mantiene la verificación de firmas para las descargas dentro de Guipper.
- Las copias personales de los shaders se conservan al instalar la nueva versión.

## [0.1.0-beta.8](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.8) — 2026-12-04

- Nuevo instalador Windows x64 generado en GitHub Actions con SDK y runtime verificados. Descarga manual; los canales automáticos conservan su versión publicada.
- Selector de señales NDI por nombre, búsqueda, persistencia y undo/redo; corregida la inicialización del nombre del emisor.
- CUE prepara apertura y aplicación de cambios progresivamente; IMPORT refresca el catálogo en segundo plano. Mejoras de actualización del grafo y detección de cambios en shaders.
- Las composiciones conservan el encuadre y recuperan una vista visible si todas las cajas quedaron fuera de pantalla. Fullscreen Linux solicita el modo real al sistema.

- Seguimiento de manos y cuerpo en Windows: el panel ya lista la cámara RGB integrada de la notebook además de Kinect, y funciona con Kinect Azure. La captura real de Seguimiento estaba compilada solo para Linux, así que en Windows el vínculo quedaba en "Captura no disponible en esta plataforma" y la lista de cámaras salía vacía. Ahora el proceso MediaPipe se lanza con `CreateProcess` sobre el mismo `worker.py` y el mismo protocolo, la cámara de PC se comparte con CAMARITA (un solo grabber por dispositivo, abierto y actualizado en el hilo de render) y el panel indica qué backend de Kinect está usando (`Azure Kinect` o `Kinect v2`), deshabilitando la fuente si el perfil apunta al que este equipo no puede abrir. El runtime se instala con `scripts\install_hand_tracking_windows.ps1` (Python 3.12, modelos verificados con SHA-256) en `%LOCALAPPDATA%\Guipper\hand-tracking`.

- Live output en Windows: el fullscreen abre en el monitor elegido, no en el principal. OF colocaba la ventana de salida dividiendo las coordenadas de pantalla por la escala del panel principal (150% en la notebook), así que la ventana caía sobre la pantalla 1 y el fullscreen la seguía; ahora se posiciona con GLFW sobre el monitor elegido, en fullscreen y en modo ventana, y la posición que se guarda ya está en coordenadas de pantalla. Con dos monitores del mismo modelo el monitor se resuelve por índice, no por nombre.

- Guardar y volver a abrir una composición cae ahora en el mismo archivo. El diálogo de guardado devuelve una ruta dentro del binario y lo escrito se reubica en el perfil del usuario, pero la sesión activa seguía apuntando a la ruta vieja: el load siguiente avisaba "File was not found" con el trabajo ya guardado en otro lado. Los grupos se escribían además en `data/data/groups` mientras la carga los buscaba en `data/groups`; ahora se guardan donde se leen y los grupos viejos siguen abriéndose desde su ubicación anterior. Un grupo sin archivo propio ya no cancela el guardado de toda la composición.

- Secuencia/galería por vista: `e` (o `/setactivecycle`, o el botón MIDI) arma el ciclo en la vista abierta, así que un boxgroup cicla sus propias cajas de a una: la activa y su cadena de entrada quedan encendidas y el resto se apaga. Sigue corriendo al navegar a otra pestaña, el slider de duración aparece en la vista armada y el diagnóstico indica qué vista está ciclando.

- Atajos para recorrer grupos hermanos, subir al padre, buscar y renombrar; indicadores diferenciados de vista en edición, caja seleccionada y salida del grupo/render principal. Ayuda ES/EN integrada.

- Buscador de grupos con rutas completas y menú contextual para abrir, localizar en el lienzo o renombrar grupos.

- Ruta de grupos separada de las pestañas de sus subgrupos, con memoria de página por grupo durante la sesión.

- Seleccionar una caja de grupo muestra automáticamente su pestaña. La barra y sus flechas se ajustan al espacio disponible antes del inspector de propiedades.

- Seleccionar una caja de grupo resalta su pestaña en cian, también dentro de grupos anidados y en selección múltiple.

- Pestañas de grupos con MAIN fijo, desplazamiento mediante flechas o rueda y nombres largos abreviados con ayuda contextual. Las zonas clickeables coinciden con la barra en grupos anidados; seleccionar el grupo actual conserva el zoom y el encuadre. El doble clic para renombrar identifica el grupo y los gestos sobre la barra no arrastran nodos del fondo.

## [0.1.0-beta.7](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.7) — 2026-09-18

- Random (Aleatorio) aparece siempre al final de la lista de transiciones, también en Favoritos. Los identificadores guardados y las selecciones de las composiciones mantienen su significado.
- Release Windows para probar la actualización desde beta.6.

## [0.1.0-beta.6](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.6) — 2026-09-18

- Primer instalador Windows x64, con actualizaciones verificadas mediante Ed25519 y canales Windows separados de Linux. La primera instalación Windows es manual; las siguientes se consultan desde F10.

- Tres transiciones que toman los colores de ambas composiciones: Eco cromático, Datamosh de paleta y Glitch espectral, con memoria de cuadros, análisis de sombras/medios/luces en GPU y control de intensidad.

- Corregido un cierre al cambiar el shader activo con NDI habilitado: la salida conserva su resolución aunque cambie el tamaño de las imágenes durante una transición.

## [0.1.0-beta.5](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.5) — 2026-09-18

### Novedades principales
- Nuevo catálogo de transiciones con familias, favoritos, aleatorio, sincronización al pulso y prueba aislada; panel plegable en SETTINGS.
- Transiciones entre composiciones completas, incluyendo FINAL, con correcciones de frames negros y continuidad al cargar XML.
- Tipografía Overpass y ajustes de alineación y filtrado para mejorar la legibilidad.
- Edición de texto unificada: selección, navegación por palabras, portapapeles y deshacer local; no incluye el editor de shaders.
- IMPORT responde mejor al abrir y buscar; abrir el panel ya no captura automáticamente el teclado en el buscador.
- CUE refleja los parámetros de imágenes y cámaras. Los rangos personalizados muestran su valor al arrastrar y la velocidad de automatización permite ajustes más finos.
- Carga por arrastre de composiciones con rutas antiguas o relativas corregida.
- Revisión compartida del curador mediante carpeta sincronizada, comentarios e historial de cambios.


### Correcciones
- Linux excluye correctamente el backend Core Audio de macOS durante la compilación.
- Gameboy Palette conserva la transparencia de entrada y la mezcla al ajustar la intensidad del efecto.
- FINAL conserva el alpha del fondo al superponer capas semitransparentes; el renderer ya no invalida los factores de mezcla separados.
- La preview de IMPORT usa imágenes de prueba solo en entradas de textura declaradas. El feedback interno queda separado, evitando que generadores sin inputs muestren accidentalmente la imagen de prueba.
- Cargar una sesión con `L` restaura los valores de los parámetros dentro de grupos, incluidos grupos anidados, sin conservar los valores aleatorios de inicialización.
- Los clics en IMPORT bloquean las cajas y controles que se ven detrás. El bloqueo se conserva hasta soltar los botones, incluso al cargar un shader o arrastrar fuera del panel.

### Mejoras
- Los filtros de curado incluyen «Mejorar» y «Pupper», combinables con búsqueda y carpeta.
- Curado permite marcar cada shader con «Mejorar shader» y «Preguntarle a Pupper», con marcas visibles en la lista y guardado inmediato.
- IMPORT unifica el encabezado del inspector, ajusta su altura al contenido y muestra pestañas con nombres cortos y cantidades. El curador experimenta en un borrador local y publica sus valores con «Guardar como default».
- LOAD importa los valores actuales de preview. Usuarios comunes pueden ajustar parámetros con RANDOM y RESET; RESET recupera los defaults guardados por el curador, sin sobrescribirlos.
- El inspector curado incluye RANDOM junto a RESET para aleatorizar y guardar los parámetros de la preview respetando sus rangos.
- IMPORT conserva la preview para todos los ítems, ajusta su recuadro a la imagen y agrega pestañas de carpetas. Curado permite filtrar por visibilidad para usuarios o por la marca de parámetros pendientes, combinado con la búsqueda.
- Curado incluye toda la biblioteca y permite marcar ítems para usuarios, anotar parámetros pendientes y asociar grupos XML con preview y carga conjunta. `run-user.sh` prueba solo la selección habilitada.
- IMPORT ordena por nombre visible en el idioma activo, también en Favoritos. En curado se puede editar el nombre desde el inspector; Enter o clic fuera guarda y Escape cancela.
- Avisos reutilizables abajo al centro para recuperación, guardado de composición y ajustes, errores y actualizaciones: hasta tres, cierre con ×, pausa al pasar el cursor y acciones de recuperación sin perder el snapshot al guardar.
- En curado, el shader seleccionado tiene un inspector de preview con sliders, booleanos, reset y ajustes guardados por shader en el perfil de prueba. Las filas de IMPORT son más compactas.
- IMPORT reúne detalles y vista previa en la zona inferior, mejora la legibilidad de la lista y agrega una barra de desplazamiento arrastrable, scroll de trackpad y navegación por páginas.
- IMPORT distingue biblioteca local de catálogo oficial y muestra la categoría derivada de la carpeta.
- La segunda entrada de la vista previa usa `img/preview1.webp`; la primera conserva el logo. Si la foto no está disponible, se usa la referencia incluida en el paquete.
- Navegador preparado para nombres, descripciones bilingües y etiquetas del catálogo oficial, conservando rutas y favoritos existentes.
- Descripción, entradas requeridas y distinción entre biblioteca oficial y copias personales en la selección.
- Vista previa enlazada a los nombres de las entradas declaradas y controles iniciales con valores definidos; navegador adaptado a ventanas pequeñas.
- Ejemplos de Getting Started accesibles en el navegador.

El paquete incluye los recursos internos y ejemplos autorizados. La biblioteca personal y las colecciones contribuidas no se redistribuyen; el catálogo oficial continúa vacío hasta completar la revisión de procedencia. La investigación de profundidad mediante webcam RGB queda pausada y no añade una función a esta beta. La publicación binaria de esta versión es para Linux; Windows/macOS requieren validación separada.

## [0.1.0-beta.4](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.4) — 2026-09-15

### Correcciones
- GitHub Actions: rutas del SDK aislado definidas en los pasos de Linux y Windows,
  evitando el error de validación de `runner.temp` en `defaults.run`.

### Mejoras
- Panel F10 alineado con los botones, colores y tipografía compartidos de Guipper.
- Acciones de actualización, preferencias y soporte agrupadas; se destaca la
  acción disponible y se muestra el estado actual del canal y la consulta diaria.
- Barra de progreso, mensajes completos con desplazamiento y distribución
  adaptable a ventanas pequeñas. Cierre con botón Esc y navegación con
  Page Up, Page Down, Home y End; se mantienen los atajos 1–9.

## [0.1.0-beta.3](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.3) — 2026-09-15

### Correcciones
- Combinar clic izquierdo y derecho, o hacer doble clic derecho, ya no aleatoriza
  los parámetros. La acción manual se activa con clic izquierdo en el botón RDM.

### Validación
- Actualización beta.2 → beta.3 comprobada contra el canal público.
- El usuario confirmó que la actualización y el fix funcionan en su equipo Linux.

## [0.1.0-beta.2](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.2) — 2026-09-15

### Correcciones
- Alt izquierdo, Alt derecho y Ctrl+Alt ya no abren el debug avanzado.
  Ctrl+D mantiene su función.

### Distribución
- Primera pre-release publicada con AppImage Linux x64 firmado y canal beta activo.
- Actualización beta.1 firmada → beta.2 comprobada con respaldo de la versión anterior.

## 0.1.0-beta.1 — candidato local, no publicado

### Base de la beta
- Datos personales separados de los recursos instalados y migración compatible.
- Guardado seguro, recuperación, diagnóstico voluntario y ejemplos iniciales.
- Panel F10 y actualización Linux con descarga, verificación de firma,
  cancelación e instalación explícita.

Existieron compilaciones beta.1 sin actualizador y un candidato posterior firmado
con actualizaciones habilitadas. Solo este último permite actualizar desde F10.
