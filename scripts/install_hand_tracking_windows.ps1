# Runtime aislado de Seguimiento (MediaPipe) para Windows.
# Mismos modelos fijados y mismo protocolo que scripts/install_hand_tracking_linux.sh.
$ErrorActionPreference = 'Stop'
# Un PYTHONPATH heredado hace que pip vea los paquetes de OTRO entorno, los de
# por satisfechos y deje el venv incompleto (p.ej. sin python-dateutil).
$env:PYTHONPATH = $null
$env:PYTHONHOME = $null
$runtime = if ($env:GUIPPER_HAND_RUNTIME) { $env:GUIPPER_HAND_RUNTIME }
           else { Join-Path $env:LOCALAPPDATA 'Guipper\hand-tracking' }
$here = Split-Path -Parent $MyInvocation.MyCommand.Path

function Find-Python {
    foreach ($v in @('3.12', '3.11', '3.13')) {
        try {
            $exe = & py "-$v" -c "import sys;print(sys.executable)" 2>$null
            if ($LASTEXITCODE -eq 0 -and $exe) { return $exe.Trim() }
        } catch { }
    }
    throw "Se necesita Python 3.12 (winget install -e --id Python.Python.3.12)."
}

$python = Find-Python
Write-Host "Python: $python"
New-Item -ItemType Directory -Force -Path $runtime | Out-Null

& $python -m venv --clear (Join-Path $runtime 'venv')
$venvPython = Join-Path $runtime 'venv\Scripts\python.exe'
& $venvPython -m pip install --index-url https://pypi.org/simple --disable-pip-version-check 'pip==25.3'
& $venvPython -m pip install --index-url https://pypi.org/simple --disable-pip-version-check `
    -r (Join-Path $here 'hand_tracking\requirements.lock')

$models = @(
    @{ name = 'hand_landmarker.task'; sha = 'fbc2a30080c3c557093b5ddfc334698132eb341044ccee322ccf8bcf3607cde1'
       url = 'https://storage.googleapis.com/mediapipe-models/hand_landmarker/hand_landmarker/float16/1/hand_landmarker.task' },
    @{ name = 'pose_landmarker_lite.task'; sha = '59929e1d1ee95287735ddd833b19cf4ac46d29bc7afddbbf6753c459690d574a'
       url = 'https://storage.googleapis.com/mediapipe-models/pose_landmarker/pose_landmarker_lite/float16/1/pose_landmarker_lite.task' }
)
foreach ($model in $models) {
    $target = Join-Path $runtime $model.name
    $download = "$target.download"
    Invoke-WebRequest -Uri $model.url -OutFile $download -UseBasicParsing
    $hash = (Get-FileHash -Algorithm SHA256 -Path $download).Hash.ToLowerInvariant()
    if ($hash -ne $model.sha) { Remove-Item $download -Force; throw "SHA-256 invalido para $($model.name)" }
    Move-Item -Force $download $target
}

Copy-Item -Force (Join-Path $here 'hand_tracking\worker.py') (Join-Path $runtime 'worker.py')
& $venvPython -m pip freeze | Set-Content -Encoding ascii (Join-Path $runtime 'installed-versions.txt')
Write-Host "Seguimiento instalado en $runtime. En Guipper: SETTINGS > Seguimiento > Manos o Cuerpo > Iniciar."
