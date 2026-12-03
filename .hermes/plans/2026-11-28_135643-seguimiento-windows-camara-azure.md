# Seguimiento de manos / cuerpo en Windows (cámara integrada + Azure Kinect) — Plan de implementación

> **For Hermes:** usar la skill `subagent-driven-development` para ejecutar este plan tarea por tarea.

**Goal:** que el panel **Seguimiento** (manos y cuerpo RGB) funcione en Windows con la cámara RGB integrada de la notebook y con la Kinect Azure, usando el mismo motor MediaPipe que ya funciona en Linux.

**Architecture:** en Windows falta *solo* la rama real del seguimiento: `jp_hand::real()` está encerrada en `#ifdef __linux__` y `jp_hand::sources()` no publica cámaras. La captura Azure ya escribe frames de tracking (`KinectV2CaptureSource::trackingFrame`) y el modo Público ya es multiplataforma, así que el trabajo es (1) proceso hijo Python en Windows, (2) runtime MediaPipe instalable en Windows, (3) fuente "Cámara de PC" para el seguimiento en Windows, (4) habilitar el camino real y etiquetar honestamente el backend Kinect.

**Tech Stack:** C++17 / openFrameworks 0.12.1 (DirectShow para `ofVideoGrabber` en Windows), Win32 (CreateProcess + pipes + job object), Python 3.12 + `mediapipe` (worker.py, protocolo binario v2), MSVC 14.52 / MSBuild (VS 18 Community).

---

## Diagnóstico — por qué no detecta hoy

| Síntoma que ve el usuario | Causa exacta | Evidencia |
| --- | --- | --- |
| Manos/cuerpo con la cámara integrada: no detecta nada (y la cámara **ni aparece** en la lista) | El backend real de seguimiento no existe en Windows | `src/JPutils/jp_hand_tracking.cpp:108` abre `#ifdef __linux__` y lo cierra en `:211`; `run()` cae al `#else` de `:226-229` con `status("Captura no disponible en esta plataforma")` |
| No aparece "Cámara de PC" en Seguimiento | `sources()` agrega cámaras solo en Linux | `src/JPutils/jp_hand_tracking.cpp:278-280` (`#ifdef TARGET_LINUX`) + `src/JPbox/jp_box_cam.h:81-86` (API `handCameraSources`/`acquireCameraByKey` declarada solo para Linux) |
| El nodo CAMARITA sí ve la cámara | CAMARITA usa la rama no-Linux de `JPCameraCaptureSource` (ofVideoGrabber en el hilo de render) | `src/JPbox/jp_box_cam.cpp:136-191` |
| La Kinect Azure sí anda en el nodo Kinect | `streamDevice()` (Azure) ya compila en `_WIN32` y publica `trackingFrame` cuando hay `handUsers` | `src/JPbox/jp_box_kinect2.cpp:170-245`, `:965` (`handLease`) |
| Seguimiento con Kinect Azure tampoco detecta | Mismo `#ifdef __linux__`; además el panel no aclara que "Kinect RGB" usará Azure | `jp_hand_tracking.cpp:108`, `:276-277` |
| Público (profundidad) sí funciona en Windows | `crowd()` es portable (usa `audienceFrame`) | `jp_hand_tracking.cpp:44-81` |

**Conclusión:** una sola raíz — el camino `real()` de seguimiento no está compilado en Windows y las cámaras de PC no existen como fuente de tracking ahí. Azure solo necesita que ese camino exista + etiquetas honestas + un par de detalles de frame.

---

## Prerrequisitos (verificar antes de tocar código)

1. `git status --short` → hay ~17 archivos modificados y 11 sin trackear **ajenos a este trabajo**. No commitear ni revertir nada de eso; commitear solo los archivos de este plan.
2. **No** sobrescribir `bin/*.exe` sin backup (no están en git).
3. MSBuild (no hay `cl`/`msbuild`/`g++` en el PATH de git-bash):
   ```bash
   cd "C:/Program Files/Microsoft Visual Studio/18/Community/MSBuild/Current/Bin" && ls MSBuild.exe
   ```
   Ruta confirmada: `C:\Program Files\Microsoft Visual Studio\18\Community\MSBuild\Current\Bin\MSBuild.exe`.
4. Python: la máquina tiene **3.14** (`py -0p`) y un 3.11 que pertenece al venv de Hermes. `mediapipe==0.10.32` publica `py3-none-win_amd64` (compatible con cualquier 3.x), pero se fija **Python 3.12** para el runtime de Guipper (cobertura de wheels más amplia: numpy 2.5.4 trae `cp312/cp313/cp314`). Si 3.12 no está:
   ```bash
   winget install -e --id Python.Python.3.12
   ```
   (decisión anotada en "Preguntas abiertas").
5. Recordatorio de entorno: `search_files` falla con IO en `C:\jpupper` → usar `grep`/`rg` por terminal.

---

## Fase 1 — Runtime MediaPipe en Windows

### Task 1.1: Script de instalación para Windows

**Objective:** crear el runtime aislado (venv + modelos + worker) en `%LOCALAPPDATA%\Guipper\hand-tracking`, equivalente al script de Linux.

**Files:**
- Create: `scripts/install_hand_tracking_windows.ps1`
- Referencia: `scripts/install_hand_tracking_linux.sh`, `scripts/hand_tracking/requirements.lock`, `scripts/hand_tracking/worker.py`

**Step 1: escribir el script** (contenido completo)

