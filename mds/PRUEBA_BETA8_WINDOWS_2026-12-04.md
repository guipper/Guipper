# Beta.8 Windows x64 — 2026-12-04

[Release publicada](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.8)
desde `f5b84428ee735712b96b43396be0ef73a8f16618`.
[Compilación y comprobaciones](https://github.com/guipper/Guipper/actions/runs/47450800713).

Instalador: `Guipper-0.1.0-beta.8-windows-x64.exe` (8 422 273 bytes).
SHA256: `8c6c4f43d130ced4b0a7a6d9072c2f92fbcef5440e9ede61f69898e809438e82`.

## Comprobado

- SDK openFrameworks 0.12.1, addons y WinSparkle descargados con SHA256 fijado.
- Runtime app-local y avisos recuperados de beta.7 y contrastados individualmente
  con el manifiesto Windows existente.
- Compilación Release x64 en Windows Server 2022, Visual Studio 2022 y MSVC
  14.44.35207.
- Suite Python de empaquetado ejecutada correctamente en Windows.
- Dependencias normales y diferidas comprobadas con dumpbin antes del staging.
- Instalación silenciosa, comparación de los 96 archivos del payload y
  desinstalación: PASS. Esta prueba no inicia la aplicación gráfica.
- Publicación como prerelease y descarga anónima del instalador con SHA256
  idéntico al publicado.

## Límites

GPU/render, audio/MIDI, cámaras y NDI entre equipos no se validaron en Windows.
La comprobación de instalación se realizó en el runner con herramientas de
desarrollo, no en una máquina limpia de uso final. No se anuncia aceptación
para una sesión en vivo. El runtime NDI 6 se instala por separado.

El instalador no tiene Authenticode ni firma Ed25519 de actualización. La
descarga es manual; los canales automáticos existentes permanecen sin cambios.
No se empaquetaron composiciones personales ni recursos fuera de la allowlist.

Las pruebas detectaron dos supuestos exclusivos de Unix en sus fixtures:
saltos de línea de zsync y comparación de rutas temporales cortas de Windows.
Se corrigieron antes de compilar. La suite de CI Linux requiere además Pango y
pugixml; se agregaron esos paquetes a su preparación.
