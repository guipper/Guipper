# Guipper 0.1.0-beta.10 para Windows x64

[Publicación](https://github.com/guipper/Guipper/releases/tag/v0.1.0-beta.10)
desde `e2c5eca1fac90e17f2b99cadaaab64bd746b5dd5`.
[Compilación de Windows](https://github.com/guipper/Guipper/actions/runs/50222105435)
y [pruebas generales](https://github.com/guipper/Guipper/actions/runs/50222105404).

## Problema reproducido

Con los recursos de beta.9 y un perfil vacío, IMPORT encontró cuatro efectos
y dos ejemplos. Faltaba `shaders/imageprocessing/transform.frag`. El archivo
estaba en el repositorio, pero faltaba en la lista de distribución.

## Pruebas

- En Windows Server 2022 pasaron el empaquetado, la instalación, el cotejo
  de los 384 archivos y la desinstalación.
- En Linux se probó el escáner de IMPORT y la inicialización del perfil
  con una instalación nueva, una actualización desde beta.9 y una copia
  de la carpeta del ZIP a beta.9 omitiendo los archivos existentes. En los
  tres casos aparecieron 288 shaders y dos ejemplos. Transform apareció
  exactamente una vez. Las pruebas de actualización y copia conservaron
  la composición, las preferencias y una edición personal de Edges.
- El parser y la compilación y enlace OpenGL de los 288 shaders pasaron
  con NVIDIA RTX 4050 y Mesa llvmpipe en Linux. Las pruebas de render en
  nodo y preview de IMPORT pasaron para Transform, Mirrorquad, Kaleidoscope,
  Mix, AllBlendingModesInOneShader, SolidColor, Soul Torus y Tunel.
- Los dos archivos se descargaron sin credenciales. Sus hashes coincidieron
  con GitHub y SHA256SUMS.txt. Los 288 shaders y los dos documentos del ZIP
  publicado coincidieron byte a byte con los usados en las pruebas.

El instalador pesa 8 550 424 bytes y el ZIP 314 277 bytes.
[Sumas SHA256](https://github.com/guipper/Guipper/releases/download/v0.1.0-beta.10/SHA256SUMS.txt).

La biblioteca conserva los nombres de archivo y las carpetas. Se excluyeron
experimentos, shaders con errores de compilación pendientes, copias privadas
y contribuciones sin permisos de distribución claros. La validación gráfica
en Windows, la sesión prolongada y los equipos externos quedan pendientes.
La instalación es manual y el canal automático permanece intacto.
