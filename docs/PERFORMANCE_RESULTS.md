# Validación de rendimiento — Linux, 4 de diciembre de 2026

Implementación compilada en Release con GCC 15.2, openFrameworks 0.12.1 y NVIDIA RTX 4050 (driver 580.196.07), a 1920×1080 y objetivo de 60 FPS.

La referencia completó 12 ejecuciones. La tanda optimizada se detuvo a pedido del usuario después de 7 ejecuciones completas; el protocolo prolongado queda incompleto. El usuario realizará la prueba interactiva. No se declara validación completa del rendimiento.

## Escenarios con tres repeticiones completas

Cada repetición tuvo 30 s de calentamiento y 300 s de medición. Los percentiles de la tabla son medianas entre repeticiones; los contadores suman las tres.

| Escena | p95 antes / después (ms) | p99 antes / después (ms) | Cuadros >100 ms antes / después |
|---|---:|---:|---:|
| synthetic50 | 26.00 / 18.84 | 27.10 / 20.79 | 23 / 0 |
| synthetic100 | 25.34 / 24.43 | 31.34 / 28.10 | 8 / 0 |

La primera repetición optimizada de 100 cajas tuvo p99 de 39,30 ms; las siguientes, 27,05 y 28,10 ms. El episodio se concentró en draw con IMPORT/CUE ya abiertos, no en preparación o liberación. No se identificó su causa definitiva y no se descartó esa ejecución. El p95 sigue superando 16,67 ms: no se prometen 60 FPS estables.

## Corrección funcional

- Ocho suites C++ aprobadas: parser, historial, medios, transiciones, perfilador, watcher, índices y catálogo.
- Catorce pruebas del comparador aprobadas.
- Regresiones nativas aprobadas de CUE, importación, defaults/RESET, carpetas personalizadas, revisión, nombres, scroll, XML, fades, alfa y Disregula.
- Prueba gráfica determinista: once pares RGBA exactamente iguales, diferencia máxima cero; secuencia de feedback idéntica.
- La corrección final de representación del reloj de archivos para libc++ se recompiló y pasó las pruebas del catálogo.
- La prueba transition_catalog quedó sin aprobar por falta del runtime NDI. Windows/macOS y validación física de NDI siguen pendientes.

Los informes, logs, hashes y notas completas están respaldados localmente en `backups/performance-2026-12-04` dentro del workspace de ChatGPT. El protocolo y las limitaciones de preparación cooperativa están en [PERFORMANCE.md](PERFORMANCE.md).

## Corrección posterior de Aplicar CUE

Las mediciones anteriores corresponden a la versión previa a esta corrección. Aplicar prepara la escena saliente y el siguiente borrador progresivamente, sin recompilar shaders. La regresión corta `cue_media` pasó: cancelación antes del commit, publicación de parámetros, grupos anidados sin XML y shaders multipaso sin archivos de origen. No se repitió la medición prolongada; la comprobación interactiva queda a cargo del usuario.