```powershell
# Runtime aislado de Seguimiento (MediaPipe) para Windows.
# Mismos modelos fijados y mismo protocolo que scripts/install_hand_tracking_linux.sh.
$ErrorActionPreference = 'Stop'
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
```

**Step 2: ejecutarlo**

```bash
powershell -ExecutionPolicy Bypass -File scripts/install_hand_tracking_windows.ps1
```

Expected: termina con `Seguimiento instalado en C:\Users\User\AppData\Local\Guipper\hand-tracking...` y existe `venv\Scripts\python.exe`, `worker.py`, los dos `.task`.

**Step 3: verificar el modelo importa**

```bash
"$LOCALAPPDATA/Guipper/hand-tracking/venv/Scripts/python.exe" -c "import mediapipe, numpy; print('mediapipe', mediapipe.__version__)"
```

Expected: imprime la versión sin traceback. Si falla por una wheel ausente, cambiar el fijado a `3.12` y reinstalar (no relajar los modelos).

---

### Task 1.2: Smoke test del worker multiplataforma

**Objective:** que `tests/hand_worker_test.py` corra también en Windows (hoy asume `venv/bin/python` y `~/.local/share`).

**Files:**
- Modify: `tests/hand_worker_test.py:9` (runtime) y las 2 apariciones de `venv/bin/python`

**Step 1: localizar**

```bash
grep -n "venv/bin/python\|runtime =" tests/hand_worker_test.py
```

**Step 2: editar**

```python
import sys
runtime = Path(os.environ.get("GUIPPER_HAND_RUNTIME",
    (Path(os.environ["LOCALAPPDATA"]) / "Guipper" / "hand-tracking") if os.name == "nt"
    else Path.home() / ".local/share/Guipper/hand-tracking"))
python = runtime / ("venv/Scripts/python.exe" if os.name == "nt" else "venv/bin/python")
```

y reemplazar `str(runtime/"venv/bin/python")` por `str(python)` en ambos `Popen`/`subprocess.run`.

**Step 3: correr**

```bash
python tests/hand_worker_test.py
```

Expected (3 líneas):
```
PASS: four distinct poses serialized, bounded to four
PASS: hands pinned model, RGB formats, empty results, clean EOF
PASS: body pinned model, RGB formats, empty results, clean EOF
```

---

## Fase 2 — Proceso hijo Python en Windows (`real()` compilado)

### Task 2.1: `Process` para Win32 en `jp_hand_tracking.cpp`

**Objective:** implementar el mismo contrato que la versión POSIX (`launch`/`transfer`/`line`) con `CreateProcessW`, pipes heredables y job object, sin bloquear el hilo del servicio.

**Files:**
- Modify: `src/JPutils/jp_hand_tracking.cpp:108-211` (bloque `#ifdef __linux__`)

**Step 1: helpers de plataforma al inicio del bloque**

Cambiar `:108` `#ifdef __linux__` por:

```cpp
#if defined(__linux__) || defined(_WIN32)
#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <io.h>
using PipeHandle = HANDLE;
static const PipeHandle kInvalidPipe = INVALID_HANDLE_VALUE;
// Windows exige comillas dobles y escapar la barra previa a una comilla.
std::string quoteArgument(const std::string &text){
 std::string out="\"";for(size_t i=0;i<text.size();++i){size_t slashes=0;
  while(i<text.size()&&text[i]=='\\'){++i;++slashes;}
  if(i==text.size()){out.append(slashes*2,'\\');break;}
  if(text[i]=='"'){out.append(slashes*2+1,'\\');out+='"';}
  else{out.append(slashes,'\\');out+=text[i];}}
 out+='"';return out;
}
std::wstring widenText(const std::string &text){
 if(text.empty())return {};const int size=MultiByteToWideChar(CP_UTF8,0,text.c_str(),int(text.size()),nullptr,0);
 std::wstring wide(size,L'\0');MultiByteToWideChar(CP_UTF8,0,text.c_str(),int(text.size()),wide.data(),size);return wide;
}
#else
using PipeHandle = int;
static const PipeHandle kInvalidPipe = -1;
#endif
```

**Step 2: implementación Windows de `Process`** (dentro del mismo namespace anónimo, antes de `real()`)

