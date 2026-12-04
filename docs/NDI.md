# NDI: prueba local y conexión entre equipos

En Linux, el addon actual carga `/usr/local/lib/libndi.so`. El runtime se obtiene
del [SDK oficial](https://ndi.video/for-developers/ndi-sdk/). Guipper debe reiniciarse
después de instalarlo; una instancia que arrancó sin biblioteca no la recarga.
El emisor se anuncia como `Guipper`, acompañado por el nombre del equipo.

## Prueba local breve

`tests/run_ndi_loopback.py` usa un perfil temporal y un proceso independiente
compilado con el SDK. Envía un patrón desde `ofApp::sendNDIOutput`, lo recibe y
retransmite en ese proceso, y comprueba el FBO de una caja `JPbox_ndi` real.
Verifica descubrimiento, colores, orientación, movimiento y el cambio del FBO
de origen conservando el tamaño anunciado. No abre ni guarda composiciones
personales. La captura dura cuatro segundos después del primer cuadro válido.

Con `NDI_SDK_DIR` apuntando al SDK extraído:

```sh
c++ -std=c++17 tests/ndi_loopback_peer.cpp -I"$NDI_SDK_DIR/include" \
  -L"$NDI_SDK_DIR/lib/x86_64-linux-gnu" \
  -Wl,-rpath,"$NDI_SDK_DIR/lib/x86_64-linux-gnu" \
  -lndi -pthread -o /tmp/guipper-ndi-peer
python3 tests/run_ndi_loopback.py --peer /tmp/guipper-ndi-peer
```

Requiere un contexto OpenGL y la biblioteca FMOD en la ruta de carga, como
cualquier prueba nativa de Guipper. Los informes quedan en `dist/ndi-test`.
La prueba local no valida el rendimiento de la red ni la recepción en macOS.

Validación Linux del 2026-12-04: runtime 6.4.0.2, NVIDIA RTX 4050; 217 cuadros
recibidos con colores y orientación correctos, ambos estados del patrón animado
y 106 cuadros después de cambiar el tamaño del FBO de origen. Resultado: PASS.

## Dos Guipper, una salida

1. Instalar el runtime compatible en ambos equipos y reiniciar Guipper.
2. Conectar ambos a la misma red, preferentemente por Ethernet gigabit.
3. En el emisor, activar `SETTINGS → NDI Output` y elegir la salida de la composición.
4. En el receptor, pulsar `n`, abrir **Señal NDI** y elegir el nombre del otro
   equipo. **Actualizar** vuelve a buscar señales. Conectar la caja al mezclador
   o shader. El clic derecho en el selector retrocede a la señal anterior.
5. Enviar la mezcla final por HDMI al proyector. Evitar devolver esa mezcla al
   emisor si este la incorpora de nuevo, porque se formaría una realimentación.

En Mac, [NDI Video Monitor](https://docs.ndi.video/all/using-ndi/ndi-tools/ndi-tools-for-mac/video-monitor)
permite comprobar la señal independientemente de Guipper. Sigue pendiente la
validación entre Linux y la Mac real, incluyendo red, reconexión y carga de visuales.

La fuente elegida se guarda por nombre. Si deja de estar disponible, la caja
espera esa misma señal. **Sin selección** detiene la recepción. El antiguo slot
`reciever` se conserva oculto para cargar composiciones anteriores; su índice
se convierte a nombre al encontrar los emisores. El selector admite flechas,
Enter y Esc; los cambios participan de undo/redo y de CUE.
