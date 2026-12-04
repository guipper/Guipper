# Rendimiento de CUE e IMPORT

La optimización conserva la resolución de render, el orden del grafo, las
animaciones, el feedback y la cadencia previa de las miniaturas. No aplica una
reducción automática de calidad.

## Medición

`GUIPPER_PROFILE_REPORT=/ruta/absoluta/informe.json` activa una traza acotada y
escribe el informe al cerrar normalmente Guipper. Sin esta variable ni
`GUIPPER_PROFILE`, los nuevos temporizadores no registran muestras.

El informe contiene CPU de update/draw/grafo, eventos de apertura/cierre,
preparación y liberación de CUE, biblioteca IMPORT, recuperación, planificación
y conexiones. Incluye p50/p95/p99, máximo, media y muestras superiores a
33 y 100 ms; en `frame.interval` estas últimas cuentan cuadros. Los percentiles
usan las últimas 32768 muestras de cada métrica;
conteos, media y máximo abarcan toda la medición. Hay un máximo de 96 métricas.

`frame.interval` mide tiempo entre comienzos de update, incluyendo callbacks,
draw y la espera del bucle. No es una medición de latencia del monitor. Los
eventos y las muestras llevan número de cuadro y tiempo monotónico para examinar
también los cuadros posteriores al clic.

Cuando el contexto soporta timer queries se registran `gpu.graph` y `gpu.draw`.
Solo se leen resultados disponibles; si se agota la cola se descarta la muestra.
No hay `glFinish` ni esperas de GPU en el perfilador. El informe identifica
explícitamente el modo CPU cuando no está disponible la medición GPU. La
implementación actual usa ese modo en macOS y OpenGL ES.

## Benchmark reproducible

Compilar antes y después desde la misma revisión base, con el mismo compilador
y perfilador. Ejecutar secuencialmente, sin otra instancia de Guipper, compilación
o carga GPU concurrente. Mantener la misma GPU, alimentación y configuración.

```sh
python3 tests/run_performance.py --binary /ruta/baseline/Guipper --output /tmp/perf-before
python3 tests/run_performance.py --binary /ruta/optimized/Guipper --output /tmp/perf-after
python3 tests/summarize_performance.py --before /tmp/perf-before --after /tmp/perf-after --output /tmp/perf-comparison
```

El script copia recursos y ejecutable, crea un perfil temporal y no consulta ni
modifica las composiciones o preferencias personales. En Linux, configurar
`LD_LIBRARY_PATH` si FMOD no está junto al ejecutable. Para NVIDIA PRIME usar las
mismas variables `__NV_PRIME_RENDER_OFFLOAD=1` y
`__GLX_VENDOR_LIBRARY_NAME=nvidia` en ambas ejecuciones.

El protocolo completo usa 1080p/60 FPS, 30 segundos de calentamiento y tres
mediciones de cinco minutos por escenario: 50 y 100 cajas sintéticas conectadas,
Disregula GIP y GI2P. Cada medición hace 30 aperturas/cierres de IMPORT y CUE,
alternando teclado y botones. Los eventos pasan por los handlers reales. Se
guardan hash del ejecutable, configuración, logs y JSON por ejecución.

`--scene`, `--seconds`, `--warmup` y `--repeat` permiten una prueba breve. El
manifiesto la identifica como protocolo incompleto. `--actions idle` sirve para
comparar la misma composición sin alternar paneles. Una compilación o un smoke
test no demuestran estabilidad durante una sesión completa.

El comparador verifica informes, duración, resolución, contexto gráfico y
eventos reales de las cuatro escenas. Publica todas las repeticiones y la
mediana y rango de sus percentiles; distingue el callback de los tres cuadros
posteriores. Los intervalos cercanos son asociaciones temporales, no pruebas
de causalidad. Un protocolo incompleto no obtiene aprobación. Las pruebas del
comparador se ejecutan con `python3 tests/performance_summary_tests.py`.

## Ciclo de vida

CUE aparece como **Preparando CUE**. Durante ese estado no permite editar ni
aplicar el borrador. Se puede cerrar en cualquier momento; la salida continúa.
La preparación y liberación se reparten con un presupuesto cooperativo de 2 ms
por cuadro. Una asignación o llamada individual del driver puede excederlo.
La copia lógica inicial también tiene un costo medido (`cue.snapshot`), que
puede crecer en dibujos PAINT muy grandes.

Los grupos se clonan desde memoria y los programas enlazados se reutilizan;
texturas y estado de feedback del borrador son independientes. Cerrar retira
inmediatamente el borrador del render y las referencias del inspector; las
fuentes que implementan desactivación liberan su participación en captura en
ese momento. Los demás recursos se cierran al procesar la liberación diferida
en el hilo de render. Cambiar de escena invalida la preparación anterior.
Aplicar prepara también por etapas la escena saliente, reutilizando programas
ya enlazados y sin recargar los XML de grupos. Mientras muestra **Preparando
cambio**, la salida continúa y se puede cancelar cerrando CUE. El cambio de
parámetros se publica al terminar; el siguiente borrador se prepara por etapas.
La escena saliente se libera progresivamente al terminar la transición. El
commit de parámetros/custom state y las reconstrucciones internas tras ediciones
estructurales todavía tienen un costo síncrono; una llamada individual del
driver puede superar el presupuesto cooperativo.

IMPORT muestra su último catálogo y lo actualiza en un worker. Las solicitudes
se agrupan; resultados de generaciones anteriores se descartan. Conserva
búsqueda, scroll, selección, carpetas y previsualización. La primera apertura
muestra carga hasta recibir el catálogo. Seleccionar una nueva previsualización
todavía puede compilar recursos GL; se mide como una operación distinta del
toggle. Al ocultarse, la previsualización deja de renderizar y solicita
desactivar sus fuentes de captura. Las fuentes que no implementan desactivación
individual liberan sus recursos cuando se retira la previsualización.

La detección de cambios de shaders comparte consultas por ruta cada 250 ms.
Guardar desde el editor despierta al worker. Recargar sigue ocurriendo en render
y conserva el último programa válido ante errores. El alcance del autoreload
permanece en las cajas del nivel principal, igual que antes.

## Comprobaciones

Las pruebas unitarias incluyen percentiles/memoria acotada, concurrencia del
perfilador, catálogo/caché, cancelación de scans, generación del watcher e
igualdad de índices frente a los recorridos anteriores.

Las regresiones gráficas cubren cancelación y reapertura de CUE, aislamiento de
parámetros y FBO, programas compartidos, grupos anidados sin guardar, capturas,
importación, XML, alpha, Disregula y continuidad del feedback. Ejecutarlas en
perfiles temporales. Windows y macOS requieren compilación y validación nativa;
los resultados Linux no las sustituyen. NDI requiere su runtime y se informa
separadamente cuando no está instalado.