```cpp
#if defined(_WIN32)
 struct Process {
  PipeHandle input=kInvalidPipe,output=kInvalidPipe;HANDLE child=nullptr,group=nullptr;
  std::string pending;
  ~Process(){close();}
  void close(){
   if(input!=kInvalidPipe){CloseHandle(input);input=kInvalidPipe;}
   if(output!=kInvalidPipe){CloseHandle(output);output=kInvalidPipe;}
   // EOF en stdin hace que worker.py salga; si no sale, se termina el arbol.
   if(child){if(WaitForSingleObject(child,1500)!=WAIT_OBJECT_0)TerminateProcess(child,1);CloseHandle(child);child=nullptr;}
   if(group){CloseHandle(group);group=nullptr;} // KILL_ON_JOB_CLOSE
  }
  bool launch(const std::string &dir,bool body){
   const std::string python=dir+"\\venv\\Scripts\\python.exe",script=dir+"\\worker.py",
    model=dir+(body?"\\pose_landmarker_lite.task":"\\hand_landmarker.task"),detector=body?"body":"hands";
   SECURITY_ATTRIBUTES inheritable{sizeof(SECURITY_ATTRIBUTES),nullptr,TRUE};
   HANDLE inRead=nullptr,inWrite=nullptr,outRead=nullptr,outWrite=nullptr;
   // 1 MB de buffer: un frame de 960x540x3 entra sin bloquear al escritor.
   if(!CreatePipe(&inRead,&inWrite,&inheritable,1<<20))return false;
   if(!CreatePipe(&outRead,&outWrite,&inheritable,1<<20)){
    CloseHandle(inRead);CloseHandle(inWrite);return false;}
   SetHandleInformation(inWrite,HANDLE_FLAG_INHERIT,0);
   SetHandleInformation(outRead,HANDLE_FLAG_INHERIT,0);
   STARTUPINFOW si{};si.cb=sizeof(si);si.dwFlags=STARTF_USESTDHANDLES|STARTF_USESHOWWINDOW;
   si.wShowWindow=SW_HIDE;si.hStdInput=inRead;si.hStdOutput=outWrite;si.hStdError=GetStdHandle(STD_ERROR_HANDLE);
   PROCESS_INFORMATION pi{};
   std::wstring command=widenText(quoteArgument(python)+" "+quoteArgument(script)+" "+
     quoteArgument(model)+" "+detector),workdir=widenText(dir);
   // Suspendido hasta estar dentro del job: si no, un crash del padre deja python.exe huerfano.
   if(!CreateProcessW(nullptr,command.data(),nullptr,nullptr,TRUE,
      CREATE_NO_WINDOW|CREATE_SUSPENDED,nullptr,workdir.c_str(),&si,&pi)){
    CloseHandle(inRead);CloseHandle(inWrite);CloseHandle(outRead);CloseHandle(outWrite);return false;}
   CloseHandle(inRead);CloseHandle(outWrite);
   group=CreateJobObjectW(nullptr,nullptr);
   if(group){JOBOBJECT_EXTENDED_LIMIT_INFORMATION limit{};
    limit.BasicLimitInformation.LimitFlags=JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(group,JobObjectExtendedLimitInformation,&limit,sizeof(limit));
    AssignProcessToJobObject(group,pi.hProcess);}
   ResumeThread(pi.hThread);CloseHandle(pi.hThread);
   child=pi.hProcess;input=inWrite;output=outRead;return true;
  }
  // Escritura por bloques con deadline entre bloques; lectura por PeekNamedPipe.
  bool transfer(Service &s,uint64_t g,PipeHandle pipe,void *data,size_t size,bool writing,double deadline){
   auto *bytes=static_cast<unsigned char*>(data);size_t done=0;
   while(done<size&&!s.cancelled(g)&&now()<deadline){
    DWORD moved=0,chunk=DWORD(std::min<size_t>(size-done,65536));
    if(writing){if(!WriteFile(pipe,bytes+done,chunk,&moved,nullptr)||!moved)return false;done+=moved;continue;}
    DWORD available=0;
    if(!PeekNamedPipe(pipe,nullptr,0,nullptr,&available,nullptr))return false;
    if(!available){s.pause(2);continue;}
    if(!ReadFile(pipe,bytes+done,std::min<DWORD>(chunk,available),&moved,nullptr)||!moved)return false;
    done+=moved;
   }
   return done==size;
  }
  bool line(Service &s,uint64_t g,std::string &line,double deadline){
   while(!s.cancelled(g)&&now()<deadline){
    auto e=pending.find('\n');
    if(e!=std::string::npos){line=pending.substr(0,e);pending.erase(0,e+1);return true;}
    if(pending.size()>65536)return false;
    DWORD available=0;
    if(!PeekNamedPipe(output,nullptr,0,nullptr,&available,nullptr))return false;
    if(!available){s.pause(2);continue;}
    char buffer[4096];DWORD read=0;
    if(!ReadFile(output,buffer,sizeof(buffer),&read,nullptr)||!read)return false;
    pending.append(buffer,read);
   }
   return false;
  }
 };
#else
 struct Process { /* ... la implementación POSIX actual, sin cambios ... */ };
#endif
```

**Step 3: puerta de compilación del `real()`**

Al cerrar el bloque (`:211`) cambiar `#endif` por `#endif` (sin cambios) pero en `run()` (`:225-229`):

```cpp
#if defined(__linux__) || defined(_WIN32)
   dormant=false;real(g);if(dormant)handled=0;
#else
   status("Seguimiento disponible en Windows, Linux y macOS con runtime instalado",g);
#endif
```

**Step 4: compilar**

```bash
MSBUILD="/c/Program Files/Microsoft Visual Studio/18/Community/MSBuild/Current/Bin/MSBuild.exe"
"$MSBUILD" guipper.vcxproj /p:Configuration=Release /p:Platform=x64 /m
```

Expected: `0 Error(s)` (warnings preexistentes permitidos). Si `CreatePipe`/`SetHandleInformation` no resuelven, falta incluir `<windows.h>` o el proyecto ya define `WIN32_LEAN_AND_MEAN`.

---

### Task 2.2: directorio de runtime y mensajes por plataforma

**Objective:** que en Windows el runtime se busque en `%LOCALAPPDATA%\Guipper\hand-tracking` con `venv\Scripts\python.exe`.

**Files:**
- Modify: `src/JPutils/jp_hand_tracking.cpp:141-150` (`real()` inicio)

**Step 1: reemplazar el cálculo de `dir` y las rutas**

