# Guipper 0.1.0-beta.9 para Windows x64

[Publicación de GitHub](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.9)
desde `4e529307d0fa456918e966e1ce59aceadf6d60c6`.

- [Compilación e instalación en Windows](https://github.com/guipper/Guipper/actions/runs/50215335054)
- [Pruebas generales](https://github.com/guipper/Guipper/actions/runs/50215335053)
- [Informe del instalador](https://github.com/guipper/Guipper/releases/download/v0.1.0-beta.9/windows-package-test.json)

El instalador `Guipper-0.1.0-beta.9-windows-x64.exe` ocupa 8 425 168 bytes.
La descarga pública sin credenciales coincide con SHA256SUMS.txt y el digest
de GitHub. SHA256 `cb21b60e3e39376219972a5fbcbee836e38593cd87fa73070d799496b152af21`.

## Comprobaciones

- Windows Server 2022 compiló Release x64 y superó las pruebas de empaquetado.
  El instalador se ejecutó en una carpeta temporal. Los 100 archivos del
  paquete coincidieron con el contenido preparado y la desinstalación terminó
  correctamente.
- En Linux pasaron 22 pruebas de distribución y las pruebas de la política de
  actualizaciones y del catálogo de IMPORT.
- En un perfil aislado de Linux se prepararon los recursos de ambas versiones
  a partir del tag beta.8 y del commit beta.9. AppPaths inicializó el perfil
  y el escáner real de IMPORT encontró una vez cada efecto incluido
  (`asciishader`, `edges`, `lighting3D` y `feedbacklimitdisplace4`).
  Al alternar de beta.8 a beta.9 y repetir el ciclo se conservaron la
  composición de prueba, las preferencias y los shaders personalizados.

## Canal y alcance

Al publicar, el canal firmado de Windows Beta ofrecía beta.7. Se verificó la
firma de ese instalador con la clave pública de beta.8. La publicación de
beta.9 es manual y conserva la validación de firma dentro de Guipper.
F10 ofrece un enlace a las versiones de GitHub si no hay notas de actualización.

El instalador no tiene firma Authenticode. Quedan pendientes el arranque
gráfico, la interfaz de F10, la GPU, el audio, las cámaras, MIDI y NDI en
un equipo Windows de uso final.
