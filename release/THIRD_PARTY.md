# Distribution notices

Guipper source and the original Getting Started examples: MIT; see LICENSE.txt.
Core runtime resources are enumerated and hash-checked in ASSETS.json.
Overpass Regular and SemiBold: SIL Open Font License 1.1; see licenses/OFL-Overpass.txt.
Montserrat Regular and Medium: SIL Open Font License 1.1; see licenses/OFL-Montserrat.txt.

The SDK dependency tree is pinned in dependencies.lock.json. openFrameworks,
ofxOsc, ofxMidi, ofxNDI, Spout and their transitive libraries retain their own
licenses. A binary release must include the corresponding SDK notices.

NDI runtime is not included by the asset staging script. Its installation and
redistribution requirements must be validated separately for each platform.
Microsoft fonts, personal media and compositions are excluded.

## Classic Guipper shaders

The installer and shader pack carry the same 288 standalone effects,
generators and mixers. The original paths and inline credits are preserved.
The installer lists each path, SHA256, license and source revision in
ASSETS.json. Guipper's own shaders are covered by LICENSE.txt. The project
credits Julián Puppo, the Guipper contributors and Kali Shade for the library.
Circuits includes its MIT notice in the source.

Four contributed works are included individually under the terms stated
in their source headers. The MIT permission notice is included in LICENSE.txt.

- `contrib/starnest.frag` — Star Nest by Pablo Roman Andrioli, MIT.
- `contrib/hyperspacetunnel.frag` — keiranhalcyon7, based on theGiallo,
  MIT. The original reference is preserved in the shader.
- `contrib/comicblobs.frag` — Blackle Mori, CC0 1.0.
- `contrib/discostartunnel.frag` — Disco Star Tunnel, CC0.

CC0 1.0 reference: https://creativecommons.org/publicdomain/zero/1.0/

## Guipper image effects

Four Guipper effects are shipped individually under the project MIT license
(LICENSE.txt). ASSETS.json identifies the exact source revisions and hashes.

- `asciishader.frag` (aa4edd8) credits movAX13h's *Bitmap to ASCII* (2013)
  for the original idea. The current implementation uses Guipper's own 5×7
  drawings, glyph filtering, sampling, edge analysis and alpha blending.
- `edges.frag` (e291650) implements Guipper's gradient, contour and glow.
- `lighting3D.frag` (6c99a69) implements relief and studio reflections.
- `feedbacklimitdisplace4.frag` (1d943da) implements feedback with flow and tint.

These effects use the bundled Guipper common shader and default vertex shader.
The separate candidate library remains excluded.

## Biblioteca de shaders en revisión

El catálogo con fichas bilingües y la lista de candidatos siguen separados
de la biblioteca clásica. El empaquetado toma únicamente los recursos
enumerados en `release/assets.json`. Los proyectos guardados mantienen sus
rutas originales.