```cpp
  const bool body=key.detector==Detector::Body;
  FrameProvider frames;{std::lock_guard<std::mutex> l(mutex);frames=provider;}
#if defined(_WIN32)
  const char *custom=getenv("GUIPPER_HAND_RUNTIME"),*local=getenv("LOCALAPPDATA");
  std::string dir=custom?custom:std::string(local?local:".")+"/Guipper/hand-tracking";
  const char *pythonPath="/venv/Scripts/python.exe";
  const char *installer="scripts/install_hand_tracking_windows.ps1";
  auto readable=[](const std::string &path){return _access(path.c_str(),4)==0;};
#else
  const char *custom=getenv("GUIPPER_HAND_RUNTIME"),*xdg=getenv("XDG_DATA_HOME"),*home=getenv("HOME");
  std::string dir=custom?custom:std::string(xdg?xdg:((std::string(home?home:".")+"/.local/share").c_str()))+"/Guipper/hand-tracking";
  const char *pythonPath="/venv/bin/python";
  const char *installer="scripts/install_hand_tracking_linux.sh";
  auto readable=[](const std::string &path){return access(path.c_str(),R_OK)==0;};
#endif
  for(auto file:{pythonPath,"/worker.py",body?"/pose_landmarker_lite.task":"/hand_landmarker.task"})
   if(!readable(dir+file)){status(std::string("Runtime ausente: ")+installer,g);return;}
```

**Step 2: compilar** (mismo comando que Task 2.1 Step 4) → Expected: `0 Error(s)`.

**Step 3: verificación negativa rápida (sin UI)**

Renombrar temporalmente el runtime y lanzar la app: el panel debe mostrar `Runtime ausente: scripts/install_hand_tracking_windows.ps1` en vez de "Captura no disponible en esta plataforma". Restaurar el nombre.

---

## Fase 3 — "Cámara de PC" como fuente de seguimiento en Windows

**Decisión de diseño (no negociable):** el `ofVideoGrabber` de Windows (DirectShow) se **abre y actualiza solo en el hilo de render**. El hilo del servicio de seguimiento nunca construye ni actualiza un grabber: pide la fuente por clave y consume `JPCameraCaptureSource::frame()`. El bombeo ocurre en `jp_hand::beginFrame()` (main thread, `ofApp.cpp:623`), que es idempotente por frame (`updateOnce()` ya lo garantiza).

### Task 3.1: helpers de clave de cámara + test

**Objective:** clave estable `win:<id>:<nombre>` parseable, con test unitario sin openFrameworks.

**Files:**
- Create: `src/JPutils/jp_camera_key.h`
- Create: `tests/camera_key_tests.cpp`

**Step 1: escribir el header**

```cpp
#pragma once
// Identidad de camara de PC para el pool de CAMARITA y para Seguimiento.
// Sin tipos de openFrameworks a proposito: la codificacion se prueba aparte.
#include <string>
namespace jp_camera_key {
inline std::string encode(int id, const std::string &name) {
	return "win:" + std::to_string(id) + ":" + name;
}
inline bool decode(const std::string &key, int &id, std::string &name) {
	const std::string prefix = "win:";
	if (key.rfind(prefix, 0) != 0) return false;
	const auto separator = key.find(':', prefix.size());
	if (separator == std::string::npos) return false;
	const std::string digits = key.substr(prefix.size(), separator - prefix.size());
	if (digits.empty() || digits.size() > 3) return false;
	int value = 0;
	for (char c : digits) { if (c < '0' || c > '9') return false; value = value * 10 + (c - '0'); }
	id = value;
	name = key.substr(separator + 1);
	return !name.empty();
}
} // namespace jp_camera_key
```

**Step 2: test (falla primero: no existe el header)**

```cpp
#include "../src/JPutils/jp_camera_key.h"
#include <cassert>
#include <cstdio>
int main() {
	int id = -1; std::string name;
	assert(!jp_camera_key::decode("/dev/v4l/by-id/usb-cam", id, name));
	assert(!jp_camera_key::decode("win:", id, name));
	assert(!jp_camera_key::decode("win:1:", id, name));
	assert(!jp_camera_key::decode("win:1x:Cam", id, name));
	assert(jp_camera_key::decode(jp_camera_key::encode(1, "Integrated Camera"), id, name));
	assert(id == 1 && name == "Integrated Camera");
	assert(jp_camera_key::decode(jp_camera_key::encode(0, "Cam: con dos puntos"), id, name));
	assert(id == 0 && name == "Cam: con dos puntos");
	std::puts("PASS: camera keys");
	return 0;
}
```

**Step 3: compilar y correr** (con el `cl` de VS 18; si el entorno no lo expone, correr el mismo archivo en Linux con `g++ -std=c++17`)

```bash
cd "/c/Program Files/Microsoft Visual Studio/18/Community/VC/Tools/MSVC/14.52.37025/bin/Hostx64/x64" && ./cl.exe /nologo /std:c++17 /EHsc \
  /Fe:obj/camera_key_tests.exe /Fo:obj/ "<repo>/tests/camera_key_tests.cpp" && ./camera_key_tests.exe
```

Expected: `PASS: camera keys`, exit 0. Si `cl` no está disponible en git-bash, dejar constancia y validar el encode/parse desde la app (Task 3.6).

**Step 4: commit**

```bash
git add src/JPutils/jp_camera_key.h tests/camera_key_tests.cpp
git commit -m "test(camera): claves win:<id>:<nombre> para el pool de camaras"
```

---

### Task 3.2: API común en `jp_box_cam.h`

**Objective:** que `acquireCameraByKey`, `handCameraSources`, `collectCameraTextures` y `shutdownCameraSources` existan en todas las plataformas, y que `JPCameraCaptureSource` exponga `frame()/status()/reconnect()/key()` también en Windows.

**Files:**
- Modify: `src/JPbox/jp_box_cam.h:33-47` y `:81-86`

**Step 1: bloque de la clase**

```cpp
	// Idempotent per frame: every box holding this source may call it, only the
	// first one in a given frame actually pumps the grabber.
	void updateOnce();
	bool isInitialized() const;
	void draw(float x, float y, float width, float height) const;
	const ofTexture &getTexture() const;
	bool hasTexture() const;

	// Tracking taps the same device on every platform. On Windows the grabber is
	// still opened and pumped only by updateOnce() on the render thread.
	std::shared_ptr<const jp_hand::Frame> frame() const;
	std::string status() const;
	void reconnect();
	const std::string &deviceKey() const;

#ifdef TARGET_LINUX
	struct State;
	JPCameraCaptureSource(const string &key, int width, int height);
private:
	std::shared_ptr<State> state;
#else
private:
	int deviceId = -1;
	int camWidth = 640, camHeight = 480;
	std::string key, statusText = "Iniciando camara";
	ofVideoGrabber grabber;
	bool initialized = false;
	bool reconnectRequested = false;
	uint64_t serial = 0, lastUpdateFrame;
	double lastFrameTime = 0;
	mutable std::mutex frameMutex;
	std::shared_ptr<const jp_hand::Frame> trackingFrame;
#endif
```

**Step 2: mover las estáticas fuera del `#ifdef`**

```cpp
	static std::shared_ptr<JPCameraCaptureSource> acquireCameraByKey(const string &key, int width = 1280, int height = 720);
	static vector<jp_hand::SourceInfo> handCameraSources();
	// Linux: descarta texturas de fuentes muertas. Windows: ademas bombea las
	// camaras de Seguimiento en el hilo de render (ver jp_hand::beginFrame()).
	static void collectCameraTextures();
	static void shutdownCameraSources();
```

**Step 3: incluir el header nuevo** al tope de `jp_box_cam.h` (`#include "../JPutils/jp_camera_key.h"`).

---

### Task 3.3: implementación Windows en `jp_box_cam.cpp`

**Objective:** apertura diferida, frame de tracking por device, y bombeo en main thread.

**Files:**
- Modify: `src/JPbox/jp_box_cam.cpp:136-317` (rama `#else`)

**Step 1: subir el namespace anónimo** (`CameraDeviceInfo`, `cameraDevices()`, `discoverCameraDevices()`, `acquireCameraSource`, etc.) al inicio del bloque `#else`, y agregar `scan` opcional:

```cpp
namespace {
	// ... CameraDeviceInfo, cameraDevices(), pruneExpiredCameraSources() sin cambios ...

	// scan=false para el hilo de Seguimiento: enumerar DirectShow abre el
	// subsistema de captura y tarda cientos de ms; eso es trabajo del render.
	const vector<CameraDeviceInfo> &discoverCameraDevices(bool scan = true) {
		if (cameraDevicesScanned() || !scan) return cameraDevices();
		/* ... el cuerpo actual ... */
	}

	std::mutex &cameraPoolMutex() { static std::mutex value; return value; }
	// Fuentes que Seguimiento pidio y que hay que bombear cada frame.
	vector<weak_ptr<JPCameraCaptureSource>> &trackingSources() {
		static vector<weak_ptr<JPCameraCaptureSource>> value; return value;
	}
	std::string nameForDevice(int deviceId) {
		for (const auto &device : discoverCameraDevices(false)) if (device.id == deviceId) return device.name;
		return {};
	}
}
```

**Step 2: constructor diferido y métodos nuevos**

```cpp
JPCameraCaptureSource::JPCameraCaptureSource(int deviceId, int width, int height)
	: deviceId(deviceId), camWidth(width), camHeight(height),
	  lastUpdateFrame(std::numeric_limits<uint64_t>::max())
{
	key = jp_camera_key::encode(deviceId, nameForDevice(deviceId));
	// El grabber se abre en updateOnce(): DirectShow crea grafo y ventana, y el
	// hilo de Seguimiento tambien pide camaras.
}

std::shared_ptr<const jp_hand::Frame> JPCameraCaptureSource::frame() const {
	std::lock_guard<std::mutex> lock(frameMutex); return trackingFrame;
}
std::string JPCameraCaptureSource::status() const { return statusText; }
void JPCameraCaptureSource::reconnect() { reconnectRequested = true; }
const std::string &JPCameraCaptureSource::deviceKey() const { return key; }

void JPCameraCaptureSource::updateOnce() {
	const uint64_t frame = ofGetFrameNum();
	if (lastUpdateFrame == frame) return;   // una sola vez por frame, varios boxes
	lastUpdateFrame = frame;
	if (reconnectRequested) { reconnectRequested = false; grabber.close(); initialized = false; statusText = "Reconectando camara"; }
	if (!initialized) {
		grabber.setDeviceID(deviceId);
		grabber.setPixelFormat(OF_PIXELS_RGB);
		grabber.setDesiredFrameRate(30);
		initialized = grabber.setup(camWidth, camHeight);
		statusText = initialized ? "Capturando" : "Camara ocupada o sin acceso. Reconectar.";
		if (!initialized) return;
	}
	grabber.update();
	if (!grabber.isFrameNew()) return;
	const auto &pixels = grabber.getPixels();
	if (pixels.getNumChannels() != 3 || pixels.getWidth() <= 0 || pixels.getHeight() <= 0) return;
	auto next = std::make_shared<jp_hand::Frame>();
	next->serial = ++serial;
	next->captured = jp_hand::now();
	next->width = next->nativeWidth = pixels.getWidth();
	next->height = next->nativeHeight = pixels.getHeight();
	next->depthWidth = next->depthHeight = 0;
	next->captureFps = lastFrameTime > 0 ? float(1 / (next->captured - lastFrameTime)) : 0;
	next->rgb.assign(pixels.begin(), pixels.end());
	lastFrameTime = next->captured;
	{ std::lock_guard<std::mutex> lock(frameMutex); trackingFrame = std::move(next); }
}
```

**Step 3: `acquireCameraSource` con mutex + registro de tracking, y estáticas**

```cpp
shared_ptr<JPCameraCaptureSource> acquireCameraSource(int deviceId, int width, int height) {
	lock_guard<mutex> lock(cameraPoolMutex());
	pruneExpiredCameraSources();
	auto &sources = cameraSources();
	if (auto existing = sources[deviceId].lock()) return existing;
	auto source = make_shared<JPCameraCaptureSource>(deviceId, width, height);
	sources[deviceId] = source;
	return source;
}

shared_ptr<JPCameraCaptureSource> JPbox_cam::acquireCameraByKey(const string &key, int width, int height) {
	int deviceId = -1; string name;
	if (!jp_camera_key::decode(key, deviceId, name)) return {};
	// Lista cacheada: el hilo de Seguimiento no enumera DirectShow.
	for (const auto &device : discoverCameraDevices(false))
		if (device.id == deviceId && device.name == name) {
			auto source = acquireCameraSource(deviceId, width, height);
			lock_guard<mutex> lock(cameraPoolMutex());
			trackingSources().push_back(source);
			return source;
		}
	return {};
}

vector<jp_hand::SourceInfo> JPbox_cam::handCameraSources() {
	vector<jp_hand::SourceInfo> out;
	for (const auto &device : discoverCameraDevices())
		out.push_back({{jp_hand::SourceKind::Camera, jp_camera_key::encode(device.id, device.name)},
			device.name + " (" + ofToString(device.id) + ")", true});
	return out;
}

void JPbox_cam::collectCameraTextures() {
	// Sin OpenGL: updateOnce() sube la textura del propio grabber.
	lock_guard<mutex> lock(cameraPoolMutex());
	for (auto it = trackingSources().begin(); it != trackingSources().end();) {
		auto source = it->lock();
		if (!source) { it = trackingSources().erase(it); continue; }
		source->updateOnce();
		++it;
	}
}

void JPbox_cam::shutdownCameraSources() { trackingSources().clear(); cameraSources().clear(); }
```

> Ojo: `collectCameraTextures()` llama `updateOnce()` con `cameraPoolMutex` tomado; `updateOnce()` no vuelve a tomar ese mutex (no llama a `acquireCameraSource`), así que no hay deadlock. Si en el futuro lo hiciera, usar copia de la lista y soltar el mutex.

**Step 4: alinear la rama Linux**

En `jp_box_cam.h` la clase Linux ya tiene `frame()/status()/reconnect()`; agregar `deviceKey()` devolviendo `state->key` en la implementación de `:133`.

**Step 5: compilar** (Task 2.1 Step 4) → Expected `0 Error(s)`.

---

### Task 3.4: publicar las cámaras y bombearlas desde `jp_hand`

**Objective:** que el panel liste la cámara integrada en Windows y que los frames se produzcan aunque no haya ningún nodo CAMARITA abierto.

**Files:**
- Modify: `src/JPutils/jp_hand_tracking.cpp:256-261` (`beginFrame`) y `:276-282` (`sources`)

**Step 1: `beginFrame`**

```cpp
void beginFrame(){
 JPbox_cam::collectCameraTextures();
 for(auto &entry:registry()){ ... igual que hoy ... }
}
```

(quitar el `#ifdef TARGET_LINUX`; en Linux `collectCameraTextures()` ya solo poda texturas muertas.)

**Step 2: `sources`**

```cpp
std::vector<SourceInfo> sources(){
 std::vector<SourceInfo> result={
  {{SourceKind::KinectRGB,{}},"Kinect RGB",JPbox_kinect2::isDriverAvailable()},
  {{SourceKind::KinectIR,{}},"Kinect infrarrojo (experimental)",JPbox_kinect2::isDriverAvailable()},
  {{SourceKind::IPhoneLidar,{}},"iPhone LiDAR (Record3D)",JPbox_iphonelidar::isDriverAvailable()}};
 auto cameras=JPbox_cam::handCameraSources();
 result.insert(result.end(),cameras.begin(),cameras.end());
 return result;
}
```

**Step 3: compilar** → Expected `0 Error(s)`.

---

### Task 3.5: verificación con la cámara integrada (manual, con evidencia)

1. `run.bat` (o `bin/guipper.exe`).
2. Seleccionar un parámetro con icono de persona → **SETTINGS → Seguimiento**.
3. Expected: además de Kinect RGB / Kinect IR / iPhone, aparece **"Camara de PC"** y, al pulsarla, la lista incluye la cámara integrada (ej. `Integrated Camera (0)`). Antes de este cambio la lista decía `No hay camaras disponibles`.
4. **Iniciar esta fuente** → preview con imagen real, detector **Manos** → `Siguiendo` al mostrar la mano; probar **Cuerpo** → `Siguiendo 1 persona(s)`; mover el torso y verificar que el valor del parámetro cambia.
5. Verificar lateralidad (mano derecha/izquierda): la imagen no está espejada; `jp_hand_tracking.cpp:199` invierte la etiqueta solo para cámaras.
6. Verificar `Distancia` muestra `Distancia no disponible en esta camara` (la webcam no tiene Z).

Evidencia a guardar: captura del panel con `Siguiendo` + el log de la app (`bin/data`/consola) sin `Error: detector desconectado`.

---

### Task 3.6: regresión de CAMARITA y de los nodos

1. Un nodo **CAMARITA** apuntando a la misma cámara: debe seguir mostrando imagen (la fuente se comparte por deviceId; no debe decir "Camara ocupada").
2. Nodo **Kinect** (Azure) sigue mostrando RGB/profundidad/IR.
3. Modo **Público** con Azure sigue emitiendo movimiento.
4. Cerrar la app con Seguimiento activo: no debe quedar `python.exe` vivo:
   ```bash
   tasklist | grep -i python
   ```
   Expected: sin procesos del runtime de Guipper (`...\Guipper\hand-tracking\venv\...`).

---

## Fase 4 — Azure Kinect: que el vínculo use realmente Azure

### Task 4.1: etiquetas honestas de fuente Kinect

**Objective:** que el panel diga con qué backend captura ("Kinect RGB" puede ser v2 o Azure) y no ofrezca una fuente que este binario no puede abrir.

**Files:**
- Modify: `src/JPutils/jp_hand_tracking.cpp:276-282`

**Step 1:**

```cpp
 const auto backend=JPbox_kinect2::captureSource();
 const std::string backendName=backend==JPbox_kinect2::Source::Azure?"Azure Kinect":"Kinect v2";
 const bool backendReady=JPbox_kinect2::sourceAvailable(backend);
 std::vector<SourceInfo> result={
  {{SourceKind::KinectRGB,{}},"Kinect RGB · "+backendName,backendReady},
  {{SourceKind::KinectIR,{}},"Kinect infrarrojo (experimental) · "+backendName,backendReady},
  ... };
```

**Step 2:** con el perfil en `azure` y la Kinect conectada, el panel debe mostrar `Kinect RGB · Azure Kinect` habilitado; si el perfil quedó en `v2` (sin SDK de Kinect v2 en Windows), debe mostrarse deshabilitado en vez de dejar “iniciar” y fallar con `Sin camara: KINECT V2 SDK NO INSTALADA`.

---

### Task 4.2: frames de tracking Azure explícitos

**Objective:** que el frame RGB de manos declare sus dimensiones de profundidad registrada y no dependa de los defaults de `jp_hand::Frame`.

**Files:**
- Modify: `src/JPbox/jp_box_kinect2.cpp:218-227`

**Step 1:**

```cpp
hands = std::make_shared<jp_hand::Frame>();
hands->captured = captured; hands->serial = ++trackingColorSerial;
hands->captureFps = lastColorCaptured > 0 ? float(1 / (captured - lastColorCaptured)) : 0;
hands->width = hands->nativeWidth = 960; hands->height = hands->nativeHeight = 540;
hands->depthWidth = kColorWidth; hands->depthHeight = kColorHeight; // colorDepth() es 1920x1080
```

**Por qué importa:** `jp_hand::measureDepth()` indexa `depth[j*depthWidth+i]`; hoy funciona por los defaults 1920x1080 de `Frame`, pero cualquier cambio futuro de esos defaults rompe silenciosamente la señal `Distancia (m)` con Azure. Es 3 líneas y elimina el acoplamiento implícito.

---

### Task 4.3 (condicional): costo de `colorDepth()` en 1080p

**Objective:** solo si en la verificación de Task 4.4 la inferencia queda por debajo de ~10 resultados/s. `Capture::colorDepth()` (`src/JPutils/jp_kinect_azure.cpp:505-555`) expande 1920×1080 floats (8 MB) por frame de color.

**Step 1: medir primero** — FPS y `inferenceMs` que muestra el diagnóstico del panel con Azure RGB. Si `>= 10/s`, **no hacer nada** (YAGNI).

**Step 2 (si hace falta):** agregar `std::vector<float> colorDepth(int width, int height)` que muestree el LUT (`colorToDepth`) en la resolución pedida, y en `streamDevice` usarla con 960×540 + `hands->depthWidth=960; hands->depthHeight=540;`.

---

### Task 4.4: verificación con Kinect Azure real

1. Perfil con `source` = `azure` (nodo Kinect → fuente AZURE). Confirmar `bin/data/.../kinect_source` o el archivo de `sourceFile()` dice `azure`.
2. Cerrar otras apps que usen la Kinect (Azure Viewer, otra instancia de Guipper).
3. Seguimiento → **Kinect RGB · Azure Kinect** → **Manos** → Iniciar: preview con imagen 960×540 y `Siguiendo`; `Distancia` con metros válidos (palma sobre el torso entre 0,7–1,5 m).
4. **Cuerpo RGB** → Iniciar: `Siguiendo 1 persona(s)`, mover torso/brazos y ver el valor cambiar; probar `Punto X/Y` sobre hombros.
5. **Kinect infrarrojo (experimental)**: debe abrir y entregar imagen normalizada; documentar que los dedos en IR siguen sin validar.
6. A la vez: la cámara integrada con otro parámetro (dos procesos Python independientes). Verificar que ambos sliders se mueven sin trabarse.
7. **Reconectar** con la fuente activa: debe reabrir Azure (`reconnectShared`), y el vínculo recuperar señal.

---

## Fase 5 — Documentación y changelog

### Task 5.1: doc de usuario

**Files:** Modify `docs/KINECT_HANDS.md` (título y sección de instalación/usos), `CHANGELOG.md` (entrada en "Sin publicar").

Contenido mínimo:
- Sección "Instalación en Windows": `powershell -ExecutionPolicy Bypass -File scripts\install_hand_tracking_windows.ps1`, requisito Python 3.12, ruta `%LOCALAPPDATA%\Guipper\hand-tracking`.
- Que Seguimiento ya funciona en Windows con cámara de PC y con Kinect v2/Azure; qué queda sin validar (IR en oscuridad, cuerpo con varias personas, distancia en webcam).
- Changelog: "Seguimiento de manos y cuerpo en Windows: cámara integrada de la notebook y Kinect Azure como fuentes, con el mismo motor MediaPipe y runtime instalable." Sin prometer precisión.

---

## Tests / validación (resumen ejecutable)

```bash
# 1. Unit test de claves (Fase 3)
<PASS: camera keys>

# 2. Smoke test del worker (Fase 1)
python tests/hand_worker_test.py
#    PASS: four distinct poses serialized, bounded to four
#    PASS: hands pinned model, RGB formats, empty results, clean EOF
#    PASS: body pinned model, RGB formats, empty results, clean EOF

# 3. Runtime instalado
"$LOCALAPPDATA/Guipper/hand-tracking/venv/Scripts/python.exe" -c "import mediapipe;print(mediapipe.__version__)"

# 4. Build Release x64
"/c/Program Files/Microsoft Visual Studio/18/Community/MSBuild/Current/Bin/MSBuild.exe" \
  guipper.vcxproj /p:Configuration=Release /p:Platform=x64 /m
#    0 Error(s)

# 5. Manual: cámara integrada (Task 3.5), CAMARITA/Kinect/Público (3.6), Azure (4.4)
```

Criterio de terminado: los 5 puntos pasan y no queda `python.exe` del runtime tras cerrar la app.

---

## Archivos que se tocan

| Archivo | Cambio |
| --- | --- |
| `scripts/install_hand_tracking_windows.ps1` | **nuevo** — runtime Windows |
| `tests/hand_worker_test.py` | rutas por plataforma |
| `src/JPutils/jp_camera_key.h` | **nuevo** — encode/decode de clave |
| `tests/camera_key_tests.cpp` | **nuevo** — unit test |
| `src/JPutils/jp_hand_tracking.cpp` | `Process` Win32, runtime dir, `real()` en Windows, `sources()`, `beginFrame()` |
| `src/JPbox/jp_box_cam.h` | API común + campos Windows de `JPCameraCaptureSource` |
| `src/JPbox/jp_box_cam.cpp` | apertura diferida, `frame()/status()/reconnect()`, pool con mutex, pump de tracking, `handCameraSources()` |
| `src/JPbox/jp_box_kinect2.cpp` | dimensiones de profundidad explícitas en el frame de manos |
| `docs/KINECT_HANDS.md`, `CHANGELOG.md` | documentación |

**No** se agregan `.cpp` al `vcxproj` (los dos archivos nuevos son header-only y un test suelto), así que no hay que tocar `guipper.vcxproj`.

---

## Riesgos y mitigaciones

| Riesgo | Mitigación |
| --- | --- |
| `DirectShow` no permite dos grabbers del mismo device | `acquireCameraSource()` comparte por `deviceId`; tracking y CAMARITA usan el mismo objeto |
| Enumerar DirectShow en el hilo de UI al abrir el panel (cientos de ms) | `discoverCameraDevices(false)` en el camino de Seguimiento; el escaneo ocurre solo al pulsar "Actualizar cámaras" o al abrir el panel |
| `CreatePipe` + frame de 1,5 MB podría bloquear | buffer de 1 MB, escritura en bloques de 64 KB con chequeo de deadline, y nunca con `Service::mutex` tomado |
| `python.exe` huérfano si Guipper crashea | job object con `KILL_ON_JOB_CLOSE` + `TerminateProcess` tras cerrar stdin |
| El pin de `mediapipe 0.10.32` no resuelve en alguna versión de Python | fijar 3.12; el script falla con mensaje claro y no relaja modelos/versiones |
| Compartir `ofVideoGrabber` entre hilos | nunca: el grabber se abre/actualiza solo en `updateOnce()` (render thread) |
| Cambiar `JPCameraCaptureSource` puede romper CAMARITA | la apertura diferida ocurre en el primer `updateOnce()`, que CAMARITA ya llama en `JPbox_cam::update()`; verificación explícita en Task 3.6 |
| El árbol tiene cambios ajenos sin commitear | commits selectivos por tarea, nunca `git add -A` |

---

## Preguntas abiertas (resolver antes de Task 1.1)

1. **Python 3.12:** la máquina solo tiene 3.14 (y el 3.11 del venv de Hermes). ¿Instalamos 3.12 con `winget install -e --id Python.Python.3.12` en la ejecución, o preferís que el script acepte 3.14 y lo probemos así?
2. ¿El instalador del runtime debe ofrecerse desde la UI (botón "Instalar runtime") o alcanza con el script en `scripts/`?
3. ¿Windows debe empaquetar el runtime en el instalador de release (`scripts/release/package-windows.ps1`) en esta entrega, o queda para una segunda?
