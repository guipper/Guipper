#include "JPgui/jp_hand_panel.h"
#include "JPutils/jp_textfield.h"
#include "JPutils/jp_shader_audit.h"
#include "JPutils/jp_version.h"
#include <ctime>
#include "JPutils/jp_storage.h"
#include "ofApp.h"
#include "JPutils/jp_perf_gl.h"
#include "JPutils/jp_perf_benchmark.h"
#ifdef TARGET_LINUX
#include "ofGstUtils.h"
#endif
#include "JPutils/jp_uishot.h"
#include "JPutils/jp_kinect_azure.h"
#include "JPutils/jp_persistence_test.h"
#include "JPutils/jp_uniform_parser.h"
#include "JPutils/jp_font.h"
#include "JPutils/jp_textfield.h"
#include <iostream>
#include <algorithm>
#include <chrono>

// Estado del banco de prueba de captura (ver GUIPPER_KINECT_TEST en setup).
// Vive aca y no en ofApp para no cargar la clase de produccion con un modo de
// verificacion que solo se usa a mano.
namespace
{
	struct KinectTestState
	{
		bool active = false;
		int phase = 0;
		double started = 0.0;
		double phaseStart = 0.0;
		uint64_t version = 0;
		int frames = 0;
		JPbox_kinect2::Source source = JPbox_kinect2::Source::KinectV2;
		std::shared_ptr<KinectV2CaptureSource> capture;
		std::vector<float> depth;
		JPbox_kinect2::DepthIntrinsics intrinsics;
		std::string status;
	};
	KinectTestState kinectTest;

	void writeKinectTestReport(ofApp &app)
	{
		using namespace jp;
		const auto cache = AppPaths::current().cache;
		ofJson report;
		report["source"] = kinectTest.source == JPbox_kinect2::Source::Azure ? "azure" : "kinect2";
		report["sdkAvailable"] = jp_kinect_azure::available();
		report["sdkPath"] = jp_kinect_azure::runtimePath();
		report["azureDevices"] = jp_kinect_azure::deviceCount();
		report["status"] = kinectTest.status;
		report["frames"] = kinectTest.frames;
		report["intrinsics"] = {{"fx", kinectTest.intrinsics.fx}, {"fy", kinectTest.intrinsics.fy},
			{"cx", kinectTest.intrinsics.cx}, {"cy", kinectTest.intrinsics.cy},
			{"valid", kinectTest.intrinsics.valid}};
		const int width = JPbox_kinect2::depthWidth();
		const int height = JPbox_kinect2::depthHeight();
		report["depthSize"] = {width, height};
		report["depthPixels"] = (int)kinectTest.depth.size();
		if (!kinectTest.depth.empty())
		{
			size_t valid = 0;
			uint16_t low = 65535, high = 0;
			double sum = 0.0;
			for (uint16_t value : kinectTest.depth)
			{
				if (value == 0) continue;
				++valid; low = std::min(low, value); high = std::max(high, value); sum += value;
			}
			report["depthCoverage"] = double(valid) / double(kinectTest.depth.size());
			report["depthMin"] = low;
			report["depthMax"] = high;
			report["depthMean"] = valid ? sum / double(valid) : 0.0;
			// PNG en gris con la misma escala que usa el nodo (near/far mm).
			ofPixels pixels;
			pixels.allocate(width, height, OF_PIXELS_GRAY);
			for (size_t i = 0; i < kinectTest.depth.size(); ++i)
			{
				const float mm = kinectTest.depth[i];
				const float tone = mm <= 0.0f ? 0.0f : ofClamp(ofMap(mm, 500.0f, 4500.0f, 1.0f, 0.0f), 0.0f, 1.0f);
				pixels[i] = (unsigned char)(tone * 255.0f);
			}
			ofSaveImage(pixels, (cache / "kinect-depth.png").string());
			report["depthImage"] = (cache / "kinect-depth.png").string();
		}
		atomicWrite(cache / "kinect-test.json", report.dump(2));
		ofLogNotice("kinect-test") << "reporte escrito: " << report.dump();
	}

	void updateKinectTest(ofApp &app)
	{
		if (!kinectTest.active) return;
		const double now = ofGetElapsedTimef();
		if (kinectTest.phase == 0)
		{
			if (auto depth = JPbox_kinect2::acquireRawDepth(kinectTest.capture, kinectTest.version))
			{
				++kinectTest.frames;
				kinectTest.depth = *depth;
				kinectTest.intrinsics = JPbox_kinect2::depthIntrinsics(kinectTest.capture);
			}
			kinectTest.status = JPbox_kinect2::captureStatus(kinectTest.capture);
			const bool enough = kinectTest.frames >= 12;
			const bool timedOut = now - kinectTest.started > 8.0;
			if (!enough && !timedOut) return;
			// Un nodo Kinect real con el inspector abierto: asi la captura de
			// pantalla muestra la fila de fuente ademas del flujo de imagenes.
			std::string nodeDirectory = "kinect2";
			if (const char *node = std::getenv("GUIPPER_KINECT_NODE")) nodeDirectory = node;
			if (app.boxes.addBox(nodeDirectory, 520.0f, 330.0f) != nullptr)
			{
				app.boxes.openguinumber = (int)app.boxes.boxes.size() - 1;
				if (auto *box = dynamic_cast<JPbox_kinect2 *>(app.boxes.boxes.back()))
				{
					if (const char *stream = std::getenv("GUIPPER_KINECT_STREAM"))
					{
						const std::string wanted = stream;
						box->setStream(wanted == "depth" ? JPbox_kinect2::DEPTH :
							wanted == "ir" ? JPbox_kinect2::INFRARED : JPbox_kinect2::COLOR);
					}
				}
				app.boxes.setControllers();
			}
			kinectTest.phase = 1;
			kinectTest.phaseStart = now;
			return;
		}
		if (kinectTest.phase == 1 && now - kinectTest.phaseStart > 3.0)
		{
			// Si el draw nunca llega a capturar, no dejar la app colgada.
			writeKinectTestReport(app);
			kinectTest.active = false;
			ofExit();
		}
	}
}
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>

namespace {
constexpr float SHADER_ROW_INDENT = 22.0f;
constexpr float SHADER_STAR_OFFSET = 10.0f;
constexpr float SHADER_STAR_HIT_HALF_WIDTH = 10.0f;
constexpr float SHADER_NAME_OFFSET = 22.0f;
constexpr int PREVIEW_MAX_WIDTH = 512;
constexpr int PREVIEW_MAX_HEIGHT = 288;
constexpr float PREVIEW_FRAME_INTERVAL = 1.0f / 30.0f;

// `absolutePath` is already resolved: ofToDataPath costs ~50 us a call, which
// over 392 shaders was 20 ms on its own.
bool shaderHasMain(const string &absolutePath)
{
	// Read with a bare ifstream rather than ofBufferFromFile: that builds an
	// ofFile (which carries a std::fstream) plus an ofBuffer, and then getText()
	// copies the whole thing again.
	std::ifstream stream(absolutePath, std::ios::binary);
	if (!stream) return false;
	std::stringstream buffer;
	buffer << stream.rdbuf();
	const string source = buffer.str();
	// Shader files use the GLSL entry-point spelling directly. Avoid the
	// regex-based filter here: it can reject valid standalone shaders when
	// their source contains preprocessing directives before main().
	return source.find("void main") != string::npos;
}

using ProfileClock = std::chrono::steady_clock;
float elapsedProfileMs(ProfileClock::time_point start)
{
	return std::chrono::duration<float, std::milli>(
		ProfileClock::now() - start).count();
}

void smoothProfileValue(float &average, float sampleMs)
{
	average = average <= 0.0f ? sampleMs : ofLerp(average, sampleMs, 0.08f);
}
}

void ofApp::recordProfileValue(float &average, float &peak, float sampleMs)
{
	average = average <= 0.0f ? sampleMs : ofLerp(average, sampleMs, 0.08f);
	peak = std::max(sampleMs, peak * 0.995f);
}

//--------------------------------------------------------------
void ofApp::setup() {
#ifdef TARGET_LINUX
    // OF's GStreamer singleton initialization uses non-atomic flags. Complete
    // it before video boxes and the asynchronous camera hub can race to init.
    { ofGstUtils initializeGstreamer; ofGstUtils::startGstMainLoop(); }
#endif
    ofSetWindowTitle("Guipper " + std::string(jp::version) + " | F10: Updates / Actualizaciones");
    loadReleasePreferences();

	// ESC is used to cancel modals / leave screens, not to quit the whole app.
	ofSetEscapeQuitsApp(false);
	isDebug = std::getenv("GUIPPER_PROFILE") != nullptr;

	// Before anything else touches GL, so the log line lands above whatever a
	// failing shader or FBO prints later - that is exactly the context you want
	// when reading someone else's crash log.
	queryGpuInfo();

	jp_font::loadLatin(font_p, jp_font::bodyFace, 11);

	// Modal font - loaded at readable size for the save dialog
	jp_font::loadLatin(modalFont, jp_font::emphasisFace, 14);

	// Shader editor
	shaderEditor.setup();
	boxes.shaderEditor = &shaderEditor;

	ofSetVerticalSync(false);
	// FreeConsole();

	ofDisableArbTex();
	// ESTAS COSAS LAS SETEA DESDE EL SETTINGS XML DESPUES. PERO ACA LES DA UN VALOR INICIAL  POR LAS DUDAS :
	float altoventana = ofGetScreenHeight() * 3 / 4;
	float anchoventana = ofGetScreenWidth() * 3 / 4;
	ofSetWindowShape(anchoventana, altoventana);
	ofSetWindowPosition(ofGetScreenWidth() / 2 - anchoventana / 2,
		ofGetScreenHeight() / 2 - altoventana / 2);

	/*ofSetWindowPosition(ofGetScreenWidth() / 2 - anchoventana / 2 - ofGetScreenWidth(),
		ofGetScreenHeight() / 2 - altoventana / 2);
	*/

	jp_constants::init(ofGetScreenWidth(), ofGetScreenHeight(), 600, 600);                   
	jp_constants::setwindow_mousex(300);
	jp_constants::setwindow_mousex(300);
	jp_constants::set_systemDialog_open(false);
	jp_constants_img::init();
	cout << "Render width  " << jp_constants::renderWidth << endl;
	boxes.setup(font_p, activerender);
	ofSetBackgroundColor(0);
	ofSetFrameRate(60);
	openloader.setJPboxgroupPointer(boxes);
	ofAddListener(ofGetWindowPtr()->events().keyPressed, this,
		&ofApp::keycodePressed);

	savedirectory = "savefiles/data.xml";

	dirmanager.loadDirectorys();

	receiver.setup(PORT);
    sender.setup("127.0.0.1", PORT + 1);
	oscout_mode1 = false;
	oscout_mode2 = false;
	midiKeymap.setup(&boxes, [this]() { autoTap(); });

	loadSettings();

	// After loadSettings so the saved device, gain and enable state apply.
	jp_audio::setup();
    // Distinct reference images for single-input effects and two-input mixers.
    previewImg1.load("guipper.png");
    if (!ofFile::doesFileExist("img/preview1.webp") || !previewImg2.load("img/preview1.webp")) {
        if (!ofFile::doesFileExist("image/demo-gradient.png") || !previewImg2.load("image/demo-gradient.png"))
            previewImg2.load("preview2.png");
    }
	if (const char* audit=std::getenv("GUIPPER_SHADER_AUDIT")) {
        if (!std::getenv("GUIPPER_USER_ROOT")) std::exit(EXIT_FAILURE);
        const bool passed=jp_shader_audit::run(*this,audit);
        jp_audio::shutdown(); std::exit(passed?EXIT_SUCCESS:EXIT_FAILURE);
    }
	if (std::getenv("GUIPPER_PERSISTENCE_TEST") != nullptr)
	{
		const bool passed = jp_persistence_test::run(*this);
        shutdownApp();
		std::exit(passed ? EXIT_SUCCESS : EXIT_FAILURE);
	}

	ofSetWindowTitle("GUIPPER");

	// After loadSettings: it auto-loads the default composition, which the
	// harness has to clobber with its own fixture.
	jp_uishot::setup(*this);

	// Banco de prueba de la captura de profundidad (Kinect v2 / Azure):
	// GUIPPER_KINECT_TEST=1 [GUIPPER_KINECT_SOURCE=azure|v2] abre la fuente,
	// espera frames, deja un Kinect seleccionado, guarda reporte + capturas y
	// sale. Sirve para verificar con hardware real sin tocar la UI a mano.
	if (std::getenv("GUIPPER_KINECT_TEST"))
	{
	    if (const char *source = std::getenv("GUIPPER_KINECT_SOURCE"))
	        JPbox_kinect2::setCaptureSource(std::string(source) == "azure" ?
	            JPbox_kinect2::Source::Azure : JPbox_kinect2::Source::KinectV2);
	    kinectTest = KinectTestState();
	    kinectTest.active = true;
	    kinectTest.started = ofGetElapsedTimef();
	    kinectTest.source = JPbox_kinect2::captureSource();
	    kinectTest.capture = JPbox_kinect2::acquireSharedCapture();
	}

	loadAspreset = true; // Default: drag XML as boxgroup. Press 't' to toggle to full session load.


	//.----------------------------------------------------------------/

#ifdef NDI
	// INIT NDI :
	//  Optionally set fbo readback using OpenGL pixel buffers
	ndiSender.SetReadback(); // Change to false to compare
	// Optionally set NDI asynchronous sending
	// instead of clocked at the specified frame rate (60fps default)
	ndiSender.SetAsync();
	// ndiSender.
	ndiSender.CreateSender(sendername, jp_constants::renderWidth, jp_constants::renderHeight);
//---------------------------------------------------/
#endif

	pantallaActiva = NODOS;

	// INIT SPOUT SENDER :
	ofBackground(COL_BG_DARK);
	ofEnableNormalizedTexCoords(); // explicitly normalize tex coords for ofBox

	strcpy(sendername, "Guipper"); // Set the sender name
	ofSetWindowTitle(sendername); // show it on the title bar

// ====== SPOUT =====
#ifdef SPOUT
	bInitialized = false; // Spout sender initialization

	// Create an OpenGL texture for data transfers
	sendertexture = 0; // make sure the ID is zero for the first time
	// InitGLtexture(sendertexture, jp_constants::renderWidth, jp_constants::renderHeight); //!?!??!!?
	// OK . Esto tira error si no pasas otros valores que no sean : ofGetWidth(), ofGetHeight().
	// HAbria que ver por que . . . . . Y si le tiras un resize la mata.
	// cout << "ANCHO VENTANA " << ofGetWidth() << endl;//1440
	// cout << "ALTO VENTANA " << ofGetHeight() << endl;//810
	// InitGLtexture(sendertexture, jp_constants::renderWidth, jp_constants::renderHeight); //!?!??!!?
	// InitGLtexture(sendertexture, jp_constants::renderWidth, jp_constants::renderHeight); //!?!??!!?

	resolution_spoutext = ofVec2f(jp_constants::renderWidth, jp_constants::renderHeight);
	// resolution_spoutext = ofVec2f(ofGetWidth(),ofGetHeight());

	// LA RECONCHA DEL PATO, NO HAY MANERA POSIBLE PARA QUE PASE EL SPOUT EN UNA RESOLUCION
	// MAS GRANDE QUE EN LA VENTANA DEL ORTO!??!?!?!?!?!
	//InitGLtexture(sendertexture,1920, 1080); //!?!??!!?
#endif

	// 3D drawing setup for a sender
	// glEnable(GL_DEPTH_TEST);							// enable depth comparisons and update the depth buffer
	// glHint(GL_PERSPECTIVE_CORRECTION_HINT, GL_NICEST);	// Really Nice Perspective Calculations
	//ofDisableArbTex(); // needed for textures to work
	// myTextureImage.loadImage("SpoutBox1.png");			// Load a texture image for the demo
	// If a default composition is configured, use it instead of savedirectory
	if (!defaultCompoPath.empty()) {
		savedirectory = defaultCompoPath;
	}
	if (!std::getenv("GUIPPER_CURATED_LIST")) loadSession(savedirectory);
	midiKeymap.load(jp::preferencePath("midi_keymap.xml"));
	registerSurfaces();
    if (std::getenv("GUIPPER_CURATED_LIST")) {
        ofSetWindowTitle("Guipper - Curado");
        enterScreen(SHADER_INDEX);
    }
    jp_perf_benchmark::setup(*this);
    jp::recordEvent("startup_complete");
    // Modo de verificacion del sync, sin tocar la UI: baja la biblioteca,
    // importa lo que compile, escribe un reporte en cache y sale.
    if (std::getenv("GUIPPER_JSE_SYNC_TEST"))
        startJpshadereditorSync(std::getenv("GUIPPER_JSE_FORCE") != nullptr);
    if (const char* health = std::getenv("GUIPPER_UPDATE_HEALTH_FILE")) {
        try {
            const std::filesystem::path marker(health);
            if (marker.parent_path() == jp::AppPaths::current().cache)
                jp::atomicWrite(marker, "ready");
        } catch (const std::exception& error) { ofLogError("updates") << error.what(); }
    }
}

bool ofApp::anyFieldFocused() const
{
	return jp_text_input::controller().focused() || focusedOptionsField >= 0 || focusedLiveOutputField >= 0 ||
		focusedSplitField >= 0 || boxes.textCaptureActive() ||
		(pantallaActiva == SHADER_INDEX && (shaderSearchFocused || shaderNameFocused || reviewCommentFocused || (shaderContextMenuOpen && shaderContextMenuInputFocused)));
}

void ofApp::clearFieldFocus()
{
    jp_text_input::controller().reset();
    shaderNameFocused = false;
    reviewCommentFocused=false;
    shaderContextMenuInputFocused = false;
	// Reverting, not just unfocusing: re-initialising a field group re-reads
	// the committed values, so an abandoned edit is discarded. The settings
	// screen already promised this on screen ("Click outside to cancel") while
	// actually leaving the typed text in the buffer.
	if (focusedOptionsField >= 0)
	{
		focusedOptionsField = -1;
		initOptionsFields();
	}
	if (focusedLiveOutputField >= 0)
	{
		focusedLiveOutputField = -1;

		initLiveOutputFields();
	}
	if (focusedSplitField >= 0)
	{
		focusedSplitField = -1;

	}
	boxes.cancelTextCapture();
	shaderSearchFocused = false;
}

// Declared once, here, so ESC / modality / click blocking all derive from the
// same table instead of from the order of early returns in the input handlers.
// These are adapters over the flags that already exist - no panel had to change
// how it stores its own state.
void ofApp::registerSurfaces()
{
	JPSurface s;

	s = JPSurface();
	s.id = s.order = SURFACE_INSPECTOR;
	s.isOpen = [this]() { return boxes.getInspectorBox() != nullptr; };
	s.close = [this]() { boxes.closeInspector(); };
	s.bounds = [this]() { return boxes.getInspectorBounds(); };
	surfaces.add(s);

	s = JPSurface();
	s.id = s.order = SURFACE_CUE_PANEL;
	s.isOpen = [this]() { return boxes.getCuePreviewBox() != nullptr; };
	s.close = [this]() { boxes.setCueBoxByIndex(-1); };
	s.bounds = [this]() { return boxes.getCuePanelBounds(); };
	surfaces.add(s);

	s = JPSurface();
	s.id = s.order = SURFACE_MAPPING_PANEL;
	s.isOpen = [this]() { return boxes.isMappingEditActive(); };
	s.close = [this]() { boxes.endMappingEdit(); };
	s.bounds = [this]() { return boxes.getMappingPanelBounds(); };
	surfaces.add(s);

	s = JPSurface();
	s.id = s.order = SURFACE_PAINT_PANEL;
	s.isOpen = [this]() { return boxes.isPaintEditActive(); };
	// endPaintEdit dismisses the colour picker first when it is open, so ESC
	// peels one layer at a time without the picker needing its own surface -
	// and getPaintPanelBounds grows to cover the popover, so clicks behind it
	// are blocked either way.
	s.close = [this]() { boxes.dismissPaintTopLayer(); };
	s.bounds = [this]() { return boxes.getPaintPanelBounds(); };
	surfaces.add(s);

	s = JPSurface();
	s.id = s.order = SURFACE_QUICK_IMAGES;
	s.isOpen = [this]() { return boxes.isQuickImageEditorOpen(); };
	s.close = [this]() { boxes.closeQuickImageEditor(); };
	s.bounds = [this]() { return boxes.getQuickImagePanelBounds(); };
	surfaces.add(s);

	// The paint panel's shortcuts dialog, registered separately from the panel so
	// the app-wide ESC rule closes it FIRST and its modality blocks the window
	// while it is up - the same shape as the MIDI conflict prompt.
	s = JPSurface();
	s.id = s.order = SURFACE_PAINT_HELP;
	s.modal = true;
	s.isOpen = [this]() { return boxes.isPaintHelpOpen(); };
	s.close = [this]() { boxes.closePaintHelp(); };
	s.bounds = [this]() { return boxes.getPaintHelpRect(); };
	surfaces.add(s);

	s = JPSurface();
	s.id = s.order = SURFACE_SHADER_EDITOR;
	s.isOpen = [this]() {
		return pantallaActiva == EDITOR && shaderEditor.isVisible();
	};
	s.close = [this]() { closeShaderEditorToMain(); };
	s.bounds = [this]() { return ofRectangle(); };
	surfaces.add(s);

    s = JPSurface();
    s.id = s.order = SURFACE_SHADER_BROWSER;
    s.isOpen = [this]() { return pantallaActiva == SHADER_INDEX || !shaderBrowserPointerButtons.empty(); };
    s.close = [this]() { enterScreen(NODOS); };
    s.bounds = [this]() {
        // Own the whole gesture, even if LOAD changes the screen or the mouse
        // leaves the panel. Draw-driven controls underneath must not inherit it.
        if (!shaderBrowserPointerButtons.empty()) return ofRectangle(0, 0, ofGetWidth(), ofGetHeight());
        auto bounds = getShaderBrowserLayout().panel;
        const auto inspector = getPreviewInspectorLayout().panel;
        if (inspector.width > 0) bounds.growToInclude(inspector);
        if (shaderContextMenuOpen) {
            const auto menuBounds = getShaderContextMenuBounds();
            if (menuBounds.width > 0) bounds.growToInclude(menuBounds);
        }
        return bounds;
    };
    surfaces.add(s);

	// No bounds: an editing field stacks and answers to ESC, but it must not
	// swallow clicks by position - clicking away from a field commits it.
	s = JPSurface();
	s.id = s.order = SURFACE_FIELD_EDIT;
	s.isOpen = [this]() { return anyFieldFocused(); };
	s.close = [this]() { clearFieldFocus(); };
	s.bounds = [this]() { return ofRectangle(); };
	surfaces.add(s);

	// The MIDI conflict prompt is modal within its screen; register it so the
	// app-wide ESC rule cancels it like any other modal. Its order comes from
	// jp_pointer so the prompt can scope its own drawing to the same number -
	// it used to be SURFACE_SAVE_MODAL - 1, a value nothing else could name.
	s = JPSurface();
	s.id = s.order = SURFACE_MIDI_CONFLICT;
	s.modal = true;
	s.isOpen = [this]() { return midiKeymap.hasConflictPrompt(); };
	s.close = [this]() { midiKeymap.cancelConflict(); };
	s.bounds = [this]() { return midiKeymap.conflictPromptRect(); };
	surfaces.add(s);

	s = JPSurface();
	s.id = s.order = SURFACE_DROPDOWN;
	// Real bounds: this was an empty rect, so an open dropdown never blocked
	// the controls it visually covers.
	s.bounds = [this]() {
		const ofRectangle audio = getAudioMenuBounds();
		return audio.getWidth() > 0.0f ? audio :
			midiKeymap.getOpenDropdownBounds();
	};
	s.isOpen = [this]() {
		return midiKeymap.hasOpenDropdown() ||
			liveOutputMenu != LIVE_OUTPUT_MENU_NONE ||
			audioMenuOpen;
	};
	s.close = [this]() {
		midiKeymap.closeDropdowns();
		liveOutputMenu = LIVE_OUTPUT_MENU_NONE;
		audioMenuOpen = false;
	};
	surfaces.add(s);

	s = JPSurface();
	s.id = s.order = jp_pointer::kDropdown + 1;
	s.isOpen = [this]{return pantallaActiva == NODOS && boxes.groupMenuOpen;};
	s.close = [this]{boxes.closeGroupMenu();};
	s.bounds = []{return ofRectangle(0,0,ofGetWidth(),ofGetHeight());};
	surfaces.add(s);

	s = JPSurface();
	s.id = s.order = jp_pointer::kDropdown + 2;
	s.isOpen = [this]{ return pantallaActiva == SHADER_INDEX && shaderContextMenuOpen; };
	s.close = [this]{ closeShaderContextMenu(); };
	s.bounds = [this]{ return getShaderContextMenuBounds(); };
	surfaces.add(s);

	s = JPSurface();
	s.id = s.order = SURFACE_SAVE_MODAL;
	s.modal = true;
	s.isOpen = [this]() { return saveModalActive; };
	s.close = [this]() { cancelSaveModal(); };
	s.bounds = [this]() { return ofRectangle(); };
	surfaces.add(s);

	// The node canvas must yield to anything stacked above it, not just to the
	// inspector and the mapping panel it happens to own.
	boxes.setExternalGuiHitTest([this](float x, float y) {
		return releasePanelOpen || surfaces.blockedAt(x, y, SURFACE_MAPPING_PANEL);
	});

	// Space pans the canvas, but space is also a character. anyFieldFocused does
	// not cover the save modal, so both are asked here rather than letting the
	// canvas guess.
	boxes.setExternalTextCaptureTest([this]() {
		return releasePanelOpen || anyFieldFocused() || saveModalActive;
	});

	// One pointer-owner rule for every control that opts into a layer.
	jp_pointer::setOcclusionTest([this](float x, float y, int order) {
        if(order<80&&jp_hand_ui::contains(x,y)&&!surfaces.modalOpen())return true;
		return jp_text_input::controller().gesture() || toastView.captures() || !toastView.hovered(x, y).empty() ||
            (releasePanelOpen && order < jp_pointer::kModal) || surfaces.blockedAt(x, y, order);
	});
}
// One way in to every screen.
//
// There used to be six copies of this, one per number key, plus a seventh in
// the tab-click chain that had already drifted from them. The line that matters
// most is hiding the shader editor: JPShaderEditor::wantsKeyCapture() is not
// gated on the screen and keyPressed returns unconditionally when it is true,
// so a screen switch that forgets it leaves the editor invisible but still
// swallowing every key - including the ones that would switch back - with no
// way out but the mouse, since its ESC surface requires pantallaActiva ==
// EDITOR and is therefore closed as far as the surface stack is concerned.
void ofApp::enterScreen(int screen)
{
    jp_perf::Scope event(screen==SHADER_INDEX ? "event.import.open" : pantallaActiva==SHADER_INDEX ? "event.import.close" : nullptr);
	const bool changed = pantallaActiva != screen;
    if (screen != SHADER_INDEX) {
        shaderNameFocused = false;
        shaderScrollbarDragging = false;
        closeShaderContextMenu();
        if (previewInspectorDrag >= 0) saveCuratedPreview();
        previewInspectorDrag = -1;
        previewInspectorScrollbarDrag = false;
    }
	pantallaActiva = screen;
	focusedOptionsField = -1;
	clearLiveOutputInteractionState();
	if (screen != EDITOR && shaderEditor.isVisible())
	{
		shaderEditor.setVisible(false);
	}
	switch (screen)
	{
	case OPCIONES:
		// Only on a real change: re-entering must not throw away text the user
		// has typed but not committed.
		if (changed)
		{
			initOptionsFields();
			optionsFieldsInitialized = true;
		}
		break;
	case SHADER_INDEX:
		// Keep screen shortcuts available until the search field is clicked.
		shaderSearchFocused = false;
		shaderSearchCursor = ofClamp(shaderSearchCursor, 0,
			(int)shaderSearchText.size());
		if (shaderFolders.empty() || std::getenv("GUIPPER_CURATED_LIST") || shaderUserLibrary || std::getenv("GUIPPER_USER_LIST")) scanShaders();
		else refreshSavedPresetsFolder();
		break;
	case EDITOR:
		shaderEditor.setVisible(true);
		break;
	default:
		break;
	}
}

void ofApp::update() {
    jp_perf::beginFrame();
    if (jp_perf::enabled()) jp_perf::gpu().poll();
    jp_perf::Scope profileUpdate("cpu.update");
    jp_perf_benchmark::update(*this);
    jp_hand::beginFrame();
    jp_hand_ui::beginFrame();
    if (kinectTest.active) updateKinectTest(*this);
    if(!boxes.loadWarnings.empty()){
        jp::Toast notice;notice.id="load-missing-boxes";notice.state=jp::ToastState::Warning;
        notice.message="Composicion abierta. Cajas no disponibles omitidas: ";
        for(size_t i=0;i<boxes.loadWarnings.size();++i){if(i)notice.message+=", ";notice.message+=boxes.loadWarnings[i];}
        toasts.publish(std::move(notice));boxes.loadWarnings.clear();
    }
    updateReview();
    // Sync con jpshadereditor: la red va en su hilo, la compilacion de cada
    // shader vuelve aca porque necesita el contexto GL vivo.
    jseSync.update();
    if (jseSync.takeRescan()) {
        const string keepSelection = getSelectedShaderPath();
        scanShaders();
        rebuildShaderFolderOrder();
        if (!keepSelection.empty()) {
            for (int folder = 0; folder < (int)shaderFolders.size(); ++folder)
                for (int shader = 0; shader < (int)shaderFolders[folder].shaders.size(); ++shader)
                    if (shaderFolders[folder].shaders[shader].path == keepSelection) {
                        selectedShaderFolder = folder;
                        selectedShaderIndex = shader;
                    }
        }
    }
    if (jseSync.status() == jp_shadereditor::Sync::Status::Failed && jseLastSummary != "failed") {
        jseLastSummary = "failed";
        jp::Toast notice;
        notice.id = "jse-sync";
        notice.state = jp::ToastState::Error;
        notice.message = (language == 0 ? "jpshadereditor sync failed: " : "Fallo el sync con jpshadereditor: ") +
            jseSync.lastError();
        toasts.publish(std::move(notice));
    }
    if (jseSync.status() == jp_shadereditor::Sync::Status::Finished && jseLastSummary.empty()) {
        jseLastSummary = "done";
        jp::Toast notice;
        notice.id = "jse-sync";
        notice.state = jseSync.failed() > 0 ? jp::ToastState::Warning : jp::ToastState::Success;
        notice.message = "jpshadereditor: " + ofToString(jseSync.imported()) +
            (language == 0 ? " imported" : " importados");
        if (jseSync.multipass() > 0)
            notice.message += " · " + ofToString(jseSync.multipass()) +
                (language == 0 ? " multipass pending" : " multipass pendientes");
        if (jseSync.failed() > 0)
            notice.message += " · " + ofToString(jseSync.failed()) + (language == 0 ? " failed" : " no compilan");
        if (jseSync.skipped() > 0)
            notice.message += " · " + ofToString(jseSync.skipped()) + (language == 0 ? " up to date" : " al dia");
        toasts.publish(std::move(notice));
    }
    if (std::getenv("GUIPPER_JSE_SYNC_TEST") && !jseSync.running()) {
        ofLogNotice("jpshadereditor") << "test: sync terminado, escribiendo reporte";
        ofJson report;
        report["status"] = jseSync.status() == jp_shadereditor::Sync::Status::Finished ? "finished" : "failed";
        report["error"] = jseSync.lastError();
        report["total"] = jseSync.total();
        report["imported"] = jseSync.imported();
        report["failed"] = jseSync.failed();
        report["multipass"] = jseSync.multipass();
        report["skipped"] = jseSync.skipped();
        ofJson results = ofJson::array();
        for (const auto &result : jseSync.results()) {
            ofJson item;
            item["name"] = result.name;
            item["file"] = result.file;
            item["error"] = result.error;
            item["parameters"] = result.parameters;
            item["multipass"] = result.multipass;
            results.push_back(item);
        }
        report["results"] = results;
        jp::atomicWrite(jp::AppPaths::current().cache / "jse-sync-report.json", report.dump(2));
        ofExit();
        return;
    }
    if (shaderOrderLanguage != language) {
        shaderNameFocused = false;
        rebuildShaderFolderOrder();
        if (pantallaActiva == SHADER_INDEX) ensureShaderSelectionVisible();
    }
    const double toastNow = ofGetElapsedTimef();
    toastView.layout(toasts, modalFont, ofGetWidth(), ofGetHeight());
    toasts.update(toastLastUpdate > 0 ? toastNow - toastLastUpdate : 0,
        toastView.hovered(ofGetMouseX(), ofGetMouseY()), toastBlocked());
    toastLastUpdate = toastNow;
    dispatchToastActions();
    if (updates.exitRequested()) {ofLogNotice("app") << "salida pedida por el servicio de updates";ofExit();return;}
    const auto lastCheck = updates.lastCheck;
    updates.check(false, std::time(nullptr));
    if (lastCheck != updates.lastCheck) saveReleasePreferences();
    const auto updateStatus=updates.status();
    if (updateStatus.state==jp::UpdateState::Available && announcedUpdate!=updateStatus.version) {
        announcedUpdate=updateStatus.version;
        jp::Toast notice;
        notice.id = "update"; notice.message = language == 0 ? "An update is available." : "Hay una actualización disponible.";
        notice.actions = {{"update", language == 0 ? "View update" : "Ver actualización"}};
        toasts.publish(std::move(notice));
    }
    if (!recoveryChecked) {
        recoveryChecked = true;
        recoveryCandidate = recovery.pending();
        if (!recoveryCandidate.empty()) {
            offerRecovery();
        }
    }
    // Keep the offered snapshot intact until the user resolves it.
    if (recoveryCandidate.empty()) { jp_perf::Scope stage("recovery.tick"); recovery.tick(boxes, ofGetElapsedTimef()); }

	const auto updateStart = ProfileClock::now();
	// Publishes last frame's media pass totals before this frame's boxes start
	// counting, so the overlay always reads a complete frame.
	jp_box_media_stats::beginFrame();
	boxes.setProfilingEnabled(isDebug);
	jp_uishot::update(*this);
	// Arming a learn from the canvas (Map mode) brings its screen up, so the
	// binding you just armed is visible and is not cancelled by the sync below.
	if (midiKeymap.consumeShowRequest()) pantallaActiva = MIDI_KEYMAP;
	midiKeymap.setPanelVisible(pantallaActiva == MIDI_KEYMAP);
	// Before boxes.update(): that is what drives JPParameter::update(), so
	// analysing after it would leave every audio-driven parameter a frame stale.
	auto stageStart = ProfileClock::now();
	jp_audio::update();
	smoothProfileValue(frameProfile.audioMs, elapsedProfileMs(stageStart));
	vector<string> requiredRenderSources;
	// Resolving here does double duty: it keeps the scheduler marking the right
	// box, and it is where a binding that no longer resolves gets retired.
	//
	// Guarded on a non-empty graph. Settings load before a composition does, so
	// without this every binding would be retired at startup before the boxes
	// it names have even been built.
	const bool graphLoaded = !boxes.boxes.empty();
	for (LiveOutputRuntime &output : liveOutputs)
	{
		if (output.config.sourceMode != LIVE_OUTPUT_FIXED_BOX) continue;
		JPbox *source = resolveLiveOutputSource(output.config);
		if (source == nullptr)
		{
			if (!graphLoaded) continue;
			// The box was deleted, or this is a different composition that
			// never had it. Fall back to MAIN Active so the output shows
			// something rather than going dark, and say so once.
			ofLogNotice("liveoutput")
				<< output.config.id << ": source '"
				<< (output.config.sourceBox.empty() ?
					output.config.sourceUid : output.config.sourceBox)
				<< "' is gone - reverting to MAIN Active";
			output.config.sourceMode = LIVE_OUTPUT_MAIN_ACTIVE;
			output.config.sourceUid.clear();
			output.config.sourceBox.clear();
			continue;
		}
		// The scheduler still marks by NAME, and only top-level boxes are ever
		// throttled - JPbox_preset::update renders its children unconditionally
		// - so passing the resolved box's current name covers every case that
		// needs covering.
		if (output.config.enabled) requiredRenderSources.push_back(source->name);
	}
	boxes.setRequiredRenderSources(requiredRenderSources);
	stageStart = ProfileClock::now();
	{ jp_perf::Scope stage("cpu.graph"); jp_perf::GpuScope gpuStage("gpu.graph"); boxes.update(); }
    { jp_perf::Scope stage("session.prepare"); boxes.pollSessionLoad(); }
    if(pantallaActiva==OPCIONES && transitionSettingsExpanded) updateTransitionPreview();
    if(!boxes.sessionPreparing()) toasts.close("transition-preparing");
    const auto &qualityState=boxes.mainTransitionState();
    if(qualityState.phase()==jp_transition::Phase::Running && !qualityState.reason().empty() &&
        (qualityState.scale()<1.f || qualityState.capture())) {
        const string key=ofToString(qualityState.seed())+":"+ofToString(qualityState.scale())+":"+ofToString(qualityState.capture());
        if(key!=lastTransitionQualityNotice) {
            lastTransitionQualityNotice=key;
            publishToast("transition-quality",jp::ToastState::Info,
                qualityState.capture()?(language==0?"Transition: outgoing captured to preserve performance.":"Transicion: captura de la escena saliente para mantener fluidez."):
                (language==0?"Transition: reduced render quality.":"Transicion: calidad de render reducida."));
        }
    }
	smoothProfileValue(frameProfile.boxesMs, elapsedProfileMs(stageStart));
	updateRetiredLiveOutputWindows();
	const float now = ofGetElapsedTimef();
	if (lastLiveOutputMonitorRefresh < 0.0f ||
		now - lastLiveOutputMonitorRefresh >= 2.0f)
	{
		refreshLiveOutputMonitors();
		for (int i = 0; i < (int)liveOutputs.size(); i++)
		{
			LiveOutputRuntime &output = liveOutputs[i];
			// Virtual screens have no monitor to lose; without this guard they
			// would be closed every two seconds.
			if (output.config.enabled && output.window &&
				!output.config.virtualMonitor &&
				resolveLiveOutputMonitor(output.config) < 0)
			{
				closeLiveOutputWindow(i, true);
				output.createAttempted = true;
			}
		}
	}

	// Auto-switch to EDITOR screen when a shader is opened from inspector/index
	if (shaderEditor.justOpened()) {
		shaderEditor.clearJustOpened();
		pantallaActiva = EDITOR;
	}

	stageStart = ProfileClock::now();
	midiKeymap.update();
	smoothProfileValue(frameProfile.midiMs, elapsedProfileMs(stageStart));

	// Clear the Import-page bind-waiting state once the MIDI message is captured
	// (or learning was cancelled elsewhere).
	if (importBindWaiting && !midiKeymap.isLearning()) {
		importBindWaiting = false;
	}

	stageStart = ProfileClock::now();
#ifdef SPOUT
	if (spoutActive && boxes.getBoxesSize() > 0) {
		ofClear(0);
		drawSpout();
	}
#endif

#ifdef NDI
	if (ndiActive) {
		if (ofFbo *output = boxes.getActiverender()) sendNDIOutput(*output);
	}
#endif
	smoothProfileValue(frameProfile.outputsMs, elapsedProfileMs(stageStart));

	stageStart = ProfileClock::now();
	updateOSC();
	smoothProfileValue(frameProfile.oscMs, elapsedProfileMs(stageStart));

	if (saveas_saver.activeflag) {
		// saveSession deja savedirectory en la ruta REAL; reasignarla acá con
		// la del diálogo volvía a desalinear guardado y carga.
		saveSession(saveas_saver.path, true);
		saveas_saver.activeflag = false;
	}

	// PARA MANEJAR UN PROCESO PARALELO QUE CARGA LOS ARCHIVOS.
	/*if (openloader.activeflag) {
		try
		{
			boxes.addBox(openloader.path);
			//if (openloader.activeFiletype == openloader.SHADER) {
				//boxes.addShaderBox(openloader.path);
		//	}
			//else if (openloader.activeFiletype == openloader.SAVEFILE) {
				//savedirectory = openloader.path;
				//boxes.load(savedirectory);
			//}
			//else if (openloader.activeFiletype == openloader.IMAGE) {
				//boxes.addImageBox(openloader.path);
			//}
			//else if (openloader.activeFiletype == openloader.VIDEO) {
				//boxes.addVideoBox(openloader.path);
			//}
		//}
		catch (const std::exception&)
		{
			cout << "COULD NOT OPEN FILE" << endl;
		}

		openloader.activeflag = false;
	}*/

	// Keep animated previews responsive without competing with the live graph
	// for a full-resolution render on every application frame.
	if ((previewShaderLoaded || previewPreset) && selectedShaderIndex >= 0 &&
		pantallaActiva == SHADER_INDEX) {
		const float now = ofGetElapsedTimef();
		if (lastPreviewRenderTime < 0.0f ||
			now - lastPreviewRenderTime >= PREVIEW_FRAME_INTERVAL) {
			renderShaderPreview(true);
		}
	}
	recordProfileValue(frameProfile.updateMs, frameProfile.updatePeakMs,
		elapsedProfileMs(updateStart));
	if (isDebug && (lastProfileLogTime < 0.0f ||
		now - lastProfileLogTime >= 1.0f))
	{
		lastProfileLogTime = now;
		const JPboxgroup::ProfileSnapshot &graph = boxes.getProfileSnapshot();
		cout << "PROFILE fps=" << ofToString(ofGetFrameRate(), 2)
			<< " update=" << ofToString(frameProfile.updateMs, 2)
			<< " draw=" << ofToString(frameProfile.drawMs, 2)
			<< " graph=" << ofToString(frameProfile.boxesMs, 2)
			<< " main=" << ofToString(graph.mainGraphMs, 2)
			<< " group=" << ofToString(graph.groupViewMs, 2)
			<< " audio=" << ofToString(frameProfile.audioMs, 2)
			<< " outputs=" << ofToString(frameProfile.outputsMs, 2)
			<< " osc=" << ofToString(frameProfile.oscMs, 2)
			<< endl;
	}
}
void ofApp::draw() {
    jp_perf::Scope profileDraw("cpu.draw");
    jp_perf::GpuScope gpuDraw("gpu.draw");
    jp_text_input::spanish()=language!=0;
    jp_text_input::controller().beginFrame();
	const auto drawStart = ProfileClock::now();
	jp_uishot::poisonWindowStateForTest();
	// FBO updates and shared output-window contexts may finish with a render-
	// sized viewport or clip. Window drawing must never inherit either state.
	jp_gl::resetWindowDrawState(ofGetWidth(), ofGetHeight());
	ofClear(0, 0, 0, 255);
	if (pantallaActiva == NODOS) {
		boxes.drawNodeEditorBackground(ofGetWidth(), ofGetHeight());
		drawScreenTabs();
		boxes.draw();
		ofSetColor(COL_TEXT_PRIMARY);
		// outletimg.draw(ofGetWidth() / 2, ofGetHeight() / 2, 200, 200);
		if (advancedDebug) {
			draw_debugAdvanced();
		}
		else if (isDebug) {
			draw_debugInfo();
		}
	}
	else if (pantallaActiva == SHADER_INDEX) {
		// Draw the live node canvas behind so the right (uncovered) half shows
		// it; a LOADed box appears there for immediate visual feedback.
		boxes.drawNodeEditorBackground(ofGetWidth(), ofGetHeight());
		boxes.draw(getPreviewInspectorLayout().panel.width <= 0);
		drawScreenTabs();
		draw_shaderindex();
	}
	else if (pantallaActiva == EDITOR) {
		// Draw active render as background behind the editor
		boxes.draw_activerender(ofGetWidth(), ofGetHeight());
		drawScreenTabs();
		shaderEditor.draw();
	}
	else {
		drawScreenTabs();
		boxes.draw_activerender(ofGetWidth(), ofGetHeight());
	}
	if (pantallaActiva == TUTORIAL) {
		draw_instrucciones();
	}
	if (pantallaActiva == OPCIONES) {
		draw_opciones();
	}
	if (pantallaActiva == AUDIO_DEBUG) {
		draw_audio();
	}
	midiKeymap.drawMappingTargets();
	if (pantallaActiva == MIDI_KEYMAP) {
		midiKeymap.draw();
	}

	drawScreenTabs();

	if (!saveModalActive && !releasePanelOpen) jp_hand_ui::draw();
	if (saveModalActive || releasePanelOpen) jp_text_input::controller().beginFrame();
	drawSaveModal();
    jp_text_input::controller().endFrame();
    drawReleasePanel();
    toastView.layout(toasts, modalFont, ofGetWidth(), ofGetHeight());
    toastView.draw(toasts, modalFont, toastBlocked(), language != 0);

	// Above every panel and modal: a tooltip that a later panel paints over is
	// the bug this deferral exists to fix.
	jp_tooltip::drawPending();

	// LAST: grabScreen is glReadPixels on the back buffer, so it must run
	// before the swap.
	jp_uishot::draw(*this);
	recordProfileValue(frameProfile.drawMs, frameProfile.drawPeakMs,
		elapsedProfileMs(drawStart));

	// Banco de prueba de Kinect: grabScreen lee el frame ya dibujado, asi que
	// la captura va al final del draw y no en update().
	if (kinectTest.active && kinectTest.phase == 1 &&
		ofGetElapsedTimef() - kinectTest.phaseStart > 1.2)
	{
		ofImage shot;
		shot.grabScreen(0, 0, ofGetWidth(), ofGetHeight());
		shot.save(jp::AppPaths::current().cache / "kinect-inspector.png");
		writeKinectTestReport(*this);
		kinectTest.active = false;
		ofExit();
	}
}
void ofApp::queryGpuInfo() {
	// glGetString returns a pointer owned by the driver that stays valid for
	// the life of the context, and returns null if called with no context
	// current or with an unsupported enum - so every one is guarded.
	auto glString = [](GLenum name) -> string {
		const GLubyte *value = glGetString(name);
		return value != nullptr ?
			string(reinterpret_cast<const char *>(value)) : string("unknown");
	};
	gpuVendor = glString(GL_VENDOR);
	gpuRenderer = glString(GL_RENDERER);
	gpuGlVersion = glString(GL_VERSION);
	gpuGlslVersion = glString(GL_SHADING_LANGUAGE_VERSION);

	// Logged as well as drawn: the overlay needs GUIPPER_PROFILE and someone
	// looking at the screen, whereas a bug report from another machine usually
	// arrives as a console log and nothing else.
	ofLogNotice("gpu") << "renderer: " << gpuRenderer;
	ofLogNotice("gpu") << "vendor:   " << gpuVendor;
	ofLogNotice("gpu") << "gl:       " << gpuGlVersion;
	ofLogNotice("gpu") << "glsl:     " << gpuGlslVersion;
}

jp_debug::Report ofApp::buildDebugReport()
{
	jp_debug::Report report;
	report.renderWidth = jp_constants::renderWidth;
	report.renderHeight = jp_constants::renderHeight;
	report.boxCount = boxes.getBoxesSize();

	// Every box owns one render-resolution FBO. Counting allocated ones rather
	// than boxes, because a box whose FBO never allocated costs nothing and
	// showing it would inflate the figure.
	int allocated = 0;
	for (JPbox *box : boxes.boxes)
	{
		if (box != nullptr && box->fbo.isAllocated()) ++allocated;
	}
	report.fboCount = allocated;
	report.fboBytes = jp_debug::fboBytes(report.renderWidth,
		report.renderHeight, allocated);

	// Cameras: the pool is refcounted and shared between CAM and CAM DEPTH
	// boxes, so the user count is the interesting number - it is what tells you
	// two boxes are on one device rather than two devices being open.
	for (const auto &entry : JPbox_cam::openCameraSources())
	{
		jp_debug::SourceRow row;
		row.kind = "CAM";
		row.label = "/dev/video" + ofToString(entry.first);
		row.users = entry.second;
		row.live = true;
		report.sources.push_back(row);
	}

	// Kinect and NDI are read per box: their state lives on the box, not in a
	// pool that can be enumerated.
	for (JPbox *box : boxes.boxes)
	{
		if (box == nullptr) continue;
		if (box->getTipo() == JPbox::KINECT2BOX)
		{
			jp_debug::SourceRow row;
			row.kind = "KINECT";
			row.label = box->name;
			row.detail = JPbox_kinect2::isDriverAvailable() ?
				"driver present" : "NO DRIVER";
			row.users = -1;
			row.live = JPbox_kinect2::isDriverAvailable();
			report.sources.push_back(row);
		}
		else if (box->getTipo() == JPbox::IPHONELIDARBOX)
		{
			JPbox_iphonelidar *phone = dynamic_cast<JPbox_iphonelidar *>(box);
			jp_debug::SourceRow row;
			row.kind = "IPHONE";
			row.label = box->name;
			row.detail = phone != nullptr ? phone->getCaptureStatus() :
				"NOT AVAILABLE";
			row.users = -1;
			row.live = JPbox_iphonelidar::isDriverAvailable();
			report.sources.push_back(row);
		}
#ifdef NDI
		else if (box->getTipo() == JPbox::NDIBOX)
		{
			JPbox_ndi *ndi = dynamic_cast<JPbox_ndi *>(box);
			if (ndi != nullptr)
			{
				jp_debug::SourceRow row;
				row.kind = "NDI";
				row.label = box->name;
				row.detail = ndi->bInitialized ?
					string(ndi->SenderName) : string("not connected");
				row.users = -1;
				row.live = ndi->bInitialized;
				report.sources.push_back(row);
			}
		}
#endif
	}

	report.transitionLerp = boxes.getTransitionLerp();
	report.transitionMs = boxes.getTransitionDurationMs();
	report.transitionType = boxes.getTransitionType();
	return report;
}

void ofApp::draw_debugAdvanced()
{
	const jp_debug::Report report = buildDebugReport();
	// The same rows the plain view prints, from the same builder - the panel is a
	// superset, not a second opinion.
	vector<DebugRow> rows = buildDebugRows();

	// Appended here rather than inside buildDebugRows so the plain view keeps the
	// shape it has always had.
	{
		DebugRow r;
		r.section = "SOURCES & MEMORY";
		r.label = "FBOs";
		r.value = ofToString(report.fboCount) + " allocated,  ~" +
			jp_debug::formatBytes(report.fboBytes) + " VRAM";
		rows.push_back(r);
		if (report.sources.empty())
		{
			DebugRow none;
			none.label = "sources";
			none.value = "none open";
			rows.push_back(none);
		}
		else
		{
			for (const jp_debug::SourceRow &srow : report.sources)
			{
				DebugRow sr;
				sr.label = srow.kind;
				sr.value = srow.label +
					(srow.users >= 0 ? ("   shared by " + ofToString(srow.users))
									 : string()) +
					(srow.detail.empty() ? string() : ("   " + srow.detail));
				sr.alert = !srow.live;
				rows.push_back(sr);
			}
		}
	}

	// --- metrics -----------------------------------------------------------
	const float padX = 18.0f;
	const float padY = 16.0f;
	const float lineH = 18.0f;
	const float headingH = 22.0f;
	const float sectionGap = 14.0f;
	const float titleH = 30.0f;
	const float labelGap = 16.0f;
	const float colGap = 34.0f;

	// A FIXED-WIDTH TABLE. NOTHING here is measured from live text.
	//
	// Measuring was the bug, twice over. First the values: "3.19" becoming
	// "10.25" widened its column, which moved the panel edge and slid the whole
	// right-hand column sideways. Then the labels, which looked safe because
	// they are fixed strings - except the SLOWEST BOXES section's labels are BOX
	// NAMES, so the panel jumped a whole column's width the moment the sort
	// order brought "mixdisplacescalefalopa" into the top five.
	//
	// So every width is a reserve. 400 on the left because the GPU string is
	// ~360px and at 320 it overflowed into the right column's labels.
	const float valueWLeft = 400.0f;
	const float valueWRight = 250.0f;
	const float labelWNarrow = 150.0f;   // fixed labels: "active sequence", "outputs"
	const float labelWNames = 215.0f;    // sections whose labels are box names

	// Group into sections so a section is never split across the fold.
	struct Section { string heading; vector<DebugRow> rows; float labelW = 0.0f; };
	vector<Section> sections;
	for (const DebugRow &r : rows)
	{
		if (!r.section.empty() || sections.empty())
		{
			Section sec;
			sec.heading = r.section;
			// The only section whose labels are not fixed strings gets the wider
			// reserve. Declared by section rather than measured, so a long box
			// name cannot move anything.
			sec.labelW = r.section == "SLOWEST BOXES (CPU ms)" ?
				labelWNames : labelWNarrow;
			sections.push_back(sec);
		}
		sections.back().rows.push_back(r);
	}
	auto sectionHeight = [&](const Section &sec) {
		return headingH + lineH * (float)sec.rows.size() + sectionGap;
	};

	// Two columns, because one is taller than the window at a readable line
	// height - the single-column version clipped its last rows off the bottom.
	vector<float> heights;
	for (const Section &sec : sections) heights.push_back(sectionHeight(sec));
	const size_t split = jp_debug::balanceSplit(heights);

	auto columnHeight = [&](size_t from, size_t to) {
		float h = 0.0f;
		for (size_t i = from; i < to && i < sections.size(); ++i)
			h += sectionHeight(sections[i]);
		return h;
	};
	auto columnLabelW = [&](size_t from, size_t to) {
		float w = labelWNarrow;
		for (size_t i = from; i < to && i < sections.size(); ++i)
			w = std::max(w, sections[i].labelW);
		return w;
	};
	const float labelWLeftCol = columnLabelW(0, split);
	const float labelWRightCol = columnLabelW(split, sections.size());
	const float leftW = labelWLeftCol + valueWLeft;
	const float rightW = labelWRightCol + valueWRight;
	const float panelH = padY * 2.0f + titleH +
		std::max(columnHeight(0, split),
			columnHeight(split, sections.size())) - sectionGap;
	float panelW = padX * 2.0f + leftW + colGap + rightW;

	const float x = 20.0f;
	// The FRAME is kept on screen. Text is never shortened, so on a narrow
	// window a long value can still reach past this edge; the clamp only stops
	// the panel itself being drawn mostly off-screen.
	panelW = std::min(panelW, (float)ofGetWidth() - x * 2.0f);
	const float y = std::max(12.0f, ofGetHeight() - panelH - 20.0f);

	ofPushStyle();
	ofSetRectMode(OF_RECTMODE_CORNER);
	ofFill();
	ofSetColor(ofColor(COL_BG_PANEL, 242));
	ofDrawRectRounded(x, y, panelW, panelH, 6.0f);
	ofNoFill();
	ofSetColor(ofColor(COL_ACCENT_CYAN, 110));
	ofDrawRectRounded(x, y, panelW, panelH, 6.0f);
	ofFill();

	float ty = y + padY + lineH * 0.7f;
	ofSetColor(COL_ACCENT_CYAN);
	font_p.drawString("DEBUG ADVANCED", x + padX, ty);
	{
		const string hint = "ctrl+D to close";
		ofSetColor(COL_TEXT_MUTED);
		font_p.drawString(hint, x + panelW - padX - font_p.stringWidth(hint), ty);
	}

	auto drawColumn = [&](size_t from, size_t to, float cx, float cw,
		float colLabelW) {
		float cy = y + padY + titleH;
		// The rule between label and value is what makes it read as a table
		// rather than two lists that happen to be near each other.
		const float ruleX = cx + colLabelW - labelGap * 0.5f;
		const float ruleTop = cy - lineH * 0.4f;
		float ruleBottom = ruleTop;

		for (size_t i = from; i < to && i < sections.size(); ++i)
		{
			const Section &sec = sections[i];
			if (!sec.heading.empty())
			{
				ofSetColor(COL_ACCENT_CYAN);
				font_p.drawString(sec.heading, cx, cy);
				ofSetColor(ofColor(COL_ACCENT_CYAN, 55));
				ofDrawLine(cx, cy + 6.0f, cx + cw, cy + 6.0f);
			}
			cy += headingH;
			for (const DebugRow &r : sec.rows)
			{
				const float lx = cx + (r.indent ? 12.0f : 0.0f);
				// Never truncated. The column was measured from the longest
				// label, so every one fits by construction.
				ofSetColor(COL_TEXT_MUTED);
				font_p.drawString(r.label, lx, cy);
				if (!r.value.empty())
				{
					const bool alarming =
						(r.label == "active sequence" && boxes.activeSequence) ||
						(r.label == "transition" &&
							r.value.find("RUNNING") != string::npos);
					ofSetColor(r.alert ? COL_ACCENT_RED :
						(alarming ? COL_ACCENT_GOLD : COL_TEXT_SECONDARY));
					// Always at the same x, whatever the value says.
					font_p.drawString(r.value, cx + colLabelW, cy);
				}
				cy += lineH;
			}
			ruleBottom = cy - lineH * 0.6f;
			cy += sectionGap;
		}
		ofSetColor(ofColor(COL_BORDER_MUTED, 90));
		ofDrawLine(ruleX, ruleTop, ruleX, ruleBottom);
	};
	drawColumn(0, split, x + padX, leftW, labelWLeftCol);
	drawColumn(split, sections.size(), x + padX + leftW + colGap, rightW,
		labelWRightCol);
	ofPopStyle();
}

vector<ofApp::DebugRow> ofApp::buildDebugRows()
{
	vector<DebugRow> rows;
	auto row = [&](const string &section, const string &label,
		const string &value, bool indent = false) {
		DebugRow r;
		r.section = section; r.label = label; r.value = value; r.indent = indent;
		rows.push_back(r);
	};

	// --- SYSTEM: what is actually running the show --------------------------
	// First because when the frame rate disappoints, the GPU actually being
	// driven is the thing worth ruling out before anything else.
	row("SYSTEM", "GPU", gpuRenderer);
	row("", "driver", gpuVendor + "  |  GL " + gpuGlVersion, true);
	row("", "render size", ofToString(jp_constants::renderWidth) + " x " +
		ofToString(jp_constants::renderHeight));
	row("", "compo", ofFilePath::getFileName(savedirectory).empty() ?
		"none" : ofFilePath::getFileName(savedirectory));

	// --- GRAPH: what is in the patch right now -----------------------------
	row("GRAPH", "boxes", ofToString(boxes.getBoxesSize()));
	// The index alone was unreadable - it is the box NAME people know.
	string activeName = "none";
	if (activerender >= 0 && activerender < (int)boxes.boxes.size() &&
		boxes.boxes[activerender] != nullptr)
	{
		activeName = boxes.boxes[activerender]->name;
	}
	row("", "active render", "#" + ofToString(activerender) + "  " + activeName);
	// A bool printed as 0/1 told you nothing about which way round it was.
	row("", "active sequence", boxes.activeSequence ?
		"ON - cycling " + boxes.sequenceViewLabel() : "off");
	const char *typeNames[] = {"MIX", "WARP", "DITHER"};
	const int ttype = boxes.getTransitionType();
	const string typeName = (ttype >= 0 && ttype < 3) ? typeNames[ttype] :
		("type " + ofToString(ttype));
	const float lerp = boxes.getTransitionLerp();
	row("", "transition", typeName + "  " +
		ofToString(boxes.getTransitionDurationMs(), 0) + " ms  " +
		(lerp < 1.0f ? ("RUNNING " + ofToString(lerp, 2)) : string("settled")));

	// --- FRAME: where the milliseconds go ----------------------------------
	// Every number here is CPU time for one frame, which is why the section
	// says so once instead of every line repeating it.
	row("FRAME (CPU ms)", "update", ofToString(frameProfile.updateMs, 2) +
		"   peak " + ofToString(frameProfile.updatePeakMs, 2));
	// One per row rather than a single crowded line: in a table the point is
	// that every number sits in the same column, and five of them strung
	// together on one line could not line up with anything.
	row("", "audio", ofToString(frameProfile.audioMs, 2), true);
	row("", "graph", ofToString(frameProfile.boxesMs, 2), true);
	row("", "MIDI", ofToString(frameProfile.midiMs, 2), true);
	row("", "outputs", ofToString(frameProfile.outputsMs, 2), true);
	row("", "OSC", ofToString(frameProfile.oscMs, 2), true);
	row("", "draw", ofToString(frameProfile.drawMs, 2) +
		"   peak " + ofToString(frameProfile.drawPeakMs, 2));
	// One decimal: the third was noise.
	row("", "fps", ofToString(ofGetFrameRate(), 1) + "   budget 16.67 ms at 60");

	const JPboxgroup::ProfileSnapshot &graph = boxes.getProfileSnapshot();
	row("GRAPH UPDATE (CPU ms)", "parameters", ofToString(graph.parametersMs, 2));
	row("", "main graph", ofToString(graph.mainGraphMs, 2));
	row("", "group view", ofToString(graph.groupViewMs, 2));
	row("", "cue draft", ofToString(graph.cueDraftMs, 2));
	row("", "transition", ofToString(graph.transitionMs, 2));
	// A skip is invisible by design, so without this a regression that
	// re-renders every frame would look perfectly fine.
	row("", "media passes",
		ofToString(jp_box_media_stats::getRendered()) + " drawn, " +
		ofToString(jp_box_media_stats::getSkipped()) + " skipped");

	// --- SLOWEST BOXES: the list had no heading and read as noise -----------
	vector<JPboxgroup::ProfileEntry> slowBoxes = graph.boxes;
	std::sort(slowBoxes.begin(), slowBoxes.end(),
		[](const JPboxgroup::ProfileEntry &a,
			const JPboxgroup::ProfileEntry &b) {
			return a.averageMs > b.averageMs;
		});
	if (slowBoxes.empty())
	{
		row("SLOWEST BOXES (CPU ms)", "none measured", "");
	}
	else
	{
		for (int i = 0; i < std::min(5, (int)slowBoxes.size()); ++i)
		{
			const JPboxgroup::ProfileEntry &entry = slowBoxes[i];
			row(i == 0 ? "SLOWEST BOXES (CPU ms)" : "", entry.name,
				ofToString(entry.averageMs, 2) + "   peak " +
				ofToString(entry.peakMs, 2));
		}
	}
	return rows;
}

vector<string> ofApp::buildDebugLines()
{
	vector<string> lines;
	for (const DebugRow &r : buildDebugRows())
	{
		lines.push_back(r.value.empty() ? r.label :
			(string(r.indent ? "  " : "") + r.label + " : " + r.value));
	}
	return lines;
}

void ofApp::draw_debugInfo() {
	// Unchanged on screen: walks upward from the window edge, so the first line
	// built lands at the bottom.
	float sepy = 20;
	float posy = ofGetHeight();
	for (const string &line : buildDebugLines())
	{
		font_p.drawString(line, 30, posy -= sepy);
	}
}
// Greedy word wrap. Nothing in the codebase did this before: the old help
// hard-wrapped its longest lines by hand inside the string array, so they never
// re-flowed when the window changed size.
static vector<string> wrapText(const ofTrueTypeFont &font, const string &text,
	float maxWidth)
{
	// The wrapping itself lives in jp_textwrap so it can be tested without a GL
	// context; this only binds the font to it.
	return jp_textwrap::wrap(
		[&font](const string &s) { return font.stringWidth(s); },
		text, maxWidth);
}

// Which section the reader is currently inside: the last one whose heading has
// passed the top of the view. Answered in one place so the highlight and any
// future "you are here" cue cannot disagree.
int ofApp::helpSectionAtScroll(const HelpLayout &l) const
{
	int current = l.sections.empty() ? -1 : 0;
	for (int i = 0; i < (int)l.sections.size(); i++)
	{
		// A few pixels of tolerance, so clicking an item highlights it rather
		// than the one above by a rounding error.
		if (l.sections[(std::size_t)i].y <= helpScroll + 4.0f) current = i;
	}
	return current;
}

void ofApp::setHelpLanguage(int selected)
{
	language = ofClamp(selected, 0, 1);
	jp_help::setLanguage(language);
	helpScroll = 0.0f;
	helpIndexScroll = 0.0f;
	helpScrollbarDragging = false;
	helpIndexScrollbarDragging = false;
	helpIndexFollowPending = true;
	helpCacheLang = -1;
}

void ofApp::setHelpIndexScroll(float value, const HelpLayout &l)
{
	helpIndexScroll = ofClamp(value, 0.0f, l.indexMaxScroll);
	// A reader deliberately browsing the index gets to keep that position until
	// the document itself moves again.
	helpIndexFollowPending = false;
}

void ofApp::keepActiveHelpSectionVisible(const HelpLayout &l)
{
	if (l.indexPanel.isEmpty() || l.sections.empty())
	{
		helpIndexScroll = 0.0f;
		helpIndexFollowPending = false;
		return;
	}

	const int active = helpSectionAtScroll(l);
	if (active < 0 || active >= (int)l.sections.size()) return;
	const HelpSection &section = l.sections[(std::size_t)active];
	const float top = section.indexY;
	const float bottom = top + l.indexItemH;
	if (top < helpIndexScroll)
	{
		helpIndexScroll = top;
	}
	else if (bottom > helpIndexScroll + l.indexViewH)
	{
		helpIndexScroll = bottom - l.indexViewH;
	}
	helpIndexScroll = ofClamp(helpIndexScroll, 0.0f, l.indexMaxScroll);
	helpIndexFollowPending = false;
}

void ofApp::setHelpContentScroll(float value, const HelpLayout &l)
{
	helpScroll = ofClamp(value, 0.0f, l.maxScroll);
	helpIndexFollowPending = true;
	keepActiveHelpSectionVisible(l);
}

// Lays out one keyboard per section and pushes the rows below it down.
//
// Runs after the rows are measured, because a section's keys come from its own
// rows. It lives INSIDE the content rather than pinned under the header: a
// pinned board whose height depends on the section you are reading would feed
// back into the scroll clamp - scroll picks the section, the section picks the
// height, the height changes maxScroll - and could oscillate at a boundary.
// Scrolling with its section also puts each board where its shortcuts are.
//
// Keyed on the SECTION, not on Scope, and those differ: the SHADER EDITOR
// section carries a row tagged Scope::Nodes. It is also what keeps a cap
// honest - DEL means four different things across the table, and the letters
// mean one thing in NODES and another in PAINT - because only one section's
// board is ever on screen.
void ofApp::buildHelpKeyboards(HelpLayout &l) const
{
	if (l.sections.empty() || l.rows.empty()) return;

	const std::vector<jp_help::Line> &table = jp_help::table();

	// Geometry is the same for every board, so measure it once.
	float widest = 0.0f;
	for (const auto &row : jp_keymap::board())
	{
		float units = 0.0f;
		for (const jp_keymap::Key &key : row) units += key.units;
		widest = std::max(widest, units);
	}
	const float pad = 8.0f;
	const float gap = 3.0f;
	// A keyboard has a natural size. Stretching it across the document made
	// every key extremely wide and only 21px tall, which read as a strip of
	// buttons rather than a keyboard. Cap the unit and centre the resulting
	// board; on narrow windows it still contracts to the available width.
	const float maxBoardW = std::min(l.contentW, 720.0f);
	const float availableUnit = std::max(8.0f,
		(maxBoardW - pad * 2.0f - gap * (widest - 1.0f)) / widest);
	const float unitW = ofClamp(availableUnit, 8.0f, 36.0f);
	const float keysNaturalW = pad * 2.0f + widest * unitW +
		gap * (widest - 1.0f);
	const float boardW = std::min(l.contentW, keysNaturalW);
	const float boardX = l.contentX + (l.contentW - boardW) * 0.5f;
	const float capH = ofClamp(unitW * 0.68f, 16.0f, 24.0f);
	const float keysH = pad * 2.0f +
		(float)jp_keymap::board().size() * (capH + gap) - gap;
	// The hover explanation belongs to the keyboard. Keeping a permanent
	// footer makes its presence layout-neutral and prevents it from painting
	// over the first shortcut row below.
	const float footerH = 32.0f;
	const float boardH = keysH + footerH;

	float shift = 0.0f;
	std::size_t sectionIndex = 0;
	for (std::size_t i = 0; i < l.rows.size(); i++)
	{
		HelpRow &row = l.rows[i];
		row.y += shift;

		const bool opensSection = row.kind == jp_help::Kind::Heading &&
			sectionIndex < l.sections.size();
		if (!opensSection) continue;

		HelpSection &section = l.sections[sectionIndex++];
		section.y = row.y;

		// Which keys the rows of this section name, and what each one does.
		// First claim wins, so a section mentioning a key twice does not flip
		// between two labels.
		std::vector<std::pair<string, string>> claimed;
		for (std::size_t k = i + 1; k < l.rows.size() && k < table.size(); k++)
		{
			if (l.rows[k].kind == jp_help::Kind::Heading) break;
			const string phys = table[k].phys;
			if (phys.empty()) continue;
			const string what = l.rows[k].desc.empty() ? l.rows[k].keys
													   : l.rows[k].desc[0];
			for (const string &id : jp_keymap::parse(phys))
			{
				bool already = false;
				for (const auto &c : claimed) if (c.first == id) already = true;
				if (!already) claimed.push_back({id, what});
			}
		}
		// No keys, no keyboard. OSC, the shader uniforms and audio have none,
		// and an empty board would say less than no board at all.
		if (claimed.empty()) continue;

		section.keyboardY = row.y + row.h + 6.0f;
		section.keyboardH = boardH;
		section.keyboardKeysH = keysH;
		section.keyboardX = boardX;
		section.keyboardW = boardW;
		float capY = pad;
		for (const auto &boardRow : jp_keymap::board())
		{
			float rowUnits = 0.0f;
			for (const jp_keymap::Key &key : boardRow) rowUnits += key.units;
			const float rowW = rowUnits * unitW + gap * (rowUnits - 1.0f);
			// Real keyboard rows are staggered. Centring each row provides that
			// silhouette while keeping the declarative key map unchanged.
			float x = pad + std::max(0.0f,
				(boardW - pad * 2.0f - rowW) * 0.5f);
			for (const jp_keymap::Key &key : boardRow)
			{
				const float w = unitW * key.units + gap * (key.units - 1.0f);
				HelpKeyCap cap;
				cap.bounds = ofRectangle(boardX + x,
					section.keyboardY + capY, w, capH);
				cap.cap = key.cap;
				for (const auto &c : claimed)
				{
					if (c.first != key.id) continue;
					cap.label = c.second;
					cap.lit = true;
				}
				section.caps.push_back(cap);
				x += w + gap;
			}
			capY += capH + gap;
		}

		// Everything after this heading moves down by the board plus its air.
		const float band = boardH + 14.0f;
		shift += band;
	}
	l.contentH += shift;
}

ofApp::HelpLayout ofApp::getHelpLayout() const
{
	const ofRectangle frame = jp_screen::frame();
	const ofRectangle body = jp_screen::body(frame);
	HelpLayout &l = helpLayoutCache;

	// Wrapping measures every string in the table, so rebuild only when
	// something that changes the wrap changed. frame and body are pure
	// functions of the window size, so body's size is the whole geometry key.
	const bool reuse = helpCacheLang == language &&
		std::abs(l.body.width - body.width) < 0.5f &&
		std::abs(l.body.height - body.height) < 0.5f;

	if (!reuse)
	{
		l = HelpLayout();
		l.frame = frame;
		l.body = body;
		l.langBtn = jp_screen::actionSlot(frame, 0, 52.0f);

		const float scrollbarW = 6.0f;
		// Wide HELP is a document workspace: the index stays at the left and the
		// content uses everything to its right. Long prose is still wrapped to a
		// readable measure below; cards, rules and keyboards get the extra width.
		const float kIndexW = 190.0f;
		const float kIndexGap = 24.0f;
		const bool roomForIndex = body.width >=
			jp_screen::kContentMaxW + kIndexW + kIndexGap + scrollbarW + 20.0f;
		const float indexW = roomForIndex ? kIndexW : 0.0f;
		if (roomForIndex)
		{
			l.indexPanel = ofRectangle(body.x, body.y, indexW, body.height);
		}

		const float textLeft = body.x + indexW + (roomForIndex ? kIndexGap : 0.0f);
		const float availableW = std::max(0.0f,
			body.getMaxX() - textLeft - scrollbarW - 10.0f);
		l.contentW = availableW;
		l.contentX = textLeft;
		l.keysW = ofClamp(l.contentW * 0.18f, 118.0f, 160.0f);
		l.descX = l.contentX + l.keysW + 12.0f;

		const float kRowH = 17.0f;    // first line of a row
		const float kWrapH = 15.0f;   // each wrapped continuation
		const float kGapH = 9.0f;
		const float kHeadLead = 22.0f;
		const float kHeadH = 26.0f;   // heading text plus its rule
		const float kTagW = 62.0f;    // reserved so a NODES tag never collides

		const std::vector<jp_help::Line> &helpTable = jp_help::table();
		const float readableW = std::min(860.0f, l.contentW);
		float y = 0.0f;
		for (std::size_t lineIndex = 0; lineIndex < helpTable.size(); lineIndex++)
		{
			const jp_help::Line &src = helpTable[lineIndex];
			HelpRow r;
			r.kind = src.kind;
			r.scope = src.scope;
			r.keys = src.keys;
			const string copy = jp_help::text(src, language);

			// The first six source rows form one visual orientation block. They stay
			// present as rows so buildHelpKeyboards keeps exact table alignment.
			if (lineIndex == 0 && helpTable.size() >= 6)
			{
				l.intro.active = true;
				l.intro.y = y;
				l.intro.titleY = y + 24.0f;
				l.intro.title = copy;
				l.intro.leadY = y + 52.0f;
				l.intro.lead = wrapText(jp_constants::inspector_body_font,
					jp_help::text(helpTable[1], language),
					std::min(820.0f, std::max(120.0f, l.contentW - 24.0f)));

				const float cardGap = 14.0f;
				const float cardPad = 16.0f;
				const float diagramH = 96.0f;
				const float lineH = 18.0f;
				const bool twoColumns = l.contentW >= 680.0f;
				const float cardsY = l.intro.leadY +
					(float)l.intro.lead.size() * 18.0f + 28.0f;

				auto card = [&](const char *number, const char *title,
					const string &text, int kind, float x, float cardY,
					float width, float bodyWidth, bool sideDiagram)
				{
					HelpIntroCard c;
					c.number = number;
					c.title = title;
					c.kind = kind;
					c.body = wrapText(jp_constants::inspector_body_font,
						text, std::max(100.0f, bodyWidth));
					const float bodyH = (float)c.body.size() * lineH;
					if (sideDiagram)
					{
						const float height = std::max(166.0f, 58.0f + bodyH + cardPad);
						c.bounds = ofRectangle(x, cardY, width, height);
						c.bodyArea = ofRectangle(x + cardPad, cardY + 50.0f,
							bodyWidth, bodyH);
						c.diagram = ofRectangle(x + width * 0.57f, cardY + 44.0f,
							width * 0.43f - cardPad, height - 60.0f);
					}
					else
					{
						const float height = 56.0f + bodyH + cardGap + diagramH + cardPad;
						c.bounds = ofRectangle(x, cardY, width, height);
						c.bodyArea = ofRectangle(x + cardPad, cardY + 50.0f,
							bodyWidth, bodyH);
						c.diagram = ofRectangle(x + cardPad,
							cardY + height - cardPad - diagramH,
							width - cardPad * 2.0f, diagramH);
					}
					return c;
				};

				const string boxTitle = language == 0 ? "THE BOX" : "LA CAJA";
				const string flowTitle = language == 0 ? "SIGNAL FLOW" : "FLUJO DE SEÑAL";
				const string renderTitle = language == 0 ? "ACTIVE RENDER" : "RENDER ACTIVO";
				const float halfW = twoColumns ?
					(l.contentW - cardGap) * 0.5f : l.contentW;
				const float halfBodyW = halfW - cardPad * 2.0f;
				HelpIntroCard first = card("01", boxTitle.c_str(),
					jp_help::text(helpTable[2], language), 0,
					l.contentX, cardsY, halfW, halfBodyW, false);
				HelpIntroCard second = card("02", flowTitle.c_str(),
					jp_help::text(helpTable[3], language), 1,
					twoColumns ? l.contentX + halfW + cardGap : l.contentX,
					twoColumns ? cardsY : first.bounds.getMaxY() + cardGap,
					halfW, halfBodyW, false);
				if (twoColumns)
				{
					const float sharedH = std::max(first.bounds.height,
						second.bounds.height);
					for (HelpIntroCard *c : {&first, &second})
					{
						c->bounds.height = sharedH;
						c->diagram.y = c->bounds.getMaxY() - cardPad - diagramH;
					}
				}
				l.intro.cards.push_back(first);
				l.intro.cards.push_back(second);

				const float thirdY = twoColumns ?
					first.bounds.getMaxY() + cardGap : second.bounds.getMaxY() + cardGap;
				const string renderText = string(jp_help::text(helpTable[4], language)) +
					" " + jp_help::text(helpTable[5], language);
				const bool sideDiagram = l.contentW >= 760.0f;
				const float thirdBodyW = sideDiagram ?
					l.contentW * 0.50f - cardPad * 2.0f :
					l.contentW - cardPad * 2.0f;
				HelpIntroCard third = card("03", renderTitle.c_str(), renderText, 2,
					l.contentX, thirdY, l.contentW, thirdBodyW, sideDiagram);
				l.intro.cards.push_back(third);
				l.intro.h = third.bounds.getMaxY() - y + 12.0f;

				r.customDrawn = true;
				r.y = y;
				r.h = l.intro.h;
				HelpSection section;
				section.title = copy;
				section.y = y;
				l.sections.push_back(section);
				y += r.h;
				l.rows.push_back(r);
				continue;
			}
			if (l.intro.active && lineIndex >= 1 && lineIndex <= 5)
			{
				r.customDrawn = true;
				r.y = y;
				l.rows.push_back(r);
				continue;
			}

			// QUICK START is a five-stage path rather than a dense paragraph list.
			// Keep all six table rows in `rows` (the heading plus five steps) so
			// table indexes remain stable for keyboard metadata and tests.
			if (lineIndex == 7 && helpTable.size() >= 13)
			{
				if (y > 0.0f) y += kHeadLead;
				l.quick.active = true;
				l.quick.y = y;
				l.quick.titleY = y + 20.0f;
				l.quick.title = copy;

				const int columns = l.contentW >= 980.0f ? 5 :
					(l.contentW >= 650.0f ? 3 :
					(l.contentW >= 420.0f ? 2 : 1));
				const float cardGap = 12.0f;
				const float lineH = 17.0f;
				const char *titlesEn[] = {
					"SOURCE", "EFFECT", "CONNECT", "INSPECT", "PERFORM"
				};
				const char *titlesEs[] = {
					"FUENTE", "EFECTO", "CONECTA", "INSPECCIONA", "PRESENTA"
				};
				float cardY = y + 48.0f;
				for (int first = 0; first < 5; first += columns)
				{
					const int count = std::min(columns, 5 - first);
					// A partial final row grows to the document edges instead of
					// leaving an arbitrary empty column (3+2 and 2+2+1 layouts).
					const float rowCardW = std::max(40.0f,
						(l.contentW - cardGap * (count - 1)) / count);
					std::vector<std::vector<string>> bodies;
					float rowH = 108.0f;
					for (int column = 0; column < count; column++)
					{
						const int step = first + column;
						bodies.push_back(wrapText(
							jp_constants::inspector_body_font,
							jp_help::text(helpTable[(std::size_t)8 + step], language),
							std::max(40.0f, rowCardW - 28.0f)));
						rowH = std::max(rowH,
							58.0f + (float)bodies.back().size() * lineH + 15.0f);
					}
					for (int column = 0; column < count; column++)
					{
						const int step = first + column;
						HelpQuickStep item;
						item.bounds = ofRectangle(
							l.contentX + column * (rowCardW + cardGap),
							cardY, rowCardW, rowH);
						item.number = helpTable[(std::size_t)8 + step].keys;
						item.title = language == 0 ? titlesEn[step] : titlesEs[step];
						item.body = bodies[(std::size_t)column];
						item.kind = step;
						l.quick.steps.push_back(item);
					}
					cardY += rowH + cardGap;
				}
				l.quick.h = cardY - cardGap - y + 12.0f;

				r.customDrawn = true;
				r.y = y;
				r.h = l.quick.h;
				HelpSection section;
				section.title = copy;
				section.y = y;
				l.sections.push_back(section);
				y += r.h;
				l.rows.push_back(r);
				continue;
			}
			if (l.quick.active && lineIndex >= 8 && lineIndex <= 12)
			{
				r.customDrawn = true;
				r.y = y;
				l.rows.push_back(r);
				continue;
			}

			switch (src.kind)
			{
			case jp_help::Kind::Gap:
				r.h = kGapH;
				break;

			case jp_help::Kind::Heading:
			{
				if (y > 0.0f) y += kHeadLead;
				// Measured with the font it is actually DRAWN with. It was
				// measured with p_font (11) and drawn with modalFont (14 Medium)
				// against a fixed height, so a long translated title could not
				// wrap and ran off the column unclipped.
				r.desc = jp_textwrap::wrap(
					[this](const string &t) {
						return modalFont.stringWidth(t);
					}, copy, l.contentW);
				r.h = kHeadH + (float)(r.desc.size() - 1) * 20.0f;
				HelpSection section;
				section.title = copy;
				section.y = y;
				l.sections.push_back(section);
				break;
			}

			case jp_help::Kind::Note:
				// The tag column is reserved even though notes do not draw one
				// today. Leaving it unreserved is a trap set for whoever decides
				// scoped notes should be tagged.
				r.desc = wrapText(jp_constants::p_font, copy,
					readableW - (jp_help::scopeTag(r.scope)[0] != '\0' ?
						kTagW : 0.0f));
				// Paragraph spacing. Consecutive notes butted straight against
				// each other and read as one wall of text - which matters most
				// in the explanatory sections, where notes come in runs.
				r.h = kRowH + (float)(r.desc.size() - 1) * kWrapH + 6.0f;
				break;

			case jp_help::Kind::Step:
				r.desc = wrapText(jp_constants::p_font, copy,
					std::max(80.0f, readableW - 34.0f));
				r.h = kRowH + (float)(r.desc.size() - 1) * kWrapH + 3.0f;
				break;

			case jp_help::Kind::Entry:
			default:
			{
				// A key label wider than the gutter drops its description to
				// the next line rather than colliding with it.
				r.keysOwnLine = jp_constants::p_font.stringWidth(r.keys) >
					l.keysW - 10.0f;
				const float tagW =
					jp_help::scopeTag(src.scope)[0] != '\0' ? kTagW : 0.0f;
				const float descW = r.keysOwnLine ?
					std::max(80.0f, readableW - tagW) :
					std::max(80.0f, std::min(readableW,
						l.contentX + l.contentW - l.descX - tagW));
				r.desc = wrapText(jp_constants::p_font, copy, descW);
				r.h = kRowH + (float)(r.desc.size() - 1) * kWrapH;
				if (r.keysOwnLine) r.h += kRowH;
				break;
			}
			}

			r.y = y;
			y += r.h;
			l.rows.push_back(r);
		}

		l.contentH = y + 20.0f;   // a little air under the last row
		// After the rows are measured: a section's keys come from its own rows,
		// and inserting a board shifts everything below it.
		buildHelpKeyboards(l);
		l.viewH = body.height;

		// The index has its own content coordinates. Screen-space bounds are
		// refreshed below because its scroll is intentionally not part of the
		// expensive wrapping cache.
		if (!l.indexPanel.isEmpty() && !l.sections.empty())
		{
			const float itemGap = 2.0f;
			float itemY = 4.0f;
			for (HelpSection &section : l.sections)
			{
				section.indexY = itemY;
				itemY += l.indexItemH + itemGap;
			}
			l.indexContentH = itemY - itemGap + 4.0f;
			l.indexViewH = l.indexPanel.height;
			l.indexMaxScroll = std::max(0.0f,
				l.indexContentH - l.indexViewH);
			l.showIndexScrollbar = l.indexMaxScroll > 0.5f;

			const float indexScrollbarW = 5.0f;
			const float indexScrollbarGap = 4.0f;
			l.indexViewport = l.indexPanel;
			if (l.showIndexScrollbar)
			{
				l.indexViewport.width = std::max(0.0f,
					l.indexPanel.width - indexScrollbarW - indexScrollbarGap);
				l.indexScrollTrack = ofRectangle(
					l.indexPanel.getMaxX() - indexScrollbarW,
					l.indexPanel.y, indexScrollbarW, l.indexPanel.height);
			}
		}
		helpCacheLang = language;
	}

	// Scroll-dependent parts are cheap and must not be cached, or the thumb
	// would freeze at wherever it sat when the rows were last built.
	l.maxScroll = std::max(0.0f, l.contentH - l.viewH);
	l.showScrollbar = l.maxScroll > 0.5f;
	if (l.showScrollbar)
	{
		const float w = 6.0f;
		const float trackX = l.body.getMaxX() - w - 2.0f;
		l.scrollTrack = ofRectangle(trackX, l.body.y, w, l.body.height);
		const float thumbH = std::max(30.0f,
			l.body.height * (l.viewH / l.contentH));
		const float t = ofClamp(helpScroll / l.maxScroll, 0.0f, 1.0f);
		l.scrollThumb = ofRectangle(trackX,
			l.body.y + t * (l.body.height - thumbH), w, thumbH);
	}
	else
	{
		l.scrollTrack = ofRectangle();
		l.scrollThumb = ofRectangle();
	}

	// Index bounds and thumb follow their cheaper, independent scroll state.
	// Keep an unclamped state from a resize harmless until draw() commits the
	// clamp and optional auto-follow.
	const float indexOffset = ofClamp(helpIndexScroll,
		0.0f, l.indexMaxScroll);
	for (HelpSection &section : l.sections)
	{
		if (l.indexViewport.isEmpty())
		{
			section.bounds = ofRectangle();
			continue;
		}
		section.bounds = ofRectangle(l.indexViewport.x,
			l.indexViewport.y + section.indexY - indexOffset,
			l.indexViewport.width, l.indexItemH);
	}
	if (l.showIndexScrollbar)
	{
		const float thumbH = std::max(24.0f,
			l.indexScrollTrack.height * (l.indexViewH / l.indexContentH));
		const float travel = std::max(0.0f,
			l.indexScrollTrack.height - thumbH);
		const float t = l.indexMaxScroll > 0.0f ?
			indexOffset / l.indexMaxScroll : 0.0f;
		l.indexScrollThumb = ofRectangle(l.indexScrollTrack.x,
			l.indexScrollTrack.y + t * travel,
			l.indexScrollTrack.width, thumbH);
	}
	else
	{
		l.indexScrollTrack = ofRectangle();
		l.indexScrollThumb = ofRectangle();
	}
	return l;
}

void ofApp::drawHelpIntro(const HelpLayout &l) const
{
	if (!l.intro.active) return;
	auto screenY = [&](float documentY) {
		return l.body.y + documentY - helpScroll;
	};
	if (screenY(l.intro.y + l.intro.h) < l.body.y ||
		screenY(l.intro.y) > l.body.getMaxY()) return;

	ofPushStyle();
	ofSetRectMode(OF_RECTMODE_CORNER);
	ofFill();
	ofSetColor(COL_ACCENT_CYAN);
	jp_constants::h_font.drawString(l.intro.title,
		l.contentX, screenY(l.intro.titleY));
	ofSetColor(ofColor(COL_BORDER_MUTED, 150));
	ofDrawLine(l.contentX, screenY(l.intro.titleY + 10.0f),
		l.contentX + l.contentW, screenY(l.intro.titleY + 10.0f));

	const float leadTop = screenY(l.intro.leadY - 4.0f);
	const float leadH = std::max(24.0f,
		(float)l.intro.lead.size() * 18.0f + 2.0f);
	ofSetColor(COL_ACCENT_CYAN, 95);
	ofDrawRectangle(l.contentX, leadTop, 2.0f, leadH);
	ofSetColor(COL_TEXT_SECONDARY);
	float leadBaseline = screenY(l.intro.leadY + 13.0f);
	for (const string &line : l.intro.lead)
	{
		jp_constants::inspector_body_font.drawString(line,
			l.contentX + 16.0f, leadBaseline);
		leadBaseline += 18.0f;
	}

	auto drawCornerIcon = [&](const HelpIntroCard &card,
		const ofRectangle &bounds)
	{
		const float cx = bounds.getMaxX() - 20.0f;
		const float cy = bounds.y + 21.0f;
		ofNoFill();
		ofSetLineWidth(1.4f);
		ofSetColor(COL_ACCENT_CYAN, 190);
		if (card.kind == 0)
		{
			for (int row = 0; row < 2; row++)
				for (int col = 0; col < 2; col++)
					ofDrawRectangle(cx - 7.0f + col * 8.0f,
						cy - 7.0f + row * 8.0f, 5.0f, 5.0f);
		}
		else if (card.kind == 1)
		{
			ofDrawLine(cx - 7.0f, cy - 6.0f, cx - 7.0f, cy + 6.0f);
			ofDrawLine(cx + 7.0f, cy - 6.0f, cx + 7.0f, cy + 6.0f);
			ofDrawCircle(cx - 7.0f, cy + 2.0f, 2.0f);
			ofDrawCircle(cx + 7.0f, cy - 2.0f, 2.0f);
			ofDrawBezier(cx - 5.0f, cy + 2.0f, cx - 1.0f, cy + 2.0f,
				cx + 1.0f, cy - 2.0f, cx + 5.0f, cy - 2.0f);
		}
		else
		{
			ofDrawBezier(cx - 9.0f, cy, cx - 3.0f, cy - 7.0f,
				cx + 3.0f, cy - 7.0f, cx + 9.0f, cy);
			ofDrawBezier(cx + 9.0f, cy, cx + 3.0f, cy + 7.0f,
				cx - 3.0f, cy + 7.0f, cx - 9.0f, cy);
			ofFill();
			ofDrawCircle(cx, cy, 2.3f);
		}
		ofFill();
	};

	for (const HelpIntroCard &card : l.intro.cards)
	{
		ofRectangle bounds = card.bounds;
		bounds.y = screenY(card.bounds.y);
		if (bounds.getMaxY() < l.body.y) continue;
		if (bounds.y > l.body.getMaxY()) break;

		ofFill();
		ofSetColor(ofColor(COL_BG_BOX, 238));
		ofDrawRectangle(bounds);
		ofNoFill();
		ofSetLineWidth(1.0f);
		ofSetColor(ofColor(COL_BORDER_MUTED, 150));
		ofDrawRectangle(bounds);
		ofFill();

		const ofRectangle badge(bounds.x + 16.0f, bounds.y + 15.0f, 28.0f, 18.0f);
		ofSetColor(COL_ACCENT_CYAN_DIM, 210);
		ofDrawRectangle(badge);
		ofSetColor(COL_TEXT_PRIMARY);
		jp_constants::p2_font.drawString(card.number,
			badge.x + 5.0f, badge.y + 13.0f);
		modalFont.drawString(card.title, badge.getMaxX() + 9.0f,
			bounds.y + 29.0f);
		drawCornerIcon(card, bounds);
		ofSetColor(ofColor(COL_BORDER_MUTED, 115));
		ofDrawLine(bounds.x + 16.0f, bounds.y + 40.0f,
			bounds.getMaxX() - 16.0f, bounds.y + 40.0f);

		ofRectangle body = card.bodyArea;
		body.y = screenY(card.bodyArea.y);
		ofSetColor(COL_TEXT_SECONDARY);
		float bodyBaseline = body.y + 13.0f;
		for (const string &line : card.body)
		{
			jp_constants::inspector_body_font.drawString(line,
				body.x, bodyBaseline);
			bodyBaseline += 18.0f;
		}

		ofRectangle diagram = card.diagram;
		diagram.y = screenY(card.diagram.y);
		ofFill();
		ofSetColor(ofColor(COL_BG_DARK, 245));
		ofDrawRectangle(diagram);
		ofNoFill();
		ofSetColor(ofColor(COL_BORDER_MUTED, 120));
		ofDrawRectangle(diagram);
		ofSetLineWidth(1.3f);

		if (card.kind == 0)
		{
			const float w = std::min(112.0f, diagram.width * 0.38f);
			const ofRectangle box(diagram.getCenter().x - w * 0.5f,
				diagram.getCenter().y - 23.0f, w, 46.0f);
			ofSetColor(COL_ACCENT_CYAN, 210);
			ofDrawRectangle(box);
			ofFill();
			ofSetColor(COL_TEXT_SECONDARY);
			ofDrawCircle(box.x - 3.0f, box.getCenter().y, 3.5f);
			ofSetColor(COL_ACCENT_CYAN);
			ofDrawCircle(box.getMaxX() + 3.0f, box.getCenter().y, 4.0f);
			ofSetColor(COL_TEXT_PRIMARY);
			const string label = language == 0 ? "EFFECT" : "EFECTO";
			const float tw = jp_constants::p2_font.stringWidth(label);
			jp_constants::p2_font.drawString(label,
				box.getCenter().x - tw * 0.5f, box.getCenter().y + 4.0f);
		}
		else if (card.kind == 1)
		{
			const float nodeW = std::min(74.0f, diagram.width * 0.24f);
			const float nodeH = 42.0f;
			const ofRectangle source(diagram.x + diagram.width * 0.12f,
				diagram.getCenter().y - nodeH * 0.5f, nodeW, nodeH);
			const ofRectangle target(diagram.getMaxX() - diagram.width * 0.12f - nodeW,
				diagram.getCenter().y - nodeH * 0.5f, nodeW, nodeH);
			ofSetColor(COL_BORDER_DEFAULT);
			ofDrawRectangle(source);
			ofDrawRectangle(target);
			ofSetColor(COL_ACCENT_CYAN, 210);
			ofDrawLine(source.getMaxX(), source.getCenter().y,
				target.x, target.getCenter().y);
			ofFill();
			ofSetColor(COL_BG_DARK);
			ofDrawCircle(source.getMaxX(), source.getCenter().y, 5.0f);
			ofNoFill();
			ofSetColor(COL_BORDER_DEFAULT);
			ofDrawCircle(source.getMaxX(), source.getCenter().y, 5.0f);
			ofSetColor(COL_ACCENT_CYAN);
			ofDrawCircle(target.x, target.getCenter().y, 5.0f);
		}
		else
		{
			const ofRectangle output(diagram.x + 10.0f, diagram.y + 10.0f,
				diagram.width - 20.0f, diagram.height - 20.0f);
			ofSetColor(COL_ACCENT_CYAN, 155);
			ofDrawRectangle(output);
			ofFill();
			ofSetColor(COL_ACCENT_CYAN_DIM, 220);
			ofDrawRectangle(output.x + 8.0f, output.y + 8.0f, 18.0f, 18.0f);
			ofSetColor(COL_TEXT_PRIMARY);
			jp_constants::p2_font.drawString("1", output.x + 14.0f,
				output.y + 21.0f);
			ofSetColor(COL_ACCENT_CYAN);
			const string label = "OUTPUT_ACTIVE";
			const float tw = jp_constants::p2_font.stringWidth(label);
			jp_constants::p2_font.drawString(label,
				output.getCenter().x - tw * 0.5f, output.getCenter().y + 4.0f);
		}
		ofFill();
	}
	ofPopStyle();
}

void ofApp::drawHelpQuickStart(const HelpLayout &l) const
{
	if (!l.quick.active) return;
	auto screenY = [&](float documentY) {
		return l.body.y + documentY - helpScroll;
	};
	if (screenY(l.quick.y + l.quick.h) < l.body.y ||
		screenY(l.quick.y) > l.body.getMaxY()) return;

	ofPushStyle();
	ofSetRectMode(OF_RECTMODE_CORNER);
	ofFill();
	ofSetColor(COL_ACCENT_CYAN);
	jp_constants::h_font.drawString(l.quick.title,
		l.contentX, screenY(l.quick.titleY));
	ofSetColor(ofColor(COL_BORDER_MUTED, 150));
	ofDrawLine(l.contentX, screenY(l.quick.titleY + 10.0f),
		l.contentX + l.contentW, screenY(l.quick.titleY + 10.0f));

	// Join cards that share a row. The small chevron makes the intended order
	// visible without turning the layout into a heavy diagram.
	ofNoFill();
	ofSetLineWidth(1.2f);
	ofSetColor(COL_ACCENT_CYAN, 125);
	for (std::size_t i = 1; i < l.quick.steps.size(); i++)
	{
		const HelpQuickStep &previous = l.quick.steps[i - 1];
		const HelpQuickStep &current = l.quick.steps[i];
		if (std::abs(previous.bounds.y - current.bounds.y) > 0.5f) continue;
		const float x1 = previous.bounds.getMaxX() + 2.0f;
		const float x2 = current.bounds.x - 2.0f;
		const float cy = screenY(previous.bounds.y + 29.0f);
		if (x2 <= x1) continue;
		ofDrawLine(x1, cy, x2, cy);
		ofDrawLine(x2 - 4.0f, cy - 3.0f, x2, cy);
		ofDrawLine(x2 - 4.0f, cy + 3.0f, x2, cy);
	}

	for (const HelpQuickStep &step : l.quick.steps)
	{
		ofRectangle bounds = step.bounds;
		bounds.y = screenY(step.bounds.y);
		if (bounds.getMaxY() < l.body.y) continue;
		if (bounds.y > l.body.getMaxY()) break;

		ofFill();
		ofSetColor(ofColor(COL_BG_BOX, 238));
		ofDrawRectRounded(bounds, 4.0f);
		ofSetColor(COL_ACCENT_CYAN, 185);
		ofDrawRectRounded(bounds.x, bounds.y, bounds.width, 3.0f, 2.0f);
		ofNoFill();
		ofSetLineWidth(1.0f);
		ofSetColor(ofColor(COL_BORDER_MUTED, 145));
		ofDrawRectRounded(bounds, 4.0f);

		const ofRectangle badge(bounds.x + 14.0f, bounds.y + 15.0f,
			24.0f, 18.0f);
		ofFill();
		ofSetColor(COL_ACCENT_CYAN_DIM, 215);
		ofDrawRectangle(badge);
		ofSetColor(COL_TEXT_PRIMARY);
		const float numberW = jp_constants::p2_font.stringWidth(step.number);
		jp_constants::p2_font.drawString(step.number,
			badge.x + (badge.width - numberW) * 0.5f, badge.y + 13.0f);

		const float iconX = bounds.getMaxX() - 18.0f;
		const float iconY = bounds.y + 24.0f;
		ofNoFill();
		ofSetLineWidth(1.2f);
		ofSetColor(COL_ACCENT_CYAN, 180);
		switch (step.kind)
		{
		case 0:
			ofDrawCircle(iconX, iconY, 5.0f);
			ofDrawLine(iconX + 5.0f, iconY, iconX + 9.0f, iconY);
			break;
		case 1:
			ofDrawRectangle(iconX - 6.0f, iconY - 6.0f, 12.0f, 12.0f);
			ofDrawLine(iconX - 3.0f, iconY, iconX + 3.0f, iconY);
			break;
		case 2:
			ofDrawCircle(iconX - 6.0f, iconY, 3.0f);
			ofDrawCircle(iconX + 6.0f, iconY, 3.0f);
			ofDrawLine(iconX - 3.0f, iconY, iconX + 3.0f, iconY);
			break;
		case 3:
			ofDrawRectangle(iconX - 7.0f, iconY - 6.0f, 14.0f, 10.0f);
			ofDrawLine(iconX, iconY + 4.0f, iconX + 5.0f, iconY + 8.0f);
			break;
		default:
			ofDrawCircle(iconX, iconY, 7.0f);
			ofFill();
			ofDrawCircle(iconX, iconY, 2.0f);
			break;
		}

		ofSetColor(COL_TEXT_PRIMARY);
		const string title = jp_tooltip::fit(step.title,
			std::max(24.0f, bounds.width - 82.0f),
			[this](const string &text) { return modalFont.stringWidth(text); });
		modalFont.drawString(title, badge.getMaxX() + 8.0f, bounds.y + 29.0f);
		ofSetColor(ofColor(COL_BORDER_MUTED, 110));
		ofDrawLine(bounds.x + 14.0f, bounds.y + 43.0f,
			bounds.getMaxX() - 14.0f, bounds.y + 43.0f);

		ofSetColor(COL_TEXT_SECONDARY);
		float baseline = bounds.y + 61.0f;
		for (const string &line : step.body)
		{
			jp_constants::inspector_body_font.drawString(line,
				bounds.x + 14.0f, baseline);
			baseline += 17.0f;
		}
	}
	ofPopStyle();
}

void ofApp::draw_instrucciones() {
	HelpLayout L = getHelpLayout();
	// Clamped BEFORE drawing, against a height measured in the layout. This
	// used to be measured as a side effect of drawing, so the clamp ran on the
	// previous frame's numbers and overshot after a resize or language switch.
	helpScroll = ofClamp(helpScroll, 0.0f, L.maxScroll);
	helpIndexScroll = ofClamp(helpIndexScroll, 0.0f, L.indexMaxScroll);
	if (helpIndexFollowPending)
	{
		keepActiveHelpSectionVisible(L);
		// Bounds and thumb depend on the index offset, unlike wrapped rows.
		L = getHelpLayout();
	}

	jp_screen::drawFrame(L.frame,
		language == 0 ? "HELP" : "AYUDA",
		language == 0 ? "keyboard and workflow" : "teclado y flujo de trabajo");

	// The button names the language it switches TO, like every other two-letter
	// toggle in the app.
	jp_button::draw(L.langBtn, language == 0 ? "ES" : "EN", false);
	jp_tooltip::draw(language == 0 ? "Ver esta pantalla en espanol" :
		"Show this screen in English",
		L.langBtn.x, L.langBtn.y, L.langBtn.width, L.langBtn.height);

	ofPushStyle();
	ofSetRectMode(OF_RECTMODE_CORNER);

	// The index is a viewport of its own. It remains fixed beside the document,
	// while its entries and thumb follow helpIndexScroll.
	if (!L.indexPanel.isEmpty() && !L.sections.empty())
	{
		const int current = helpSectionAtScroll(L);
		ofPushStyle();
		ofSetRectMode(OF_RECTMODE_CORNER);
		{
			jp_gl::ScopedScissor indexClip(L.indexViewport);
			const bool pointerInIndex = L.indexViewport.inside(
				(float)ofGetMouseX(), (float)ofGetMouseY());
			for (int i = 0; i < (int)L.sections.size(); i++)
			{
				const HelpSection &section = L.sections[(std::size_t)i];
				if (section.bounds.isEmpty()) continue;
				if (section.bounds.getMaxY() <= L.indexViewport.y) continue;
				if (section.bounds.y >= L.indexViewport.getMaxY()) break;

				const bool active = i == current;
				const bool over = pointerInIndex &&
					jp_button::hovered(section.bounds);
				if (active)
				{
					ofSetColor(COL_ACCENT_CYAN, 38);
					ofDrawRectRounded(section.bounds, 4.0f);
					// A bar on the leading edge, so the current section is legible
					// even where the tint is subtle.
					ofSetColor(COL_ACCENT_CYAN, 220);
					ofDrawRectangle(section.bounds.x, section.bounds.y + 3.0f,
						2.0f, section.bounds.height - 6.0f);
				}
				else if (over)
				{
					ofSetColor(COL_BG_HOVER, 120);
					ofDrawRectRounded(section.bounds, 4.0f);
				}

				ofSetColor(active ? ofColor(COL_ACCENT_CYAN)
								  : ofColor(over ? COL_TEXT_SECONDARY
											 : COL_TEXT_MUTED));
				const string title = jp_tooltip::fit(section.title,
					std::max(0.0f, section.bounds.width - 14.0f),
					[](const string &text) {
						return jp_constants::p2_font.stringWidth(text);
					});
				jp_constants::p2_font.drawString(title,
					section.bounds.x + 10.0f,
					section.bounds.y + section.bounds.height * 0.5f + 4.0f);
				if (title != section.title)
				{
					jp_tooltip::drawFor(section.title, section.bounds, over,
						"help-index-" + ofToString(i));
				}
			}
		}
		if (L.showIndexScrollbar)
		{
			ofFill();
			ofSetColor(ofColor(COL_BG_SCROLLBAR, 60));
			ofDrawRectRounded(L.indexScrollTrack, 2.5f);
			const bool over = L.indexScrollTrack.inside(
				(float)ofGetMouseX(), (float)ofGetMouseY());
			ofSetColor(over ? COL_BORDER_HOVER : COL_BORDER_DEFAULT);
			ofDrawRectRounded(L.indexScrollThumb, 2.5f);
		}
		ofPopStyle();
	}

	// Clip document rows so partial content cannot paint over the frame header.
	jp_gl::ScopedScissor helpClip(L.body);
	drawHelpIntro(L);
	drawHelpQuickStart(L);

	// Each section's keyboard, inside the clipped span so it scrolls with the
	// section it belongs to.
	for (const HelpSection &section : L.sections)
	{
		if (section.caps.empty()) continue;
		const float boardTop = L.body.y + section.keyboardY - helpScroll;
		if (boardTop + section.keyboardH < L.body.y) continue;
		if (boardTop > L.body.getMaxY()) break;

		ofPushStyle();
		ofSetRectMode(OF_RECTMODE_CORNER);
		ofFill();
		ofSetColor(COL_BG_DARK, 190);
		ofDrawRectRounded(section.keyboardX, boardTop, section.keyboardW,
			section.keyboardH, 6.0f);
		ofNoFill();
		ofSetColor(COL_BORDER_MUTED, 80);
		ofDrawRectRounded(section.keyboardX, boardTop, section.keyboardW,
			section.keyboardH, 6.0f);
		ofFill();

		const HelpKeyCap *hovered = nullptr;
		for (const HelpKeyCap &cap : section.caps)
		{
			ofRectangle r = cap.bounds;
			r.y = boardTop + (cap.bounds.y - section.keyboardY);
			const bool over = cap.lit && jp_button::hovered(r);
			if (over) hovered = &cap;

			ofFill();
			ofSetColor(cap.lit ? ofColor(COL_ACCENT_CYAN, over ? 215 : 110)
							   : ofColor(COL_BG_INPUT, 80));
			ofDrawRectRounded(r, 3.0f);
			if (cap.lit)
			{
				ofNoFill();
				ofSetColor(COL_ACCENT_CYAN, 220);
				ofDrawRectRounded(r, 3.0f);
				ofFill();
			}

			// Only if it fits: a cap is narrow, and a label that overflows would
			// spill onto its neighbours.
			ofSetColor(cap.lit ? ofColor(COL_TEXT_PRIMARY)
							   : ofColor(COL_TEXT_MUTED, 140));
			const float capW = jp_constants::p2_font.stringWidth(cap.cap);
			if (capW < r.width - 3.0f)
			{
				jp_constants::p2_font.drawString(cap.cap,
					r.x + (r.width - capW) * 0.5f,
					r.y + r.height * 0.5f + 4.0f);
			}
		}

		// A permanent footer owns the hover explanation. Previously this string
		// was drawn 12px *below* keyboardH, directly over the first shortcut.
		const float footerTop = boardTop + section.keyboardKeysH;
		ofSetColor(ofColor(COL_BORDER_MUTED, 105));
		ofDrawLine(section.keyboardX + 8.0f, footerTop,
			section.keyboardX + section.keyboardW - 8.0f, footerTop);
		const string footer = hovered != nullptr ?
			hovered->cap + "  -  " + hovered->label :
			(language == 0 ?
				"Highlighted keys work here. Hover a key for details." :
				"Las teclas resaltadas funcionan aqui. Pasa el mouse para ver detalles.");
		ofSetColor(hovered != nullptr ? ofColor(COL_ACCENT_CYAN, 235) :
			ofColor(COL_TEXT_MUTED, 185));
		jp_constants::p2_font.drawString(
			jp_tooltip::fit(footer, std::max(20.0f, section.keyboardW - 16.0f),
				[](const string &text) {
					return jp_constants::p2_font.stringWidth(text);
				}),
			section.keyboardX + 8.0f, footerTop + 20.0f);
		ofPopStyle();
	}

	for (size_t i = 0; i < L.rows.size(); i++)
	{
		const HelpRow &r = L.rows[i];
		if (r.customDrawn) continue;
		const float top = L.body.y + r.y - helpScroll;
		if (top + r.h < L.body.y) continue;
		if (top > L.body.getMaxY()) break;
		if (r.kind == jp_help::Kind::Gap) continue;

		if (r.kind == jp_help::Kind::Heading)
		{
			ofSetColor(COL_ACCENT_CYAN);
			float headY = top + 13.0f;
			for (const string &line : r.desc)
			{
				modalFont.drawString(line, L.contentX, headY);
				headY += 20.0f;
			}
			const float ruleY = top + r.h - 6.0f;
			ofSetColor(ofColor(COL_BORDER_MUTED, 150));
			ofSetLineWidth(1.0f);
			ofDrawLine(L.contentX, ruleY, L.contentX + L.contentW, ruleY);
			continue;
		}

		float lineY = top + 12.0f;
		if (r.kind == jp_help::Kind::Step)
		{
			const ofRectangle badge(L.contentX, top, 22.0f, 18.0f);
			ofFill();
			ofSetColor(ofColor(COL_ACCENT_CYAN, 185));
			ofDrawRectRounded(badge, 4.0f);
			ofSetColor(COL_TEXT_PRIMARY);
			const float numberW = jp_constants::p_font.stringWidth(r.keys);
			jp_constants::p_font.drawString(r.keys,
				badge.x + (badge.width - numberW) * 0.5f, badge.y + 13.0f);
			ofSetColor(COL_TEXT_SECONDARY);
			for (size_t d = 0; d < r.desc.size(); d++)
			{
				jp_constants::p_font.drawString(r.desc[d],
					L.contentX + 34.0f, lineY);
				lineY += 15.0f;
			}
			continue;
		}
		if (r.kind == jp_help::Kind::Entry && !r.keys.empty())
		{
			// A chip, not bare text. The keys column is what the reader scans,
			// and plain type at the same size as the description gave it
			// nothing to catch on.
			const float keyW = jp_constants::p_font.stringWidth(r.keys);
			const ofRectangle chip(L.contentX - 5.0f, lineY - 11.0f,
				keyW + 10.0f, 16.0f);
			ofPushStyle();
			ofSetRectMode(OF_RECTMODE_CORNER);
			ofFill();
			ofSetColor(COL_BG_INPUT, 190);
			ofDrawRectRounded(chip, 3.0f);
			ofNoFill();
			ofSetLineWidth(1.0f);
			ofSetColor(COL_BORDER_MUTED, 110);
			ofDrawRectRounded(chip, 3.0f);
			ofPopStyle();

			ofSetColor(COL_TEXT_PRIMARY);
			jp_constants::p_font.drawString(r.keys, L.contentX, lineY);
			if (r.keysOwnLine) lineY += 17.0f;
		}

		const bool fullWidth =
			r.kind == jp_help::Kind::Note || r.keysOwnLine;
		ofSetColor(r.kind == jp_help::Kind::Note ?
			COL_TEXT_DIM : COL_TEXT_SECONDARY);
		for (size_t d = 0; d < r.desc.size(); d++)
		{
			jp_constants::p_font.drawString(r.desc[d],
				fullWidth ? L.contentX : L.descX, lineY);
			lineY += 15.0f;
		}

		// Which screen the shortcut is live on. The old help listed the
		// NODES-only letter keys as though they worked everywhere.
		const char *tag = jp_help::scopeTag(r.scope);
		if (r.kind == jp_help::Kind::Entry && tag[0] != '\0')
		{
			ofSetColor(COL_TEXT_MUTED);
			const float tw = jp_constants::p2_font.stringWidth(tag);
			jp_constants::p2_font.drawString(tag,
				L.contentX + L.contentW - tw, top + 12.0f);
		}
	}
	if (L.showScrollbar)
	{
		ofFill();
		ofSetColor(ofColor(COL_BG_SCROLLBAR, 60));
		ofDrawRectRounded(L.scrollTrack, 3.0f);
		const bool over = L.scrollTrack.inside(
			(float)ofGetMouseX(), (float)ofGetMouseY());
		ofSetColor(over ? COL_BORDER_HOVER : COL_BORDER_DEFAULT);
		ofDrawRectRounded(L.scrollThumb, 3.0f);
	}
	ofPopStyle();
}
namespace
{
	// Every string drawn in the SETTINGS label column, in one place, because
	// the column's width is measured from them.
	//
	// The column used to be a hardcoded 175px gutter. "Graph Render Height:"
	// renders at 166px against the 160px of usable column that left, so it
	// overran the input field beside it. Measuring means a label can be
	// renamed or translated without anyone recomputing a magic number - but
	// only if it is listed HERE as well as at its draw site.
	const char *const kSettingsLabels[] = {
		"OSC Port In:", "OSC Port Out:", "Graph Render Width:",
		"Graph Render Height:", "BPM:", "Spout Output", "NDI Output",
		"OSC IP Out:", "Default Compo:", "Active Compo:", "AUDIO IN",
		"Device", "Gain", "Noise gate",
		"Transition:", "Transition type",
	};
	// Shared by the width calculation and the layout itself, so the panel can
	// never be narrower than the controls it has to hold.
	constexpr float kSettingsGutter = 15.0f;     // panel edge to label
	constexpr float kSettingsColumnGap = 14.0f;  // label column to field
	constexpr float kSettingsFieldW = 200.0f;
	constexpr float kSettingsActionBtnW = 100.0f;
	constexpr float kSettingsControlGap = 10.0f; // field to action button
	// Transition duration range. 60ms is about four frames - fast enough to
	// read as a cut; 4000ms is a slow morph you can watch.
	constexpr float kTransitionMinMs = 60.0f;
	constexpr float kTransitionMaxMs = 4000.0f;
}

string ofApp::liveOutputSourceLabel(const LiveOutputConfig &config) const
{
	// The path-qualified label from the candidate list, so a nested source
	// reads as "gusanos / mirrorquad" rather than an ambiguous bare name. Falls
	// back to the stored name when the box is gone, which is what makes the
	// "Missing source" row still say WHICH box went missing.
	for (const JPboxgroup::OutputCandidate &candidate :
		boxes.getOutputCandidates())
	{
		if (candidate.uid == config.sourceUid) return candidate.label;
	}
	return config.sourceBox.empty() ? string("(none)") : config.sourceBox;
}

void ofApp::applyTransitionDurationFromMouse(float mouseX,
	const SettingsLayout &L)
{
	const float t = ofClamp(
		(mouseX - L.transitionDurationSlider.x) /
			std::max(1.0f, L.transitionDurationSlider.width), 0.0f, 1.0f);
	boxes.setTransitionDurationMs(
		ofLerp(kTransitionMinMs, kTransitionMaxMs, t));
}

float ofApp::getSettingsPanelWidth() const
{
	float labelColumnW = 0.0f;
	for (const char *label : kSettingsLabels)
		labelColumnW = std::max(labelColumnW, font_p.stringWidth(label));
	// gutter + labels + gap + field + gap + action button + gutter
	return std::max(500.0f,
		kSettingsGutter + labelColumnW + kSettingsColumnGap +
		kSettingsFieldW + kSettingsControlGap + kSettingsActionBtnW +
		kSettingsGutter);
}

float ofApp::getSettingsPanelHeight() const
{
	const float rowSpacing = 40.0f;
	// +9: the session rows, a blank separator and the two transition rows. It
	// was +16 while the AUDIO IN block lived here. This count is the ONLY thing
	// that sizes the panel, so a control added without touching it simply hangs
	// off the bottom.
	const int totalRows = FIELD_OSC_IP_OUT + 9;
	return jp_screen::kHeaderH + totalRows * rowSpacing + (transitionSettingsExpanded ? 680.0f + 27.0f*((jp_transition::EffectCount+1)/2-10) : 0.0f);
}

bool ofApp::settingsUseTwoColumns() const
{
	constexpr float panelGap = 16.0f;
	constexpr float minimumOutputWidth = 500.0f;
	return ofGetWidth() >= jp_screen::kMarginX * 2.0f +
		getSettingsPanelWidth() + panelGap + minimumOutputWidth;
}

ofApp::SettingsLayout ofApp::getSettingsLayout() const
{
	SettingsLayout l;
	const float panelW = getSettingsPanelWidth();
	const float sepy = 40.0f;
	l.rowH = 28.0f;
	l.panel.set(jp_screen::kMarginX, jp_screen::kTop - settingsScroll, panelW,
		getSettingsPanelHeight());
	l.labelX = l.panel.x + kSettingsGutter;

	// Fields begin after the widest label, not at a fixed offset from the
	// panel edge. Derived from the same measurement the panel width uses, so
	// the two cannot disagree.
	float labelColumnW = 0.0f;
	for (const char *label : kSettingsLabels)
		labelColumnW = std::max(labelColumnW, font_p.stringWidth(label));
	l.labelWidth = labelColumnW;
	const float fieldX = l.labelX + labelColumnW + kSettingsColumnGap;
	const float fieldW = kSettingsFieldW;
	const float actionBtnW = kSettingsActionBtnW;
	// Row 0 sits one header-gap below the header rule, like every screen.
	auto row = [&](int index) {
		return l.panel.y + jp_screen::kHeaderH + (float)index * sepy;
	};

	for (int i = 0; i < FIELD_OSC_IP_OUT; i++)
	{
		l.fields[i].set(fieldX, row(i), fieldW, l.rowH);
	}
	l.autoTapButton.set(fieldX + fieldW + 10.0f, row(FIELD_BPM),
		actionBtnW, l.rowH);

	int r = FIELD_OSC_IP_OUT;
#ifdef SPOUT
	l.spoutToggle.set(fieldX, row(r), actionBtnW, l.rowH);
	r++;
#endif
#ifdef NDI
	l.ndiToggle.set(fieldX, row(r), actionBtnW, l.rowH);
	r++;
#endif
	l.fields[FIELD_OSC_IP_OUT].set(fieldX, row(r), fieldW, l.rowH);
	r++;
	l.fields[FIELD_DEFAULT_COMPO].set(fieldX, row(r), fieldW, l.rowH);
	l.browseButton.set(fieldX + fieldW + 10.0f, row(r), actionBtnW, l.rowH);
	r++;
	l.activeCompoRow.set(fieldX, row(r), fieldW, l.rowH);
	r++;
	l.saveButton.set(fieldX, row(r), fieldW, l.rowH);
	r++;

	// The AUDIO IN block used to sit here, between the session rows and the
	// transition ones. It moved to the AUDIO screen, whole.
	r++;   // blank row as a separator
	l.transitionDurationSlider.set(fieldX, row(r), fieldW, l.rowH);
	r++;
	l.transitionTypeButton.set(fieldX, row(r), actionBtnW, l.rowH);
	return l;
}

void ofApp::draw_opciones() {
	// Clip to the area below the tab bar. Both panels on this screen offset
	// their y by settingsScroll, and one wheel notch is 36px against a tab bar
	// that occupies y 8..36 - so a single scroll used to paint the panel and
	// its output list straight up through the tabs. drawScreenTabs() repaints
	// the tabs afterwards, which is why the tabs stayed readable and the bleed
	// showed up as a slab of panel floating behind them.
	//
	// Same primitive draw_instrucciones uses for exactly the same reason.
	const ofRectangle clip(0.0f, jp_screen::kTop,
		(float)ofGetWidth(), (float)ofGetHeight() - jp_screen::kTop);
	jp_gl::ScopedScissor settingsClip(clip);

	const SettingsLayout L = getSettingsLayout();
	const float panelX = L.panel.x;
	const float panelY = L.panel.y;
	const float panelW = L.panel.width;
	const float panelH = L.panel.height;
	const float fieldX = L.fields[0].x;
	const float fieldW = L.fields[0].width;
	const float rowH = L.rowH;
	const float actionBtnW = L.autoTapButton.width;
	// Layout stays here; the look comes from the shared renderer.
	auto drawSettingsButton = [&](const ofRectangle &bounds,
		const string &label, const ofColor &accent, bool active) {
		jp_button::draw(bounds, label, active, true, accent);
	};

	jp_screen::drawFrame(ofRectangle(panelX, panelY, panelW, panelH),
		"SETTINGS", "settings.xml");
    jp_hand_ui::settingsButton(ofRectangle(L.panel.getRight()-112,L.panel.y+8,98,26));

	// Field labels & inputs
	string labels[FIELD_OSC_IP_OUT] = {
		"OSC Port In:",
		"OSC Port Out:",
		"Graph Render Width:",
		"Graph Render Height:",
		"BPM:"
	};

	for (int i = 0; i < FIELD_OSC_IP_OUT; i++) {
		const float rowY = L.fields[i].y;

		// Label
		ofSetColor(COL_TEXT_SECONDARY);
		font_p.drawString(labels[i], L.labelX, rowY + rowH - 7);

		// Field background
		ofSetColor(focusedOptionsField == i ? COL_BG_HOVER : COL_BG_INPUT);
		ofDrawRectRounded(fieldX, rowY, fieldW, rowH, 4.0f);

		// Field border
		ofNoFill();
		if (focusedOptionsField == i) {
			ofSetColor(COL_ACCENT_CYAN);
			ofSetLineWidth(2.0f);
		} else {
			ofSetColor(COL_MAPPED_OFF);
			ofSetLineWidth(1.0f);
		}
		ofDrawRectRounded(fieldX, rowY, fieldW, rowH, 4.0f);
		ofFill();
		ofSetLineWidth(1.0f);

		drawOptionsTextInput(i, L.fields[i]);

		// AUTOTAP button next to BPM field
		if (i == FIELD_BPM) {
			float tapX = fieldX + fieldW + 10;
			drawSettingsButton(
				ofRectangle(tapX, rowY, actionBtnW, rowH),
				"AUTOTAP", COL_ACCENT_GOLD, false);
		}
		const char *fieldTooltips[] = {
			"Edit OSC input port",
			"Edit OSC output port",
			"Edit graph render width",
			"Edit graph render height",
			"Edit BPM"
		};
		jp_tooltip::draw(fieldTooltips[i], fieldX, rowY, fieldW, rowH);
	}

	// --- Toggle: Spout ---
	int toggleRow = FIELD_OSC_IP_OUT;
#ifdef SPOUT
	{
		const float rowY = L.spoutToggle.y;
		ofSetColor(COL_TEXT_SECONDARY);
		font_p.drawString("Spout Output", L.labelX, rowY + rowH - 7);

		float btnX = fieldX;
		bool isOn = spoutActive;
		drawSettingsButton(
			ofRectangle(btnX, rowY, actionBtnW, rowH),
			isOn ? "ON" : "OFF", COL_ACCENT_GREEN, isOn);
		jp_tooltip::draw("Toggle Spout output",
			btnX, rowY, actionBtnW, rowH);
	}
	toggleRow++;
#endif

	// --- Toggle: NDI ---
#ifdef NDI
	{
		const float rowY = L.ndiToggle.y;
		ofSetColor(COL_TEXT_SECONDARY);
		font_p.drawString("NDI Output", L.labelX, rowY + rowH - 7);

		float btnX = fieldX;
		bool isOn = ndiActive;
		drawSettingsButton(
			ofRectangle(btnX, rowY, actionBtnW, rowH),
			isOn ? "ON" : "OFF", COL_ACCENT_GREEN, isOn);
		jp_tooltip::draw("Toggle NDI output",
			btnX, rowY, actionBtnW, rowH);
	}
	toggleRow++;
#endif

	// --- OSC IP Out (editable text field) ---
	{
		const float rowY = L.fields[FIELD_OSC_IP_OUT].y;
		ofSetColor(COL_TEXT_SECONDARY);
		font_p.drawString("OSC IP Out:", L.labelX, rowY + rowH - 7);

		int fieldIdx = FIELD_OSC_IP_OUT;
		// Field background
		ofSetColor(focusedOptionsField == fieldIdx ? COL_BG_HOVER : COL_BG_INPUT);
		ofDrawRectRounded(fieldX, rowY, fieldW, rowH, 4.0f);
		// Field border
		ofNoFill();
		if (focusedOptionsField == fieldIdx) {
			ofSetColor(COL_ACCENT_CYAN);
			ofSetLineWidth(2.0f);
		} else {
			ofSetColor(COL_MAPPED_OFF);
			ofSetLineWidth(1.0f);
		}
		ofDrawRectRounded(fieldX, rowY, fieldW, rowH, 4.0f);
		ofFill();
		ofSetLineWidth(1.0f);
		drawOptionsTextInput(fieldIdx, L.fields[fieldIdx]);
		jp_tooltip::draw("Edit OSC output address", fieldX, rowY, fieldW, rowH);
	}
	toggleRow++;

	// --- Default Compo (editable text field + browse button) ---
	{
		const float rowY = L.fields[FIELD_DEFAULT_COMPO].y;
		ofSetColor(COL_TEXT_SECONDARY);
		font_p.drawString("Default Compo:", L.labelX, rowY + rowH - 7);

		int fieldIdx = FIELD_DEFAULT_COMPO;
		// Field background
		ofSetColor(focusedOptionsField == fieldIdx ? COL_BG_HOVER : COL_BG_INPUT);
		ofDrawRectRounded(fieldX, rowY, fieldW, rowH, 4.0f);
		// Field border
		ofNoFill();
		if (focusedOptionsField == fieldIdx) {
			ofSetColor(COL_ACCENT_CYAN);
			ofSetLineWidth(2.0f);
		} else {
			ofSetColor(COL_MAPPED_OFF);
			ofSetLineWidth(1.0f);
		}
		ofDrawRectRounded(fieldX, rowY, fieldW, rowH, 4.0f);
		ofFill();
		ofSetLineWidth(1.0f);
		drawOptionsTextInput(fieldIdx, L.fields[fieldIdx]);

		// BROWSE button next to the field
		float browseX = fieldX + fieldW + 10;
		drawSettingsButton(
			ofRectangle(browseX, rowY, actionBtnW, rowH),
			"BROWSE", COL_ACCENT_CYAN, false);
		jp_tooltip::draw("Edit default composition path", fieldX, rowY, fieldW, rowH);
	}
	toggleRow++;

	// --- Active Compo (read-only display) ---
	{
		const float rowY = L.activeCompoRow.y;
		ofSetColor(COL_ACCENT_CYAN);
		font_p.drawString("Active Compo:", L.labelX, rowY + rowH - 7);

		// Show just the filename portion, or full path if short
		string activeName = ofFilePath::getFileName(savedirectory);
		if (activeName.empty()) activeName = "none";
		ofSetColor(COL_TEXT_DIM);
		font_p.drawString(activeName, fieldX, rowY + rowH - 7);
	}
	toggleRow++;

	// --- Save button ---
	{
		const float rowY = L.saveButton.y;
		float saveW = fieldW;
		float saveX = fieldX;
		drawSettingsButton(
			ofRectangle(saveX, rowY, saveW, rowH),
			"SAVE SETTINGS", COL_ACCENT_CYAN, true);


	}

	drawTransitionSettings(L);

	// Hint text when focused
	if (focusedOptionsField >= 0) {
		ofSetColor(COL_TEXT_MUTED);
		font_p.drawString(language==0 ? "Enter / Tab to apply · Esc to cancel" : "Enter / Tab para aplicar · Esc para cancelar", panelX + 15, panelY + panelH - 10);
	}
	drawLiveOutputSettings();
}

ofRectangle ofApp::getAudioMenuBounds() const
{
	if (!audioMenuOpen) return ofRectangle();
	// The device picker moved to the AUDIO screen with the rest of the input
	// chain, so its bounds come from that layout now.
	const AudioScreenLayout L = getAudioScreenLayout();
	const int rows = std::max(1, (int)jp_audio::getSourceDeviceIndices().size() + 1);
	return ofRectangle(L.audioDevice.x, L.audioDevice.getMaxY() + 2.0f,
		std::min(440.0f, float(ofGetWidth()) - L.audioDevice.x - 8.0f),
		std::min(240.0f, (float)rows * 24.0f + 4.0f));
}

void ofApp::updateTransitionPreview()
{
    ofPushStyle();ofSetRectMode(OF_RECTMODE_CORNER);
    if(!transitionPreviewA.isAllocated()) {
        transitionPreviewA.allocate(240,135,GL_RGBA); transitionPreviewB.allocate(240,135,GL_RGBA);
        transitionPreview.setup(&transitionPreviewA,&transitionPreviewB);
    }
    for(int i=0;i<2;++i) {
        auto &fbo=i?transitionPreviewB:transitionPreviewA;
        fbo.begin(); ofClear(i?12:4,i?30:10,i?10:35,255);
        ofSetColor(i?COL_ACCENT_GOLD:COL_ACCENT_CYAN);
        for(int j=0;j<5;++j) ofDrawCircle(120+sin(ofGetElapsedTimef()*(i?-.8:1.)+j*1.2)*90,67+cos(ofGetElapsedTimef()+j)*40,14);
        fbo.end();
    }
    if(transitionPreviewRunning) {
        transitionPreview.update();
        if(transitionPreview.getLerpValue()>=1.f) transitionPreviewRunning=false;
    } else transitionPreview.update(false);
    ofPopStyle();
}

void ofApp::drawTransitionSettings(const SettingsLayout &L)
{
    using namespace jp_transition;
    auto &config = TransitionSR::preferences();
    transitionControls.clear();
    ofPushStyle(); ofSetRectMode(OF_RECTMODE_CORNER);
    const bool es = language != 0;
    const float x = L.labelX, w = L.panel.width - 30.f;
    float y = L.transitionDurationSlider.y;
    auto text = [&](const string &value, float tx, float ty) {
        ofSetColor(COL_TEXT_PRIMARY); font_p.drawString(value, tx, ty);
    };
    auto button = [&](ofRectangle r, string label, bool selected, std::function<void()> action) {
        const string fullLabel=label;
        bool shortened=false;
        while(!label.empty() && font_p.stringWidth(label+(shortened?"...":""))>r.width-12) {
            size_t at=label.size()-1;
            while(at>0 && (static_cast<unsigned char>(label[at])&0xc0)==0x80) --at;
            label.erase(at); shortened=true;
        }
        jp_button::draw(r,label+(shortened?"...":""),selected);
        if(shortened) jp_tooltip::draw(fullLabel,r.x,r.y,r.width,r.height);
        transitionControls.push_back({r,std::move(action)});
    };
    const ofRectangle header(x, y-34, w, 28);
    button(header, "", false, [this] {
        transitionSettingsExpanded = !transitionSettingsExpanded;
        transitionDurationDragging = false;
        if (!transitionSettingsExpanded) transitionPreviewRunning = false;
        clampSettingsScroll();
    });
    ofSetColor(COL_ACCENT_CYAN);
    const float cx = header.x+12, cy = header.getCenter().y;
    if (transitionSettingsExpanded)
        ofDrawTriangle(cx-4,cy-2,cx+4,cy-2,cx,cy+3);
    else
        ofDrawTriangle(cx-2,cy-4,cx-2,cy+4,cx+3,cy);
    const string title = es ? "TRANSICIONES" : "TRANSITIONS";
    text(title, x+26, header.y+19);
    const int effect = std::clamp(config.effect, 0, int(EffectCount)-1);
    const string summary = string(es ? catalog[effect].es : catalog[effect].en) +
        " · " + ofToString(config.duration,2) + (config.beats ? (es ? " pulsos" : " beats") : " s");
    const float summaryX = x+26+font_p.stringWidth(title)+18;
    ofSetColor(COL_TEXT_SECONDARY);
    font_p.drawString(jp_tooltip::fit(summary, std::max(0.f,header.getRight()-summaryX-10),
        [&](const string &value) { return font_p.stringWidth(value); }),summaryX,header.y+19);
    jp_tooltip::draw(es ? "Mostrar / ocultar ajustes de transiciones" : "Show / hide transition settings",
        header.x,header.y,header.width,header.height);
    if (!transitionSettingsExpanded) { ofPopStyle(); return; }
    text(es ? "Duración" : "Duration", x, y+19);
    const float durationT = ofClamp((boxes.getTransitionDurationMs()-kTransitionMinMs)/(kTransitionMaxMs-kTransitionMinMs),0.f,1.f);
    ofSetColor(COL_BG_INPUT); ofDrawRectRounded(L.transitionDurationSlider,4);
    ofSetColor(COL_ACCENT_CYAN); ofDrawRectRounded(L.transitionDurationSlider.x,L.transitionDurationSlider.y,
        std::max(4.f,L.transitionDurationSlider.width*durationT),L.transitionDurationSlider.height,4);
    text(ofToString(config.duration,2)+(config.beats ? (es ? " pulsos" : " beats") : " s"),L.transitionDurationSlider.x+8,y+20);
    button({L.transitionDurationSlider.getRight()+8,y,75,28},config.beats ? "BEATS" : "SEC",false,[&config]{config.beats=!config.beats;});
    y+=40;
    const char *families[]={"All","Basic","Organic","AVS","Pattern","Morph","Random","Favorites"};
    const char *familyES[]={"Todos","Básicos","Orgánicos","AVS","Trama","Morph","Azar","Favoritos"};
    float tabW=(w-3*3)/4;
    for(int i=0;i<8;++i) button({x+(i%4)*(tabW+3),y+(i/4)*28,tabW,24},es?familyES[i]:families[i],transitionFamily==i,[this,i]{transitionFamily=i;});
    y+=62;
    // A bounded list, two columns. Marks have independent hit regions.
    int slot=0;
    for(int position=0;position<EffectCount;++position) {
        // Keep persisted effect IDs stable; Random is always the last UI entry.
        const int i = position == EffectCount-1 ? Random :
            (position >= Random ? position+1 : position);
        if(transitionFamily==7 && !config.favorites[i]) continue;
        if(transitionFamily>0 && transitionFamily<7 && string(catalog[i].family)!=families[transitionFamily]) continue;
        const float rowW=(w-10)*.5f;
        float rx=x+(slot%2)*(rowW+10), ry=y+(slot/2)*27;
        button({rx,ry,rowW-58,24},es?catalog[i].es:catalog[i].en,config.effect==i,[this,i]{boxes.setTransitionType(i);});
        button({rx+rowW-54,ry,24,24},"*",config.favorites[i],[&config,i]{config.favorites[i]=!config.favorites[i];});
        if(i!=Random) button({rx+rowW-27,ry,27,24},"R",config.randomEnabled[i],[&config,i]{config.randomEnabled[i]=!config.randomEnabled[i];});
        ++slot;
    }
    y+=((slot+1)/2)*27;
    text(es ? "* Favorito    R Incluir en aleatorio" : "* Favorite    R Include in random",x,y+16);
    y+=30;
    auto choices=[&](const string &label, const vector<string> &items,int selected,std::function<void(int)> change) {
        text(label,x,y+18);
        const float cx=x+110, bw=(w-110)/items.size();
        for(int i=0;i<int(items.size());++i) button({cx+i*bw,y,bw-3,25},items[i],selected==i,[change,i]{change(i);});
        y+=34;
    };
    choices(es?"Inicio":"Start",es?vector<string>{"Ahora","Pulso","4 pulsos"}:vector<string>{"Now","Beat","4 beats"},int(config.start),[&config](int i){config.start=Start(i);});
    choices(es?"Calidad":"Quality",es?vector<string>{"Auto","Viva","Reducida","Captura"}:vector<string>{"Auto","Live","Reduced","Capture"},int(config.quality),[&config](int i){config.quality=Quality(i);});
    if(config.effect==Push || config.effect==Wipe || config.effect==Random)
        choices(es?"Direccion":"Direction",es?vector<string>{"Izq.","Der.","Arriba","Abajo"}:vector<string>{"Left","Right","Up","Down"},config.direction,[&config](int i){config.direction=i;});
    if(config.effect==RadialIn || config.effect==RadialOut || config.effect==Warp)
        choices(es?"Centro X":"Center X",{"25%","50%","75%"},int(config.centerX*4)-1,[&config](int i){config.centerX=.25f*(i+1);});
    if(config.effect==RadialIn || config.effect==RadialOut || config.effect==Warp)
        choices(es?"Centro Y":"Center Y",{"25%","50%","75%"},int(config.centerY*4)-1,[&config](int i){config.centerY=.25f*(i+1);});
    if(config.effect==Plasma)
        choices(es?"Escala":"Scale",{"1","3","6","12"},config.plasmaScale==1?0:config.plasmaScale==3?1:config.plasmaScale==6?2:3,[&config](int i){config.plasmaScale=std::array<float,4>{1,3,6,12}[i];});
    if(config.effect==Warp || config.effect==PaletteEcho || config.effect==PaletteMosh || config.effect==SpectralGlitch)
        choices(es?"Intensidad":"Intensity",{"10%","25%","50%"},config.intensity<.2?0:config.intensity<.4?1:2,[&config](int i){config.intensity=std::array<float,3>{.1f,.25f,.5f}[i];});
    if(config.effect==Plasma || config.effect==RadialIn || config.effect==RadialOut || config.effect==Wipe || config.effect==Blocks)
        choices(es?"Borde":"Edge",es?vector<string>{"Duro","Suave","Amplio"}:vector<string>{"Hard","Soft","Wide"},config.softness<.01?0:config.softness<.2?1:2,[&config](int i){config.softness=std::array<float,3>{0,.12f,.3f}[i];});
    // Isolated animated A/B sources: exercising the compositor never changes MAIN.
    button({x,y,110,26},es?"PROBAR":"TEST",transitionPreviewRunning,[this]{
        transitionPreview.setType(boxes.getTransitionType()); transitionPreview.setDurationMs(boxes.getTransitionDurationMs());
        transitionPreview.setLerpValue(0); transitionPreviewRunning=true;
    });
    ofSetColor(255); transitionPreviewA.draw(x+120,y,100,56); transitionPreviewB.draw(x+224,y,100,56);
    if(transitionPreview.getOutput()) transitionPreview.draw(x+328,y,140,79);
    text("A",x+120,y+72);text("B",x+224,y+72);
    y+=94;
    text(es?"Preview aislada de MAIN":"Preview isolated from MAIN",x,y);
    text(boxes.transitionStatus(es),x,y+24);
    ofPopStyle();
}

bool ofApp::handleTransitionSettingsClick(int x, int y, int button)
{
    if(button!=OF_MOUSE_BUTTON_LEFT) return false;
    const auto L=getSettingsLayout();
    if(transitionSettingsExpanded && L.transitionDurationSlider.inside(x,y)) {
        transitionDurationDragging=true; applyTransitionDurationFromMouse(float(x),L); return true;
    }
    for(size_t i=0;i<transitionControls.size();++i) {
        if(i>0 && !transitionSettingsExpanded) break;
        auto &control=transitionControls[i];
        if(control.bounds.inside(x,y)) {control.action();return true;}
    }
    return false;
}

vector<string> ofApp::getLiveOutputSourceOptions() const
{
	// Row 0 is always MAIN Active; the rest are the boxes marked TO OUTPUT, in
	// tree order, path-qualified. This used to be every box in the graph, which
	// was noise, and it could not reach a box inside a group at all.
	vector<string> options;
	options.push_back("MAIN Active");
	for (const JPboxgroup::OutputCandidate &candidate :
		boxes.getOutputCandidates())
	{
		options.push_back(candidate.label);
	}
	return options;
}

vector<string> ofApp::getLiveOutputSourceUids() const
{
	// Parallel to getLiveOutputSourceOptions: index 0 is MAIN Active and holds
	// no uid, so the two vectors stay index-aligned and the click handler can
	// map a row straight onto an identity.
	vector<string> uids;
	uids.push_back(string());
	for (const JPboxgroup::OutputCandidate &candidate :
		boxes.getOutputCandidates())
	{
		uids.push_back(candidate.uid);
	}
	return uids;
}

ofApp::LiveOutputSettingsLayout
ofApp::getLiveOutputSettingsLayout() const
{
	LiveOutputSettingsLayout layout;
	const float margin = jp_screen::kMarginX;
	const float panelGap = 16.0f;
	// Asked for, not assumed. This used to be its own 500.0f literal beside the
	// SETTINGS panel's 500.0f; the moment that one moved, this panel sat on top
	// of it.
	const float generalPanelW = getSettingsPanelWidth();
	const float generalPanelH = getSettingsPanelHeight();
	layout.twoColumns = settingsUseTwoColumns();
	layout.panel.x = layout.twoColumns ?
		margin + generalPanelW + panelGap : margin;
	layout.panel.y = layout.twoColumns ?
		jp_screen::kTop : jp_screen::kTop + generalPanelH + panelGap;
	layout.panel.y -= settingsScroll;
	layout.panel.width = layout.twoColumns ?
		ofGetWidth() - layout.panel.x - margin :
		std::max(500.0f, ofGetWidth() - margin * 2.0f);
	layout.panel.height = getLiveOutputPanelHeight(liveOutputTab);


	// Content starts below the shared header, not at a hand-picked offset that
	// assumed a shorter one - the tab strip used to be drawn over the subtitle.
	const float contentTop = layout.panel.y + jp_screen::kHeaderH;
	// Tab strip sits between the title and everything else, so every rect below
	// shifts by tabStripH rather than overlapping the first control row.
	const float tabH = 22.0f;
	const float tabStripH = tabH + 8.0f;
	const char *tabLabels[LO_TAB_COUNT] = {"OUTPUTS", "WALL"};
	float tabX = layout.panel.x + 14.0f;
	for (int i = 0; i < LO_TAB_COUNT; i++)
	{
		const float tabW = std::max(70.0f,
			font_p.stringWidth(tabLabels[i]) + 24.0f);
		layout.tabs.push_back(ofRectangle(
			tabX, contentTop, tabW, tabH));
		tabX += tabW + 2.0f;
	}

	const float listW = std::min(184.0f, layout.panel.width * 0.34f);
	// Add/remove sit directly under the list they act on, instead of in the
	// panel header where nothing said which thing they added to.
	const float listButtonH = 26.0f;
	layout.list.set(layout.panel.x + 14.0f,
		contentTop + 12.0f + tabStripH,
		listW, layout.panel.height - jp_screen::kHeaderH - 26.0f - tabStripH
			- (listButtonH + 8.0f));
	const float halfListW = (listW - 6.0f) * 0.5f;
	layout.addButton.set(layout.list.x, layout.list.getBottom() + 8.0f,
		halfListW, listButtonH);
	layout.deleteButton.set(layout.list.x + halfListW + 6.0f,
		layout.list.getBottom() + 8.0f, halfListW, listButtonH);
	const int visibleRows = std::max(1, (int)(layout.list.height / 31.0f));
	const int maxListScroll = std::max(
		0, (int)liveOutputs.size() - visibleRows);
	const int firstOutput = ofClamp(
		liveOutputListScroll, 0, maxListScroll);
	for (int row = 0;
		row < visibleRows && firstOutput + row < (int)liveOutputs.size();
		row++)
	{
		layout.rows.push_back(ofRectangle(
			layout.list.x, layout.list.y + row * 31.0f,
			layout.list.width, 28.0f));
		layout.rowIndices.push_back(firstOutput + row);
	}

	const float editorX = layout.list.getRight() + 18.0f;
	const float editorW =
		layout.panel.getRight() - 14.0f - editorX;
	const float controlX = editorX + 94.0f;
	const float controlW = std::max(120.0f, editorW - 94.0f);
	float rowY = contentTop + 40.0f + tabStripH;
	if (liveOutputTab == LO_TAB_OUTPUTS)
	{
		layout.enabledToggle.set(controlX, rowY, 70.0f, 28.0f);
		rowY += 43.0f;
		layout.sourceButton.set(controlX, rowY, controlW, 28.0f);
		rowY += 43.0f;
		layout.monitorButton.set(controlX, rowY, controlW, 28.0f);
		rowY += 47.0f;
		layout.windowModeButton.set(
			controlX, rowY, controlW * 0.5f - 3.0f, 28.0f);
		layout.fullscreenModeButton.set(
			controlX + controlW * 0.5f + 3.0f, rowY,
			controlW * 0.5f - 3.0f, 28.0f);
		rowY += 47.0f;
		layout.widthField.set(
			controlX, rowY, controlW * 0.5f - 3.0f, 28.0f);
		layout.heightField.set(
			controlX + controlW * 0.5f + 3.0f, rowY,
			controlW * 0.5f - 3.0f, 28.0f);
		rowY += 47.0f;
		const float rotW = (controlW - 9.0f) * 0.25f;
		for (int i = 0; i < 4; i++)
			layout.rotationButtons[i].set(
				controlX + i * (rotW + 3.0f), rowY, rotW, 28.0f);
	}
	else
	{
		const float halfW = controlW * 0.5f - 3.0f;
		const float rightX = controlX + controlW * 0.5f + 3.0f;

		// --- This output only ---
		layout.tiledToggle.set(controlX, rowY, 70.0f, 28.0f);
		layout.patternToggle.set(controlX + 78.0f, rowY,
			std::max(110.0f, controlW - 78.0f), 28.0f);
		rowY += 43.0f;
		// X / Y then W / H, two per row.
		layout.fieldRects[LO_FIELD_CROP_X].set(controlX, rowY, halfW, 28.0f);
		layout.fieldRects[LO_FIELD_CROP_Y].set(rightX, rowY, halfW, 28.0f);
		rowY += 43.0f;
		layout.fieldRects[LO_FIELD_CROP_W].set(controlX, rowY, halfW, 28.0f);
		layout.fieldRects[LO_FIELD_CROP_H].set(rightX, rowY, halfW, 28.0f);
		rowY += 43.0f;
		layout.fieldRects[LO_FIELD_BEZEL].set(controlX, rowY,
			halfW - 36.0f, 28.0f);
		layout.bezelSignButton.set(controlX + halfW - 32.0f, rowY, 32.0f, 28.0f);
		const float matchW = halfW * 0.5f - 3.0f;
		layout.matchAspectButton.set(rightX, rowY, matchW, 28.0f);
		layout.matchResolutionButton.set(
			rightX + matchW + 6.0f, rowY, matchW, 28.0f);
		rowY += 44.0f;

		// --- Everything below applies to the whole installation ---
		// The wall mode, the split grid and the preview are not per output:
		// mode reinterprets every crop, SPLIT rewrites every enabled output's
		// rect, and the preview shows all of them at once. Sitting in the same
		// column as this output's own fields, they read as if they belonged to
		// the selected output.
		layout.globalSectionY = rowY;
		// Divider at +8, caption baseline at +28, then a full row gap. The
		// caption used to land on the Mode control a pixel below it.
		rowY += 42.0f;
		layout.modeToggle.set(controlX, rowY, controlW, 28.0f);
		rowY += 43.0f;
		// SPLIT fills every enabled output's rect from a cols x rows grid.
		const float thirdW = std::max(44.0f, (controlW - 12.0f) / 3.0f);
		layout.splitColsField.set(controlX, rowY, thirdW, 28.0f);
		layout.splitRowsField.set(controlX + thirdW + 6.0f, rowY,
			thirdW, 28.0f);
		layout.splitButton.set(controlX + (thirdW + 6.0f) * 2.0f, rowY,
			controlW - (thirdW + 6.0f) * 2.0f, 28.0f);
		rowY += 43.0f;
		layout.viewToggle.set(controlX, rowY, halfW, 28.0f);
		rowY += 40.0f;
		// Preview of every tile, in canvas aspect, filling what is left.
		// Reserve the status line that is drawn under the preview; it used to
		// be painted past the panel's bottom edge, over the list buttons.
		const float statusH = 26.0f;
		const float previewH = std::max(60.0f,
			layout.panel.getBottom() - 14.0f - statusH - rowY);
		const float canvasAspect = jp_constants::renderHeight > 0 ?
			(float)jp_constants::renderWidth /
				(float)jp_constants::renderHeight : 1.7778f;
		float previewW = previewH * canvasAspect;
		float finalH = previewH;
		if (previewW > controlW) { previewW = controlW; finalH = previewW / canvasAspect; }
		layout.preview.set(controlX, rowY, previewW, finalH);
	}

	if (liveOutputTab == LO_TAB_OUTPUTS &&
		liveOutputMenu != LIVE_OUTPUT_MENU_NONE)
	{
		const ofRectangle &anchor =
			liveOutputMenu == LIVE_OUTPUT_MENU_SOURCE ?
				layout.sourceButton : layout.monitorButton;
		const int optionCount =
			liveOutputMenu == LIVE_OUTPUT_MENU_SOURCE ?
				(int)getLiveOutputSourceOptions().size() :
				(int)liveOutputMonitors.size() + 1;
		const int visibleOptions = std::min(8, optionCount);
		const int firstOption = ofClamp(liveOutputMenuScroll, 0,
			std::max(0, optionCount - visibleOptions));
		layout.popup.set(anchor.x, anchor.getBottom() + 2.0f,
			anchor.width, visibleOptions * 27.0f + 4.0f);
		for (int i = 0; i < visibleOptions; i++)
		{
			layout.popupRows.push_back(ofRectangle(
				layout.popup.x + 2.0f,
				layout.popup.y + 2.0f + i * 27.0f,
				layout.popup.width - 4.0f, 25.0f));
			layout.popupOptionIndices.push_back(firstOption + i);
		}
	}
	return layout;
}

void ofApp::drawLiveOutputTestPattern(const ofRectangle &bounds,
	int outputIndex)
{
	if (bounds.width < 4.0f || bounds.height < 4.0f) return;
	ofPushStyle();
	ofSetRectMode(OF_RECTMODE_CORNER);
	ofFill();
	ofSetColor(0);
	ofDrawRectangle(bounds);

	// Grid, so geometry errors and non-square pixels are visible.
	ofSetColor(40, 60, 70);
	ofSetLineWidth(1.0f);
	for (int i = 1; i < 10; i++)
	{
		const float fx = bounds.x + bounds.width * i / 10.0f;
		const float fy = bounds.y + bounds.height * i / 10.0f;
		ofDrawLine(fx, bounds.y, fx, bounds.getBottom());
		ofDrawLine(bounds.x, fy, bounds.getRight(), fy);
	}

	// Labelled rings at 2/4/6/8 percent. Read off the outermost ring you can
	// still see on the tube and type that as the overscan; on a CRT the frame
	// eats the edges, so the answer goes in as a NEGATIVE bezel, which samples
	// wider to compensate.
	const int percents[4] = {2, 4, 6, 8};
	const ofColor ringColors[4] = {
		ofColor(255, 80, 80), ofColor(226, 174, 64),
		ofColor(46, 190, 120), ofColor(0, 175, 190)};
	ofNoFill();
	for (int i = 0; i < 4; i++)
	{
		const float insetX = bounds.width * percents[i] / 100.0f;
		const float insetY = bounds.height * percents[i] / 100.0f;
		ofSetColor(ringColors[i]);
		ofSetLineWidth(1.5f);
		ofDrawRectangle(bounds.x + insetX, bounds.y + insetY,
			bounds.width - insetX * 2.0f, bounds.height - insetY * 2.0f);
		if (bounds.width > 220.0f)
		{
			const string label = ofToString(percents[i]) + "%";
			ofFill();
			font_p.drawString(label, bounds.x + insetX + 3.0f,
				bounds.y + insetY + 13.0f);
			ofNoFill();
		}
	}

	// Corner brackets, so a cut corner is unmistakable.
	ofSetColor(255);
	ofSetLineWidth(2.0f);
	const float arm = std::min(bounds.width, bounds.height) * 0.08f;
	const float cx[2] = {bounds.x, bounds.getRight()};
	const float cy[2] = {bounds.y, bounds.getBottom()};
	for (int i = 0; i < 2; i++)
	{
		for (int j = 0; j < 2; j++)
		{
			const float sx = i == 0 ? 1.0f : -1.0f;
			const float sy = j == 0 ? 1.0f : -1.0f;
			ofDrawLine(cx[i], cy[j], cx[i] + arm * sx, cy[j]);
			ofDrawLine(cx[i], cy[j], cx[i], cy[j] + arm * sy);
		}
	}

	// Screen identity, centred and large enough to read across a room.
	ofFill();
	const string name = outputIndex >= 0 &&
		outputIndex < (int)liveOutputs.size() ?
		getLiveOutputDisplayName(outputIndex) : "";
	const string number = ofToString(outputIndex + 1);
	if (bounds.width > 120.0f)
	{
		ofSetColor(255);
		jp_constants::h_font.drawString(number,
			bounds.getCenter().x -
				jp_constants::h_font.stringWidth(number) * 0.5f,
			bounds.getCenter().y + 7.0f);
		ofSetColor(COL_TEXT_SECONDARY);
		font_p.drawString(name,
			bounds.getCenter().x - font_p.stringWidth(name) * 0.5f,
			bounds.getCenter().y + 28.0f);
	}
	else
	{
		ofSetColor(255);
		font_p.drawString(number, bounds.getCenter().x - 3.0f,
			bounds.getCenter().y + 4.0f);
	}
	ofPopStyle();
}

ofRectangle ofApp::getInstallationBounds() const
{
	bool any = false;
	float minX = 0.0f, minY = 0.0f, maxX = 0.0f, maxY = 0.0f;
	for (const LiveOutputRuntime &output : liveOutputs)
	{
		const LiveOutputConfig &config = output.config;
		// Only measured, tiled screens take part. A screen with no measurement
		// would otherwise drag the bounding box to the origin.
		if (!config.cropEnabled) continue;
		if (config.physW <= 0.0 || config.physH <= 0.0) continue;
		const float x0 = (float)config.physX;
		const float y0 = (float)config.physY;
		const float x1 = (float)(config.physX + config.physW);
		const float y1 = (float)(config.physY + config.physH);
		if (!any) { minX = x0; minY = y0; maxX = x1; maxY = y1; any = true; }
		else
		{
			minX = std::min(minX, x0);
			minY = std::min(minY, y0);
			maxX = std::max(maxX, x1);
			maxY = std::max(maxY, y1);
		}
	}
	if (!any) return ofRectangle();
	return ofRectangle(minX, minY, maxX - minX, maxY - minY);
}

void ofApp::applySpatialLayout()
{
	if (wallMode != WALL_MODE_SPATIAL) return;
	const ofRectangle bounds = getInstallationBounds();
	if (bounds.width <= 0.0f || bounds.height <= 0.0f) return;
	// The canvas is stretched across the installation's bounding box, so each
	// screen samples exactly the part of it that falls behind its own glass.
	// Everything between the screens is canvas nobody sees, which is the point.
	for (LiveOutputRuntime &output : liveOutputs)
	{
		LiveOutputConfig &config = output.config;
		if (!config.cropEnabled) continue;
		if (config.physW <= 0.0 || config.physH <= 0.0) continue;
		config.cropX = (config.physX - bounds.x) / bounds.width;
		config.cropY = (config.physY - bounds.y) / bounds.height;
		config.cropW = config.physW / bounds.width;
		config.cropH = config.physH / bounds.height;
	}
}

ofRectangle ofApp::getRoomScreenRect(const LiveOutputSettingsLayout &layout,
	int outputIndex) const
{
	if (outputIndex < 0 || outputIndex >= (int)liveOutputs.size())
		return ofRectangle();
	const LiveOutputConfig &config = liveOutputs[outputIndex].config;
	if (config.physW <= 0.0 || config.physH <= 0.0) return ofRectangle();
	const ofRectangle bounds = getInstallationBounds();
	if (bounds.width <= 0.0f || bounds.height <= 0.0f) return ofRectangle();
	// One scale for both axes so the room is not distorted: the installation is
	// letterboxed inside the preview.
	const float scale = std::min(layout.preview.width / bounds.width,
		layout.preview.height / bounds.height);
	const float originX = layout.preview.x +
		(layout.preview.width - bounds.width * scale) * 0.5f;
	const float originY = layout.preview.y +
		(layout.preview.height - bounds.height * scale) * 0.5f;
	return ofRectangle(
		originX + ((float)config.physX - bounds.x) * scale,
		originY + ((float)config.physY - bounds.y) * scale,
		(float)config.physW * scale, (float)config.physH * scale);
}

void ofApp::drawWallRoomView(const LiveOutputSettingsLayout &layout)
{
	// The room itself, so the empty space between scattered screens reads as
	// wall rather than as missing content.
	ofSetColor(8, 10, 12);
	ofDrawRectRounded(layout.preview, 4.0f);
	ofNoFill();
	ofSetColor(ofColor(COL_BORDER_MUTED, 200));
	ofDrawRectRounded(layout.preview, 4.0f);
	ofFill();

	const ofRectangle bounds = getInstallationBounds();
	if (bounds.width <= 0.0f || bounds.height <= 0.0f)
	{
		ofSetColor(COL_TEXT_MUTED);
		font_p.drawString("Measure each screen (Pos/Size mm) to see the room",
			layout.preview.x + 10.0f, layout.preview.y + 22.0f);
		return;
	}

	for (int i = 0; i < (int)liveOutputs.size(); i++)
	{
		const LiveOutputConfig &config = liveOutputs[i].config;
		const ofRectangle screen = getRoomScreenRect(layout, i);
		if (screen.width < 1.0f || screen.height < 1.0f) continue;
		const bool isSelected = i == selectedLiveOutput;

		// Live content, drawn through the same path the real window uses so
		// what you see here is what the screen shows.
		if (config.testPattern)
		{
			drawLiveOutputTestPattern(screen, i);
		}
		else
		{
			ofSetColor(0);
			ofDrawRectangle(screen);
			const ofRectangle crop = config.cropEnabled ?
				ofRectangle(config.cropX, config.cropY,
					config.cropW, config.cropH) :
				ofRectangle(0.0f, 0.0f, 1.0f, 1.0f);
			const float bezel = config.cropEnabled ?
				(float)config.bezelPx : 0.0f;
			ofPushMatrix();
			ofTranslate(screen.x, screen.y);
			ofSetColor(255);
			boxes.drawLiveOutputSource(
				config.sourceMode == LIVE_OUTPUT_MAIN_ACTIVE,
				config.sourceUid, screen.width, screen.height, crop, bezel);
			ofPopMatrix();
		}

		ofNoFill();
		ofSetLineWidth(isSelected ? 2.0f : 1.0f);
		ofSetColor(isSelected ? COL_ACCENT_CYAN : COL_TEXT_MUTED);
		ofDrawRectangle(screen);
		ofFill();
		ofSetLineWidth(1.0f);
		if (screen.width > 24.0f && screen.height > 14.0f)
		{
			ofSetColor(isSelected ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY);
			font_p.drawString(ofToString(i + 1),
				screen.x + 4.0f, screen.getBottom() - 4.0f);
		}
	}

	// Scale readout, so the preview can be related to the real thing.
	const float scale = std::min(layout.preview.width / bounds.width,
		layout.preview.height / bounds.height);
	ofSetColor(COL_TEXT_MUTED);
	font_p.drawString(ofToString((int)std::lround(bounds.width)) + " x " +
		ofToString((int)std::lround(bounds.height)) + " mm   1:" +
		ofToString((int)std::lround(1.0f / std::max(0.0001f, scale))),
		layout.preview.x + 6.0f, layout.preview.getBottom() - 6.0f);
}

ofRectangle ofApp::getWallTileRect(const LiveOutputSettingsLayout &layout,
	int outputIndex) const
{
	if (outputIndex < 0 || outputIndex >= (int)liveOutputs.size())
		return ofRectangle();
	const LiveOutputConfig &config = liveOutputs[outputIndex].config;
	return ofRectangle(
		layout.preview.x + config.cropX * layout.preview.width,
		layout.preview.y + config.cropY * layout.preview.height,
		config.cropW * layout.preview.width,
		config.cropH * layout.preview.height);
}

bool ofApp::handleLiveOutputSettingsDrag(int x, int y, int button)
{
	if (button != OF_MOUSE_BUTTON_LEFT) return false;
	if (wallDragMode == WALL_DRAG_NONE) return false;
	if (wallDragOutput < 0 || wallDragOutput >= (int)liveOutputs.size())
	{
		wallDragMode = WALL_DRAG_NONE;
		wallDragOutput = -1;
		wallDragCorner = -1;
		return false;
	}
	const LiveOutputSettingsLayout layout = getLiveOutputSettingsLayout();
	if (layout.preview.width <= 0.0f || layout.preview.height <= 0.0f)
		return true;
	LiveOutputConfig &config = liveOutputs[wallDragOutput].config;
	const ofVec2f canvas = getLiveOutputCanvasSize(config);

	// Snapshot plus delta, in normalized units.
	const double dx = (x - wallDragStartMouse.x) / layout.preview.width;
	const double dy = (y - wallDragStartMouse.y) / layout.preview.height;
	const ofRectangle &start = wallDragStartCrop;

	// Snap candidates: the canvas edges and every other tile's edges, so tiles
	// can be made to abut exactly instead of leaving a one pixel seam.
	const double snapX = 6.0 / layout.preview.width;
	const double snapY = 6.0 / layout.preview.height;
	vector<double> edgesX{0.0, 1.0};
	vector<double> edgesY{0.0, 1.0};
	for (int i = 0; i < (int)liveOutputs.size(); i++)
	{
		if (i == wallDragOutput) continue;
		const LiveOutputConfig &other = liveOutputs[i].config;
		if (!other.cropEnabled) continue;
		edgesX.push_back(other.cropX);
		edgesX.push_back(other.cropX + other.cropW);
		edgesY.push_back(other.cropY);
		edgesY.push_back(other.cropY + other.cropH);
	}
	// Reports whether it actually snapped. Without that flag an edge that did
	// not snap looks like a zero distance move and always wins the comparison
	// below against the edge that did.
	auto snap = [](double value, const vector<double> &edges, double tol,
		bool &snapped) {
		double best = value;
		double bestDist = tol;
		snapped = false;
		for (double edge : edges)
		{
			const double dist = std::abs(value - edge);
			if (dist < bestDist)
			{
				bestDist = dist;
				best = edge;
				snapped = true;
			}
		}
		return best;
	};
	// Whole canvas pixels, so the fields stay clean integers.
	auto quantX = [&](double v) {
		return std::lround(v * canvas.x) / (double)canvas.x; };
	auto quantY = [&](double v) {
		return std::lround(v * canvas.y) / (double)canvas.y; };

	if (wallDragMode == WALL_DRAG_MOVE)
	{
		double nx = start.x + dx;
		double ny = start.y + dy;
		// Snap whichever of the two opposing edges landed on a candidate,
		// preferring the smaller correction when both did.
		bool hitLeft = false, hitRight = false;
		const double leftSnap = snap(nx, edgesX, snapX, hitLeft);
		const double rightSnap = snap(nx + start.width, edgesX, snapX,
			hitRight) - start.width;
		if (hitLeft && hitRight)
			nx = std::abs(leftSnap - nx) <= std::abs(rightSnap - nx) ?
				leftSnap : rightSnap;
		else if (hitLeft) nx = leftSnap;
		else if (hitRight) nx = rightSnap;
		bool hitTop = false, hitBottom = false;
		const double topSnap = snap(ny, edgesY, snapY, hitTop);
		const double bottomSnap = snap(ny + start.height, edgesY, snapY,
			hitBottom) - start.height;
		if (hitTop && hitBottom)
			ny = std::abs(topSnap - ny) <= std::abs(bottomSnap - ny) ?
				topSnap : bottomSnap;
		else if (hitTop) ny = topSnap;
		else if (hitBottom) ny = bottomSnap;
		config.cropX = ofClamp(quantX(nx), 0.0, 1.0 - start.width);
		config.cropY = ofClamp(quantY(ny), 0.0, 1.0 - start.height);
	}
	else
	{
		// The opposite corner stays put and the mouse applies one uniform scale,
		// preserving the tile's source-pixel aspect ratio throughout the drag.
		const bool right = wallDragCorner == 1 || wallDragCorner == 3;
		const bool bottom = wallDragCorner == 2 || wallDragCorner == 3;
		const double anchorX = right ? start.x : start.x + start.width;
		const double anchorY = bottom ? start.y : start.y + start.height;
		double movingX = (right ? start.x + start.width : start.x) + dx;
		double movingY = (bottom ? start.y + start.height : start.y) + dy;
		bool snappedX = false, snappedY = false;
		movingX = snap(movingX, edgesX, snapX, snappedX);
		movingY = snap(movingY, edgesY, snapY, snappedY);
		movingX = ofClamp(quantX(movingX), 0.0, 1.0);
		movingY = ofClamp(quantY(movingY), 0.0, 1.0);

		const double startPixelW = std::max(
			1.0, (double)start.width * canvas.x);
		const double startPixelH = std::max(
			1.0, (double)start.height * canvas.y);
		const double rawPixelW = std::abs(movingX - anchorX) * canvas.x;
		const double rawPixelH = std::abs(movingY - anchorY) * canvas.y;
		const double scaleX = rawPixelW / startPixelW;
		const double scaleY = rawPixelH / startPixelH;
		double requestedScale =
			std::abs(scaleX - 1.0) >= std::abs(scaleY - 1.0) ?
				scaleX : scaleY;
		if (snappedX != snappedY)
			requestedScale = snappedX ? scaleX : scaleY;
		const double maxPixelW = (right ? 1.0 - anchorX : anchorX) * canvas.x;
		const double maxPixelH = (bottom ? 1.0 - anchorY : anchorY) * canvas.y;
		const double minimumScale = std::max(
			1.0 / startPixelW, 1.0 / startPixelH);
		const double maximumScale = std::max(minimumScale, std::min(
			maxPixelW / startPixelW, maxPixelH / startPixelH));
		const double uniformScale = ofClamp(
			requestedScale, minimumScale, maximumScale);
		const double targetW = std::min(maxPixelW, std::max(1.0,
			(double)std::lround(startPixelW * uniformScale))) / canvas.x;
		const double targetH = std::min(maxPixelH, std::max(1.0,
			(double)std::lround(startPixelH * uniformScale))) / canvas.y;
		config.cropX = right ? anchorX : anchorX - targetW;
		config.cropY = bottom ? anchorY : anchorY - targetH;
		config.cropW = targetW;
		config.cropH = targetH;
	}
	// Keep the numbers in the fields tracking the drag.
	if (selectedLiveOutput == wallDragOutput && focusedLiveOutputField < 0 &&
		focusedSplitField < 0)
	{
		initLiveOutputFields();
	}
	return true;
}

bool ofApp::handleLiveOutputSettingsRelease(int x, int y, int button)
{
	(void)x; (void)y;
	if (button != OF_MOUSE_BUTTON_LEFT) return false;
	if (wallDragMode == WALL_DRAG_NONE) return false;
	wallDragMode = WALL_DRAG_NONE;
	wallDragOutput = -1;
	wallDragCorner = -1;
	// Saved once here rather than on every drag frame: saveSettings rewrites
	// the whole settings file.
	initLiveOutputFields();
	saveSettings();
	return true;
}

void ofApp::drawLiveOutputWallTab(const LiveOutputSettingsLayout &layout,
	float editorX)
{
	LiveOutputRuntime &output = liveOutputs[selectedLiveOutput];
	LiveOutputConfig &config = output.config;
	const ofVec2f canvas = getLiveOutputCanvasSize(config);
	const ofVec2f targetSize = getLiveOutputTargetSize(output);

	// Same control renderer the outputs tab uses.
	auto drawControl = [&](const ofRectangle &bounds, const string &label,
		bool active, bool disabled = false) {
		const bool hovered = !disabled &&
			bounds.inside(ofGetMouseX(), ofGetMouseY());
		ofSetColor(disabled ? COL_BG_DARK :
			(active ? COL_ACCENT_CYAN_DIM :
				(hovered ? COL_BG_HOVER : COL_BG_INPUT)));
		ofDrawRectRounded(bounds, 4.0f);
		ofNoFill();
		ofSetColor(active ? COL_ACCENT_CYAN :
			(disabled ? COL_TEXT_MUTED : COL_MAPPED_OFF));
		ofDrawRectRounded(bounds, 4.0f);
		ofFill();
		ofSetColor(disabled ? COL_TEXT_MUTED : COL_TEXT_PRIMARY);
		string visible = label;
		if (bounds.width < 76.0f && label == "MATCH AR") visible = "AR";
		if (bounds.width < 76.0f && label == "MATCH RES") visible = "RES";
		const float textX = bounds.width < 40.0f ?
			bounds.getCenter().x - font_p.stringWidth(visible) * 0.5f :
			bounds.x + 7.0f;
		font_p.drawString(visible, textX, bounds.getBottom() - 8.0f);
	};

	ofSetColor(COL_ACCENT_CYAN);
	font_p.drawString(getLiveOutputDisplayName(selectedLiveOutput),
		editorX, layout.panel.y + jp_screen::kHeaderH + 21.0f);
	ofSetColor(COL_TEXT_MUTED);
	font_p.drawString("this output only",
		editorX + font_p.stringWidth(
			getLiveOutputDisplayName(selectedLiveOutput)) + 10.0f,
		layout.panel.y + jp_screen::kHeaderH + 21.0f);

	// Labels, each aligned to the control it belongs to.
	struct WallLabel { const char *text; const ofRectangle *bounds; };
	const bool spatial = wallMode == WALL_MODE_SPATIAL;
	const WallLabel wallLabels[] = {
		{"Tiled",    &layout.tiledToggle},
		{spatial ? "Position mm" : "Position X/Y",
			&layout.fieldRects[LO_FIELD_CROP_X]},
		{spatial ? "Size mm" : "Size W/H",
			&layout.fieldRects[LO_FIELD_CROP_W]},
		{"Overscan", &layout.fieldRects[LO_FIELD_BEZEL]},
		{"Mode",     &layout.modeToggle},
		{"Split",    &layout.splitColsField},
		{"Preview",  &layout.viewToggle}
	};
	for (const WallLabel &label : wallLabels)
	{
		ofSetColor(COL_TEXT_SECONDARY);
		font_p.drawString(label.text, editorX,
			label.bounds->getBottom() - 7.0f);
	}

	// Divider and caption marking where per-output settings end.
	{
		const float lineY = layout.globalSectionY + 8.0f;
		const float captionBaseline = lineY + 20.0f;
		ofSetColor(ofColor(COL_BORDER_MUTED, 150));
		ofSetLineWidth(1.0f);
		ofDrawLine(editorX, lineY, layout.panel.getRight() - 14.0f, lineY);
		ofSetColor(COL_ACCENT_CYAN);
		font_p.drawString("ALL OUTPUTS", editorX, captionBaseline);
		ofSetColor(COL_TEXT_MUTED);
		const string caption = "applies to the whole installation";
		font_p.drawString(caption,
			editorX + font_p.stringWidth("ALL OUTPUTS") + 10.0f,
			captionBaseline);
	}

	drawControl(layout.tiledToggle,
		config.cropEnabled ? "ON" : "OFF", config.cropEnabled);
	drawControl(layout.modeToggle,
		spatial ? "SPATIAL (measured mm)" : "FREEFORM (canvas px)", spatial);
	drawControl(layout.viewToggle, wallRoomView ? "ROOM" : "CANVAS",
		wallRoomView);
	drawControl(layout.patternToggle,
		config.testPattern ? "PATTERN ON" : "PATTERN OFF", config.testPattern);

	// Crop and bezel stay editable while fullscreen, unlike the window size
	// fields: a wall is normally run fullscreen.
	const int cropFields[] = {LO_FIELD_CROP_X, LO_FIELD_CROP_Y,
		LO_FIELD_CROP_W, LO_FIELD_CROP_H, LO_FIELD_BEZEL};
	for (int field : cropFields)
	{
		const ofRectangle &bounds = layout.fieldRects[field];
        drawControl(bounds, config.cropEnabled ? "" : liveOutputFieldText[field], focusedLiveOutputField == field, !config.cropEnabled);
        if(config.cropEnabled) drawOutputTextInput(field,bounds);
    }

	// The text field takes digits only, so the sign lives on its own button.
	// Minus samples WIDER, which is how CRT overscan is compensated.
	drawControl(layout.bezelSignButton, config.bezelPx < 0 ? "-" : "+",
		config.bezelPx < 0, !config.cropEnabled);
	drawControl(layout.matchAspectButton, "MATCH AR", false,
		!config.cropEnabled || spatial);
	drawControl(layout.matchResolutionButton, "MATCH RES", false,
		!config.cropEnabled || spatial);

    drawControl(layout.splitColsField,"",focusedSplitField==0);
    drawControl(layout.splitRowsField,"",focusedSplitField==1);
    drawOutputTextInput(0,layout.splitColsField,true);
    drawOutputTextInput(1,layout.splitRowsField,true);

	drawControl(layout.splitButton, "SPLIT", false);

	if (wallRoomView)
	{
		drawWallRoomView(layout);
		ofSetColor(COL_TEXT_MUTED);
		font_p.drawString(spatial ?
			"Room view - screens at their measured positions" :
			"Room view needs measured positions (switch to SPATIAL)",
			editorX, layout.preview.getBottom() + 15.0f);
		jp_tooltip::draw("Drag a tile to move it, drag a corner to resize. "
			"Edges snap to the canvas and to other tiles.",
			layout.viewToggle.x, layout.viewToggle.y,
			layout.viewToggle.width, layout.viewToggle.height);
		jp_tooltip::draw("Replace the content with an alignment pattern: "
			"labelled rings at 2/4/6/8% and the screen number",
			layout.patternToggle.x, layout.patternToggle.y,
			layout.patternToggle.width, layout.patternToggle.height);
		return;
	}

	// Preview: every tile of every output that shares this source, over a box
	// in canvas aspect. This is how gaps and overlaps become visible at all.
	ofSetColor(COL_BG_DARK);
	ofDrawRectRounded(layout.preview, 4.0f);
	ofNoFill();
	ofSetColor(ofColor(COL_BORDER_MUTED, 200));
	ofDrawRectRounded(layout.preview, 4.0f);
	ofFill();

	float coverage = 0.0f;
	bool overlaps = false;
	vector<int> peers;
	for (int i = 0; i < (int)liveOutputs.size(); i++)
	{
		const LiveOutputConfig &other = liveOutputs[i].config;
		// Only outputs sharing a source are comparable; tiles of different
		// sources say nothing about each other.
		if (!other.cropEnabled) continue;
		if (other.sourceMode != config.sourceMode) continue;
		if (other.sourceMode == LIVE_OUTPUT_FIXED_BOX &&
			other.sourceUid != config.sourceUid) continue;
		peers.push_back(i);
	}
	for (size_t a = 0; a < peers.size(); a++)
	{
		const LiveOutputConfig &ca = liveOutputs[peers[a]].config;
		coverage += (float)(ca.cropW * ca.cropH);
		for (size_t b = a + 1; b < peers.size(); b++)
		{
			const LiveOutputConfig &cb = liveOutputs[peers[b]].config;
			const bool apart =
				ca.cropX + ca.cropW <= cb.cropX + 0.0001 ||
				cb.cropX + cb.cropW <= ca.cropX + 0.0001 ||
				ca.cropY + ca.cropH <= cb.cropY + 0.0001 ||
				cb.cropY + cb.cropH <= ca.cropY + 0.0001;
			if (!apart) overlaps = true;
		}
	}
	for (int index : peers)
	{
		const ofRectangle tile = getWallTileRect(layout, index);
		const bool isSelected = index == selectedLiveOutput;
		ofSetColor(isSelected ? ofColor(COL_ACCENT_CYAN, 70) :
			ofColor(COL_TEXT_MUTED, 45));
		ofDrawRectangle(tile);
		ofNoFill();
		ofSetLineWidth(isSelected ? 2.0f : 1.0f);
		ofSetColor(isSelected ? COL_ACCENT_CYAN : COL_TEXT_MUTED);
		ofDrawRectangle(tile);
		ofFill();
		ofSetLineWidth(1.0f);
		if (tile.width > 26.0f && tile.height > 14.0f)
		{
			ofSetColor(isSelected ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY);
			font_p.drawString(ofToString(index + 1),
				tile.x + 4.0f, tile.getBottom() - 4.0f);
		}
		if (isSelected)
		{
			// Grab handles, so drag to resize is visible rather than guessed.
			const ofVec2f corners[4] = {
				ofVec2f(tile.x, tile.y),
				ofVec2f(tile.getRight(), tile.y),
				ofVec2f(tile.x, tile.getBottom()),
				ofVec2f(tile.getRight(), tile.getBottom())};
			for (const ofVec2f &corner : corners)
			{
				ofSetColor(COL_BG_DARK);
				ofDrawRectangle(corner.x - 4.0f, corner.y - 4.0f, 8.0f, 8.0f);
				ofSetColor(COL_ACCENT_CYAN);
				ofDrawRectangle(corner.x - 3.0f, corner.y - 3.0f, 6.0f, 6.0f);
			}
		}
	}

	// Advisory only: deliberate overlap is a legitimate edge blend setup.
	string status;
	ofColor statusColor = COL_TEXT_MUTED;
	if (!config.cropEnabled)
	{
		status = "Not tiled - this output shows the whole canvas";
	}
	else if (overlaps)
	{
		status = "Tiles overlap";
		statusColor = COL_ACCENT_GOLD;
	}
	else if (coverage < 0.999f && !spatial)
	{
		// Only a complaint in FREEFORM. In SPATIAL the gaps are the wall
		// between scattered screens, which is exactly what was measured.
		status = "Coverage has gaps (" +
			ofToString((int)std::lround(coverage * 100.0f)) + "%)";
		statusColor = COL_ACCENT_GOLD;
	}
	else if (spatial)
	{
		status = "Tiled from measured layout (" +
			ofToString((int)std::lround(coverage * 100.0f)) + "% of canvas seen)";
		statusColor = COL_ACCENT_GREEN;
		// The canvas is stretched onto the installation's bounding box, so if
		// their aspects differ the content is distorted everywhere. Silent
		// otherwise, and a 33% stretch is very visible, so give the number and
		// the render size that fixes it.
		const ofRectangle bounds = getInstallationBounds();
		if (bounds.width > 0.0f && bounds.height > 0.0f)
		{
			const float installAspect = bounds.width / bounds.height;
			const float canvasAspect = canvas.y > 0.0f ?
				canvas.x / canvas.y : 1.0f;
			const float stretch = installAspect / std::max(0.0001f, canvasAspect);
			if (std::abs(stretch - 1.0f) > 0.01f)
			{
				status = "Content stretched " +
					ofToString(stretch, 2) + " : 1  |  set render to " +
					ofToString((int)std::lround(canvas.y * installAspect)) +
					"x" + ofToString((int)std::lround(canvas.y));
				statusColor = COL_ACCENT_GOLD;
			}
		}
	}
	else
	{
		status = "Tiled";
		statusColor = COL_ACCENT_GREEN;
	}
	// Aspect advisory: the tile is stretched to the window, so a mismatch is a
	// silent geometry error otherwise.
	// Suppressed while the canvas-stretch note is showing: they have the same
	// single cause, and fixing the render size clears both.
	const bool stretchNoteShown = spatial &&
		status.rfind("Content stretched", 0) == 0;
	if (config.cropEnabled && targetSize.y > 0.0f && !stretchNoteShown)
	{
		const ofRectangle src = getLiveOutputSourceRect(config);
		if (src.height > 0.0f)
		{
			const float cropAspect = src.width / src.height;
			const float windowAspect = targetSize.x / targetSize.y;
			if (std::abs(cropAspect - windowAspect) / windowAspect > 0.01f)
			{
				status += "  |  aspect off " + ofToString(
					(int)std::lround((cropAspect / windowAspect - 1.0f) *
						100.0f)) + "%";
				statusColor = COL_ACCENT_GOLD;
			}
		}
	}
	ofSetColor(statusColor);
	font_p.drawString(status, editorX, layout.preview.getBottom() + 15.0f);

	jp_tooltip::draw("Show only a sub-rectangle of the source on this output",
		layout.tiledToggle.x, layout.tiledToggle.y,
		layout.tiledToggle.width, layout.tiledToggle.height);
	jp_tooltip::draw("Canvas pixels hidden by this monitor's frame, inset on "
		"all four sides",
		layout.fieldRects[LO_FIELD_BEZEL].x,
		layout.fieldRects[LO_FIELD_BEZEL].y,
		layout.fieldRects[LO_FIELD_BEZEL].width,
		layout.fieldRects[LO_FIELD_BEZEL].height);
	jp_tooltip::draw("Solve height from width so the tile matches this "
		"output's window aspect",
		layout.matchAspectButton.x, layout.matchAspectButton.y,
		layout.matchAspectButton.width, layout.matchAspectButton.height);
	jp_tooltip::draw("Set the tile's canvas-pixel size from this output's "
		"window resolution",
		layout.matchResolutionButton.x, layout.matchResolutionButton.y,
		layout.matchResolutionButton.width,
		layout.matchResolutionButton.height);
	jp_tooltip::draw("Fill every enabled output from a columns x rows grid",
		layout.splitButton.x, layout.splitButton.y,
		layout.splitButton.width, layout.splitButton.height);
	jp_tooltip::draw("SPATIAL derives every crop from measured mm positions, "
		"so gaps between scattered screens are handled for you. FREEFORM keeps "
		"hand authored crops.",
		layout.modeToggle.x, layout.modeToggle.y,
		layout.modeToggle.width, layout.modeToggle.height);
	jp_tooltip::draw("Switch the preview between the canvas and the room",
		layout.viewToggle.x, layout.viewToggle.y,
		layout.viewToggle.width, layout.viewToggle.height);
	jp_tooltip::draw("Replace the content with an alignment pattern: labelled "
		"rings at 2/4/6/8% and the screen number",
		layout.patternToggle.x, layout.patternToggle.y,
		layout.patternToggle.width, layout.patternToggle.height);
	jp_tooltip::draw("Drag a tile to move it, drag a corner to resize. Edges "
		"snap to the canvas and to other tiles; corner resizing keeps aspect.",
		layout.preview.x, layout.preview.y,
		layout.preview.width, layout.preview.height);
	(void)canvas;
}

void ofApp::drawLiveOutputSettings()
{
	const LiveOutputSettingsLayout layout =
		getLiveOutputSettingsLayout();
	auto clippedText = [&](const string &text, float maxWidth) {
		if (font_p.stringWidth(text) <= maxWidth)
		{
			return text;
		}
		string clipped = text;
		while (!clipped.empty() &&
			font_p.stringWidth(clipped + "...") > maxWidth)
		{
			clipped.pop_back();
		}
		return clipped + "...";
	};
	auto drawControl = [&](const ofRectangle &bounds,
		const string &label, bool active, bool disabled = false) {
		jp_button::draw(bounds, label, active, !disabled);
	};

	jp_screen::drawFrame(layout.panel, "LIVE OUTPUTS",
		"windows, monitors and wall");
	drawControl(layout.addButton, "+ ADD", false);
	drawControl(layout.deleteButton, "REMOVE", false, liveOutputs.empty());

	// Tab strip, following the house pattern used by JPboxgroup::drawTabs.
	const char *tabLabels[LO_TAB_COUNT] = {"OUTPUTS", "WALL"};
	for (int i = 0; i < (int)layout.tabs.size(); i++)
	{
		const ofRectangle &bounds = layout.tabs[i];
		const bool active = liveOutputTab == (LiveOutputSettingsTab)i;
		const bool hovered = bounds.inside(ofGetMouseX(), ofGetMouseY());
		ofSetColor(active ? ofColor(COL_ACCENT_GREEN, 235) :
			(hovered ? ofColor(COL_BG_HOVER, 235) :
				ofColor(COL_TAB_INACTIVE_BG, 225)));
		ofDrawRectRounded(bounds, 3.0f);
		ofNoFill();
		ofSetColor(active ? COL_ACCENT_GREEN_BR :
			ofColor(COL_BORDER_MUTED, 200));
		ofDrawRectRounded(bounds, 3.0f);
		ofFill();
		ofSetColor(active ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY);
		font_p.drawString(tabLabels[i],
			bounds.getCenter().x - font_p.stringWidth(tabLabels[i]) * 0.5f,
			bounds.getBottom() - 7.0f);
		if (active)
		{
			ofSetColor(COL_ACCENT_GREEN_BR);
			ofDrawRectangle(bounds.x + 6.0f, bounds.getBottom() - 3.0f,
				bounds.width - 12.0f, 2.0f);
		}
		jp_tooltip::draw(i == LO_TAB_WALL ?
			"Tile outputs into one big canvas" :
			"Per output source, monitor and window",
			bounds.x, bounds.y, bounds.width, bounds.height);
	}

	ofSetColor(COL_BG_INPUT);
	ofDrawRectRounded(layout.list, 5.0f);
	if (liveOutputs.empty())
	{
		ofSetColor(COL_TEXT_MUTED);
		font_p.drawString("No outputs", layout.list.x + 10.0f,
			layout.list.y + 24.0f);
	}
	for (int row = 0; row < (int)layout.rows.size(); row++)
	{
		const int outputIndex = layout.rowIndices[row];
		const LiveOutputRuntime &output = liveOutputs[outputIndex];
		const bool selected = outputIndex == selectedLiveOutput;
		const ofRectangle &bounds = layout.rows[row];
		if (selected)
		{
			ofSetColor(COL_ACCENT_CYAN_DIM);
			ofDrawRectRounded(bounds, 4.0f);
		}
		else if (bounds.inside(ofGetMouseX(), ofGetMouseY()))
		{
			ofSetColor(COL_BG_HOVER);
			ofDrawRectRounded(bounds, 4.0f);
		}

		ofSetColor(output.window ? COL_ACCENT_GREEN :
			(output.config.enabled ? COL_ACCENT_GOLD : COL_TEXT_MUTED));
		ofDrawCircle(bounds.x + 10.0f, bounds.getCenter().y, 3.5f);
		ofSetColor(selected ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY);
		font_p.drawString(getLiveOutputDisplayName(outputIndex),
			bounds.x + 20.0f, bounds.getBottom() - 8.0f);
	}

	if (selectedLiveOutput >= 0 &&
		selectedLiveOutput < (int)liveOutputs.size())
	{
		const LiveOutputRuntime &output =
			liveOutputs[selectedLiveOutput];
		const LiveOutputConfig &config = output.config;
		const float editorX = layout.list.getRight() + 18.0f;
		const float labelX = editorX;
		ofSetColor(COL_ACCENT_CYAN);
		font_p.drawString(getLiveOutputDisplayName(selectedLiveOutput),
			editorX, layout.panel.y + jp_screen::kHeaderH + 21.0f);
		ofSetColor(COL_TEXT_MUTED);
		font_p.drawString("this output only",
			editorX + font_p.stringWidth(
				getLiveOutputDisplayName(selectedLiveOutput)) + 10.0f,
			layout.panel.y + jp_screen::kHeaderH + 21.0f);

		if (liveOutputTab == LO_TAB_WALL)
		{
			drawLiveOutputWallTab(layout, editorX);
			return;
		}

		const float labelYs[] = {
			layout.enabledToggle.getBottom() - 7.0f,
			layout.sourceButton.getBottom() - 7.0f,
			layout.monitorButton.getBottom() - 7.0f,
			layout.windowModeButton.getBottom() - 7.0f,
			layout.widthField.getBottom() - 7.0f,
			layout.rotationButtons[0].getBottom() - 7.0f
		};
		const char *labels[] = {
			"Enabled", "Source", "Monitor", "Mode", "Resolution", "Rotation"
		};
		for (int i = 0; i < 6; i++)
		{
			ofSetColor(COL_TEXT_SECONDARY);
			font_p.drawString(labels[i], labelX, labelYs[i]);
		}

		drawControl(layout.enabledToggle,
			config.enabled ? "ON" : "OFF", config.enabled);
		const string sourceLabel =
			config.sourceMode == LIVE_OUTPUT_MAIN_ACTIVE ?
				"MAIN Active" : liveOutputSourceLabel(config);
		drawControl(layout.sourceButton,
			sourceLabel + "  v", false);

		const int monitorIndex = resolveLiveOutputMonitor(config);
		string monitorLabel = config.virtualMonitor ? "(virtual screen)" :
			(config.monitorName.empty() ? "Select monitor" :
				config.monitorName);
		if (monitorIndex >= 0)
		{
			const LiveOutputMonitor &monitor =
				liveOutputMonitors[monitorIndex];
			monitorLabel += " | " + ofToString(monitor.width) +
				"x" + ofToString(monitor.height);
			if (monitor.primary)
			{
				monitorLabel += " | Primary";
			}
		}
		drawControl(layout.monitorButton,
			monitorLabel + "  v", false);
		drawControl(layout.windowModeButton, "WINDOW",
			!config.fullscreen);
		drawControl(layout.fullscreenModeButton, "FULLSCREEN",
			config.fullscreen);
		drawControl(layout.widthField,
			config.fullscreen ? liveOutputFieldText[0] : "",
			focusedLiveOutputField == 0, config.fullscreen);
		drawControl(layout.heightField,
			config.fullscreen ? liveOutputFieldText[1] : "",
			focusedLiveOutputField == 1, config.fullscreen);
		static const int kRotations[4] = {0, 90, 180, 270};
		for (int i = 0; i < 4; i++)
			drawControl(layout.rotationButtons[i],
				ofToString(kRotations[i]) + "\u00b0",
				config.rotationDegrees == kRotations[i]);
        if(!config.fullscreen) {
            drawOutputTextInput(0,layout.widthField);
            drawOutputTextInput(1,layout.heightField);
        }

		const bool sourceMissing =
			config.sourceMode == LIVE_OUTPUT_FIXED_BOX &&
			!boxes.hasBoxUid(config.sourceUid);
		string status = "Disabled";
		ofColor statusColor = COL_TEXT_MUTED;
		if (config.enabled && monitorIndex < 0 && !config.virtualMonitor)
		{
			status = "Monitor disconnected";
			statusColor = COL_ACCENT_RED;
		}
		else if (sourceMissing)
		{
			status = "Missing source";
			statusColor = COL_ACCENT_RED;
		}
		else if (output.window)
		{
			status = "Live";
			statusColor = COL_ACCENT_GREEN;
		}
		else if (config.enabled)
		{
			status = "Opening...";
			statusColor = COL_ACCENT_GOLD;
		}
		// Surfaced here because openRenderWindow force-enables output 0, and a
		// cropped window would otherwise read as a bug.
		if (config.cropEnabled) status += "  |  Tiled";
		ofSetColor(statusColor);
		font_p.drawString(status, layout.sourceButton.x,
			layout.heightField.getBottom() + 31.0f);

		jp_tooltip::draw("Enable this live output",
			layout.enabledToggle.x, layout.enabledToggle.y,
			layout.enabledToggle.width, layout.enabledToggle.height);
		jp_tooltip::draw("Choose the render source",
			layout.sourceButton.x, layout.sourceButton.y,
			layout.sourceButton.width, layout.sourceButton.height);
		jp_tooltip::draw("Choose the output monitor",
			layout.monitorButton.x, layout.monitorButton.y,
			layout.monitorButton.width, layout.monitorButton.height);
		jp_tooltip::draw("Use a resizable output window",
			layout.windowModeButton.x, layout.windowModeButton.y,
			layout.windowModeButton.width,
			layout.windowModeButton.height);
		jp_tooltip::draw("Turn the render inside this window, for a screen "
			"or projector mounted rotated",
			layout.rotationButtons[0].x, layout.rotationButtons[0].y,
			layout.rotationButtons[3].getRight() -
				layout.rotationButtons[0].x,
			layout.rotationButtons[0].height);
		jp_tooltip::draw("Use the monitor native fullscreen mode",
			layout.fullscreenModeButton.x,
			layout.fullscreenModeButton.y,
			layout.fullscreenModeButton.width,
			layout.fullscreenModeButton.height);
	}
	else
	{
		ofSetColor(COL_TEXT_MUTED);
		font_p.drawString("Add an output to configure it",
			layout.list.getRight() + 18.0f,
			layout.panel.y + jp_screen::kHeaderH + 44.0f);
	}

	jp_tooltip::draw("Add live output",
		layout.addButton.x, layout.addButton.y,
		layout.addButton.width, layout.addButton.height);
	if (!liveOutputs.empty())
	{
		jp_tooltip::draw("Delete selected live output",
			layout.deleteButton.x, layout.deleteButton.y,
			layout.deleteButton.width, layout.deleteButton.height);
	}

	if (liveOutputMenu != LIVE_OUTPUT_MENU_NONE)
	{
		const vector<string> sourceOptions =
			getLiveOutputSourceOptions();
		ofSetColor(COL_BG_DARK);
		ofDrawRectRounded(layout.popup, 4.0f);
		ofNoFill();
		ofSetColor(COL_ACCENT_CYAN);
		ofDrawRectRounded(layout.popup, 4.0f);
		ofFill();
		for (int row = 0; row < (int)layout.popupRows.size(); row++)
		{
			const ofRectangle &bounds = layout.popupRows[row];
			const int optionIndex = layout.popupOptionIndices[row];
			if (bounds.inside(ofGetMouseX(), ofGetMouseY()))
			{
				ofSetColor(COL_BG_HOVER);
				ofDrawRectangle(bounds);
			}
			string label;
			if (liveOutputMenu == LIVE_OUTPUT_MENU_SOURCE)
			{
				label = sourceOptions[optionIndex];
			}
			else if (optionIndex == 0)
			{
				label = "(virtual screen)";
			}
			else
			{
				const LiveOutputMonitor &monitor =
					liveOutputMonitors[optionIndex - 1];
				label = monitor.name + " | " +
					ofToString(monitor.width) + "x" +
					ofToString(monitor.height);
				if (monitor.primary)
				{
					label += " | Primary";
				}
			}
			ofSetColor(COL_TEXT_PRIMARY);
			font_p.drawString(
				clippedText(label, bounds.width - 12.0f),
				bounds.x + 6.0f, bounds.getBottom() - 7.0f);
		}
	}
}

void ofApp::clearLiveOutputInteractionState()
{
	focusedLiveOutputField = -1;

	focusedSplitField = -1;

	liveOutputMenu = LIVE_OUTPUT_MENU_NONE;
	liveOutputMenuScroll = 0;
	// The audio device dropdown is the third one on this screen and was the only
	// one left open by a screen switch: SURFACE_DROPDOWN's bounds come straight
	// from getAudioMenuBounds(), so it stayed registered as an open, invisible
	// surface swallowing clicks in that rect until something else closed it.
	audioMenuOpen = false;
	wallDragMode = WALL_DRAG_NONE;
	wallDragOutput = -1;
	wallDragCorner = -1;
}

void ofApp::focusAdjacentLiveOutputField(bool backwards)
{
	vector<int> order;
	if (liveOutputTab == LO_TAB_OUTPUTS)
	{
		if (selectedLiveOutput < 0 ||
			selectedLiveOutput >= (int)liveOutputs.size() ||
			liveOutputs[selectedLiveOutput].config.fullscreen)
			return;
		order = {LO_FIELD_WIDTH, LO_FIELD_HEIGHT};
	}
	else
	{
		order = {LO_FIELD_CROP_X, LO_FIELD_CROP_Y, LO_FIELD_CROP_W,
			LO_FIELD_CROP_H, LO_FIELD_BEZEL, LO_FIELD_COUNT,
			LO_FIELD_COUNT + 1};
	}

	const int current = focusedSplitField >= 0 ?
		LO_FIELD_COUNT + focusedSplitField : focusedLiveOutputField;
	auto it = std::find(order.begin(), order.end(), current);
	if (it == order.end()) return;
	const int currentIndex = (int)std::distance(order.begin(), it);
	const int direction = backwards ? -1 : 1;
	const int count = (int)order.size();
	const int next = order[(currentIndex + direction + count) % count];

	if (focusedLiveOutputField >= 0) applyLiveOutputField();
	else if (focusedSplitField >= 0) applySplitField();

	if (next < LO_FIELD_COUNT)
	{
		focusedLiveOutputField = next;
		focusedSplitField = -1;
		liveOutputFieldCursor = (int)liveOutputFieldText[next].size();


	}
	else
	{
		focusedSplitField = next - LO_FIELD_COUNT;
		focusedLiveOutputField = -1;
		splitFieldCursor = (int)splitFieldText[focusedSplitField].size();


	}
}

void ofApp::setSelectedLiveOutput(int index)
{
	selectedLiveOutput = liveOutputs.empty() ? -1 :
		ofClamp(index, 0, (int)liveOutputs.size() - 1);
	clearLiveOutputInteractionState();
	initLiveOutputFields();
}

ofVec2f ofApp::getLiveOutputCanvasSize(const LiveOutputConfig &config) const
{
	// Measured against the texture actually sampled, not jp_constants: nothing
	// reallocates render FBOs at runtime, so after a render resize the real
	// canvas and jp_constants disagree.
	if (config.sourceMode == LIVE_OUTPUT_FIXED_BOX)
	{
		const ofVec2f size = boxes.getBoxFboSizeByUid(config.sourceUid);
		if (size.x >= 1.0f && size.y >= 1.0f) return size;
	}
	else
	{
		const ofVec2f size = boxes.getMasterCanvasSize();
		if (size.x >= 1.0f && size.y >= 1.0f) return size;
	}
	return ofVec2f(std::max(1, jp_constants::renderWidth),
		std::max(1, jp_constants::renderHeight));
}

ofVec2f ofApp::getLiveOutputTargetSize(
	const LiveOutputRuntime &output) const
{
	if (output.window)
	{
		const float width = output.window->getWidth();
		const float height = output.window->getHeight();
		if (width >= 1.0f && height >= 1.0f)
		{
			return ofVec2f(width, height);
		}
	}

	if (output.config.fullscreen && !output.config.virtualMonitor)
	{
		const int monitorIndex = resolveLiveOutputMonitor(output.config);
		if (monitorIndex >= 0 && monitorIndex < (int)liveOutputMonitors.size())
		{
			const LiveOutputMonitor &monitor = liveOutputMonitors[monitorIndex];
			return ofVec2f(std::max(1, monitor.width),
				std::max(1, monitor.height));
		}
	}

	return ofVec2f(std::max(1, output.config.width),
		std::max(1, output.config.height));
}

ofRectangle ofApp::getLiveOutputSourceRect(const LiveOutputConfig &config) const
{
	const ofVec2f canvas = getLiveOutputCanvasSize(config);
	ofRectangle rect(config.cropX * canvas.x, config.cropY * canvas.y,
		config.cropW * canvas.x, config.cropH * canvas.y);
	const float bezel = (float)config.bezelPx;
	const float left = ofClamp(rect.x + bezel, 0.0f,
		std::max(0.0f, canvas.x - 1.0f));
	const float top = ofClamp(rect.y + bezel, 0.0f,
		std::max(0.0f, canvas.y - 1.0f));
	const float right = ofClamp(rect.getRight() - bezel, left + 1.0f,
		canvas.x);
	const float bottom = ofClamp(rect.getBottom() - bezel, top + 1.0f,
		canvas.y);
	rect.set(left, top, right - left, bottom - top);
	return rect;
}

void ofApp::initLiveOutputFields()
{
	if (selectedLiveOutput < 0 ||
		selectedLiveOutput >= (int)liveOutputs.size())
	{
		for (int i = 0; i < LO_FIELD_COUNT; i++)
			liveOutputFieldText[i].clear();
		focusedLiveOutputField = -1;
		return;
	}
	const LiveOutputConfig &config =
		liveOutputs[selectedLiveOutput].config;
	const ofVec2f canvas = getLiveOutputCanvasSize(config);
	liveOutputFieldText[LO_FIELD_WIDTH] = ofToString(config.width);
	liveOutputFieldText[LO_FIELD_HEIGHT] = ofToString(config.height);
	// Crop is stored normalized but edited in canvas pixels: the numeric text
	// field only accepts digits, so a decimal could not be typed.
	if (wallMode == WALL_MODE_SPATIAL)
	{
		// The four fields become the measured glass rect, in mm.
		liveOutputFieldText[LO_FIELD_CROP_X] =
			ofToString((int)std::lround(config.physX));
		liveOutputFieldText[LO_FIELD_CROP_Y] =
			ofToString((int)std::lround(config.physY));
		liveOutputFieldText[LO_FIELD_CROP_W] =
			ofToString((int)std::lround(config.physW));
		liveOutputFieldText[LO_FIELD_CROP_H] =
			ofToString((int)std::lround(config.physH));
	}
	else
	{
		liveOutputFieldText[LO_FIELD_CROP_X] =
			ofToString((int)std::lround(config.cropX * canvas.x));
		liveOutputFieldText[LO_FIELD_CROP_Y] =
			ofToString((int)std::lround(config.cropY * canvas.y));
		liveOutputFieldText[LO_FIELD_CROP_W] =
			ofToString((int)std::lround(config.cropW * canvas.x));
		liveOutputFieldText[LO_FIELD_CROP_H] =
			ofToString((int)std::lround(config.cropH * canvas.y));
	}
	liveOutputFieldText[LO_FIELD_BEZEL] = ofToString(std::abs(config.bezelPx));
	if (splitFieldText[0].empty()) splitFieldText[0] = "2";
	if (splitFieldText[1].empty()) splitFieldText[1] = "1";
}

void ofApp::applyLiveOutputField()
{
	if (focusedLiveOutputField < 0 ||
		selectedLiveOutput < 0 ||
		selectedLiveOutput >= (int)liveOutputs.size())
	{
		focusedLiveOutputField = -1;

		return;
	}
	LiveOutputRuntime &output = liveOutputs[selectedLiveOutput];
	LiveOutputConfig &config = output.config;
	const int field = focusedLiveOutputField;
	const int raw = ofToInt(liveOutputFieldText[field]);
	const ofVec2f canvas = getLiveOutputCanvasSize(config);
	// Per field clamps. The single 64..16384 clamp this used to apply to every
	// field would have turned a crop of 0 into 64.
	switch (field)
	{
	case LO_FIELD_WIDTH:
		config.width = ofClamp(raw, 64, 16384);
		break;
	case LO_FIELD_HEIGHT:
		config.height = ofClamp(raw, 64, 16384);
		break;
	case LO_FIELD_CROP_W:
		if (wallMode == WALL_MODE_SPATIAL)
		{
			config.physW = std::max(0, raw);
			applySpatialLayout();
			break;
		}
		config.cropW = ofClamp(raw, 1, (int)canvas.x) / (double)canvas.x;
		config.cropX = std::min(config.cropX, 1.0 - config.cropW);
		break;
	case LO_FIELD_CROP_H:
		if (wallMode == WALL_MODE_SPATIAL)
		{
			config.physH = std::max(0, raw);
			applySpatialLayout();
			break;
		}
		config.cropH = ofClamp(raw, 1, (int)canvas.y) / (double)canvas.y;
		config.cropY = std::min(config.cropY, 1.0 - config.cropH);
		break;
	case LO_FIELD_CROP_X:
		if (wallMode == WALL_MODE_SPATIAL)
		{
			// Positions may be negative: the origin is wherever you started
			// measuring from, not necessarily the leftmost screen.
			config.physX = raw;
			applySpatialLayout();
			break;
		}
		config.cropX = ofClamp(raw, 0,
			std::max(0, (int)std::lround(canvas.x * (1.0 - config.cropW)))) /
			(double)canvas.x;
		break;
	case LO_FIELD_CROP_Y:
		if (wallMode == WALL_MODE_SPATIAL)
		{
			config.physY = raw;
			applySpatialLayout();
			break;
		}
		config.cropY = ofClamp(raw, 0,
			std::max(0, (int)std::lround(canvas.y * (1.0 - config.cropH)))) /
			(double)canvas.y;
		break;
	case LO_FIELD_BEZEL:
	{
		// Clamped against the crop, so the number shown is the number applied.
		const int limit = std::max(0, (int)(std::min(
			config.cropW * canvas.x, config.cropH * canvas.y) / 2.0) - 1);
		// The field holds the magnitude; the sign button owns the direction.
		const int magnitude = ofClamp(std::abs(raw), 0, limit);
		config.bezelPx = config.bezelPx < 0 ? -magnitude : magnitude;
		break;
	}
	default:
		break;
	}
	focusedLiveOutputField = -1;

	initLiveOutputFields();
	// Only the window size fields touch the window.
	if ((field == LO_FIELD_WIDTH || field == LO_FIELD_HEIGHT) &&
		output.window && !config.fullscreen)
	{
		output.window->setWindowShape(config.width, config.height);
	}
	saveSettings();
}

void ofApp::applySplitField()
{
	if (focusedSplitField < 0)
	{
		focusedSplitField = -1;

		return;
	}
	splitFieldText[focusedSplitField] = ofToString(
		ofClamp(ofToInt(splitFieldText[focusedSplitField]), 1, 16));
	focusedSplitField = -1;

}

void ofApp::applyWallSplit()
{
	const int cols = ofClamp(ofToInt(splitFieldText[0]), 1, 16);
	const int rows = ofClamp(ofToInt(splitFieldText[1]), 1, 16);
	// Fills every ENABLED output in reading order, left to right then top to
	// bottom, and leaves disabled ones alone.
	int cell = 0;
	for (LiveOutputRuntime &output : liveOutputs)
	{
		if (!output.config.enabled) continue;
		if (cell >= cols * rows) break;
		const int col = cell % cols;
		const int row = cell / cols;
		output.config.cropEnabled = true;
		output.config.cropW = 1.0 / cols;
		output.config.cropH = 1.0 / rows;
		output.config.cropX = col / (double)cols;
		output.config.cropY = row / (double)rows;
		cell++;
	}
	initLiveOutputFields();
	saveSettings();
}

void ofApp::setLiveOutputTab(LiveOutputSettingsTab tab)
{
	if (liveOutputTab == tab) return;
	// Commit rather than discard: losing a typed value on a tab click is the
	// surprising behaviour.
	if (focusedLiveOutputField >= 0) applyLiveOutputField();
	if (focusedSplitField >= 0) applySplitField();
	// Mandatory. The popup rects are anchored to the source/monitor buttons,
	// which do not exist on the wall tab, and the popup hit test runs first in
	// the click handler - a stale popup would swallow the next click.
	clearLiveOutputInteractionState();
	liveOutputTab = tab;
	settingsScroll = 0.0f;
	clampSettingsScroll();
}

bool ofApp::handleLiveOutputSettingsClick(int x, int y, int button)
{
	if (button != OF_MOUSE_BUTTON_LEFT)
	{
		return false;
	}
	LiveOutputSettingsLayout layout = getLiveOutputSettingsLayout();


	if (liveOutputMenu != LIVE_OUTPUT_MENU_NONE)
	{
		for (int row = 0; row < (int)layout.popupRows.size(); row++)
		{
			if (!layout.popupRows[row].inside(x, y))
			{
				continue;
			}
			if (selectedLiveOutput < 0 ||
				selectedLiveOutput >= (int)liveOutputs.size())
			{
				clearLiveOutputInteractionState();
				return true;
			}
			const int optionIndex =
				layout.popupOptionIndices[row];
			LiveOutputRuntime &output =
				liveOutputs[selectedLiveOutput];
			if (liveOutputMenu == LIVE_OUTPUT_MENU_SOURCE)
			{
				const vector<string> options =
					getLiveOutputSourceOptions();
				if (optionIndex == 0)
				{
					output.config.sourceMode =
						LIVE_OUTPUT_MAIN_ACTIVE;
				}
				else if (optionIndex < (int)options.size())
				{
					const vector<string> uids =
						getLiveOutputSourceUids();
					output.config.sourceMode =
						LIVE_OUTPUT_FIXED_BOX;
					// Bind to identity. The label is path-qualified and would
					// not survive a rename or match a nested box anyway.
					if (optionIndex < (int)uids.size())
						output.config.sourceUid = uids[optionIndex];
					// Kept in step so a downgrade, or a settings file read by
					// an older build, still points somewhere sensible.
					JPbox *bound = boxes.findBoxByUid(
						output.config.sourceUid);
					output.config.sourceBox =
						bound != nullptr ? bound->name : string();
				}
			}
			else if (optionIndex == 0)
			{
				// Stand-in for hardware that is not attached. monitorName is
				// kept so switching back to the real screen is one click.
				output.config.virtualMonitor = true;
				output.config.hasPosition = false;
				requestLiveOutputRecreate(selectedLiveOutput);
				updateLiveOutputs();
			}
			else if (optionIndex >= 1 &&
				optionIndex <= (int)liveOutputMonitors.size())
			{
				const LiveOutputMonitor &monitor =
					liveOutputMonitors[optionIndex - 1];
				output.config.virtualMonitor = false;
				output.config.monitorName = monitor.name;
				output.config.monitorIndex = monitor.index;
				output.config.hasPosition = false;
				requestLiveOutputRecreate(selectedLiveOutput);
				updateLiveOutputs();
			}
			clearLiveOutputInteractionState();
			initLiveOutputFields();
			saveSettings();
			return true;
		}
		if (layout.popup.inside(x, y))
		{
			return true;
		}
		clearLiveOutputInteractionState();
		layout = getLiveOutputSettingsLayout();
	}

	for (int i = 0; i < (int)layout.tabs.size(); i++)
	{
		if (!layout.tabs[i].inside(x, y)) continue;
		setLiveOutputTab((LiveOutputSettingsTab)i);
		return true;
	}

	// Commit when leaving the active field, including when moving directly to
	// another input in the same row.
	const bool clickedFocusedSplit = focusedSplitField == 0 ?
		layout.splitColsField.inside(x, y) :
		(focusedSplitField == 1 && layout.splitRowsField.inside(x, y));
	if (focusedSplitField >= 0 && !clickedFocusedSplit)
	{
		applySplitField();
	}
	bool clickedFocusedLive = false;
	if (focusedLiveOutputField >= 0)
	{
		if (liveOutputTab == LO_TAB_OUTPUTS)
			clickedFocusedLive = focusedLiveOutputField == LO_FIELD_WIDTH ?
				layout.widthField.inside(x, y) :
				layout.heightField.inside(x, y);
		else
			clickedFocusedLive =
				layout.fieldRects[focusedLiveOutputField].inside(x, y);
	}
	if (focusedLiveOutputField >= 0 && !clickedFocusedLive)
	{
		applyLiveOutputField();
		layout = getLiveOutputSettingsLayout();
	}

	if (layout.addButton.inside(x, y))
	{
		addLiveOutput();
		return true;
	}
	if (!liveOutputs.empty() &&
		layout.deleteButton.inside(x, y))
	{
		removeSelectedLiveOutput();
		return true;
	}
	for (int row = 0; row < (int)layout.rows.size(); row++)
	{
		if (layout.rows[row].inside(x, y))
		{
			setSelectedLiveOutput(layout.rowIndices[row]);
			return true;
		}
	}

	if (selectedLiveOutput < 0 ||
		selectedLiveOutput >= (int)liveOutputs.size())
	{
		return layout.panel.inside(x, y);
	}
	LiveOutputRuntime &output = liveOutputs[selectedLiveOutput];
	if (liveOutputTab == LO_TAB_WALL)
	{
		LiveOutputConfig &config = output.config;
		if (layout.tiledToggle.inside(x, y))
		{
			config.cropEnabled = !config.cropEnabled;
			focusedLiveOutputField = -1;
			applySpatialLayout();
			initLiveOutputFields();
			saveSettings();
			return true;
		}
		if (layout.modeToggle.inside(x, y))
		{
			wallMode = wallMode == WALL_MODE_SPATIAL ?
				WALL_MODE_FREEFORM : WALL_MODE_SPATIAL;
			// Entering SPATIAL seeds unmeasured screens from their current crop
			// so the switch is not destructive: 1 canvas px becomes 1 mm, which
			// you then correct with the real tape measurements.
			if (wallMode == WALL_MODE_SPATIAL)
			{
				for (LiveOutputRuntime &other : liveOutputs)
				{
					LiveOutputConfig &oc = other.config;
					if (!oc.cropEnabled) continue;
					if (oc.physW > 0.0 && oc.physH > 0.0) continue;
					const ofVec2f oCanvas = getLiveOutputCanvasSize(oc);
					oc.physX = oc.cropX * oCanvas.x;
					oc.physY = oc.cropY * oCanvas.y;
					oc.physW = oc.cropW * oCanvas.x;
					oc.physH = oc.cropH * oCanvas.y;
				}
				applySpatialLayout();
			}
			focusedLiveOutputField = -1;
			initLiveOutputFields();
			saveSettings();
			return true;
		}
		if (layout.viewToggle.inside(x, y))
		{
			wallRoomView = !wallRoomView;
			return true;
		}
		if (layout.patternToggle.inside(x, y))
		{
			config.testPattern = !config.testPattern;
			saveSettings();
			return true;
		}
		if (config.cropEnabled && layout.bezelSignButton.inside(x, y))
		{
			config.bezelPx = -config.bezelPx;
			initLiveOutputFields();
			saveSettings();
			return true;
		}
		if (layout.splitColsField.inside(x, y) ||
			layout.splitRowsField.inside(x, y))
		{
			focusedSplitField = layout.splitColsField.inside(x, y) ? 0 : 1;
			splitFieldCursor = (int)splitFieldText[focusedSplitField].size();

			focusedLiveOutputField = -1;

			return true;
		}
		if (layout.splitButton.inside(x, y))
		{
			if (focusedSplitField >= 0) applySplitField();
			applyWallSplit();
			return true;
		}
		if (config.cropEnabled && wallMode == WALL_MODE_FREEFORM &&
			layout.matchAspectButton.inside(x, y))
		{
			// Solve crop height from crop width against the window aspect, so
			// the tile stops being stretched.
			const ofVec2f canvas = getLiveOutputCanvasSize(config);
			const ofVec2f targetSize = getLiveOutputTargetSize(output);
			const float windowAspect = targetSize.x / targetSize.y;
			const double wantH = (config.cropW * canvas.x) /
				std::max(0.0001f, windowAspect) / canvas.y;
			config.cropH = ofClamp(wantH, 1.0 / canvas.y, 1.0);
			config.cropY = std::min(config.cropY, 1.0 - config.cropH);
			initLiveOutputFields();
			saveSettings();
			return true;
		}
		if (config.cropEnabled && wallMode == WALL_MODE_FREEFORM &&
			layout.matchResolutionButton.inside(x, y))
		{
			const ofVec2f canvas = getLiveOutputCanvasSize(config);
			const ofVec2f targetSize = getLiveOutputTargetSize(output);
			// Use an exact 1:1 tile when it fits. If the output resolution is
			// larger than the source canvas, scale both dimensions together.
			const double fitScale = std::min(1.0, std::min(
				(double)canvas.x / targetSize.x,
				(double)canvas.y / targetSize.y));
			const double pixelW = std::max(1.0,
				(double)std::lround(targetSize.x * fitScale));
			const double pixelH = std::max(1.0,
				(double)std::lround(targetSize.y * fitScale));
			config.cropW = pixelW / canvas.x;
			config.cropH = pixelH / canvas.y;
			config.cropX = std::min(config.cropX, 1.0 - config.cropW);
			config.cropY = std::min(config.cropY, 1.0 - config.cropH);
			initLiveOutputFields();
			saveSettings();
			return true;
		}
		if (layout.preview.inside(x, y))
		{
			// In SPATIAL the crops are derived from the measured layout, so a
			// drag would be overwritten on the next recompute. Selecting still
			// works; editing is via the mm fields.
			if (wallMode == WALL_MODE_SPATIAL || wallRoomView)
			{
				for (int i = (int)liveOutputs.size() - 1; i >= 0; i--)
				{
					if (!liveOutputs[i].config.cropEnabled) continue;
					const ofRectangle hitRect = wallRoomView ?
						getRoomScreenRect(layout, i) :
						getWallTileRect(layout, i);
					if (!hitRect.inside(x, y)) continue;
					if (i != selectedLiveOutput) setSelectedLiveOutput(i);
					break;
				}
				return true;
			}
			// Corner handles of the SELECTED tile win, so a handle sitting on
			// top of a neighbouring tile is still grabbable.
			if (config.cropEnabled)
			{
				const ofRectangle tile =
					getWallTileRect(layout, selectedLiveOutput);
				const ofVec2f corners[4] = {
					ofVec2f(tile.x, tile.y),
					ofVec2f(tile.getRight(), tile.y),
					ofVec2f(tile.x, tile.getBottom()),
					ofVec2f(tile.getRight(), tile.getBottom())};
				for (int i = 0; i < 4; i++)
				{
					if (corners[i].distance(ofVec2f(x, y)) > 9.0f) continue;
					wallDragMode = WALL_DRAG_RESIZE;
					wallDragOutput = selectedLiveOutput;
					wallDragCorner = i;
					wallDragStartMouse.set(x, y);
					wallDragStartCrop.set(config.cropX, config.cropY,
						config.cropW, config.cropH);
					return true;
				}
			}
			// Then tile interiors. Backwards so the last drawn wins, except the
			// selected one always gets first refusal.
			int hit = -1;
			if (config.cropEnabled &&
				getWallTileRect(layout, selectedLiveOutput).inside(x, y))
			{
				hit = selectedLiveOutput;
			}
			for (int i = (int)liveOutputs.size() - 1; i >= 0 && hit < 0; i--)
			{
				if (!liveOutputs[i].config.cropEnabled) continue;
				if (getWallTileRect(layout, i).inside(x, y)) hit = i;
			}
			if (hit >= 0)
			{
				// Dragging a tile also selects its output, so the preview is a
				// picker too.
				if (hit != selectedLiveOutput) setSelectedLiveOutput(hit);
				const LiveOutputConfig &hitConfig = liveOutputs[hit].config;
				wallDragMode = WALL_DRAG_MOVE;
				wallDragOutput = hit;
				wallDragCorner = -1;
				wallDragStartMouse.set(x, y);
				wallDragStartCrop.set(hitConfig.cropX, hitConfig.cropY,
					hitConfig.cropW, hitConfig.cropH);
				return true;
			}
			return true;
		}
		if (config.cropEnabled)
		{
			// Deliberately not gated on fullscreen, unlike the window size
			// fields: a wall is normally run fullscreen.
			const int wallFields[] = {LO_FIELD_CROP_X, LO_FIELD_CROP_Y,
				LO_FIELD_CROP_W, LO_FIELD_CROP_H, LO_FIELD_BEZEL};
			for (int field : wallFields)
			{
				if (!layout.fieldRects[field].inside(x, y)) continue;
				focusedLiveOutputField = field;
				liveOutputFieldCursor =
					(int)liveOutputFieldText[field].size();

				focusedSplitField = -1;

				focusedOptionsField = -1;
				return true;
			}
		}
		return layout.panel.inside(x, y);
	}

	if (layout.enabledToggle.inside(x, y))
	{
		output.config.enabled = !output.config.enabled;
		output.createAttempted = false;
		if (output.config.enabled)
		{
			requestLiveOutputRecreate(selectedLiveOutput);
		}
		else
		{
			output.closePending = true;
		}
		updateLiveOutputs();
		saveSettings();
		return true;
	}
	if (layout.sourceButton.inside(x, y))
	{
		clearLiveOutputInteractionState();
		liveOutputMenu = LIVE_OUTPUT_MENU_SOURCE;
		return true;
	}
	if (layout.monitorButton.inside(x, y))
	{
		refreshLiveOutputMonitors();
		clearLiveOutputInteractionState();
		liveOutputMenu = LIVE_OUTPUT_MENU_MONITOR;
		return true;
	}
	if (layout.windowModeButton.inside(x, y))
	{
		if (output.config.fullscreen)
		{
			output.config.fullscreen = false;
			output.config.hasPosition = false;
			requestLiveOutputRecreate(selectedLiveOutput);
			updateLiveOutputs();
			saveSettings();
		}
		return true;
	}
	if (layout.fullscreenModeButton.inside(x, y))
	{
		if (!output.config.fullscreen)
		{
			syncLiveOutputMonitorFromWindow(selectedLiveOutput);
			output.config.fullscreen = true;
			requestLiveOutputRecreate(selectedLiveOutput);
			updateLiveOutputs();
			saveSettings();
		}
		return true;
	}
	{
		static const int kRotations[4] = {0, 90, 180, 270};
		for (int i = 0; i < 4; i++)
		{
			if (!layout.rotationButtons[i].inside(x, y)) continue;
			// No window recreation: the rotation only changes how the render is
			// drawn INTO the window, not the window itself. A portrait
			// projector is already reporting a portrait resolution.
			output.config.rotationDegrees = kRotations[i];
			saveSettings();
			return true;
		}
	}
	if (!output.config.fullscreen &&
		(layout.widthField.inside(x, y) ||
		 layout.heightField.inside(x, y)))
	{
		focusedLiveOutputField =
			layout.widthField.inside(x, y) ? 0 : 1;
		liveOutputFieldCursor =
			liveOutputFieldText[focusedLiveOutputField].size();

		focusedSplitField = -1;

		focusedOptionsField = -1;
		return true;
	}
	return layout.panel.inside(x, y);
}

float ofApp::getLiveOutputPanelHeight(LiveOutputSettingsTab tab) const
{
	// Keep adjacent panels aligned and never calculate scrolling from a shorter
	// proxy than the SETTINGS panel actually draws.
	const float generalPanelH = getSettingsPanelHeight();
	if (tab != LO_TAB_WALL) return generalPanelH;
	// The wall tab carries a room/canvas preview under its fields.
	return std::max(generalPanelH, 640.0f);
}

float ofApp::getSettingsContentHeight() const
{
	const float generalPanelH = getSettingsPanelHeight();
	const float outputPanelH = getLiveOutputPanelHeight(liveOutputTab);
	if (settingsUseTwoColumns())
	{
		// Side by side: the taller of the two panels sets the content height.
		return jp_screen::kTop + std::max(generalPanelH, outputPanelH) +
			jp_screen::kMarginBottom;
	}
	return jp_screen::kTop + generalPanelH + 16.0f + outputPanelH +
		jp_screen::kMarginBottom;
}

void ofApp::clampSettingsScroll()
{
	// Gated on whether the content actually overflows, not on the column count:
	// the wall tab is taller than the general panel, so two column mode can
	// overflow too and used to have scrolling hard disabled.
	const float maxScroll = std::max(0.0f,
		getSettingsContentHeight() - ofGetHeight());
	settingsScroll = ofClamp(settingsScroll, 0.0f, maxScroll);
}

void ofApp::initOptionsFields() {
	optionsFieldText[FIELD_OSC_PORT_IN] = ofToString(receiver.getPort());
	optionsFieldText[FIELD_OSC_PORT_OUT] = ofToString(sender.getPort());
	optionsFieldText[FIELD_RENDER_WIDTH] = ofToString(jp_constants::renderWidth);
	optionsFieldText[FIELD_RENDER_HEIGHT] = ofToString(jp_constants::renderHeight);
	optionsFieldText[FIELD_BPM] = ofToString((int)jp_constants::bpm);
	optionsFieldText[FIELD_OSC_IP_OUT] = sender.getHost();
	if (optionsFieldText[FIELD_OSC_IP_OUT].empty()) {
		optionsFieldText[FIELD_OSC_IP_OUT] = "127.0.0.1";
	}
	optionsFieldText[FIELD_DEFAULT_COMPO] = defaultCompoPath;
	if (optionsFieldText[FIELD_DEFAULT_COMPO].empty()) {
		optionsFieldText[FIELD_DEFAULT_COMPO] = "savefiles/data.xml";
	}
	focusedOptionsField = -1;
	clearLiveOutputInteractionState();
	refreshLiveOutputMonitors();
	bool reopenConnectedOutput = false;
	for (LiveOutputRuntime &output : liveOutputs)
	{
		// A virtual screen needs no monitor to resolve, so it must be allowed
		// to retry here too or it never reopens after a failed attempt.
		if (output.config.enabled && !output.window &&
			(output.config.virtualMonitor ||
				resolveLiveOutputMonitor(output.config) >= 0))
		{
			output.createAttempted = false;
			reopenConnectedOutput = true;
		}
	}
	if (reopenConnectedOutput)
	{
		updateLiveOutputs();
	}
	initLiveOutputFields();
	clampSettingsScroll();
}

void ofApp::applyOptionsField() {
    if(focusedOptionsField<0 || focusedOptionsField>=OPTIONS_FIELD_COUNT)return;
    const int field=focusedOptionsField;
    const string value=optionsFieldText[field];
    const int number=ofToInt(value);
    std::function<void()> restore;
    bool applied=true;
    switch(field) {
    case FIELD_OSC_PORT_IN: {
        const int old=receiver.getPort();restore=[this,old]{receiver.setup(old);};
        applied=receiver.setup(number);break;
    }
    case FIELD_OSC_PORT_OUT: {
        const int old=sender.getPort();const auto host=sender.getHost();
        restore=[this,old,host]{sender.setup(host,old);};applied=sender.setup(host,number);break;
    }
    case FIELD_OSC_IP_OUT: {
        const int port=sender.getPort();const auto old=sender.getHost();
        restore=[this,port,old]{sender.setup(old,port);};applied=sender.setup(value,port);break;
    }
    case FIELD_RENDER_WIDTH: {
        const int old=jp_constants::renderWidth;restore=[old]{jp_constants::setrenderWidth(old);};
        jp_constants::setrenderWidth(number);break;
    }
    case FIELD_RENDER_HEIGHT: {
        const int old=jp_constants::renderHeight;restore=[old]{jp_constants::setrenderHeight(old);};
        jp_constants::setrenderHeight(number);break;
    }
    case FIELD_BPM: {
        const float old=jp_constants::bpm;restore=[old]{jp_constants::setBpm(old);};
        jp_constants::setBpm(number);break;
    }
    case FIELD_DEFAULT_COMPO: {
        const string old=defaultCompoPath;restore=[this,old]{defaultCompoPath=old;};
        defaultCompoPath=value;break;
    }
    default:return;
    }
    if(!applied || !saveSettings()) {if(restore)restore();return;}
    if(field==FIELD_RENDER_WIDTH || field==FIELD_RENDER_HEIGHT)initLiveOutputFields();
    focusedOptionsField=-1;
}
void ofApp::autoTap() {
	float now = ofGetElapsedTimef();
	// Keep only taps within the last 3 seconds
	float cutoff = now - 3.0f;
	for (int i = tapTimestamps.size() - 1; i >= 0; i--) {
		if (tapTimestamps[i] < cutoff) {
			tapTimestamps.erase(tapTimestamps.begin() + i);
		}
	}
	tapTimestamps.push_back(now);
	jp_constants::syncBeat(now);

	if (tapTimestamps.size() >= 2) {
		// Calculate average interval
		float totalInterval = 0;
		for (size_t i = 1; i < tapTimestamps.size(); i++) {
			totalInterval += tapTimestamps[i] - tapTimestamps[i - 1];
		}
		float avgInterval = totalInterval / (tapTimestamps.size() - 1);
		int bpmVal = (int)(60.0f / avgInterval + 0.5f);
		bpmVal = ofClamp(bpmVal, 0, 999);
		optionsFieldText[FIELD_BPM] = ofToString(bpmVal);
		jp_constants::setBpm((float)bpmVal);
	}
}
// Lists the .frag files of one directory, in the order ofDirectory used to
// produce (SORT_NATURAL degrades to a lexicographic path compare for names that
// are not purely numeric, which is every shader here).
//
// This used to be ofDirectory::listDir() + sort(). Both build an ofFile per
// entry - and sort() builds a second one per entry - and every ofFile carries a
// std::fstream. Across 392 shaders that cost 91 ms of the ~100 ms stall the
// first press of 4 produced; the file reads inside it were only 17 ms of that.
// A plain directory_iterator does the same walk in under 6 ms.
//
// Each entry is {path as the rest of the app stores it, resolved path to read}.
// The stored form has to stay relative: it is what goes into the favorites file,
// what the MIDI ADD_SHADER_BOX bindings match on, and what loads the shader.
static vector<std::pair<string, string>> listFragFiles(const string &directory)
{
	vector<std::pair<string, string>> paths;
	std::error_code error;
	const string root = ofToDataPath(directory, true);
	for (std::filesystem::directory_iterator it(root, error), end;
		it != end && !error; it.increment(error))
	{
		if (!it->is_regular_file(error)) continue;
		const string filename = it->path().filename().string();
		// ofDirectory dropped hidden files; keep doing that. Los `_algo.frag` son
		// piezas de otro shader (el header `_jse_common`, los buffers de un
		// multipass): no son shaders elegibles.
		if (filename.empty() || filename[0] == '.' || filename[0] == '_') continue;
		if (ofToLower(it->path().extension().string()) != ".frag") continue;
		paths.emplace_back(directory + "/" + filename, it->path().string());
	}
	std::sort(paths.begin(), paths.end());
	return paths;
}

static string trimShaderBrowserText(const string &raw) {
	const size_t first = raw.find_first_not_of(" \t\r\n");
	if (first == string::npos) return {};
	const size_t last = raw.find_last_not_of(" \t\r\n");
	return raw.substr(first, last - first + 1);
}

ofApp::ShaderFolder ofApp::buildSavedPresetsFolder() const {
	ShaderFolder presetsFolder;
	presetsFolder.name = "presets";
	presetsFolder.path = "presets";
	presetsFolder.category = "presets";
	presetsFolder.expanded = false;

	std::set<string> seenRelPaths;
	auto scanPresetRoot = [&](const std::filesystem::path &rootDir, const string &prefix) {
		std::error_code error;
		if (!std::filesystem::is_directory(rootDir, error)) return;
		vector<std::filesystem::path> files;
		for (std::filesystem::recursive_directory_iterator it(rootDir, error), end;
			it != end && !error; it.increment(error)) {
			if (!it->is_regular_file(error)) continue;
			const string fname = it->path().filename().string();
			if (fname.empty() || fname[0] == '.') continue;
			if (ofToLower(it->path().extension().string()) != ".xml") continue;
			files.push_back(it->path());
		}
		std::sort(files.begin(), files.end());
		for (const auto &fullPath : files) {
			std::error_code relErr;
			const auto rel = std::filesystem::relative(fullPath, rootDir, relErr);
			if (relErr || rel.empty()) continue;
			const string relPath = prefix + "/" + rel.generic_string();
			if (relPath == "savefiles/recovered.xml") continue;
			if (!seenRelPaths.insert(relPath).second) continue;

			ofXml xml;
			if (!xml.load(fullPath.string()) || !xml.getChild("box")) continue;

			ShaderEntry entry;
			entry.name = ofFilePath::getBaseName(relPath);
			entry.path = relPath;
			entry.standalone = true;
			entry.personal = true;
			entry.catalogued = true;
			entry.metadata.path = relPath;
			entry.metadata.category = "presets";
			entry.metadata.groupPath = ofFile::doesFileExist(relPath) ? relPath : fullPath.generic_string();
			entry.metadata.name = { entry.name, entry.name };
			const bool isGroup = relPath.rfind("groups/", 0) == 0;
			entry.metadata.description = {
				(isGroup ? "Saved group preset (" : "Saved preset (") + relPath + ")",
				(isGroup ? "Preset de grupo guardado (" : "Preset guardado (") + relPath + ")"
			};
			presetsFolder.shaders.push_back(std::move(entry));
		}
	};

	const auto &appPaths = jp::AppPaths::current();
	for (const string &dirName : { string("savefiles"), string("groups") }) {
		scanPresetRoot(std::filesystem::path(ofToDataPath(dirName, true)), dirName);
		if (!appPaths.bundle.empty()) {
			scanPresetRoot(appPaths.bundle / dirName, dirName);
		}
	}
	return presetsFolder;
}

void ofApp::refreshSavedPresetsFolder() {
	if (shaderCuratedMode || shaderUserLibrary || shaderFolders.empty()) return;
	ShaderFolder presetsFolder = buildSavedPresetsFolder();
	bool wasExpanded = false;
	int existingIdx = -1;
	for (int i = 0; i < (int)shaderFolders.size(); ++i) {
		if (shaderFolders[i].path == "presets") {
			wasExpanded = shaderFolders[i].expanded;
			existingIdx = i;
			break;
		}
	}
	if (presetsFolder.shaders.empty()) {
		if (existingIdx >= 0) shaderFolders.erase(shaderFolders.begin() + existingIdx);
	} else {
		if (existingIdx >= 0) {
			presetsFolder.expanded = wasExpanded;
			shaderFolders[existingIdx] = std::move(presetsFolder);
		} else {
			shaderFolders.push_back(std::move(presetsFolder));
		}
	}
	rebuildFavoritesFolder();
}

void ofApp::scanShaders() {
	shaderFolders.clear();
    std::map<string,jp_shader_catalog::Entry> catalog;
    const char* curatedList = std::getenv("GUIPPER_CURATED_LIST");
    shaderCuratedMode = curatedList != nullptr;
    shaderCuratedError.clear();
    const char* userList = std::getenv("GUIPPER_USER_LIST");
    const auto bundledSelection = jp::AppPaths::current().bundle / "shader-selection.json";
    shaderUserLibrary = !shaderCuratedMode && (userList || std::filesystem::is_regular_file(bundledSelection));
    const auto catalogFile = shaderCuratedMode ? std::filesystem::path(curatedList) : shaderUserLibrary ?
        (userList ? std::filesystem::path(userList) : bundledSelection) : jp::AppPaths::current().bundle/"shader-library.json";
    shaderReviewFile = (shaderCuratedMode || shaderUserLibrary) ? catalogFile.string() : string();
    try {
        if (std::filesystem::is_regular_file(catalogFile)) {
            if(std::filesystem::file_size(catalogFile)>1024*1024) throw std::runtime_error("Shader catalog is too large");
            const auto json = ofJson::parse(jp::readBytes(catalogFile));
            const auto entries = (shaderCuratedMode || shaderUserLibrary) ? jp_shader_catalog::parseCurated(json) : jp_shader_catalog::parse(json);
            for (const auto& entry : entries) {
                if (shaderUserLibrary && !entry.userVisible) continue;
                catalog.emplace(entry.path, entry);
            }
        } else if (shaderCuratedMode || shaderUserLibrary) throw std::runtime_error("Shader selection list not found");
    } catch(const std::exception& error) {
        catalog.clear();
        if (shaderCuratedMode || shaderUserLibrary) shaderCuratedError = error.what();
        ofLogWarning("shader-catalog")<<error.what();
    }
    if (shaderCuratedMode) {
        std::error_code error;
        const std::filesystem::path root=ofToDataPath("shaders",true);
        for (std::filesystem::recursive_directory_iterator it(root,error), end; it!=end && !error; it.increment(error)) {
            if (!it->is_regular_file(error) || it->path().extension()!=".frag") continue;
            const string path="shaders/"+it->path().lexically_relative(root).generic_string();
            if (catalog.count(path)) continue;
            jp_shader_catalog::Entry entry;entry.path=path;entry.userVisible=false;
            entry.name={it->path().stem().string(),it->path().stem().string()};
            entry.description={"Pending review.","Pendiente de revisión."};
            entry.category=path.rfind("shaders/generative/",0)==0?"generative":path.rfind("shaders/imageprocessing/",0)==0?"effects":
                path.rfind("shaders/blending/",0)==0?"mixers":path.rfind("shaders/contrib/",0)==0?"contrib":path.rfind("shaders/combo/",0)==0?"combo":"internal";
            if (!shaderHasMain(it->path().string())) entry.category="internal";
            catalog.emplace(path,std::move(entry));
        }
    }
    loadCuratedShaderNames();
    if (shaderCuratedMode) for (auto& item : catalog) {
        const auto found = curatedShaderNames.find(item.first);
        if (found == curatedShaderNames.end() || !found->is_object()) continue;
        if (found->contains("en") && (*found)["en"].is_string()) item.second.name.en=(*found)["en"].get<string>();
        if (found->contains("es") && (*found)["es"].is_string()) item.second.name.es=(*found)["es"].get<string>();
    }
    shaderNameFocused = false;
    std::set<string> listed;

	// Only scan these specific root folders (no sub-subdirectories)
	vector<string> targetFolders = { "blending", "contrib", "generative", "imageprocessing", "Getting Started", "jpshadereditor" };
	int helperFragmentsSkipped = 0;
	auto appendStandaloneShader = [&](ShaderFolder &folder, const string &path,
		const string &absolutePath) {
        if(listed.count(path) || ((shaderCuratedMode || shaderUserLibrary) && !catalog.count(path)))return;
		if (!shaderHasMain(absolutePath) && !shaderCuratedMode && (catalog.find(path)==catalog.end() || catalog.at(path).groupPath.empty())) {
			helperFragmentsSkipped++;
			return;
		}
		ShaderEntry entry;
		entry.name = ofFilePath::getBaseName(path);
		entry.path = path;
        entry.standalone = shaderHasMain(absolutePath);
        const auto bundled=jp::AppPaths::current().bundle/path;
        try {entry.personal=!std::filesystem::is_regular_file(bundled)||jp::readBytes(bundled)!=jp::readBytes(absolutePath);}
        catch(const std::exception&) {entry.personal=true;}
        auto metadata=catalog.find(path);
        if(metadata!=catalog.end()) {entry.catalogued=true;entry.metadata=metadata->second;entry.official=!shaderCuratedMode && !shaderUserLibrary && !entry.personal;}
        listed.insert(path);
		folder.shaders.push_back(entry);
	};

    for(const string category:{"generative","effects","mixers","contrib","combo","internal"}) {
        ShaderFolder folder;folder.name=jp_shader_catalog::categoryName(category,false);folder.category=category;
        folder.path="catalog:"+category;folder.expanded=true;
        for(const auto& pair:catalog) if(pair.second.category==category) {
            const auto resolved=ofToDataPath(pair.first,true);
            if(shaderCuratedMode || std::filesystem::is_regular_file(resolved) || !pair.second.groupPath.empty())appendStandaloneShader(folder,pair.first,resolved);
        }
        if(!folder.shaders.empty())shaderFolders.push_back(folder);
    }
    if (!shaderCuratedMode && !shaderUserLibrary) {
	// Root shaders/ folder (files directly in shaders/)
	{
		ShaderFolder rootFolder;
		rootFolder.name = "root";
		rootFolder.path = "shaders";
		rootFolder.expanded = true;
		for (const auto &entry : listFragFiles("shaders")) {
			appendStandaloneShader(rootFolder, entry.first, entry.second);
		}
		if (!rootFolder.shaders.empty()) {
			shaderFolders.push_back(rootFolder);
		}
	}

	// Scan each target folder (only immediate frag files, no subdirs)
	for (const string &folderName : targetFolders) {
		string folderPath = "shaders/" + folderName;

		ShaderFolder folder;
		folder.name = folderName;
		folder.path = folderPath;
		folder.expanded = false;
		for (const auto &entry : listFragFiles(folderPath)) {
			appendStandaloneShader(folder, entry.first, entry.second);
		}
		if (!folder.shaders.empty()) {
			shaderFolders.push_back(folder);
		}
	}

	ShaderFolder presetsFolder = buildSavedPresetsFolder();
	if (!presetsFolder.shaders.empty()) {
		shaderFolders.push_back(std::move(presetsFolder));
	}

    } // Normal library scan; curated mode only uses the explicit list.
	shaderScroll = 0;
	selectedShaderFolder = -1;
	selectedShaderIndex = -1;
	previewShaderLoaded = false;
    previewPreset.reset();
	previewShaderPath.clear();
	lastPreviewRenderTime = -1.0f;
	loadFavorites();
    shaderFolderTab.clear();
	rebuildFavoritesFolder(); // pins a "favorites" folder on top when any exist
	cout << "Shader index: found " << shaderFolders.size() << " folders" << endl;
	int totalShaders = 0;
	for (auto &f : shaderFolders) {
		if (!f.isFavorites) totalShaders += (int)f.shaders.size();
	}
	cout << "  total shaders: " << totalShaders << endl;
	if (helperFragmentsSkipped > 0) {
		cout << "  helper fragments hidden: " << helperFragmentsSkipped << endl;
	}
}
bool ofApp::isFavorite(const string &path) const {
	return std::find(favoritePaths.begin(), favoritePaths.end(), path) != favoritePaths.end();
}
void ofApp::loadFavorites() {
	favoritePaths.clear();
	customShaderFolders.clear();
	shaderFolderAssignments.clear();
	string p = jp::preferencePath("shader_favorites.xml");
	if (!ofFile(p).exists()) return;
	ofXml xml;
	if (!xml.load(p)) return;
	auto favs = xml.find("/favorite");
	for (auto &n : favs) {
		string s = jp_normalizePath(n.getValue());
		if (!s.empty()) favoritePaths.push_back(s);
	}
	for (auto &fn : xml.getChildren("folder")) {
		CustomShaderFolder cf;
		auto idNode = fn.getChild("id");
		auto nameNode = fn.getChild("name");
		cf.id = idNode ? idNode.getValue() : fn.getAttribute("id").getValue();
		cf.name = nameNode ? nameNode.getValue() : fn.getAttribute("name").getValue();
		if (!cf.id.empty() && !cf.name.empty()) {
			customShaderFolders.push_back(std::move(cf));
		}
	}
	for (auto &an : xml.getChildren("assign")) {
		auto pathNode = an.getChild("path");
		auto targetNode = an.getChild("target");
		string itemPath = jp_normalizePath(pathNode ? pathNode.getValue() : an.getAttribute("path").getValue());
		string target = targetNode ? targetNode.getValue() : an.getAttribute("target").getValue();
		if (!itemPath.empty() && !target.empty()) {
			auto &vec = shaderFolderAssignments[itemPath];
			if (std::find(vec.begin(), vec.end(), target) == vec.end()) {
				vec.push_back(target);
			}
		}
	}
}
void ofApp::saveFavorites() {
	ofXml xml;
	for (auto &p : favoritePaths) {
		xml.appendChild("favorite").set(p);
	}
	for (const auto &cf : customShaderFolders) {
		auto fn = xml.appendChild("folder");
		fn.appendChild("id").set(cf.id);
		fn.appendChild("name").set(cf.name);
	}
	for (const auto &kv : shaderFolderAssignments) {
		for (const auto &target : kv.second) {
			auto an = xml.appendChild("assign");
			an.appendChild("path").set(kv.first);
			an.appendChild("target").set(target);
		}
	}
	jp::saveXml(xml, jp::preferencePath("shader_favorites.xml"));
}
void ofApp::toggleFavorite(const string &path) {
	auto it = std::find(favoritePaths.begin(), favoritePaths.end(), path);
	if (it == favoritePaths.end()) {
		favoritePaths.push_back(path);
	} else {
		favoritePaths.erase(it);
	}
	saveFavorites();
	rebuildFavoritesFolder();
}
string ofApp::createCustomShaderFolder(const string &name) {
	const string clean = trimShaderBrowserText(name);
	if (clean.empty()) return {};
	int idx = 1;
	string id;
	for (;;) {
		id = "folder_" + ofToString(idx++);
		bool exists = false;
		for (const auto &f : customShaderFolders) {
			if (f.id == id) { exists = true; break; }
		}
		if (!exists) break;
	}
	CustomShaderFolder cf;
	cf.id = id;
	cf.name = clean;
	customShaderFolders.push_back(cf);
	customFolderExpanded[id] = true;
	saveFavorites();
	rebuildFavoritesFolder();
	return id;
}
bool ofApp::renameCustomShaderFolder(const string &id, const string &newName) {
	const string clean = trimShaderBrowserText(newName);
	if (id.empty() || clean.empty()) return false;
	for (auto &f : customShaderFolders) {
		if (f.id == id) {
			f.name = clean;
			saveFavorites();
			rebuildFavoritesFolder();
			return true;
		}
	}
	return false;
}
bool ofApp::deleteCustomShaderFolder(const string &id) {
	if (id.empty()) return false;
	const size_t before = customShaderFolders.size();
	customShaderFolders.erase(
		std::remove_if(customShaderFolders.begin(), customShaderFolders.end(),
			[&](const CustomShaderFolder &f) { return f.id == id; }),
		customShaderFolders.end());
	if (customShaderFolders.size() == before) return false;
	const string targetKey = "custom:" + id;
	for (auto it = shaderFolderAssignments.begin(); it != shaderFolderAssignments.end(); ) {
		auto &vec = it->second;
		vec.erase(std::remove(vec.begin(), vec.end(), targetKey), vec.end());
		if (vec.empty()) it = shaderFolderAssignments.erase(it);
		else ++it;
	}
	customFolderExpanded.erase(id);
	if (shaderFolderTab == targetKey) shaderFolderTab.clear();
	if (shaderContextMenuEditingFolderId == id) shaderContextMenuEditingFolderId.clear();
	if (shaderContextMenuPath.empty() && shaderContextMenuFolderId == id) closeShaderContextMenu();
	saveFavorites();
	rebuildFavoritesFolder();
	return true;
}
bool ofApp::isShaderAssignedToFolder(const string &shaderPath, const string &targetFolderPath) const {
	auto it = shaderFolderAssignments.find(shaderPath);
	if (it == shaderFolderAssignments.end()) return false;
	return std::find(it->second.begin(), it->second.end(), targetFolderPath) != it->second.end();
}
void ofApp::toggleShaderFolderAssignment(const string &shaderPath, const string &targetFolderPath) {
	if (shaderPath.empty() || targetFolderPath.empty()) return;
	for (const auto &folder : shaderFolders) {
		if (folder.isFavorites || folder.isCustomFolder) continue;
		const bool matchFolder = folder.path == targetFolderPath ||
			(!folder.category.empty() && ("catalog:" + folder.category) == targetFolderPath);
		if (!matchFolder) continue;
		for (const auto &e : folder.shaders) {
			if (!e.assignedCopy && e.path == shaderPath) return;
		}
	}
	auto &vec = shaderFolderAssignments[shaderPath];
	auto it = std::find(vec.begin(), vec.end(), targetFolderPath);
	if (it == vec.end()) vec.push_back(targetFolderPath);
	else vec.erase(it);
	if (vec.empty()) shaderFolderAssignments.erase(shaderPath);
	saveFavorites();
	rebuildFavoritesFolder();
}
void ofApp::startJpshadereditorSync(bool force)
{
    // Un click normal solo trae lo nuevo o lo que cambió de fecha. Con force
    // (shift+click) se vuelve a bajar todo, incluso lo que ya está al día.
    if (jseSync.running()) return;
    jseLastSummary.clear();
    jseSync.start(jp_shadereditor::kApiRoot, jp_shadereditor::importDirectory(), force);
    jp::Toast notice;
    notice.id = "jse-sync";
    notice.state = jp::ToastState::Info;
    notice.message = language == 0 ? "Syncing shaders from jpshadereditor..."
                                   : "Sincronizando shaders de jpshadereditor...";
    toasts.publish(std::move(notice));
}

void ofApp::rebuildFavoritesFolder() {
	// Preserve the current selection by path and folder across the rebuild.
	string selPath;
	string selFolderPath;
	bool selectedWasFavorites = false;
	if (selectedShaderFolder >= 0 && selectedShaderFolder < (int)shaderFolders.size() &&
		selectedShaderIndex >= 0 && selectedShaderIndex < (int)shaderFolders[selectedShaderFolder].shaders.size()) {
		selPath = shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex].path;
		selFolderPath = shaderFolders[selectedShaderFolder].path;
		selectedWasFavorites = shaderFolders[selectedShaderFolder].isFavorites;
	}

	// Preserve expanded states of synthetic favorites and custom folders.
	if (!shaderFolders.empty() && shaderFolders.front().isFavorites) {
		favoritesFolderExpanded = shaderFolders.front().expanded;
	}
	for (const auto &f : shaderFolders) {
		if (f.isCustomFolder && !f.customFolderId.empty()) {
			customFolderExpanded[f.customFolderId] = f.expanded;
		}
	}

	// Strip synthetic favorites/custom folders and assigned copies from built-in folders.
	shaderFolders.erase(
		std::remove_if(shaderFolders.begin(), shaderFolders.end(),
			[](const ShaderFolder &f) { return f.isFavorites || f.isCustomFolder; }),
		shaderFolders.end());
	for (auto &folder : shaderFolders) {
		folder.shaders.erase(
			std::remove_if(folder.shaders.begin(), folder.shaders.end(),
				[](const ShaderEntry &e) { return e.assignedCopy; }),
			folder.shaders.end());
	}

	// Re-mark entries and build canonical lookup for copies.
	std::map<string, ShaderEntry> canonicalEntries;
	for (auto &folder : shaderFolders) {
		for (auto &e : folder.shaders) {
			e.favorite = isFavorite(e.path);
			if (!e.path.empty()) canonicalEntries.emplace(e.path, e);
		}
	}

	// Rebuild assigned copies in built-in category/folder tabs.
	for (auto &folder : shaderFolders) {
		for (const auto &kv : shaderFolderAssignments) {
			const string &itemPath = kv.first;
			const auto &targets = kv.second;
			const bool matched = std::find(targets.begin(), targets.end(), folder.path) != targets.end() ||
				(!folder.category.empty() &&
					std::find(targets.begin(), targets.end(), "catalog:" + folder.category) != targets.end());
			if (!matched) continue;
			auto canonicalIt = canonicalEntries.find(itemPath);
			if (canonicalIt == canonicalEntries.end()) continue;
			bool alreadyPresent = false;
			for (const auto &existing : folder.shaders) {
				if (existing.path == itemPath) { alreadyPresent = true; break; }
			}
			if (alreadyPresent) continue;
			ShaderEntry copy = canonicalIt->second;
			copy.assignedCopy = true;
			copy.favorite = isFavorite(copy.path);
			folder.shaders.push_back(std::move(copy));
		}
	}

	// Build user custom folders.
	vector<ShaderFolder> builtCustomFolders;
	for (const auto &cf : customShaderFolders) {
		ShaderFolder folder;
		folder.name = cf.name;
		folder.path = "custom:" + cf.id;
		folder.isCustomFolder = true;
		folder.customFolderId = cf.id;
		auto expIt = customFolderExpanded.find(cf.id);
		folder.expanded = expIt != customFolderExpanded.end() ? expIt->second : true;
		for (const auto &kv : shaderFolderAssignments) {
			const string &itemPath = kv.first;
			const auto &targets = kv.second;
			if (std::find(targets.begin(), targets.end(), folder.path) == targets.end()) continue;
			auto canonicalIt = canonicalEntries.find(itemPath);
			if (canonicalIt == canonicalEntries.end()) continue;
			ShaderEntry copy = canonicalIt->second;
			copy.assignedCopy = true;
			copy.favorite = isFavorite(copy.path);
			folder.shaders.push_back(std::move(copy));
		}
		builtCustomFolders.push_back(std::move(folder));
	}
	if (!builtCustomFolders.empty()) {
		shaderFolders.insert(shaderFolders.begin(),
			std::make_move_iterator(builtCustomFolders.begin()),
			std::make_move_iterator(builtCustomFolders.end()));
	}

	// Collect the favorited ones (in file order).
	ShaderFolder fav;
	fav.name = "favorites";
	fav.path = "favorites:";
	fav.isFavorites = true;
	fav.expanded = favoritesFolderExpanded;
	for (const string &favPath : favoritePaths) {
		auto it = canonicalEntries.find(favPath);
		if (it != canonicalEntries.end()) {
			ShaderEntry c = it->second;
			c.favorite = true;
			c.assignedCopy = true;
			fav.shaders.push_back(std::move(c));
		}
	}
	if (favoritesDisplayMode == FAVORITES_TOP && !fav.shaders.empty()) {
		shaderFolders.insert(shaderFolders.begin(), fav);
	}

	// Restore selection by path.
	selectedShaderFolder = -1;
	selectedShaderIndex = -1;
	if (!selPath.empty()) {
		for (int pass = 0; pass < 3 && selectedShaderIndex < 0; pass++) {
			for (size_t f = 0; f < shaderFolders.size() && selectedShaderIndex < 0; f++) {
				if (pass == 0 && (selFolderPath.empty() || shaderFolders[f].path != selFolderPath)) continue;
				if (pass == 1) {
					const bool preferredFolder = selectedWasFavorites ?
						shaderFolders[f].isFavorites :
						(!shaderFolders[f].isFavorites && !shaderFolders[f].isCustomFolder);
					if (!preferredFolder) continue;
				}
				for (size_t s = 0; s < shaderFolders[f].shaders.size(); s++) {
					if (shaderFolders[f].shaders[s].path == selPath) {
						selectedShaderFolder = (int)f;
						selectedShaderIndex = (int)s;
						break;
					}
				}
			}
		}
	}
	// The selection can genuinely be lost here - the path may no longer be in
	// any folder. Drop the preview with it: the panel already draws "select a
	// shader to preview" in that state, while update() kept rendering the old
	// shader at 30 Hz forever because its only gate was previewShaderLoaded.
	if (selectedShaderIndex < 0) {
		previewShaderLoaded = false;
		previewShaderPath.clear();
		previewShader.unload();
    previewPreset.reset();
		lastPreviewRenderTime = -1.0f;
	}
	rebuildShaderFolderOrder();
}
void ofApp::rebuildShaderFolderOrder() {
    shaderFilterCacheValid = false;
    shaderOrderLanguage = language;
	shaderFolderOrder.clear();
	shaderFolderOrder.resize(shaderFolders.size());
	for (int f = 0; f < (int)shaderFolders.size(); f++) {
		const ShaderFolder &folder = shaderFolders[f];
		vector<int> &indices = shaderFolderOrder[f];
		indices.reserve(folder.shaders.size());
		for (int i = 0; i < (int)folder.shaders.size(); i++) {
			indices.push_back(i);
		}
        std::stable_sort(indices.begin(), indices.end(), [&](int a, int b) {
            const auto ka=jp_shader_catalog::nameSortKey(folder.shaders[a].displayName(language!=0));
            const auto kb=jp_shader_catalog::nameSortKey(folder.shaders[b].displayName(language!=0));
            return ka==kb ? folder.shaders[a].path < folder.shaders[b].path : ka<kb;
        });
		if (favoritesDisplayMode == FAVORITES_IN_FOLDERS && !folder.isFavorites) {
			std::stable_partition(indices.begin(), indices.end(), [&](int shaderIndex) {
				return folder.shaders[shaderIndex].favorite;
			});
		}
	}
}
void ofApp::toggleFavoritesDisplayMode() {
	favoritesDisplayMode = favoritesDisplayMode == FAVORITES_TOP ?
		FAVORITES_IN_FOLDERS : FAVORITES_TOP;
	rebuildFavoritesFolder();
	shaderScroll = 0;
	ensureShaderSelectionVisible();
	saveSettings();
}
ofApp::ShaderBrowserLayout ofApp::getShaderBrowserLayout() const {
	ShaderBrowserLayout layout;
	const float panelX = std::min(30.0f,ofGetWidth()*0.04f);
	const float panelY = 44.0f;
	const float preferredW = ofGetWidth() < 900 ? ofGetWidth() - panelX * 2.0f :
        std::max(300.0f, ofGetWidth() * 0.5f - panelX - 4.0f);
    const float panelW = std::max(1.0f, std::min(float(ofGetWidth()) - panelX * 2.0f, preferredW));
	const float panelH = std::max(1.0f, ofGetHeight() - panelY - 16.0f);
	const float inset = 15.0f;
	const float contentX = panelX + inset;
	const float contentW = panelW - inset * 2.0f;
	const float footerH = 30.0f;
	const float footerY = panelY + panelH - footerH - 10.0f;
	const float searchY = panelY + (panelH < 480.f ? 44.f : jp_screen::kHeaderH);
	const float searchH = 26.0f;
	const float buttonGap = 8.0f;
	const float footerW = (contentW - buttonGap * 2.0f) / 3.0f;

	layout.panel.set(panelX, panelY, panelW, panelH);
	layout.titleBaseline = panelY + jp_screen::kTitleBaseline;
	layout.hintBaseline = panelY + jp_screen::kSubtitleBaseline;
	layout.favoritesModeButton.set(panelX + panelW - inset - 52.0f, panelY + 10.0f, 52.0f, 24.0f);
	{
		// El boton del sync se mide contra el ancho disponible para no pisar el
		// buscador ni el toggle de favoritos en ventanas chicas.
		const float available = contentW - 52.0f - 16.0f;
		const float jseW = ofClamp(available * 0.42f, 74.0f, 152.0f);
		layout.jseButton.set(layout.favoritesModeButton.x - 8.0f - jseW, panelY + 10.0f, jseW, 24.0f);
	}
	layout.search.set(contentX, searchY, contentW, searchH);
	layout.searchClear.set(contentX + contentW - searchH, searchY, searchH, searchH);
    if (shaderCuratedMode) for (int i=0;i<6;++i) {
        const float width=(contentW-20.f)/6.f;
        layout.reviewFilters[i].set(contentX+i*(width+4.f),searchY+searchH+8.f,width,25.f);
    }
    const float tabsY=searchY+searchH+8.f+(shaderCuratedMode?33.f:0.f);
    const float tabsRight=contentX+contentW-60.f;
    float tabX=contentX;
    int tab=std::min(shaderFolderTabPage,int(shaderFolders.size()));
    for(;tab<=int(shaderFolders.size());++tab) {
        const float width=std::min(std::max(1.f,tabsRight-contentX),font_p.stringWidth(folderTabLabel(tab))+18.f);
        if(tabX+width>tabsRight+0.1f)break;
        layout.folderTabs.emplace_back(tabX,tabsY,width,25.f);layout.folderTabIndices.push_back(tab);tabX+=width+4.f;
    }
    layout.folderNextIndex=tab;
    layout.folderPrev.set(tabsRight+4,tabsY,25,25);layout.folderNext.set(tabsRight+33,tabsY,25,25);
    const float bodyTop=tabsY+33.f;
    const float bodyH = std::max(0.0f, footerY - 12.0f - bodyTop);
    const bool compact = panelH < 480.0f;
    const bool editingCurated = !getSelectedShaderPath().empty() && ofGetWidth() < 900;
    const bool wide = contentW >= 480.0f || compact || editingCurated;
    float infoH = std::min(wide ? 208.0f : 240.0f,
        bodyH * (compact ? 0.50f : wide ? 0.40f : 0.48f));
    if (editingCurated) infoH = std::max(infoH, std::min(156.0f, std::max(shaderCuratedMode?128.f:112.f,bodyH * 0.65f)));
    const float imageAspect=previewFbo.isAllocated() ? float(previewFbo.getHeight())/previewFbo.getWidth() : 9.f/16.f;
    const float desiredPreviewW=std::min(240.f,contentW*(compact?0.34f:0.40f));
    const float fittedPreviewH=30.f+std::max(0.f,desiredPreviewW-12.f)*imageAspect;
    if (wide && !editingCurated) infoH=std::min(infoH,fittedPreviewH);
    const float infoY = footerY - 12.0f - infoH;
    const float listH = std::max(0.0f, infoY - bodyTop - 16.0f);
    layout.list.set(contentX, bodyTop, std::max(0.0f, contentW - 20.0f), listH);
    layout.scrollbar.set(contentX + contentW - 14.0f, bodyTop, 14.0f, listH);
    if (wide) {
        const float previewW = std::min(240.0f, contentW * (compact ? 0.34f : 0.40f));
        layout.preview.set(contentX, infoY, previewW, std::min(infoH,fittedPreviewH));
        layout.details.set(contentX + previewW + 16.0f, infoY,
            contentW - previewW - 16.0f, infoH);
    } else {
        const float previewH = std::min(104.0f, infoH * 0.48f);
        layout.details.set(contentX, infoY, contentW, std::max(0.0f, infoH - previewH - 8.0f));
        layout.preview.set(contentX, infoY + infoH - previewH, contentW, previewH);
    }
	layout.loadButton.set(contentX, footerY, footerW, footerH);
	layout.bindButton.set(contentX + footerW + buttonGap, footerY, footerW, footerH);
	layout.editButton.set(contentX + (footerW + buttonGap) * 2.0f, footerY, footerW, footerH);
	return layout;
}
const vector<int> &ofApp::getOrderedShaderIndices(int folderIndex) const {
	static const vector<int> empty;
	if (folderIndex < 0 || folderIndex >= (int)shaderFolderOrder.size()) return empty;
	return shaderFolderOrder[folderIndex];
}
const vector<vector<int>>& ofApp::getFilteredShaderIndices() const {
    if (shaderFilterCacheValid && shaderFilterCacheQuery == shaderSearchText &&
        shaderFilterCacheReview == shaderReviewFilter && shaderFilterCacheCurated == shaderCuratedMode)
        return shaderFilteredIndices;
    shaderFilteredIndices.assign(shaderFolders.size(), {});
    const string query = ofToLower(shaderSearchText);
    for (int f = 0; f < (int)shaderFolders.size(); ++f) {
        const auto& folder = shaderFolders[f];
        const bool folderMatch = query.empty() ||
            ofToLower(folder.name + " " + jp_shader_catalog::categoryName(folder.category, true)).find(query) != string::npos;
        for (int index : getOrderedShaderIndices(f)) {
            const auto& entry = folder.shaders[index];
            if (matchesShaderReviewFilter(entry) && (folderMatch ||
                ofToLower(entry.name + " " + entry.path).find(query) != string::npos ||
                (entry.catalogued && jp_shader_catalog::matches(entry.metadata, shaderSearchText))))
                shaderFilteredIndices[f].push_back(index);
        }
    }
    shaderFilterCacheQuery = shaderSearchText;
    shaderFilterCacheReview = shaderReviewFilter;
    shaderFilterCacheCurated = shaderCuratedMode;
    shaderFilterCacheValid = true;
    return shaderFilteredIndices;
}
vector<ofApp::ShaderBrowserRow> ofApp::buildShaderBrowserRows() const {
	vector<ShaderBrowserRow> rows;
	const bool searchActive = !shaderSearchText.empty();
	const auto& filtered = getFilteredShaderIndices();

	for (int f = 0; f < (int)shaderFolders.size(); f++) {
		const ShaderFolder &folder = shaderFolders[f];
		if (!shaderFolderTab.empty() && shaderFolderTab!=folder.path) continue;
		if (searchActive && folder.isFavorites && shaderFolderTab.empty()) continue;

        const auto& visibleShaders = filtered[f];
        const bool showEmptyCustom = folder.isCustomFolder && !searchActive && !(shaderCuratedMode && shaderReviewFilter!=0);
        if (visibleShaders.empty() && !showEmptyCustom) continue;

		ShaderBrowserRow folderRow;
		folderRow.folderHeader = true;
		folderRow.folderIndex = f;
		folderRow.height = 25.0f;
		if (shaderFolderTab.empty()) rows.push_back(folderRow);

		if (!searchActive && shaderFolderTab.empty() && !(shaderCuratedMode && shaderReviewFilter!=0) && !folder.expanded) continue;
		const vector<int> &shaderIndices =
			visibleShaders;
		for (int shaderIndex : shaderIndices) {
			ShaderBrowserRow shaderRow;
			shaderRow.folderIndex = f;
			shaderRow.shaderIndex = shaderIndex;
			shaderRow.height = 21.0f;
			rows.push_back(shaderRow);
		}
	}
	return rows;
}
float ofApp::getMaxShaderScroll(const vector<ShaderBrowserRow> &rows, float viewportHeight) const {
    float contentHeight = 0.0f;
    for (const auto& row : rows) contentHeight += row.height;
    return std::max(0.0f, contentHeight - viewportHeight);
}
ofRectangle ofApp::getShaderScrollbarThumb(const ShaderBrowserLayout& layout) const {
    const float maximum = getMaxShaderScroll(buildShaderBrowserRows(), layout.list.height);
    if (maximum <= 0.0f || layout.scrollbar.height <= 0.0f) return ofRectangle();
    const float height = std::min(layout.scrollbar.height,
        std::max(28.0f, layout.scrollbar.height * layout.list.height / (layout.list.height + maximum)));
    const float y = layout.scrollbar.y + (layout.scrollbar.height - height) *
        ofClamp(shaderScroll / maximum, 0.0f, 1.0f);
    return ofRectangle(layout.scrollbar.x, y, layout.scrollbar.width, height);
}
void ofApp::dragShaderScrollbar(float y) {
    const auto layout = getShaderBrowserLayout();
    const auto thumb = getShaderScrollbarThumb(layout);
    const float travel = layout.scrollbar.height - thumb.height;
    const float maximum = getMaxShaderScroll(buildShaderBrowserRows(), layout.list.height);
    shaderScroll = travel > 0.0f ? ofClamp((y - shaderScrollbarGrab - layout.scrollbar.y) / travel,
        0.0f, 1.0f) * maximum : 0.0f;
}
void ofApp::clampShaderScroll(const ShaderBrowserLayout &layout) {
	const vector<ShaderBrowserRow> rows = buildShaderBrowserRows();
	shaderScroll = ofClamp(shaderScroll, 0.0f, getMaxShaderScroll(rows, layout.list.height));
}
vector<ofApp::ShaderBrowserRow> ofApp::getVisibleShaderBrowserRows(const ShaderBrowserLayout &layout) const {
	const vector<ShaderBrowserRow> rows = buildShaderBrowserRows();
	return getVisibleShaderBrowserRows(layout, rows);
}
vector<ofApp::ShaderBrowserRow> ofApp::getVisibleShaderBrowserRows(
	const ShaderBrowserLayout &layout,
	const vector<ShaderBrowserRow> &rows) const {
	vector<ShaderBrowserRow> visibleRows;
    float rowY = layout.list.y - ofClamp(shaderScroll, 0.0f,
        getMaxShaderScroll(rows, layout.list.height));
    for (const auto& source : rows) {
        if (rowY >= layout.list.getBottom()) break;
        if (rowY + source.height > layout.list.y) {
            ShaderBrowserRow row = source;
            row.bounds.set(layout.list.x, rowY, layout.list.width, row.height);
            visibleRows.push_back(row);
        }
        rowY += source.height;
    }
	return visibleRows;
}
void ofApp::clearShaderSearch() {
	shaderSearchText.clear();
	shaderSearchCursor = 0;
	shaderScroll = 0;
	shaderSearchFocused = true;
	if (selectedShaderFolder >= 0 && selectedShaderFolder < (int)shaderFolders.size() &&
		!shaderFolders[selectedShaderFolder].isFavorites) {
		shaderFolders[selectedShaderFolder].expanded = true;
	}
	ensureShaderSelectionVisible();
}
string ofApp::getSelectedShaderPath() const {
	if (selectedShaderFolder < 0 || selectedShaderIndex < 0) return "";
	if (selectedShaderFolder >= (int)shaderFolders.size()) return "";
	if (selectedShaderIndex >= (int)shaderFolders[selectedShaderFolder].shaders.size()) return "";
	return shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex].path;
}
ofApp::PreviewInspectorLayout ofApp::getPreviewInspectorLayout() const {
    PreviewInspectorLayout result;
    if (getSelectedShaderPath().empty()) return result;
    const auto browser = getShaderBrowserLayout();
    if (ofGetWidth() < 900) result.panel = reviewPanelOpen && shaderCuratedMode ? browser.panel : browser.details;
    else {
        const float width = std::min(440.0f, ofGetWidth() - browser.panel.getRight() - 32.0f);
        const float count = previewInspectorRows();
        result.panel.set(ofGetWidth() - width - 16.0f, browser.panel.y, width,
            std::min(browser.panel.height, std::max(100.0f, std::min(540.0f, (shaderCuratedMode ? 134.f : 88.f) + count * 30.0f))));
    }
    if(reviewPanelOpen && shaderCuratedMode && ofGetWidth()>=900)result.panel.height=browser.panel.height;
    result.reset.set(result.panel.getRight() - 72, result.panel.y + 7, 64, 25);
    result.random.set(result.reset.x - 80, result.reset.y, 74, 25);
    const float nameY = shaderCuratedMode && result.panel.height>=180 ? 54.f : 32.f;
    const float bodyY = nameY+32.f;
    if(shaderCuratedMode)result.saveDefault.set(result.panel.x+8,result.panel.getBottom()-33,result.panel.width-16,25);
    result.name.set(result.panel.x + 8, result.panel.y + nameY, std::max(1.0f, result.panel.width - 16), 26);
    result.body.set(result.panel.x + 8, result.panel.y + bodyY,
        std::max(0.0f, result.panel.width - 32), std::max(0.0f, result.panel.height - bodyY - (shaderCuratedMode ? 40.f : 24.f)));
    result.track.set(result.body.getRight() + 5, result.body.y, 12, result.body.height);
    return result;
}
ofRectangle ofApp::getPreviewInspectorThumb(const PreviewInspectorLayout& layout) const {
    const float content = previewInspectorRows() * 30.0f;
    if (content <= layout.body.height || layout.body.height <= 0.0f) return ofRectangle();
    const float height = std::min(layout.body.height, std::max(20.0f, layout.body.height * layout.body.height / content));
    return ofRectangle(layout.track.x, layout.track.y + (layout.track.height - height) *
        ofClamp(previewInspectorScroll / (content - layout.body.height), 0.0f, 1.0f), layout.track.width, height);
}
void ofApp::restoreCuratedPreview() {
    try {
        if (shaderCuratedMode && !curatedPreviewSettingsLoaded) {
            curatedPreviewSettings = ofJson::object();
            const auto path = jp::preferencePath("curated-previews.json");
            if (std::filesystem::is_regular_file(path)) {
                if (std::filesystem::file_size(path) > 1024 * 1024) throw std::runtime_error("Preview settings too large");
                auto loaded = ofJson::parse(jp::readBytes(path));
                if (!loaded.is_object()) throw std::runtime_error("Invalid preview settings");
                curatedPreviewSettings = std::move(loaded);
            }
            const auto drafts=jp::preferencePath("curated-preview-drafts.json");
            if(std::filesystem::is_regular_file(drafts)) {
                const auto loaded=ofJson::parse(jp::readBytes(drafts));
                if(!loaded.is_object())throw std::runtime_error("Invalid preview drafts");
                curatedPreviewSettings.update(loaded);
            }
            curatedPreviewSettingsLoaded = true;
        }
        ofJson values=ofJson::object();
        const auto& entry=shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex];
        if (!entry.metadata.previewDefaults.empty()) values=entry.metadata.previewDefaults;
        if (shaderCuratedMode) {
            const auto found=curatedPreviewSettings.find(previewShaderPath);
            if(found!=curatedPreviewSettings.end() && found->is_object()) {
                values=*found;

            }
        }
        const auto* found=&values;
        for (size_t i = 0; i < previewUniformNames.size(); ++i) {
            auto value = found->find(previewUniformNames[i]);
            if (value != found->end() && value->is_number()) {
                const float number = value->get<float>();
                if (std::isfinite(number)) previewRdmValues[i] = ofClamp(number, previewUniformMins[i], previewUniformMaxs[i]);
            }
        }
        for (size_t i = 0; i < previewBoolNames.size(); ++i) {
            auto value = found->find(previewBoolNames[i]);
            if (value != found->end() && value->is_boolean()) previewBoolValues[i] = value->get<bool>();
        }
    } catch (const std::exception& error) {
        curatedPreviewNotice = language == 0 ? "Could not read preview settings" : "No se pudieron leer los ajustes";
        ofLogWarning("curated-preview") << error.what();
    }
}
void ofApp::saveCuratedPreview(bool publishDefault) {
    if (!shaderCuratedMode || !previewShaderLoaded || previewShaderPath.empty()) return;
    try {
        if (!curatedPreviewSettings.is_object()) curatedPreviewSettings = ofJson::object();
        auto values = ofJson::object();
        for (size_t i = 0; i < previewUniformNames.size(); ++i) values[previewUniformNames[i]] = previewRdmValues[i];
        for (size_t i = 0; i < previewBoolNames.size(); ++i) values[previewBoolNames[i]] = bool(previewBoolValues[i]);
        if (publishDefault && !shaderReviewFile.empty() && !saveShaderReview(previewShaderPath,{{"preview_defaults",values}})) {
            curatedPreviewNotice=language==0?"Could not save shared defaults":"No se pudieron guardar los defaults compartidos";
            return;
        }
        curatedPreviewSettings[previewShaderPath] = values;
        jp::atomicWrite(jp::preferencePath(publishDefault ? "curated-previews.json" : "curated-preview-drafts.json"), curatedPreviewSettings.dump(2) + "\n");
        curatedPreviewNotice.clear();
        curatedPreviewSettingsLoaded = true;
        if(publishDefault)publishToast("preview-default",jp::ToastState::Success,language==0?"Preview default saved":"Default de preview guardado");
    } catch (const std::exception& error) {
        curatedPreviewNotice = language == 0 ? "Could not save preview" : "No se pudo guardar la preview";
        ofLogError("curated-preview") << error.what();
    }
}
void ofApp::dragPreviewInspector(float x, float y) {
    const auto layout = getPreviewInspectorLayout();
    if (previewInspectorScrollbarDrag) {
        const auto thumb = getPreviewInspectorThumb(layout);
        const float travel = layout.track.height - thumb.height;
        const float maximum = std::max(0.0f, previewInspectorRows() * 30.0f - layout.body.height);
        previewInspectorScroll = travel > 0 ? ofClamp((y - previewInspectorGrab - layout.track.y) / travel, 0.0f, 1.0f) * maximum : 0.0f;
    } else if (previewInspectorDrag >= 0 && previewInspectorDrag < (int)previewRdmValues.size()) {
        const int i = previewInspectorDrag;
        previewRdmValues[i] = ofLerp(previewUniformMins[i], previewUniformMaxs[i],
            ofClamp((x - layout.body.x) / std::max(1.0f, layout.body.width), 0.0f, 1.0f));
        lastPreviewRenderTime = -1.0f;
    }
}
bool ofApp::pressPreviewInspector(int x, int y) {
    if(reviewPanelOpen && shaderCuratedMode)return pressReviewPanel(x,y);
    const auto layout = getPreviewInspectorLayout();
    if (layout.panel.width <= 0 || !layout.panel.inside(x, y)) return false;
    shaderSearchFocused = false;
    if (shaderCuratedMode && layout.name.inside(x, y)) {
        if (!shaderNameFocused) {
            shaderNamePath = getSelectedShaderPath(); shaderNameLanguage = language;
            shaderNameText = shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex].displayName(language!=0);
            shaderNameCursor = shaderNameText.size();
        }
        shaderNameFocused = true;
        return true;
    }
    if (shaderNameFocused && !commitShaderName()) return true;
    if (shaderCuratedMode && layout.saveDefault.inside(x,y)) { saveCuratedPreview(true);return true; }
    if (layout.random.inside(x, y)) {
        if (previewShaderLoaded && (!previewRdmValues.empty() || !previewBoolValues.empty())) {
            for (size_t i=0;i<previewRdmValues.size();++i)
                previewRdmValues[i]=ofRandom(previewUniformMins[i],previewUniformMaxs[i]);
            for (size_t i=0;i<previewBoolValues.size();++i) previewBoolValues[i]=ofRandom(1.f)>=0.5f;
            previewRdmActive=true;
            saveCuratedPreview();
            lastPreviewRenderTime=-1.f;
        }
        return true;
    }
    if (layout.reset.inside(x, y)) {
        previewRdmValues = previewDefaultValues;
        previewBoolValues = previewBoolDefaults;
        saveCuratedPreview();
        lastPreviewRenderTime = -1.0f;
        return true;
    }
    const auto thumb = getPreviewInspectorThumb(layout);
    if (thumb.height > 0 && layout.track.inside(x, y)) {
        previewInspectorScrollbarDrag = true;
        previewInspectorGrab = thumb.inside(x, y) ? y - thumb.y : thumb.height * 0.5f;
        dragPreviewInspector(x, y);
        return true;
    }
    if (layout.body.inside(x, y)) {
        int row = (y - layout.body.y + previewInspectorScroll) / 30.0f;
        if (row < curatedReviewRows()) {
            pressShaderReviewRow(row,x,ofRectangle(layout.body.x,layout.body.y+row*30-previewInspectorScroll+2,layout.body.width,25));
            return true;
        }
        row -= curatedReviewRows();
        if (row >= 0 && row < (int)previewUniformNames.size()) {
            previewInspectorDrag = row;
            dragPreviewInspector(x, y);
        } else if (row < (int)(previewUniformNames.size() + previewBoolNames.size())) {
            const int index = row - previewUniformNames.size();
            previewBoolValues[index] = !previewBoolValues[index];
            saveCuratedPreview();
            lastPreviewRenderTime = -1.0f;
        }
    }
    return true;
}
void ofApp::drawPreviewInspector() {
    if(reviewPanelOpen && shaderCuratedMode && !getSelectedShaderPath().empty()){drawReviewPanel();return;}
    const auto layout = getPreviewInspectorLayout();
    if (layout.panel.width <= 0) return;
    const int count = previewInspectorRows();
    previewInspectorScroll = ofClamp(previewInspectorScroll, 0.0f, std::max(0.0f, count * 30.0f - layout.body.height));
    auto fit = [&](string text, float width) {
        if (font_p.stringWidth(text) <= width) return text;
        while (!text.empty() && font_p.stringWidth(text + "...") > width) {
            size_t end = text.size() - 1;
            while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
            text.erase(end);
        }
        return text.empty() ? string() : text + "...";
    };
    ofSetColor(ofColor(COL_BG_PANEL, 255));
    ofDrawRectRounded(layout.panel, 4);
    ofSetColor(COL_TEXT_PRIMARY);
    font_p.drawString(fit(language == 0 ? "Preview parameters" : "Parámetros de preview", std::max(0.f,layout.random.x-layout.panel.x-16.f)),
        layout.panel.x + 8, std::round(layout.panel.y + 24));
    jp_button::draw(layout.reset, "RESET", false, true, COL_BORDER_MUTED);
    jp_button::draw(layout.random, "RANDOM", false, previewShaderLoaded && (!previewRdmValues.empty() || !previewBoolValues.empty()), COL_BORDER_MUTED);
    jp_tooltip::drawFor(language==0?"Randomize preview parameters":"Aleatorizar parámetros de preview",layout.random,
        layout.random.inside(ofGetMouseX(),ofGetMouseY()),"preview-random");
    ofSetColor(COL_TEXT_SECONDARY);
    if (shaderCuratedMode && layout.panel.height >= 180) font_p.drawString(language==0 ? "Display name (EN)" : "Nombre visible (ES)", layout.name.x, layout.name.y - 5);
    if (shaderCuratedMode) drawShaderNameField(layout.name);
    else {
        ofSetColor(COL_TEXT_PRIMARY);
        font_p.drawString(fit(shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex].displayName(language!=0),layout.name.width),layout.name.x,layout.name.y+19);
    }
    {
        jp_gl::ScopedScissor clip(layout.body);
        for (int i = 0; i < count; ++i) {
            const float y = layout.body.y + i * 30.0f - previewInspectorScroll;
            if (y + 30 <= layout.body.y || y >= layout.body.getBottom()) continue;
            ofRectangle row(layout.body.x, y + 2, layout.body.width, 25);
            if (i < curatedReviewRows()) { drawShaderReviewRow(i,row); continue; }
            const int parameter = i - curatedReviewRows();
            if (parameter >= (int)(previewUniformNames.size()+previewBoolNames.size())) {
                ofSetColor(COL_TEXT_SECONDARY);
                font_p.drawString(fit(previewPreset ? (language==0 ? "Edit parameters inside the group" : "Editá parámetros dentro del grupo") :
                    (language==0 ? "No adjustable parameters" : "Sin parámetros ajustables"),row.width),row.x,row.y+18);
                continue;
            }
            const bool numeric = parameter < (int)previewUniformNames.size();
            const int boolean = parameter - previewUniformNames.size();
            const string label = numeric ? previewUniformNames[parameter] : previewBoolNames[boolean];
            const string value = numeric ? ofToString(previewRdmValues[parameter], 2) :
                (previewBoolValues[boolean] ? "ON" : "OFF");
            ofSetColor(COL_BG_INPUT);
            ofDrawRectRounded(row, 3);
            const float amount = numeric ? ofMap(previewRdmValues[parameter], previewUniformMins[parameter], previewUniformMaxs[parameter], 0, 1, true) :
                (previewBoolValues[boolean] ? 1.0f : 0.0f);
            ofSetColor(ofColor(COL_ACCENT_CYAN_DIM, 180));
            ofDrawRectRounded(row.x, row.y, row.width * amount, row.height, 3);
            ofSetColor(COL_TEXT_PRIMARY);
            const float valueWidth = font_p.stringWidth(value);
            font_p.drawString(fit(label, row.width - valueWidth - 24), row.x + 7, std::round(row.y + 17));
            font_p.drawString(value, row.getRight() - valueWidth - 7, std::round(row.y + 17));
        }

    }
    const auto thumb = getPreviewInspectorThumb(layout);
    if (thumb.height > 0) {
        ofSetColor(COL_BG_INPUT);
        ofDrawRectRounded(layout.track.x + 3, layout.track.y, 6, layout.track.height, 3);
        ofSetColor(previewInspectorScrollbarDrag ? COL_ACCENT_CYAN : COL_TEXT_MUTED);
        ofDrawRectRounded(thumb.x + 2, thumb.y, 8, thumb.height, 4);
    }
    if(shaderCuratedMode) {
        jp_button::draw(layout.saveDefault,language==0?"Save as default":"Guardar como default",false,previewShaderLoaded,COL_ACCENT_CYAN);
        if(!curatedPreviewNotice.empty())jp_tooltip::drawFor(curatedPreviewNotice,layout.saveDefault,
            layout.saveDefault.inside(ofGetMouseX(),ofGetMouseY()),"preview-save-error");
    } else {
        ofSetColor(curatedPreviewNotice.empty()?COL_TEXT_SECONDARY:COL_ACCENT_GOLD);
        const string status=curatedPreviewNotice.empty() ? (language==0?"LOAD uses these values · RESET restores defaults":"LOAD usa estos valores · RESET restaura defaults") : curatedPreviewNotice;
        font_p.drawString(fit(status,layout.panel.width-16),layout.panel.x+8,std::round(layout.panel.getBottom()-7));
    }
}

void ofApp::ensurePreviewFbo() {
	const int renderWidth = std::max(1, jp_constants::renderWidth);
	const int renderHeight = std::max(1, jp_constants::renderHeight);
	const float scale = std::min({
		1.0f,
		PREVIEW_MAX_WIDTH / (float)renderWidth,
		PREVIEW_MAX_HEIGHT / (float)renderHeight
	});
	const int previewWidth = std::max(1, (int)std::round(renderWidth * scale));
	const int previewHeight = std::max(1, (int)std::round(renderHeight * scale));
	if (!previewFbo.isAllocated() ||
		(int)previewFbo.getWidth() != previewWidth ||
		(int)previewFbo.getHeight() != previewHeight) {
		previewFbo.allocate(previewWidth, previewHeight);
	}
}
void ofApp::renderShaderPreview(bool useLiveMouse) {
    if (previewPreset) {
        ensurePreviewFbo();
        previewPreset->update(); previewPreset->updateFBO();
        previewFbo.begin(); ofClear(0,0,0,255); ofPushStyle(); ofSetRectMode(OF_RECTMODE_CORNER); ofSetColor(255);
        previewPreset->fbo.draw(0,0,previewFbo.getWidth(),previewFbo.getHeight());
        ofPopStyle(); previewFbo.end(); lastPreviewRenderTime=ofGetElapsedTimef(); return;
    }
	if (!previewShaderLoaded) return;
	ensurePreviewFbo();

	// The mouse/frame freezing now lives in jp_shader_globals::apply via
	// ctx.liveMouse, so the preview no longer computes its own copies.
	const int previewFrame = useLiveMouse ? ofGetFrameNum() : 0;

	previewFbo.begin();
	ofClear(0, 0, 0, 255);
	previewShader.begin();
	{
		// Same globals every box gets, from the one shared helper. The preview
		// freezes the mouse and frame counter so a thumbnail does not depend on
		// where the pointer happens to be.
		JPShaderGlobalsCtx ctx;
		ctx.width = previewFbo.getWidth();
		ctx.height = previewFbo.getHeight();
		ctx.boxFrameNum = previewFrame;
		ctx.liveMouse = useLiveMouse;
		jp_shader_globals::apply(previewShader, ctx);
	}
	if (previewRdmActive && !previewRdmValues.empty()) {
		for (int i = 0;
			i < (int)previewRdmValues.size() && i < (int)previewUniformNames.size();
			i++) {
			previewShader.setUniform1f(previewUniformNames[i], previewRdmValues[i]);
		}
	}
    for (size_t i = 0; i < previewBoolNames.size(); ++i)
        previewShader.setUniform1i(previewBoolNames[i], previewBoolValues[i] ? 1 : 0);
    // Only declared external inputs receive demo images. Unit zero belongs to
    // feedback and must never alias a demo image (including after selection changes).
    if (!previewEmptyFeedback.isAllocated()) {
        ofPixels black; black.allocate(1,1,OF_PIXELS_RGBA); black.setColor(ofColor(0,0,0,255));
        ofTextureData data; data.width=1;data.height=1;data.glInternalFormat=GL_RGBA;data.textureTarget=GL_TEXTURE_2D;
        previewEmptyFeedback.allocate(data);previewEmptyFeedback.loadData(black);
    }
    previewShader.setUniformTexture("feedback",previewEmptyFeedback,0);
    for(size_t i=0;i<previewInputNames.size();++i) {
        const auto& image=i%2==0?previewImg1:previewImg2;
        const int unit=1+i%2;
        previewShader.setUniformTexture(previewInputNames[i],image.isAllocated()?image.getTexture():previewEmptyFeedback,unit);
    }
	ofSetColor(COL_TEXT_PRIMARY);
	ofDrawRectangle(0, 0, previewFbo.getWidth(), previewFbo.getHeight());
	previewShader.end();
	previewEmptyFeedback.unbind(0);
    if (!previewInputNames.empty() && previewImg1.isAllocated()) previewImg1.getTexture().unbind(1);
    if (previewInputNames.size()>1 && previewImg2.isAllocated()) previewImg2.getTexture().unbind(2);
	previewFbo.end();
	lastPreviewRenderTime = ofGetElapsedTimef();
}
void ofApp::selectShaderForPreview(int f, int s) {
    shaderNameFocused = false;
	if (f < 0 || f >= (int)shaderFolders.size()) return;
	if (s < 0 || s >= (int)shaderFolders[f].shaders.size()) return;
	const string shaderPath = shaderFolders[f].shaders[s].path;
	selectedShaderFolder = f;
	selectedShaderIndex = s;
	if (shaderPath == previewShaderPath && (previewShaderLoaded || previewPreset)) return;
    if (previewInspectorDrag >= 0) saveCuratedPreview();

	// Load into preview shader (kept for RDM/EDIT + optional preview render).
	previewShaderPath = shaderPath;
	previewShader.unload();
	previewShaderLoaded = false;
    previewPreset.reset();
	lastPreviewRenderTime = -1.0f;
	previewUniformNames.clear();
    previewInputNames.clear();
	previewUniformMins.clear();
	previewUniformMaxs.clear();
	previewRdmValues.clear();
    previewDefaultValues.clear();
    previewBoolNames.clear(); previewBoolValues.clear(); previewBoolDefaults.clear();
    previewInspectorScroll = 0.0f;
    previewInspectorDrag = -1;
    previewInspectorScrollbarDrag = false;
    curatedPreviewNotice.clear();
	previewRdmActive = false;
    const auto& selected=shaderFolders[f].shaders[s];
    if (!selected.metadata.groupPath.empty()) {
        const auto group=selected.metadata.groupPath;
        if (!JPboxgroup::validateGroupFile(group)) {
            curatedPreviewNotice=language==0 ? "Group unavailable or invalid" : "Grupo inválido o no disponible";
            return;
        }
        previewPreset=std::shared_ptr<JPbox_preset>(new JPbox_preset(),[](JPbox_preset* p){p->clear();delete p;});
        previewPreset->setup(group,"curated-group-preview");previewPreset->setonoff(true);
        renderShaderPreview(false);return;
    }
    if (!selected.standalone) {
        curatedPreviewNotice=language==0 ? "Helper file · no standalone preview" : "Archivo auxiliar · sin preview independiente";
        return;
    }
	if (previewShader.load("shaders/default.vert", shaderPath)) {
		previewShaderLoaded = true;
		// The same lexer as shader boxes; preview only filters a broader set
		// of globals, because it has no saved positional parameter slots.
		const auto parsed = jp_uniform_parser::parse(ofBufferFromFile(shaderPath).getText());
		if (!parsed.hasErrors()) for (const auto &uniform : parsed.declarations)
		{
            if ((uniform.type==jp_uniform_parser::Type::Sampler2D || uniform.type==jp_uniform_parser::Type::Sampler2DRect) &&
                !uniform.internal && !uniform.array && !jp_shader_globals::isGlobalName(uniform.name))previewInputNames.push_back(uniform.name);
            if (uniform.type == jp_uniform_parser::Type::Bool && !uniform.internal && !uniform.array &&
                !jp_shader_globals::isGlobalName(uniform.name)) {
                previewBoolNames.push_back(uniform.name);
                previewBoolValues.push_back(uniform.boolDefault.value_or(false));
                previewBoolDefaults.push_back(uniform.boolDefault.value_or(false));
            }
			if (uniform.type != jp_uniform_parser::Type::Float ||
				uniform.internal || uniform.array) continue;
			const string &uname = uniform.name;
			if (jp_shader_globals::isGlobalName(uname) ||
				uname == "texture1" || uname == "texture2" ||
				uname == "textura" || uname == "textura1" || uname == "textura2" ||
				uname == "tex0" || uname == "tex1" || uname == "input_texture" || uname == "texture") continue;
			previewUniformNames.push_back(uname);
			const bool scaleRatio = uname == "scaleratio" || uname == "scale_ratio";
            previewUniformMins.push_back(scaleRatio ? 0.1f : 0.0f);
            previewUniformMaxs.push_back(scaleRatio ? 4.0f : 1.0f);
            previewRdmValues.push_back(ofClamp(uniform.floatDefault.value_or(scaleRatio ? 1.0f : 0.5f),
                previewUniformMins.back(), previewUniformMaxs.back()));
            previewDefaultValues.push_back(previewRdmValues.back());
		}
        previewRdmActive=true;
        restoreCuratedPreview();
        if (!shaderCuratedMode) {
            previewDefaultValues=previewRdmValues;
            previewBoolDefaults=previewBoolValues;
        }
		renderShaderPreview(false);
	}
}
void ofApp::loadSelectedShaderBox() {
	if (selectedShaderFolder < 0 || selectedShaderIndex < 0) return;
	if (selectedShaderFolder >= (int)shaderFolders.size()) return;
	if (selectedShaderIndex >= (int)shaderFolders[selectedShaderFolder].shaders.size()) return;
	string selPath = selectedShaderLoadPath();
    if (selPath.empty()) return;
    if (!shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex].metadata.groupPath.empty() && !JPboxgroup::validateGroupFile(selPath)) {
        publishToast("curation",jp::ToastState::Error,language==0 ? "Could not load the group. Check its files." : "No se pudo cargar el grupo. Revisá sus archivos.");return;
    }
	cout << "SHADER INDEX: Loading " << selPath << endl;
	// Add near the centre of the right (visible) half so the box appears in the
	// uncovered area; grid subsequent adds so they don't stack.
	float sepx = 112, sepy = 128;
	int cols = 3;
	int row = loadBoxCount / cols;
	int col = loadBoxCount % cols;
	float rightHalfX = ofGetWidth() * 0.75f;
	ofVec2f anchor = boxes.screenToCanvas(ofVec2f(rightHalfX, ofGetHeight() * 0.45f));
	float startX = anchor.x - cols * sepx * 0.5f;
	if (!boxes.addBox(selPath, startX + col * sepx, anchor.y + row * sepy)) return;
    if (previewShaderLoaded && selPath==previewShaderPath && !boxes.boxes.empty()) {
        auto& parameters=boxes.boxes.back()->parameters;
        for(size_t i=0;i<previewUniformNames.size();++i) {
            const int index=parameters.indexOfName(previewUniformNames[i]);
            if(index>=0 && parameters.getJParameter(index)->variabletype==JPParameter::FLOAT) {
                parameters.setFloatValue(previewRdmValues[i],index);
                parameters.setFloatLerpValue(previewRdmValues[i],index);
            }
        }
        for(size_t i=0;i<previewBoolNames.size();++i) {
            const int index=parameters.indexOfName(previewBoolNames[i]);
            if(index>=0 && parameters.getJParameter(index)->variabletype==JPParameter::BOOL)
                parameters.setBoolValue(previewBoolValues[i],index);
        }
    }
	loadBoxCount++;
}
void ofApp::moveShaderSelection(int dir) {
	vector<std::pair<int, int>> vis;
	for (const ShaderBrowserRow &row : buildShaderBrowserRows()) {
		if (!row.folderHeader) vis.push_back({row.folderIndex, row.shaderIndex});
	}
	if (vis.empty()) return;
	int cur = -1;
	for (size_t i = 0; i < vis.size(); i++)
		if (vis[i].first == selectedShaderFolder && vis[i].second == selectedShaderIndex) { cur = (int)i; break; }
	int next = (cur < 0) ? (dir > 0 ? 0 : (int)vis.size() - 1)
						 : (cur + dir + (int)vis.size()) % (int)vis.size();
	selectShaderForPreview(vis[next].first, vis[next].second);
	ensureShaderSelectionVisible();
}
void ofApp::ensureShaderSelectionVisible() {
	if (selectedShaderFolder < 0 || selectedShaderIndex < 0) return;
	const ShaderBrowserLayout layout = getShaderBrowserLayout();
	const vector<ShaderBrowserRow> rows = buildShaderBrowserRows();
	int target = -1;
	for (int i = 0; i < (int)rows.size(); i++) {
		if (!rows[i].folderHeader &&
			rows[i].folderIndex == selectedShaderFolder &&
			rows[i].shaderIndex == selectedShaderIndex) {
			target = i;
			break;
		}
	}
	if (target < 0) return;
    float top = 0.0f;
    for (int i = 0; i < target; ++i) top += rows[i].height;
    const float bottom = top + rows[target].height;
    if (top < shaderScroll) shaderScroll = top;
    else if (bottom > shaderScroll + layout.list.height) shaderScroll = bottom - layout.list.height;
	clampShaderScroll(layout);
}
namespace {
struct ShaderCtxItemRect {
	enum Kind {
		CustomFolderToggle = 0,
		CategoryToggle = 1,
		FolderOpenTabAction = 2,
		FolderRenameAction = 3,
		FolderDeleteAction = 4
	};
	Kind kind = CustomFolderToggle;
	string targetId;
	string label;
	bool checked = false;
	bool isNative = false;
	ofRectangle rowBounds;
	ofRectangle renameBounds;
	ofRectangle deleteBounds;
};

struct ShaderCtxMenuLayout {
	ofRectangle panel;
	ofRectangle header;
	ofRectangle favoriteRow;
	ofRectangle inputRect;
	ofRectangle inputButton;
	ofRectangle body;
	float contentHeight = 0.0f;
	float maxScroll = 0.0f;
	bool emptyCustomHint = false;
	ofRectangle emptyHintRect;
	vector<std::pair<ofRectangle, string>> sections;
	vector<ShaderCtxItemRect> items;
};

ShaderCtxMenuLayout buildShaderContextMenuLayout(const ofApp *app) {
	ShaderCtxMenuLayout layout;
	if (!app || !app->shaderContextMenuOpen) return layout;
	const bool hasItem = !app->shaderContextMenuPath.empty();
	const bool hasFolder = !app->shaderContextMenuFolderId.empty();
	if (!hasItem && !hasFolder) return layout;

	const bool es = app->language != 0;
	const float panelW = std::min(276.0f, std::max(180.0f, float(ofGetWidth()) - 16.0f));
	const float pad = 8.0f;
	const float innerW = panelW - pad * 2.0f;
	const float headerH = 26.0f;
	const float favoriteH = hasItem ? 26.0f : 0.0f;
	const float inputRowH = 28.0f;
	const float topFixedH = pad + headerH + 4.0f + (favoriteH > 0.0f ? favoriteH + 4.0f : 0.0f) + inputRowH + 6.0f;

	float contentHeight = 0.0f;
	if (hasItem) {
		contentHeight += 20.0f; // FOLDERS section header
		if (app->customShaderFolders.empty()) {
			contentHeight += 20.0f;
		} else {
			contentHeight += float(app->customShaderFolders.size()) * 24.0f;
		}
		contentHeight += 4.0f;
		contentHeight += 20.0f; // CATEGORIES section header
		int catCount = 0;
		for (const auto &folder : app->shaderFolders) {
			if (!folder.isFavorites && !folder.isCustomFolder) ++catCount;
		}
		contentHeight += float(catCount) * 24.0f;
	} else {
		contentHeight += 3.0f * 26.0f;
	}
	layout.contentHeight = contentHeight;

	const float maxPanelH = std::max(140.0f, std::min(440.0f, float(ofGetHeight()) - 20.0f));
	const float maxBodyH = std::max(40.0f, maxPanelH - topFixedH - pad);
	const float bodyH = std::min(contentHeight, maxBodyH);
	const float panelH = topFixedH + bodyH + pad;

	const float px = ofClamp(app->shaderContextMenuPos.x, 8.0f, std::max(8.0f, float(ofGetWidth()) - panelW - 8.0f));
	const float py = ofClamp(app->shaderContextMenuPos.y, 8.0f, std::max(8.0f, float(ofGetHeight()) - panelH - 8.0f));
	layout.panel.set(px, py, panelW, panelH);

	float curY = py + pad;
	layout.header.set(px + pad, curY, innerW, headerH);
	curY += headerH + 4.0f;
	if (hasItem) {
		layout.favoriteRow.set(px + pad, curY, innerW, favoriteH);
		curY += favoriteH + 4.0f;
	}
	layout.inputButton.set(px + pad + innerW - 34.0f, curY, 34.0f, inputRowH);
	layout.inputRect.set(px + pad, curY, std::max(40.0f, innerW - 38.0f), inputRowH);
	curY += inputRowH + 6.0f;

	layout.body.set(px + pad, curY, innerW, bodyH);
	layout.maxScroll = std::max(0.0f, contentHeight - bodyH);
	const float scroll = ofClamp(app->shaderContextMenuScroll, 0.0f, layout.maxScroll);

	float itemY = curY - scroll;
	if (hasItem) {
		layout.sections.emplace_back(ofRectangle(px + pad, itemY, innerW, 20.0f), es ? "CARPETAS" : "FOLDERS");
		itemY += 20.0f;
		if (app->customShaderFolders.empty()) {
			layout.emptyCustomHint = true;
			layout.emptyHintRect.set(px + pad, itemY, innerW, 20.0f);
			itemY += 20.0f;
		} else {
			const float delW = 22.0f;
			const float renW = 22.0f;
			for (const auto &cf : app->customShaderFolders) {
				ShaderCtxItemRect item;
				item.kind = ShaderCtxItemRect::CustomFolderToggle;
				item.targetId = cf.id;
				item.label = cf.name;
				item.checked = app->isShaderAssignedToFolder(app->shaderContextMenuPath, "custom:" + cf.id);
				item.rowBounds.set(px + pad, itemY, innerW, 24.0f);
				item.deleteBounds.set(px + pad + innerW - delW, itemY + 2.0f, delW, 20.0f);
				item.renameBounds.set(px + pad + innerW - delW - renW - 2.0f, itemY + 2.0f, renW, 20.0f);
				layout.items.push_back(std::move(item));
				itemY += 24.0f;
			}
		}
		itemY += 4.0f;
		layout.sections.emplace_back(ofRectangle(px + pad, itemY, innerW, 20.0f), es ? "CATEGORIAS (TABS)" : "CATEGORIES (TABS)");
		itemY += 20.0f;
		for (const auto &folder : app->shaderFolders) {
			if (folder.isFavorites || folder.isCustomFolder) continue;
			ShaderCtxItemRect item;
			item.kind = ShaderCtxItemRect::CategoryToggle;
			item.targetId = folder.path;
			if (folder.category == "presets") item.label = "Presets";
			else if (!folder.category.empty()) item.label = jp_shader_catalog::categoryName(folder.category, es);
			else item.label = folder.name;
			for (const auto &e : folder.shaders) {
				if (!e.assignedCopy && e.path == app->shaderContextMenuPath) {
					item.isNative = true;
					break;
				}
			}
			item.checked = item.isNative || app->isShaderAssignedToFolder(app->shaderContextMenuPath, folder.path);
			item.rowBounds.set(px + pad, itemY, innerW, 24.0f);
			layout.items.push_back(std::move(item));
			itemY += 24.0f;
		}
	} else {
		const vector<std::pair<ShaderCtxItemRect::Kind, string>> actions = {
			{ ShaderCtxItemRect::FolderOpenTabAction, es ? "Abrir pestaña" : "Open tab" },
			{ ShaderCtxItemRect::FolderRenameAction, es ? "Renombrar carpeta" : "Rename folder" },
			{ ShaderCtxItemRect::FolderDeleteAction, es ? "Eliminar carpeta" : "Delete folder" }
		};
		for (const auto &act : actions) {
			ShaderCtxItemRect item;
			item.kind = act.first;
			item.targetId = app->shaderContextMenuFolderId;
			item.label = act.second;
			item.rowBounds.set(px + pad, itemY, innerW, 26.0f);
			layout.items.push_back(std::move(item));
			itemY += 26.0f;
		}
	}
	return layout;
}
} // namespace

static void drawStarGlyph(float cx, float cy, float r, bool filled);

void ofApp::openShaderContextMenu(const string &shaderPath, float x, float y, const string &customFolderId) {
	if (shaderPath.empty() && customFolderId.empty()) return;
	shaderContextMenuOpen = true;
	shaderContextMenuPath = shaderPath;
	shaderContextMenuFolderId = customFolderId;
	shaderContextMenuPos.set(x, y);
	shaderContextMenuScroll = 0.0f;
	shaderContextMenuInputFocused = false;
	shaderContextMenuInputText.clear();
	shaderContextMenuEditingFolderId.clear();
}

void ofApp::closeShaderContextMenu() {
	shaderContextMenuOpen = false;
	shaderContextMenuPath.clear();
	shaderContextMenuFolderId.clear();
	shaderContextMenuInputFocused = false;
	shaderContextMenuInputText.clear();
	shaderContextMenuEditingFolderId.clear();
}

ofRectangle ofApp::getShaderContextMenuBounds() const {
	return buildShaderContextMenuLayout(this).panel;
}

bool ofApp::pressShaderContextMenu(int x, int y, int button) {
	if (!shaderContextMenuOpen) return false;
	const ShaderCtxMenuLayout layout = buildShaderContextMenuLayout(this);
	if (layout.panel.width <= 0 || !layout.panel.inside(x, y)) return false;
	if (button != OF_MOUSE_BUTTON_LEFT) return true;

	shaderContextMenuScroll = ofClamp(shaderContextMenuScroll, 0.0f, layout.maxScroll);

	if (layout.favoriteRow.width > 0 && layout.favoriteRow.inside(x, y)) {
		toggleFavorite(shaderContextMenuPath);
		clampShaderScroll(getShaderBrowserLayout());
		return true;
	}
	if (layout.inputButton.inside(x, y)) {
		if (!shaderContextMenuEditingFolderId.empty()) {
			if (renameCustomShaderFolder(shaderContextMenuEditingFolderId, shaderContextMenuInputText)) {
				shaderContextMenuEditingFolderId.clear();
				shaderContextMenuInputText.clear();
				shaderContextMenuInputFocused = false;
			}
		} else {
			const string newId = createCustomShaderFolder(shaderContextMenuInputText);
			if (!newId.empty()) {
				if (!shaderContextMenuPath.empty()) {
					toggleShaderFolderAssignment(shaderContextMenuPath, "custom:" + newId);
				}
				shaderContextMenuInputText.clear();
				shaderContextMenuInputFocused = false;
			}
		}
		return true;
	}
	if (layout.inputRect.inside(x, y)) {
		shaderContextMenuInputFocused = true;
		return true;
	}
	if (layout.body.inside(x, y)) {
		for (const auto &item : layout.items) {
			if (item.kind == ShaderCtxItemRect::CustomFolderToggle) {
				if (item.deleteBounds.inside(x, y)) {
					deleteCustomShaderFolder(item.targetId);
					return true;
				}
				if (item.renameBounds.inside(x, y)) {
					shaderContextMenuEditingFolderId = item.targetId;
					shaderContextMenuInputText = item.label;
					shaderContextMenuInputFocused = true;
					return true;
				}
				if (item.rowBounds.inside(x, y)) {
					toggleShaderFolderAssignment(shaderContextMenuPath, "custom:" + item.targetId);
					return true;
				}
			} else if (item.kind == ShaderCtxItemRect::CategoryToggle) {
				if (item.rowBounds.inside(x, y)) {
					if (!item.isNative) {
						toggleShaderFolderAssignment(shaderContextMenuPath, item.targetId);
					}
					return true;
				}
			} else if (item.kind == ShaderCtxItemRect::FolderOpenTabAction) {
				if (item.rowBounds.inside(x, y)) {
					shaderFolderTab = "custom:" + item.targetId;
					shaderScroll = 0.0f;
					closeShaderContextMenu();
					return true;
				}
			} else if (item.kind == ShaderCtxItemRect::FolderRenameAction) {
				if (item.rowBounds.inside(x, y)) {
					string currentName;
					for (const auto &cf : customShaderFolders) {
						if (cf.id == item.targetId) { currentName = cf.name; break; }
					}
					shaderContextMenuEditingFolderId = item.targetId;
					shaderContextMenuInputText = currentName;
					shaderContextMenuInputFocused = true;
					return true;
				}
			} else if (item.kind == ShaderCtxItemRect::FolderDeleteAction) {
				if (item.rowBounds.inside(x, y)) {
					deleteCustomShaderFolder(item.targetId);
					closeShaderContextMenu();
					return true;
				}
			}
		}
	}
	return true;
}

void ofApp::drawShaderContextMenu() {
	if (!shaderContextMenuOpen) return;
	const ShaderCtxMenuLayout layout = buildShaderContextMenuLayout(this);
	if (layout.panel.width <= 0) return;

	shaderContextMenuScroll = ofClamp(shaderContextMenuScroll, 0.0f, layout.maxScroll);

	auto fit = [&](string text, float maxWidth) {
		if (maxWidth <= 0.0f) return string();
		if (font_p.stringWidth(text) <= maxWidth) return text;
		const string suffix = "...";
		while (!text.empty() && font_p.stringWidth(text + suffix) > maxWidth) {
			size_t end = text.size() - 1;
			while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xc0) == 0x80) --end;
			text.erase(end);
		}
		return text.empty() ? suffix : text + suffix;
	};

	jp_pointer::Scope menuLayer(jp_pointer::kDropdown + 2);
	ofPushStyle();
	ofSetRectMode(OF_RECTMODE_CORNER);

	// Shadow + Panel background
	ofSetColor(0, 0, 0, 120);
	ofDrawRectRounded(layout.panel.x + 4, layout.panel.y + 4, layout.panel.width, layout.panel.height, 6.0f);
	ofSetColor(ofColor(COL_BG_DARK, 245));
	ofDrawRectRounded(layout.panel, 6.0f);
	ofNoFill();
	ofSetColor(ofColor(COL_ACCENT_CYAN, 175));
	ofDrawRectRounded(layout.panel, 6.0f);
	ofFill();

	const bool es = language != 0;
	string headerTitle;
	if (!shaderContextMenuPath.empty()) {
		headerTitle = ofFilePath::getBaseName(shaderContextMenuPath);
		for (const auto &folder : shaderFolders) {
			bool found = false;
			for (const auto &entry : folder.shaders) {
				if (entry.path == shaderContextMenuPath) {
					headerTitle = entry.displayName(es);
					found = true;
					break;
				}
			}
			if (found) break;
		}
	} else {
		for (const auto &cf : customShaderFolders) {
			if (cf.id == shaderContextMenuFolderId) { headerTitle = cf.name; break; }
		}
	}

	ofSetColor(COL_BG_PANEL);
	ofDrawRectRounded(layout.header, 3.0f);
	ofSetColor(COL_ACCENT_CYAN);
	font_p.drawString(fit(headerTitle, layout.header.width - 12.0f),
		layout.header.x + 6.0f, std::round(layout.header.getCenter().y + 4.0f));

	if (layout.favoriteRow.width > 0) {
		const bool fav = isFavorite(shaderContextMenuPath);
		const bool hovered = layout.favoriteRow.inside(ofGetMouseX(), ofGetMouseY());
		ofSetColor(hovered ? COL_BG_HOVER : COL_BG_BUTTON);
		ofDrawRectRounded(layout.favoriteRow, 3.0f);
		ofSetColor(fav ? COL_ACCENT_GOLD : COL_TEXT_MUTED);
		drawStarGlyph(layout.favoriteRow.x + 13.0f, layout.favoriteRow.getCenter().y, 5.0f, fav);
		ofSetColor(fav ? COL_ACCENT_GOLD : COL_TEXT_PRIMARY);
		font_p.drawString(fit(fav ? (es ? "En Favoritos" : "In Favorites") : (es ? "Agregar a Favoritos" : "Add to Favorites"),
			layout.favoriteRow.width - 28.0f), layout.favoriteRow.x + 25.0f, std::round(layout.favoriteRow.getCenter().y + 4.0f));
	}

	// Inline create/rename folder input + confirm button
	ofSetColor(COL_BG_INPUT);
	ofDrawRectRounded(layout.inputRect, 3.0f);
	ofNoFill();
	ofSetColor(shaderContextMenuInputFocused ? COL_ACCENT_CYAN : COL_BORDER_MUTED);
	ofDrawRectRounded(layout.inputRect, 3.0f);
	ofFill();

	if (!shaderContextMenuInputFocused && shaderContextMenuInputText.empty()) {
		ofSetColor(COL_TEXT_MUTED);
		const string placeholder = !shaderContextMenuEditingFolderId.empty()
			? (es ? "Nuevo nombre..." : "New name...")
			: (es ? "+ Nueva carpeta..." : "+ New folder...");
		font_p.drawString(fit(placeholder, layout.inputRect.width - 12.0f),
			layout.inputRect.x + 6.0f, std::round(layout.inputRect.getCenter().y + 4.0f));
	}

	auto f = jp_text_input::field("import-context-folder", "import-context", layout.inputRect,
		font_p, shaderContextMenuInputText, shaderContextMenuInputFocused);
	f.restoreOnCancel = false;
	f.limit = 128;
	f.focus = [this] { shaderContextMenuInputFocused = true; };
	f.cancel = [this] {
		shaderContextMenuInputFocused = false;
		shaderContextMenuEditingFolderId.clear();
		shaderContextMenuInputText.clear();
	};
	f.commit = [this] {
		const string clean = trimShaderBrowserText(shaderContextMenuInputText);
		if (!clean.empty()) {
			if (!shaderContextMenuEditingFolderId.empty()) {
				renameCustomShaderFolder(shaderContextMenuEditingFolderId, clean);
			} else {
				const string newId = createCustomShaderFolder(clean);
				if (!newId.empty() && !shaderContextMenuPath.empty()) {
					toggleShaderFolderAssignment(shaderContextMenuPath, "custom:" + newId);
				}
			}
		}
		shaderContextMenuEditingFolderId.clear();
		shaderContextMenuInputText.clear();
		shaderContextMenuInputFocused = false;
		return true;
	};
	f.special = [this](int key) {
		if (key != OF_KEY_RETURN) return false;
		jp_text_input::controller().finish();
		return true;
	};
	jp_text_input::controller().add(std::move(f));

	const string btnLabel = !shaderContextMenuEditingFolderId.empty() ? "OK" : "+";
	jp_button::draw(layout.inputButton, btnLabel, false, !trimShaderBrowserText(shaderContextMenuInputText).empty(), COL_ACCENT_CYAN);

	// Scrollable body
	{
		jp_gl::ScopedScissor bodyClip(layout.body);
		for (const auto &sec : layout.sections) {
			if (sec.first.getBottom() < layout.body.y || sec.first.y > layout.body.getBottom()) continue;
			ofSetColor(COL_TEXT_DIM);
			font_p.drawString(sec.second, sec.first.x + 2.0f, std::round(sec.first.getCenter().y + 4.0f));
		}
		if (layout.emptyCustomHint && layout.emptyHintRect.getBottom() >= layout.body.y && layout.emptyHintRect.y <= layout.body.getBottom()) {
			ofSetColor(COL_TEXT_MUTED);
			font_p.drawString(es ? "(sin carpetas aun)" : "(no custom folders yet)",
				layout.emptyHintRect.x + 6.0f, std::round(layout.emptyHintRect.getCenter().y + 4.0f));
		}
		for (const auto &item : layout.items) {
			if (item.rowBounds.getBottom() < layout.body.y || item.rowBounds.y > layout.body.getBottom()) continue;
			const bool hovered = layout.body.inside(ofGetMouseX(), ofGetMouseY()) && item.rowBounds.inside(ofGetMouseX(), ofGetMouseY());
			ofSetColor(hovered ? COL_BG_HOVER : COL_BG_BUTTON);
			ofDrawRectRounded(item.rowBounds, 3.0f);

			if (item.kind == ShaderCtxItemRect::CustomFolderToggle || item.kind == ShaderCtxItemRect::CategoryToggle) {
				ofRectangle cb(item.rowBounds.x + 6.0f, item.rowBounds.getCenter().y - 6.0f, 12.0f, 12.0f);
				ofNoFill();
				ofSetColor(item.checked ? (item.isNative ? COL_ACCENT_CYAN : COL_ACCENT_GOLD) : COL_TEXT_MUTED);
				ofDrawRectRounded(cb, 2.0f);
				ofFill();
				if (item.checked) {
					ofSetColor(item.isNative ? COL_ACCENT_CYAN : COL_ACCENT_GOLD);
					ofDrawRectRounded(cb.x + 2.5f, cb.y + 2.5f, cb.width - 5.0f, cb.height - 5.0f, 1.5f);
				}

				float textRight = item.rowBounds.getRight() - 6.0f;
				if (item.kind == ShaderCtxItemRect::CustomFolderToggle) {
					textRight = item.renameBounds.x - 4.0f;
					jp_button::draw(item.renameBounds, "R", shaderContextMenuEditingFolderId == item.targetId, true, COL_BORDER_MUTED);
					jp_button::draw(item.deleteBounds, "x", false, true, COL_BORDER_MUTED);
				} else if (item.isNative) {
					const string tag = es ? "orig" : "base";
					const float tagW = font_p.stringWidth(tag) + 6.0f;
					ofSetColor(COL_TEXT_MUTED);
					font_p.drawString(tag, textRight - tagW + 3.0f, std::round(item.rowBounds.getCenter().y + 4.0f));
					textRight -= tagW;
				}
				ofSetColor(item.isNative ? COL_ACCENT_CYAN : (item.checked ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY));
				font_p.drawString(fit(item.label, std::max(20.0f, textRight - (cb.getRight() + 6.0f))),
					cb.getRight() + 6.0f, std::round(item.rowBounds.getCenter().y + 4.0f));
			} else {
				ofSetColor(item.kind == ShaderCtxItemRect::FolderDeleteAction ? ofColor(255, 130, 130) : COL_TEXT_PRIMARY);
				font_p.drawString(fit(item.label, item.rowBounds.width - 12.0f),
					item.rowBounds.x + 6.0f, std::round(item.rowBounds.getCenter().y + 4.0f));
			}
		}
	}

	ofPopStyle();
}

// Draw a small 5-pointed star (filled or outline) at (cx,cy) with radius r.
static void drawStarGlyph(float cx, float cy, float r, bool filled) {
	ofBeginShape();
	for (int i = 0; i < 10; i++) {
		float rad = (i % 2 == 0) ? r : r * 0.45f;
		float a = -PI / 2 + i * PI / 5.0f;
		ofVertex(cx + cosf(a) * rad, cy + sinf(a) * rad);
	}
	if (filled) {
		ofEndShape(true);
	} else {
		ofNoFill();
		ofSetLineWidth(1.0f);
		ofEndShape(true);
		ofFill();
	}
}
void ofApp::draw_shaderindex() {
	ofSetRectMode(OF_RECTMODE_CORNER);

	const ShaderBrowserLayout layout = getShaderBrowserLayout();
	clampShaderScroll(layout);

	auto fitText = [&](const string &text, float maxWidth) {
		if (maxWidth <= 0.0f) return string();
		if (font_p.stringWidth(text) <= maxWidth) return text;
		string result = text;
		const string suffix = "...";
		while (!result.empty() && font_p.stringWidth(result + suffix) > maxWidth) {
            size_t end = result.size() - 1;
            while (end > 0 && (static_cast<unsigned char>(result[end]) & 0xc0) == 0x80) --end;
            result.erase(end);
		}
		return result.empty() ? suffix : result + suffix;
	};

	int totalShaders = 0;
	for (const ShaderFolder &folder : shaderFolders) {
		if (!folder.isFavorites) totalShaders += (int)folder.shaders.size();
	}
    const string title = (shaderCuratedMode ? (language == 0 ? "CURATED" : "CURADO") :
        (language == 0 ? "IMPORT" : "IMPORTAR")) + string("  |  ") + ofToString(totalShaders) + " shaders";
	ofSetColor(ofColor(COL_BG_PANEL, 255));
    ofDrawRectRounded(layout.panel, 6.0f);
	// Half width so the node canvas stays visible behind it, but otherwise the
	// same frame, border, title and subtitle as every other screen.
    string frameHint = layout.panel.height < 480 ? "" : layout.panel.width < 480 ?
        (language == 0 ? "Up/Down select | Enter load" : "Arriba/Abajo | Enter cargar") :
        (language == 0 ? "Up/Down navigate | double click/Enter to load" :
        "Arriba/Abajo navegar | doble clic/Enter para cargar");
    // Mientras corre el sync, la bajada del marco es el progreso: es el unico
    // lugar de la pantalla que no le saca ancho a la lista.
    if (jseSync.running() || jseSync.status() == jp_shadereditor::Sync::Status::Failed)
        frameHint = jseSync.statusLine(language != 0);
	jp_screen::drawFrame(layout.panel, title, frameHint);

	const bool modeHovered = layout.favoritesModeButton.inside(ofGetMouseX(), ofGetMouseY());
	ofSetColor(ofColor(COL_BG_BUTTON, 235));
	ofDrawRectRounded(layout.favoritesModeButton, 4.0f);
	const float segmentW = layout.favoritesModeButton.width * 0.5f;
	const float activeSegmentX = favoritesDisplayMode == FAVORITES_TOP ?
		layout.favoritesModeButton.x : layout.favoritesModeButton.x + segmentW;
	ofSetColor(modeHovered ? ofColor(COL_ACCENT_GOLD_DIM, 105) :
		ofColor(COL_ACCENT_GOLD_DIM, 65));
	ofDrawRectRounded(activeSegmentX + 2.0f, layout.favoritesModeButton.y + 2.0f,
		segmentW - 4.0f, layout.favoritesModeButton.height - 4.0f, 3.0f);
	ofNoFill();
	ofSetColor(modeHovered ? COL_ACCENT_GOLD : COL_BORDER_MUTED);
	ofDrawRectRounded(layout.favoritesModeButton, 4.0f);
	ofFill();
	ofSetColor(ofColor(COL_BORDER_MUTED, 150));
	ofDrawLine(layout.favoritesModeButton.x + segmentW,
		layout.favoritesModeButton.y + 4.0f,
		layout.favoritesModeButton.x + segmentW,
		layout.favoritesModeButton.getBottom() - 4.0f);

	const float topModeCx = layout.favoritesModeButton.x + segmentW * 0.5f;
	const float topModeY = layout.favoritesModeButton.y;
	ofSetColor(COL_ACCENT_GOLD);
	drawStarGlyph(topModeCx, topModeY + 7.0f, 3.5f, true);
	ofSetColor(favoritesDisplayMode == FAVORITES_TOP ?
		COL_ACCENT_CYAN : COL_TEXT_MUTED);
	ofSetLineWidth(1.4f);
	ofDrawLine(topModeCx - 7.0f, topModeY + 15.0f,
		topModeCx + 7.0f, topModeY + 15.0f);
	ofDrawLine(topModeCx - 7.0f, topModeY + 19.0f,
		topModeCx + 4.0f, topModeY + 19.0f);

	const float folderModeX = layout.favoritesModeButton.x + segmentW;
	for (int i = 0; i < 3; i++) {
		const float rowY = layout.favoritesModeButton.y + 6.0f + i * 6.0f;
		ofSetColor(COL_ACCENT_GOLD);
		drawStarGlyph(folderModeX + 7.0f, rowY, 2.4f, true);
		ofSetColor(favoritesDisplayMode == FAVORITES_IN_FOLDERS ?
			COL_ACCENT_CYAN : COL_TEXT_MUTED);
		ofDrawLine(folderModeX + 12.0f, rowY,
			folderModeX + segmentW - 5.0f, rowY);
	}
	ofSetLineWidth(1.0f);
	jp_tooltip::draw(
		favoritesDisplayMode == FAVORITES_TOP ?
			"Show favorites inside folders" :
			"Show favorites at top",
		layout.favoritesModeButton.x,
		layout.favoritesModeButton.y,
		layout.favoritesModeButton.width,
		layout.favoritesModeButton.height);

	// Sync con jpshadereditor: un click baja la biblioteca online y deja los
	// shaders que compilan en la carpeta jpshadereditor del IMPORT.
	{
		const bool jseRunning = jseSync.running();
		string jseLabel = layout.jseButton.width < 118.0f ? "JSE SYNC" : "JPSHADEREDITOR";
		if (jseRunning)
			jseLabel = ofToString(jseSync.processed()) + "/" + ofToString(jseSync.total());
		jp_button::draw(layout.jseButton, jseLabel, jseRunning, true, COL_ACCENT_GOLD);
		const int jseTotal = jseSync.total();
		if (jseRunning && jseTotal > 0)
		{
			const float jseProgress = ofClamp(float(jseSync.processed()) / float(jseTotal), 0.0f, 1.0f);
			ofFill();
			ofSetColor(ofColor(COL_ACCENT_GOLD, 190));
			ofDrawRectangle(layout.jseButton.x + 3.0f, layout.jseButton.getBottom() - 4.0f,
				std::max(0.0f, (layout.jseButton.width - 6.0f) * jseProgress), 2.0f);
		}
		jp_tooltip::draw(
			jseRunning ? (language == 0 ? "Syncing with jpshadereditor" : "Sincronizando con jpshadereditor") :
			(language == 0 ? "Import shaders from jpshadereditor" : "Importar shaders desde jpshadereditor"),
			layout.jseButton.x, layout.jseButton.y,
			layout.jseButton.width, layout.jseButton.height);
	}

	const bool clearVisible = !shaderSearchText.empty();
	const bool clearHovered = clearVisible &&
		layout.searchClear.inside(ofGetMouseX(), ofGetMouseY());
	ofSetColor(COL_BG_BUTTON);
	ofDrawRectRounded(layout.search, 4.0f);
	ofNoFill();
	ofSetColor(ofColor(COL_ACCENT_CYAN, 135));
	ofSetLineWidth(1.0f);
	ofDrawRectRounded(layout.search, 4.0f);
	ofFill();

	const string searchLabel = language == 0 ? "Search:" : "Buscar:";
	const float searchLabelX = layout.search.x + 7.0f;
	const float searchBaseline = layout.search.y + layout.search.height * 0.5f + 4.0f;
	ofSetColor(COL_TEXT_MUTED);
	font_p.drawString(searchLabel, searchLabelX, searchBaseline);

	const float textX = searchLabelX + font_p.stringWidth(searchLabel) + 5.0f;
	const float textRight = layout.searchClear.x - 5.0f;
	const float textMaxW = std::max(1.0f, textRight - textX);
	shaderSearchCursor = ofClamp(shaderSearchCursor, 0, (int)shaderSearchText.size());

    auto search = jp_text_input::field("import-search", "import", ofRectangle(textX-6,layout.search.y,textMaxW+12,layout.search.height),font_p,shaderSearchText,shaderSearchFocused);
    search.restoreOnCancel=false;
    search.focus=[this]{shaderSearchFocused=true;};
    search.cancel=search.commit=[this]{shaderSearchFocused=false;return true;};
    search.change=[this]{shaderScroll=0;clampShaderScroll(getShaderBrowserLayout());};
    search.special=[this](int key){
        if(key==OF_KEY_UP || key==OF_KEY_DOWN){moveShaderSelection(key==OF_KEY_DOWN?1:-1);return true;}
        if(key==OF_KEY_RETURN){loadSelectedShaderBox();return true;}return false;
    };
    jp_text_input::controller().add(std::move(search));

	if (clearVisible) {
		if (clearHovered) {
			ofSetColor(ofColor(COL_TEXT_MUTED, 45));
			ofDrawRectRounded(layout.searchClear.x + 3.0f, layout.searchClear.y + 3.0f,
				layout.searchClear.width - 6.0f, layout.searchClear.height - 6.0f, 3.0f);
		}
		ofSetColor(clearHovered ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);
		const float cx = layout.searchClear.getCenter().x;
		const float cy = layout.searchClear.getCenter().y;
		ofSetLineWidth(1.5f);
		ofDrawLine(cx - 4.0f, cy - 4.0f, cx + 4.0f, cy + 4.0f);
		ofDrawLine(cx + 4.0f, cy - 4.0f, cx - 4.0f, cy + 4.0f);
		ofSetLineWidth(1.0f);
	}

    if (shaderCuratedMode) {
        const vector<string> labels = language==0 ? vector<string>{"All","Visible","Hidden","Parameters","Improve","Pupper"} :
            vector<string>{"Todos","Visibles","Ocultos","Parámetros","Mejorar","Pupper"};
        const vector<string> hints = language==0 ? vector<string>{"All shaders","Shown to users","Hidden from users","Marked as needing parameters","Marked for improvement","Marked to ask Pupper"} :
            vector<string>{"Todos los shaders","Visibles para el usuario","Ocultos para el usuario","Marcados para agregar parámetros","Marcados para mejorar","Marcados para preguntarle a Pupper"};
        for (int i=0;i<6;++i) {
            jp_button::draw(layout.reviewFilters[i],fitText(labels[i],layout.reviewFilters[i].width-8),shaderReviewFilter==i,true,COL_ACCENT_CYAN);
            jp_tooltip::drawFor(hints[i],layout.reviewFilters[i],layout.reviewFilters[i].inside(ofGetMouseX(),ofGetMouseY()),"curation-filter-"+ofToString(i));
        }
    }
    for(size_t i=0;i<layout.folderTabs.size();++i) {
        const int index=layout.folderTabIndices[i];
        const string label=folderTabLabel(index);
        const string key=index==0?string():shaderFolders[index-1].path;
        jp_button::draw(layout.folderTabs[i],label,shaderFolderTab==key,true,COL_BORDER_MUTED);
    }
    jp_button::draw(layout.folderPrev,"<",false,shaderFolderTabPage>0,COL_BORDER_MUTED);
    jp_button::draw(layout.folderNext,">",false,layout.folderNextIndex<=int(shaderFolders.size()),COL_BORDER_MUTED);

	const vector<ShaderBrowserRow> allRows = buildShaderBrowserRows();
	const vector<ShaderBrowserRow> visibleRows =
		getVisibleShaderBrowserRows(layout, allRows);
    const auto thumb = getShaderScrollbarThumb(layout);
    if (thumb.height > 0.0f) {
        ofSetColor(COL_BG_INPUT);
        ofDrawRectRounded(layout.scrollbar.x + 4.0f, layout.scrollbar.y,
            6.0f, layout.scrollbar.height, 3.0f);
        ofSetColor(shaderScrollbarDragging || layout.scrollbar.inside(ofGetMouseX(), ofGetMouseY()) ?
            COL_ACCENT_CYAN : COL_TEXT_MUTED);
        ofDrawRectRounded(thumb.x + 3.0f, thumb.y, 8.0f, thumb.height, 4.0f);
    }
    { // Partially visible rows must neither draw nor receive clicks outside the list.
    jp_gl::ScopedScissor listClip(layout.list);
	for (const ShaderBrowserRow &row : visibleRows) {
		const bool isSelected = row.folderIndex == selectedShaderFolder &&
			row.shaderIndex == selectedShaderIndex;
		const bool isHovered = layout.list.inside(ofGetMouseX(), ofGetMouseY()) &&
            row.bounds.inside(ofGetMouseX(), ofGetMouseY());

		if (row.folderHeader) {
			const ShaderFolder &folder = shaderFolders[row.folderIndex];
			if (isSelected) {
				ofSetColor(ofColor(COL_ACCENT_CYAN_DIM, 80));
				ofDrawRectRounded(row.bounds, 3.0f);
			} else if (isHovered) {
				ofSetColor(ofColor(COL_BG_HOVER, 210));
				ofDrawRectRounded(row.bounds, 3.0f);
			}

			const bool expanded = !shaderSearchText.empty() || (shaderCuratedMode && shaderReviewFilter!=0) || folder.expanded;
			const float arrowCx = row.bounds.x + 7.0f;
			const float arrowCy = row.bounds.getCenter().y;
			ofSetColor(folder.isFavorites ? COL_ACCENT_GOLD :
				(folder.isCustomFolder ? COL_ACCENT_GREEN :
				(isHovered ? COL_ACCENT_CYAN : ofColor(120, 200, 255))));
			if (expanded) {
				ofDrawTriangle(arrowCx - 4.0f, arrowCy - 2.5f,
					arrowCx + 4.0f, arrowCy - 2.5f,
					arrowCx, arrowCy + 2.5f);
			} else {
				ofDrawTriangle(arrowCx - 2.5f, arrowCy - 4.0f,
					arrowCx - 2.5f, arrowCy + 4.0f,
					arrowCx + 2.5f, arrowCy);
			}

			float folderNameX = row.bounds.x + 16.0f;
			if (folder.isFavorites) {
				drawStarGlyph(folderNameX + 4.0f, arrowCy, 5.0f, true);
				folderNameX += 14.0f;
			} else if (folder.isCustomFolder) {
				ofSetColor(COL_ACCENT_GREEN);
				ofDrawRectRounded(folderNameX, arrowCy - 4.0f, 9.0f, 8.0f, 1.5f);
				folderNameX += 13.0f;
			}
			const int matchingCount=std::count_if(folder.shaders.begin(),folder.shaders.end(),[this](const ShaderEntry& entry){return matchesShaderReviewFilter(entry);});
			const string countText = "(" + ofToString(matchingCount) + ")";
			const float countWidth = font_p.stringWidth(countText);
			const string folderName = fitText(folder.category.empty()?folder.name:jp_shader_catalog::categoryName(folder.category,language!=0),
				row.bounds.width - (folderNameX - row.bounds.x) - countWidth - 16.0f);
			ofSetColor(folder.isFavorites ? COL_ACCENT_GOLD :
				(folder.isCustomFolder ? (isHovered ? COL_TEXT_PRIMARY : COL_ACCENT_GREEN) :
				(isHovered ? COL_TEXT_PRIMARY : ofColor(120, 200, 255))));
			font_p.drawString(folderName, folderNameX, std::round(row.bounds.getCenter().y + 4.0f));
			ofSetColor(COL_TEXT_MUTED);
			font_p.drawString(countText, row.bounds.getRight() - countWidth - 7.0f,
				std::round(row.bounds.getCenter().y + 4.0f));
		} else {
			const ShaderEntry &entry =
				shaderFolders[row.folderIndex].shaders[row.shaderIndex];
			ofRectangle shaderBounds = row.bounds;
			shaderBounds.x += SHADER_ROW_INDENT;
			shaderBounds.width -= SHADER_ROW_INDENT;
			if (isSelected) {
				ofSetColor(ofColor(COL_ACCENT_CYAN_DIM, 120));
				ofDrawRectRounded(shaderBounds, 3.0f);
				ofSetColor(COL_ACCENT_CYAN);
				ofDrawRectangle(shaderBounds.x, shaderBounds.y + 2.0f, 2.0f,
					shaderBounds.height - 4.0f);
			} else if (isHovered) {
				ofSetColor(ofColor(COL_BG_HOVER, 220));
				ofDrawRectRounded(shaderBounds, 3.0f);
			}

			const float starCx = shaderBounds.x + SHADER_STAR_OFFSET;
			const float starCy = shaderBounds.getCenter().y;
			if (entry.favorite) {
				ofSetColor(COL_ACCENT_GOLD);
				drawStarGlyph(starCx, starCy, 5.0f, true);
			} else {
				ofSetColor(isHovered || isSelected ?
					ofColor(COL_TEXT_MUTED, 180) : ofColor(COL_TEXT_MUTED, 65));
				drawStarGlyph(starCx, starCy, 5.0f, false);
			}
			const float nameX = shaderBounds.x + SHADER_NAME_OFFSET;
			const string bindingKey =
				midiKeymap.getAddShaderBindingLabel(entry.name, entry.path);
			string bindingLabel = bindingKey.empty() ? "" : "MIDI " + bindingKey;
			float nameRight = shaderBounds.getRight() - 7.0f;
			float bindingX = nameRight;
			if (!bindingLabel.empty()) {
				const float bindingMaxW =
					std::min(145.0f, shaderBounds.width * 0.44f);
				bindingLabel = fitText(bindingLabel, bindingMaxW);
				const float bindingWidth = font_p.stringWidth(bindingLabel);
				bindingX = shaderBounds.getRight() - bindingWidth - 7.0f;
				nameRight = bindingX - 10.0f;
			}
            if (shaderCuratedMode) {
                const string reviewExtra=reviewSummary(entry.path);
                const bool reviewActivity=reviewExtra.find(" · ")!=string::npos;
                const string badge=(reviewActivity?string("! "):string())+string(entry.metadata.userVisible?"U":"-") + (entry.metadata.needsParameters?" P":" -") + (entry.metadata.needsImprovement?" M":"") + (entry.metadata.askPupper?" ?":"") + (!entry.metadata.groupPath.empty()?" G":"");
                const float badgeWidth=font_p.stringWidth(badge)+10;
                ofSetColor((entry.metadata.needsParameters || entry.metadata.needsImprovement || entry.metadata.askPupper)?COL_ACCENT_GOLD:COL_ACCENT_CYAN);
                font_p.drawString(badge,nameRight-badgeWidth+5,std::round(row.bounds.getCenter().y+4));
                jp_tooltip::drawFor(language==0 ? "U: user library · P: parameters · M: improve · ?: Pupper · G: group · "+reviewExtra : "U: usuario · P: parámetros · M: mejorar · ?: Pupper · G: grupo · "+reviewExtra,
                    row.bounds,isHovered,"review-badge-"+entry.path);
                nameRight-=badgeWidth;
            }
			const string shaderName =
				fitText(entry.displayName(language!=0), std::max(20.0f, nameRight - nameX));
			ofSetColor(isSelected || isHovered ? COL_TEXT_PRIMARY : COL_TEXT_DIM);
			font_p.drawString(shaderName, nameX, std::round(shaderBounds.getCenter().y + 4.0f));
			if (!bindingLabel.empty()) {
				ofSetColor(isSelected || isHovered ? COL_ACCENT_CYAN : COL_MAPPED_ON);
				font_p.drawString(bindingLabel, bindingX,
					std::round(shaderBounds.getCenter().y + 4.0f));
			}
		}

		if (showShaderHitBoxes) {
			ofNoFill();
			ofSetColor(isHovered ? ofColor(255, 80, 80, 200) : ofColor(80, 230, 0, 100));
			ofDrawRectangle(row.bounds);
			ofFill();
		}
	}

    } // listClip
	if (allRows.empty()) {
		ofSetColor(COL_TEXT_MUTED);
		const string emptyText = shaderSearchText.empty() ?
			((shaderCuratedMode || shaderUserLibrary) && !shaderCuratedError.empty() ?
                (language == 0 ? "Cannot load curation list" : "No se pudo cargar la lista de curado") :
                (language == 0 ? "No shaders found" : "No se encontraron shaders")) :
			(language == 0 ? "No shaders match this search" : "Ningun shader coincide");
		font_p.drawString(emptyText, layout.list.x + 8.0f, layout.list.y + 22.0f);
	}

	const bool hasSelection = !getSelectedShaderPath().empty();
    ofSetColor(COL_BORDER_MUTED);
    ofDrawLine(layout.list.x, layout.details.y - 8.0f,
        layout.search.getRight(), layout.details.y - 8.0f);
    if (!(hasSelection && ofGetWidth() < 900)) {
        jp_gl::ScopedScissor detailClip(layout.details);
        const float x = layout.details.x;
        float y = layout.details.y + 16.0f;
        if (hasSelection) {
            const auto& entry = shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex];
            ofSetColor(COL_TEXT_PRIMARY);
            font_p.drawString(fitText(entry.displayName(language != 0), layout.details.width), x, y);
            y += 22.0f;
            string origin = shaderCuratedMode ? (language == 0 ? "Curation list" : "Lista de curado") :
                entry.official ? (language == 0 ? "Official library" : "Biblioteca oficial") :
                entry.personal ? "Personal" : (language == 0 ? "Local library" : "Biblioteca local");
            if (entry.catalogued) origin += " / " + jp_shader_catalog::categoryName(entry.metadata.category, language != 0);
            ofSetColor(COL_ACCENT_CYAN);
            if (layout.details.height >= 64.0f)
                font_p.drawString(fitText(origin, layout.details.width), x, y);
            y += 24.0f;
            const string description = entry.catalogued ? entry.metadata.description.get(language != 0) : entry.path;
            auto lines = jp_textwrap::wrap([this](const string& text) { return font_p.stringWidth(text); },
                description, layout.details.width);
            const int count = std::min<int>(lines.size(), std::max(0, (int)((layout.details.getBottom() - y - 24.0f) / 18.0f)));
            ofSetColor(COL_TEXT_SECONDARY);
            for (int i = 0; i < count; ++i) {
                font_p.drawString(fitText(lines[i] + (i + 1 == count && count < (int)lines.size() ? "..." : ""),
                    layout.details.width), x, y);
                y += 18.0f;
            }
            string inputs = language == 0 ? "Inputs: " : "Entradas: ";
            const auto& names = entry.catalogued ? entry.metadata.inputs : previewInputNames;
            if (names.empty()) inputs += language == 0 ? "none" : "ninguna";
            for (size_t i = 0; i < names.size(); ++i) inputs += (i ? ", " : "") + names[i];
            ofSetColor(COL_TEXT_DIM);
            font_p.drawString(fitText(inputs, layout.details.width), x, layout.details.getBottom() - 6.0f);
        } else {
            ofSetColor(COL_TEXT_PRIMARY);
            font_p.drawString(fitText(language == 0 ? "Shader details" : "Detalles del shader", layout.details.width), x, y);
            auto lines = jp_textwrap::wrap([this](const string& text) { return font_p.stringWidth(text); },
                language == 0 ? "Select a shader to see its description, inputs and preview." :
                    "Seleccioná un shader para ver su descripción, entradas y vista previa.", layout.details.width);
            ofSetColor(COL_TEXT_SECONDARY);
            for (const auto& line : lines) {
                y += 18.0f;
                if (y > layout.details.getBottom() - 4.0f) break;
                font_p.drawString(line, x, y);
            }
        }
    }

	auto drawFooterButton = [&](const ofRectangle &button, ofColor fill,
		ofColor border, const string &label, bool enabled) {
		jp_button::draw(button, label, false, enabled, border);
		return;
		const bool hovered = enabled && button.inside(ofGetMouseX(), ofGetMouseY());
		ofSetColor(enabled ? (hovered ? fill.getLerped(COL_TEXT_PRIMARY, 0.08f) : fill) :
			ofColor(fill, 55));
		ofDrawRectRounded(button, 4.0f);
		ofNoFill();
		ofSetColor(enabled ? border : ofColor(border, 70));
		ofDrawRectRounded(button, 4.0f);
		ofFill();
		ofSetColor(enabled ? COL_TEXT_PRIMARY : COL_TEXT_MUTED);
		const float labelWidth = font_p.stringWidth(label);
		font_p.drawString(label, button.getCenter().x - labelWidth * 0.5f,
			button.getCenter().y + 4.0f);
	};

	drawFooterButton(layout.loadButton, COL_ACCENT_CYAN_DIM, COL_ACCENT_CYAN,
		language == 0 ? "LOAD" : "CARGAR", !selectedShaderLoadPath().empty());
	if (importBindWaiting) {
		drawFooterButton(layout.bindButton, COL_ACCENT_GOLD_DIM, COL_ACCENT_GOLD,
			language == 0 ? "MOVE MIDI" : "MUEVE MIDI", true);
	} else {
		drawFooterButton(layout.bindButton, COL_BG_BUTTON, COL_ACCENT_GOLD_DIM,
			"BIND", hasSelection && !selectedShaderLoadPath().empty() && shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex].metadata.groupPath.empty());
	}
	drawFooterButton(layout.editButton, COL_BG_BUTTON, COL_ACCENT_GOLD_DIM,
		"EDIT", hasSelection);

    if (layout.preview.width > 0 && layout.preview.height > 0) {
	ofSetColor(COL_BG_INPUT);
	ofDrawRectRounded(layout.preview, 6.0f);
	ofNoFill();
	ofSetColor(ofColor(COL_BORDER_MUTED, 210));
	ofDrawRectRounded(layout.preview, 6.0f);
	ofFill();

	const float previewTitleH = 18.0f;
	const float previewPad = 6.0f;
	if (hasSelection && (previewShaderLoaded || previewPreset) && previewFbo.isAllocated()) {
		const ShaderEntry &selected =
			shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex];
		const string previewTitle = fitText(
			(language == 0 ? "PREVIEW: " : "PREVISTA: ") + selected.displayName(language!=0),
			layout.preview.width - previewPad * 2.0f);
		ofSetColor(COL_ACCENT_CYAN);
		font_p.drawString(previewTitle, layout.preview.x + previewPad,
			layout.preview.y + previewTitleH - 3.0f);

		const float availableW = layout.preview.width - previewPad * 2.0f;
		const float availableH = layout.preview.height - previewTitleH - previewPad * 2.0f;
		const float aspect = previewFbo.getHeight() / (float)previewFbo.getWidth();
		float previewW = availableW;
		float previewH = previewW * aspect;
		if (previewH > availableH) {
			previewH = availableH;
			previewW = previewH / aspect;
		}
		const float previewX = layout.preview.x + (layout.preview.width - previewW) * 0.5f;
		const float previewY = layout.preview.y + previewTitleH + previewPad +
			(availableH - previewH) * 0.5f;
		ofSetColor(COL_TEXT_PRIMARY);
		previewFbo.draw(previewX, previewY, previewW, previewH);
	} else {
		ofSetColor(COL_TEXT_MUTED);
		const string previewState = hasSelection ?
			(language == 0 ? "preview unavailable" : "vista previa no disponible") :
			(language == 0 ? "select a shader to preview" : "selecciona un shader");
		font_p.drawString(fitText(previewState, layout.preview.width - 16.0f), layout.preview.x + 8.0f,
			layout.preview.getCenter().y);
	}
    } // Optional preview image
    drawPreviewInspector();
    drawShaderContextMenu();
}
// Esta es la que se dibuja en la otra ventana
void ofApp::drawRender() {
	boxes.draw_activerender();
}

void ofApp::closeShaderEditorToMain()
{
	shaderEditor.setVisible(false);
	pantallaActiva = NODOS;
	focusedOptionsField = -1;
	boxes.navigateToBreadcrumbLevel(0);
}

void ofApp::keyPressed(int key) {
    auto& input = jp_text_input::controller();
    if (!surfaces.modalOpen() && !releasePanelOpen && !input.focused() && jp_hand_ui::key(key)) return;
    input.consumed = false;
    if (!releasePanelOpen && (!surfaces.modalOpen() || saveModalActive) && !input.focused() &&
        (anyFieldFocused() || midiKeymap.textFocused() || (saveModalActive && saveModalTextFocused)) && key!=OF_KEY_ESC) {
        input.defer(key);
        return;
    }
    if (!releasePanelOpen && (!surfaces.modalOpen() || saveModalActive) && input.key(key)) return;
    if(pantallaActiva==AUDIO_DEBUG && audioMenuOpen && !releasePanelOpen && !surfaces.modalOpen() && !anyFieldFocused()) {
        const auto indices=jp_audio::getSourceDeviceIndices();
        audioMenuCursor=ofClamp(audioMenuCursor,0,int(indices.size()));
        if(key==OF_KEY_ESC)audioMenuOpen=false;
        else if(key==OF_KEY_RETURN){jp_audio::setDevice(audioMenuCursor==0?jp_audio::getSourceDefaultId():jp_audio::getDeviceId(indices[audioMenuCursor-1]));audioMenuOpen=false;saveSettings();}
        else if(key==OF_KEY_UP || key==OF_KEY_DOWN){
            audioMenuCursor=ofClamp(audioMenuCursor+(key==OF_KEY_UP?-1:1),0,int(indices.size()));
            const int visible=std::max(1,int((getAudioMenuBounds().height-4)/24));
            audioMenuScroll=ofClamp(audioMenuScroll,std::max(0,audioMenuCursor-visible+1),audioMenuCursor);
        }
        return;
    }
    if (pantallaActiva == NODOS && !releasePanelOpen && !saveModalActive && boxes.groupMenuOpen) {
        boxes.groupMenuKeyPressed(key); return;
    }
    if(pantallaActiva==SHADER_INDEX && reviewPanelOpen && shaderCuratedMode && !toastBlocked()){reviewKeyPressed(key);return;}
    if (pantallaActiva == SHADER_INDEX && shaderNameFocused && !toastBlocked()) {
        handleShaderNameKey(key); return;
    }
    // Modified save chords belong exclusively to keycodePressed. Both
    // callbacks receive the same event; treating its 's' as a bare shortcut
    // here would overwrite the original before Save As is even confirmed.
    if (key == 19 || ((key == 's' || key == 'S') &&
        (ofGetKeyPressed(OF_KEY_CONTROL) || ofGetKeyPressed(OF_KEY_COMMAND)))) return;
    if (key == OF_KEY_F10 && !anyFieldFocused() && !saveModalActive && updates.status().state!=jp::UpdateState::Installing) { releasePanelOpen=!releasePanelOpen; return; }
    if (releasePanelOpen) {
        if (key == OF_KEY_ESC && updates.status().state!=jp::UpdateState::Installing) releasePanelOpen=false;
        else if (key >= '1' && key <= '9') releaseAction(key-'1');
        else if (key == OF_KEY_PAGE_DOWN) releaseScroll += releaseViewport.height*0.8f;
        else if (key == OF_KEY_PAGE_UP) releaseScroll -= releaseViewport.height*0.8f;
        else if (key == OF_KEY_HOME) releaseScroll=0;
        else if (key == OF_KEY_END) releaseScroll=releaseScrollMax;
        return;
    }
    if (!toastBlocked() && !recoveryCandidate.empty() && (key == OF_KEY_F9 || key == OF_KEY_F8)) {
        handleToastAction(key == OF_KEY_F9 ? "recover" : "discard-recovery");
        return;
    }

	if (midiKeymap.keyPressed(key)) {
		return;
	}

    // Alt+Up is routed once, through the modifier-aware callback. Do not let
    // the legacy Up event also capture an inspector slider's range endpoint.
    if (pantallaActiva==NODOS && !anyFieldFocused() && !boxes.wantsKeyCapture() &&
        !surfaces.modalOpen() && key==OF_KEY_UP && ofGetKeyPressed(OF_KEY_ALT)) return;

	// ONE ESC RULE FOR THE WHOLE PROGRAM: dismiss the topmost surface, one
	// layer per press - field edit, then dropdown, then panel, then modal.
	// When nothing is open it does nothing. It never changes screen and never
	// quits, so ESC is always safe. This replaces eight separate handlers whose
	// meaning depended on where they happened to sit in this function.
	if (key == OF_KEY_ESC) {
		surfaces.closeTopmost();
		return;
	}

	// Shader Editor key capture (when visible, consumes all keys)
	if (shaderEditor.wantsKeyCapture()) {
		shaderEditor.keyPressed(key);
		if (!shaderEditor.isVisible()) {
			closeShaderEditorToMain();
		}
		return;
	}

	// Forward key to boxgroup for inline tab renaming and the media IN/OUT
	// time fields. Gating this on tabRenaming alone meant the time fields were
	// unreachable: JPboxgroup::keyPressed handles them, but nothing ever called
	// it while they had focus, so typing an in-point silently did nothing.
	// Gated on the node screen, where both surfaces are actually drawn. Without
	// it a focus left set behind would swallow the keyboard on SETTINGS or MIDI
	// - including the 1-6 screen switches - with no visible field to explain
	// why and no way back except ESC.
	if (pantallaActiva == NODOS && boxes.wantsKeyCapture()) {
		boxes.keyPressed(key);
		return;
	}

	// Save-as modal input handling
	if (saveModalActive) {
		if (key == OF_KEY_RETURN || key == '\r') {
			confirmSaveModal();
			return;
		}
        return;
    }
    // A newly opened field is bound on the next draw. Do not leak its first
    // event to composition shortcuts during that interval.
    if(focusedOptionsField>=0 || focusedLiveOutputField>=0 || focusedSplitField>=0) return;

	// IMPORT used to swallow every key unconditionally, so 1-5 and every other
	// shortcut were dead on this screen and ESC was the only way out. Typing
	// only wins while the search field actually has focus; ESC releases it and
	// the global keymap comes back.
	if (pantallaActiva == SHADER_INDEX) {
        if (key == OF_KEY_PAGE_UP || key == OF_KEY_PAGE_DOWN ||
            (!shaderSearchFocused && (key == OF_KEY_HOME || key == OF_KEY_END))) {
            const auto layout = getShaderBrowserLayout();
            if (key == OF_KEY_HOME) shaderScroll = 0.0f;
            else if (key == OF_KEY_END) shaderScroll = getMaxShaderScroll(buildShaderBrowserRows(), layout.list.height);
            else shaderScroll += (key == OF_KEY_PAGE_DOWN ? 1.0f : -1.0f) * layout.list.height * 0.85f;
            clampShaderScroll(layout);
            return;
        }
		if (key == OF_KEY_UP || key == OF_KEY_DOWN) {
			moveShaderSelection(key == OF_KEY_DOWN ? 1 : -1);
			return;
		}
		if (key == OF_KEY_RETURN || key == '\r') {
			loadSelectedShaderBox();
			return;
		}

	}

	if (shaderSearchFocused && pantallaActiva==SHADER_INDEX) return;
	if (key == '1') enterScreen(NODOS);
	if (key == '2') enterScreen(OPCIONES);
	if (key == '3') enterScreen(TUTORIAL);
	if (key == '4') enterScreen(SHADER_INDEX);
	if (key == '5') enterScreen(EDITOR);
	if (key == '6') enterScreen(MIDI_KEYMAP);
	if (key == '7') enterScreen(AUDIO_DEBUG);

	// H toggles hit-box visualization in shader index
	if (key == 'h' && pantallaActiva == SHADER_INDEX) {
		showShaderHitBoxes = !showShaderHitBoxes;
		return;
	}
	// J sincroniza la biblioteca con jpshadereditor sin usar el mouse.
	if (key == 'j' && pantallaActiva == SHADER_INDEX) {
		startJpshadereditorSync(false);
		return;
	}

	// The detailed key event handles graph clipboard shortcuts below. Consume
	// their legacy key callback so Ctrl+C cannot also create a camera box.
	//
	// Command as well as Control, or the whole guard is a no-op on macOS: the
	// chords themselves are recognised there via ctrlOrCmd, so Cmd+Z would undo
	// AND toggle the cue, and Cmd+C would copy AND add a camera box. Polling
	// both is what paintCtrlHeld already does.
	if (pantallaActiva == NODOS &&
		(ofGetKeyPressed(OF_KEY_CONTROL) || ofGetKeyPressed(OF_KEY_COMMAND)) &&
		(key == 'c' || key == 'C' || key == 'v' || key == 'V' ||
		 key == 'd' || key == 'D' ||
		 // 'z' and 'g' bare are cue-toggle and (formerly) group. keyPressed and
		 // keycodePressed are two callbacks on the SAME event, so without this
		 // Ctrl+Z would undo AND toggle the cue in one press.
		 key == 'z' || key == 'Z' || key == 'g' || key == 'G')) {
		return;
	}

	if (pantallaActiva == NODOS) {
		if (boxes.quickImageKeyPressed(key)) {
			return;
		}
		if (boxes.handleInspectorRangeShortcut(key)) {
			return;
		}
		if (key == 't') {
			loadAspreset = !loadAspreset;
		}
		if (key == 'h') {
#ifdef SPOUT
			boxes.addBox("spoutReceiver");
#else
			std::cerr << "Spout not supported" << std::endl;
#endif
		}
		if (key == 'i') {
			boxes.addBox("framedifference");
		}
		// b for brush. The only box whose contents come from the user rather
		// than from a file or a device.
		if (key == 'b') {
			boxes.addBox("paint");
		}
        if (key == 'V' && !surfaces.modalOpen() && !anyFieldFocused() &&
            !ofGetKeyPressed(OF_KEY_CONTROL) && !ofGetKeyPressed(OF_KEY_COMMAND) && !ofGetKeyPressed(OF_KEY_ALT)) {
            boxes.addBox("sarv");
            if (!boxes.isGroupViewActive()) boxes.selectOpenBoxByIndex(int(boxes.boxes.size()) - 1);
            boxes.setControllers();return;
        }
        if (key == 'K' && !surfaces.modalOpen() && !anyFieldFocused() &&
            !ofGetKeyPressed(OF_KEY_CONTROL) && !ofGetKeyPressed(OF_KEY_COMMAND) && !ofGetKeyPressed(OF_KEY_ALT)) {
            boxes.addBox("kinectParticles");
            if (!boxes.isGroupViewActive()) boxes.selectOpenBoxByIndex(int(boxes.boxes.size()) - 1);
            boxes.setControllers();return;
        }
        if (key == 'B' && !surfaces.modalOpen() && !anyFieldFocused() &&
            !ofGetKeyPressed(OF_KEY_CONTROL) && !ofGetKeyPressed(OF_KEY_COMMAND) && !ofGetKeyPressed(OF_KEY_ALT)) {
            boxes.addBox("dvdBounce");
            if (!boxes.isGroupViewActive()) boxes.selectOpenBoxByIndex(int(boxes.boxes.size()) - 1);
            boxes.setControllers();return;
        }
        if (key == 'R' && !surfaces.modalOpen() && !anyFieldFocused() &&
            !ofGetKeyPressed(OF_KEY_CONTROL) && !ofGetKeyPressed(OF_KEY_COMMAND) && !ofGetKeyPressed(OF_KEY_ALT)) {
            boxes.addBox("analogColor");
            if (!boxes.isGroupViewActive()) boxes.selectOpenBoxByIndex(int(boxes.boxes.size()) - 1);
            boxes.setControllers();return;
        }
        if (key == 'T' && !surfaces.modalOpen() && !anyFieldFocused() &&
            !ofGetKeyPressed(OF_KEY_CONTROL) && !ofGetKeyPressed(OF_KEY_COMMAND) && !ofGetKeyPressed(OF_KEY_ALT)) {
            boxes.addBox("textSource");
            if (!boxes.isGroupViewActive()) boxes.selectOpenBoxByIndex(int(boxes.boxes.size()) - 1);
            boxes.setControllers();
            return;
        }
        if (key == 'Y' && !surfaces.modalOpen() && !anyFieldFocused() &&
            !ofGetKeyPressed(OF_KEY_CONTROL) && !ofGetKeyPressed(OF_KEY_COMMAND) && !ofGetKeyPressed(OF_KEY_ALT)) {
            boxes.addBox("youtubeVideo");
            if (!boxes.isGroupViewActive()) boxes.selectOpenBoxByIndex(int(boxes.boxes.size()) - 1);
            boxes.setControllers();
            return;
        }
        if (key == 'W' && !surfaces.modalOpen() && !anyFieldFocused() &&
            !ofGetKeyPressed(OF_KEY_CONTROL) && !ofGetKeyPressed(OF_KEY_COMMAND) && !ofGetKeyPressed(OF_KEY_ALT)) {
            boxes.addBox("webRender");
            if (!boxes.isGroupViewActive()) boxes.selectOpenBoxByIndex(int(boxes.boxes.size()) - 1);
            boxes.setControllers();
            return;
        }
		if (key == 'S' && !surfaces.modalOpen() && !anyFieldFocused() &&
			!ofGetKeyPressed(OF_KEY_CONTROL) && !ofGetKeyPressed(OF_KEY_COMMAND) &&
			!ofGetKeyPressed(OF_KEY_ALT)) {
			boxes.addBox("screenCapture");
			return;
		}
		if (key == 'c') {
			// boxes.addCamBox();
			boxes.addBox("cam");
		}
		if (key == 'C') {
			boxes.addBox("kinect2");
		}
		// L for LiDAR: the phone is the other metric depth device.
		if (key == 'L') {
			boxes.addBox("iphoneLidar");
		}
		// Next to c/C, which are the camera and the Kinect - this is the third
		// source of a depth-ish image.
		if (key == 'D') {
			boxes.addBox("camdepth");
		}
		if (key == 'P') {
			boxes.addBox("pointercloud");
		}
		if (key == 'p' && !surfaces.modalOpen() &&
			!ofGetKeyPressed(OF_KEY_CONTROL) &&
			!ofGetKeyPressed(OF_KEY_COMMAND) && !ofGetKeyPressed(OF_KEY_ALT)) {
			boxes.pauseSelectedBoxes();
			return;
		}
		if (key == 'n') {
#ifdef NDI
			boxes.addBox("ndiReceiver");
#else
			std::cerr << "NDI not supported" << std::endl;
#endif
		}

		// BACKSPACE as well as DEL. On a Mac keyboard the key labelled Delete
		// is backspace - forward-delete only exists as fn+Delete - so matching
		// OF_KEY_DEL alone left macOS users with no way to delete a box at all.
		// Every text surface returns before this point, so neither key can be
		// swallowed here while something is being typed.
		if (key == OF_KEY_DEL || key == OF_KEY_BACKSPACE) {
			cout << "DEL " << endl;
			boxes.deleteSelectedShader();
		}


		/*if (key == 'l') {
			cout << "savedirectory" << savedirectory << endl;
			if (loadAspreset) {
				boxes.load2(savedirectory);
			}else{
				boxes.load(savedirectory);
			}//boxes.update_resized(renderwidth, renderheight); //ESTA LINEA ES RE CACUIJA .
		}*/

		if (key == 's') {
			cout << "Save session to " << savedirectory << endl;
			saveSession(savedirectory, true);
		}
		if (key == 'l') {
			cout << "Load session from " << savedirectory << endl;
			queueSessionLoad(savedirectory);
		}
		if (key == 'd') {
			isDebug = !isDebug;
			cout << "IS DEBUG " << isDebug << endl;
		}
		if (key == 'r') {
			boxes.reloadActiveshader();
		}
		if (key == 'w') {
			openRenderWindow();
		}
		// if (key == 'm') {

		//}
		if (key == 'm') {

			ofFbo fbo;

			fbo = *boxes.getActiverender();
			ofPixels pix;

			/*cout << "DAY " << ofGetDay() << endl;
			cout << "MONTH " << ofGetMonth() << endl;
			cout << "YEAT " << ofGetYear() << endl;
			cout << "CURRENT TIME " << ofToString(ofGetCurrentTime()) << endl;
			*/
			string txtname = "-" + ofToString(ofGetDay()) + "-" + ofToString(ofGetMonth()) + "-" + ofToString(ofGetYear()) + "-" + ofToString(ofGetHours()) + "-" + ofToString(ofGetMinutes()) + "-" + ofToString(ofGetSeconds()) + "-";
			fbo.readToPixels(pix);
			ofSaveImage(pix, "exportimgs/export" + txtname + ".png");
		}
		if (key == 'e') {
			// Secuencia por vista: si estás dentro de un boxgroup la arma ahí.
			boxes.toggleSequenceForCurrentView();
		}

		if (key == 'z') {
            jp_perf::Scope event(boxes.hasCue() ? "event.cue.close" : "event.cue.open");
			// Cue the selected box for the graph on screen; falls back to that
			// graph's active render (works in main and inside any box-group).
			int cueIndex = boxes.getCueEntryIndexForCurrentView();
			cout << "Z PRESSED: groupView=" << boxes.isGroupViewActive()
				 << " cueIndex=" << cueIndex << endl;
			boxes.toggleCueBoxByIndex(cueIndex);
		}
		if (key == 'x') {
			cout << "Trigger CODE " << endl;
			boxes.triggerCodeOnActiveShader();
		}
	}
	/*if (prevKey == OF_KEY_CONTROL && key == 's') {
		cout << "lala" << endl;
	}
	if (key == OF_KEY_CONTROL) {
		cout << "PRESS CONTROL " << endl;
	}
	prevKey = key;*/
}
void ofApp::keycodePressed(ofKeyEventArgs & e) {
    if (jp_text_input::controller().consumed || jp_text_input::controller().focused() || anyFieldFocused() || midiKeymap.textFocused()) return;
    if(pantallaActiva==SHADER_INDEX && reviewPanelOpen && shaderCuratedMode)return;
    if (shaderNameFocused && pantallaActiva==SHADER_INDEX) return;
    if (releasePanelOpen || saveModalActive) return;
    if (pantallaActiva == NODOS && boxes.groupMenuOpen) return;
    if (pantallaActiva == NODOS && !surfaces.modalOpen() && !shaderEditor.wantsKeyCapture()) {
        const int tabKey=e.keycode==GLFW_KEY_F?'f':e.key;
        if(boxes.handleGroupShortcut(tabKey,e.hasModifier(OF_KEY_CONTROL)||e.hasModifier(OF_KEY_SUPER),
            e.hasModifier(OF_KEY_ALT),e.hasModifier(OF_KEY_SHIFT))) return;
    }

	// cout << "KEY : " << e.key << endl;

	// CUANDO APRETAS CONTROL TE TOMA COMO DOS INPUTS EN EL MOMENTO.
	cout << "-------------------------------------" << endl;

	// Forward Ctrl/Cmd editing chords to the shader editor. Keep Ctrl/Cmd+S in
	// this function because it saves the file rather than editing text.
	bool editorShortcutHandled = false;
	if (shaderEditor.wantsKeyCapture()) {
		editorShortcutHandled = shaderEditor.keycodePressed(e);
	}

	// Ctrl+S / Cmd+S -> save the composition. Shift opens the in-app modal.
	//
	// The old test was `e.key == 46 || e.key == 19` with NO modifier check.
	// 19 is Ctrl+S folded to its control code, but 46 is a bare '.', so tapping
	// the period key opened the save dialog. Modifiers were available all along
	// - the copy/paste branch immediately below already reads hasModifier -
	// this branch simply never asked for them.
	const bool ctrlOrCmd = e.hasModifier(OF_KEY_CONTROL) ||
		e.hasModifier(OF_KEY_SUPER);
	const bool saveChord = e.key == 19 ||
		(ctrlOrCmd && (e.key == 's' || e.key == 'S'));
	if (saveChord) {
		// If shader editor is visible, save the shader file instead
		if (shaderEditor.wantsKeyCapture()) {
			shaderEditor.saveCurrentTab();
			return;
		}
		if (e.hasModifier(OF_KEY_SHIFT)) openSaveModal();
		else saveSessionAs();
		return;
	}
	if (editorShortcutHandled) return;

	// Ctrl+D opens the advanced debug panel. In keycodePressed because the
	// legacy callback never sees modifiers, and bare 'd' already toggles the
	// plain readout - without the swallow below one press would do both.
	{
		const bool ctrlOrCmd = e.hasModifier(OF_KEY_CONTROL) ||
			e.hasModifier(OF_KEY_SUPER);
		// OF_KEY_ALT and the folded Ctrl+D character are both 4. Use the
		// physical D key so modifier events cannot open the panel.
		const bool debugChord = ctrlOrCmd && !e.hasModifier(OF_KEY_ALT) &&
			e.keycode == GLFW_KEY_D;
		if (debugChord)
		{
			if (shaderEditor.wantsKeyCapture()) return;
			if (anyFieldFocused() || saveModalActive) return;
			if (boxes.wantsKeyCapture()) return;
			advancedDebug = !advancedDebug;
			// The panel reads the profile snapshot's neighbours, and profiling
			// is what fills them, so opening the panel turns it on.
			if (advancedDebug) isDebug = true;
			boxes.setProfilingEnabled(isDebug);
			return;
		}
	}

	const bool selectAllShortcut =
		ctrlOrCmd &&
		(e.keycode == GLFW_KEY_A || e.key == 'a' || e.key == 'A');
	const bool copyShortcut =
		e.key == 3 ||
		(ctrlOrCmd &&
			(e.keycode == GLFW_KEY_C || e.key == 'c' || e.key == 'C'));
	const bool cutShortcut =
		e.key == 24 ||
		(ctrlOrCmd &&
			(e.keycode == GLFW_KEY_X || e.key == 'x' || e.key == 'X'));
	const bool pasteShortcut =
		e.key == 22 ||
		(ctrlOrCmd &&
			(e.keycode == GLFW_KEY_V || e.key == 'v' || e.key == 'V'));
	const bool duplicateLayerShortcut = ctrlOrCmd &&
		(e.keycode == GLFW_KEY_J || e.key == 'j' || e.key == 'J');
	// Plain Ctrl/Cmd+G only: Ctrl+Shift+G and Ctrl+Alt+G are the GIF and sprite
	// sheet exports, so both modifiers have to be absent.
	const bool groupShortcut = ctrlOrCmd &&
		!e.hasModifier(OF_KEY_SHIFT) && !e.hasModifier(OF_KEY_ALT) &&
		(e.keycode == GLFW_KEY_G || e.key == 'g' || e.key == 'G');
	const bool mergeLayerShortcut = ctrlOrCmd &&
		(e.keycode == GLFW_KEY_E || e.key == 'e' || e.key == 'E');
	const bool exportPngShortcut = ctrlOrCmd && e.hasModifier(OF_KEY_SHIFT) &&
		!e.hasModifier(OF_KEY_ALT) && e.keycode == GLFW_KEY_P;
	const bool exportSequenceShortcut = ctrlOrCmd && e.hasModifier(OF_KEY_ALT) &&
		e.keycode == GLFW_KEY_P;
	const bool exportGifShortcut = ctrlOrCmd && e.hasModifier(OF_KEY_SHIFT) &&
		!e.hasModifier(OF_KEY_ALT) && e.keycode == GLFW_KEY_G;
	// Ctrl+Alt beside Ctrl+Shift, the same pairing the two PNG exports use:
	// Shift is the single image, Alt is the one that covers every frame.
	const bool exportSheetShortcut = ctrlOrCmd && e.hasModifier(OF_KEY_ALT) &&
		e.keycode == GLFW_KEY_G;

	// Undo lives here rather than in keyPressed for the same reason Ctrl+D and
	// Ctrl+S do: the legacy character callback never sees modifiers.
	const bool undoShortcut =
		e.key == 26 ||
		(ctrlOrCmd &&
			(e.keycode == GLFW_KEY_Z || e.key == 'z' || e.key == 'Z'));
	if (undoShortcut && pantallaActiva == NODOS &&
		!shaderEditor.wantsKeyCapture() && !anyFieldFocused() &&
		!saveModalActive) {
		// Shift makes it a redo. Tested BEFORE the clipboard chords so an undo
		// can never be read as something else.
		const bool wantRedo = e.hasModifier(OF_KEY_SHIFT);
		// Innermost surface first. Each returns false when its panel is not the
		// one being edited, so the chord lands on whatever the user is actually
		// looking at; the graph is last and always consumes it.
		if (boxes.quickImageUndoShortcut(wantRedo)) {
			return;
		}
		if (boxes.paintUndoShortcut(wantRedo)) {
			return;
		}
		if (boxes.mappingUndoShortcut(wantRedo)) {
			return;
		}
		if (boxes.graphUndoShortcut(wantRedo)) {
			return;
		}
	}

	if (groupShortcut && pantallaActiva == NODOS &&
		!shaderEditor.wantsKeyCapture() && !anyFieldFocused() &&
		!saveModalActive) {
		boxes.groupSelectedBoxes();
		return;
	}

	if (selectAllShortcut && pantallaActiva == NODOS &&
		!shaderEditor.wantsKeyCapture() && !anyFieldFocused() &&
		!saveModalActive) {
		if (boxes.paintSelectAllShortcut()) return;
	}

	// GLFW reports Ctrl+letter as a normal letter plus a modifier on Linux.
	if (copyShortcut && pantallaActiva == NODOS) {
		if (boxes.paintClipboardShortcut('c')) return;
		boxes.copySelectedBoxes();
		return;
	}

	if (cutShortcut && pantallaActiva == NODOS) {
		if (boxes.paintClipboardShortcut('x')) return;
	}

	if (pasteShortcut && pantallaActiva == NODOS) {
		if (boxes.paintClipboardShortcut('v')) return;
		boxes.pasteBoxes();
		return;
	}

	if (duplicateLayerShortcut && pantallaActiva == NODOS &&
		boxes.paintLayerShortcut('j')) return;
	if (mergeLayerShortcut && pantallaActiva == NODOS &&
		boxes.paintLayerShortcut('e')) return;
	if (exportPngShortcut && pantallaActiva == NODOS &&
		boxes.paintExportShortcut(0)) return;
	if (exportSequenceShortcut && pantallaActiva == NODOS &&
		boxes.paintExportShortcut(1)) return;
	if (exportGifShortcut && pantallaActiva == NODOS &&
		boxes.paintExportShortcut(2)) return;
	if (exportSheetShortcut && pantallaActiva == NODOS &&
		boxes.paintExportShortcut(3)) return;

	// Ctrl+Shift+G ungroups. It sits AFTER the GIF export deliberately: the two
	// share the chord, and paintExportShortcut returns false unless a paint box
	// is actually being edited, so the export wins whenever its panel is open and
	// the chord falls through to here otherwise. Same innermost-surface-first
	// rule the undo chain follows. exportGifShortcut is reused rather than
	// redeclared - it is already exactly Ctrl+Shift+G with Alt excluded.
	if (exportGifShortcut && pantallaActiva == NODOS &&
		!shaderEditor.wantsKeyCapture() && !anyFieldFocused() &&
		!saveModalActive) {
		boxes.ungroupSelectedBoxes();
		return;
	}

	if (prevKey == 12) {
		openloader.startThread();
	}

	prevKey = e.keycode;
}
void ofApp::mouseDragged(int x, int y, int button) {
    if (!saveModalActive && !releasePanelOpen && jp_hand_ui::drag(x,y)) return;
    if (jp_text_input::controller().drag(x,y)) return;
    if(reviewScrollbarDragging){dragReviewScrollbar(y);return;}
    if (toastView.captures()) return;
    if (button == OF_MOUSE_BUTTON_LEFT && (previewInspectorDrag >= 0 || previewInspectorScrollbarDrag)) {
        dragPreviewInspector(x, y); return;
    }
    if (shaderScrollbarDragging && button == OF_MOUSE_BUTTON_LEFT) { dragShaderScrollbar(y); return; }
    if (shaderBrowserPointerButtons.count(button)) return;
    if (releasePanelOpen) return;
	if (pantallaActiva == TUTORIAL && helpIndexScrollbarDragging)
	{
		const HelpLayout L = getHelpLayout();
		if (!L.showIndexScrollbar)
		{
			helpIndexScrollbarDragging = false;
			helpIndexScroll = 0.0f;
			return;
		}
		const float travel = std::max(1.0f,
			L.indexScrollTrack.height - L.indexScrollThumb.height);
		const float thumbY = ofClamp(
			y - helpIndexScrollbarDragOffset,
			L.indexScrollTrack.y, L.indexScrollTrack.y + travel);
		setHelpIndexScroll(
			((thumbY - L.indexScrollTrack.y) / travel) * L.indexMaxScroll, L);
		return;
	}
	if (pantallaActiva == TUTORIAL && helpScrollbarDragging)
	{
		const HelpLayout L = getHelpLayout();
		if (!L.showScrollbar)
		{
			helpScrollbarDragging = false;
			helpScroll = 0.0f;
			return;
		}
		const float travel = std::max(1.0f,
			L.scrollTrack.height - L.scrollThumb.height);
		const float thumbY = ofClamp(
			y - helpScrollbarDragOffset,
			L.scrollTrack.y, L.scrollTrack.y + travel);
		setHelpContentScroll(
			((thumbY - L.scrollTrack.y) / travel) * L.maxScroll, L);
		return;
	}
	midiKeymap.mouseDragged(x, y, button);

	// Forward to shader editor for selection dragging, on its screen only.
	if (pantallaActiva == EDITOR && shaderEditor.isVisible()) {
		shaderEditor.mouseDragged(x, y, button);
	}

	if (pantallaActiva == AUDIO_DEBUG) {
		if (audioDragRow >= 0) {
			applyAudioTuningFromMouse(getAudioScreenLayout(), (float)x);
			return;
		}
		if (audioGateDragging || audioGainDragging) {
			const AudioScreenLayout L = getAudioScreenLayout();
			if (audioGateDragging) {
				jp_audio::setNoiseGate(ofClamp(
					((float)x - L.audioGate.x) / L.audioGate.width,
					0.0f, 1.0f) * 0.25f);
			} else {
				jp_audio::setGain(ofLerp(0.05f, 8.0f, ofClamp(
					((float)x - L.audioGain.x) / L.audioGain.width,
					0.0f, 1.0f)));
			}
			return;
		}
	}
	if (pantallaActiva == OPCIONES) {
		if (transitionDurationDragging) {
			applyTransitionDurationFromMouse((float)x, getSettingsLayout());
			return;
		}
		if (handleLiveOutputSettingsDrag(x, y, button)) {
			return;
		}
	}

	if (pantallaActiva == NODOS) {
		if (boxes.update_quickImageMouseDragged(button)) {
			return;
		}
		if (boxes.update_mappingMouseDragged(button)) {
			return;
		}
		if (boxes.update_paintMouseDragged(button)) {
			return;
		}
		if (boxes.update_cueMouseDragged(button)) {
			return;
		}
		// jp_constants::set_mousePressedPos(ofVec2f(ofGetMouseX(), ofGetMouseY()));
		boxes.update_mouseDragged(button);
	}
}
void ofApp::mousePressed(int x, int y, int button) {
    toastView.layout(toasts, modalFont, ofGetWidth(), ofGetHeight());
    if (!toastBlocked() && jp_text_input::controller().focused() &&
        !toastView.hovered(x,y).empty() && jp_text_input::controller().press(x,y,button)) {
        JPdragobject::notePressOrigin(-10000.f,-10000.f);
        return;
    }
    if (toastView.press(x, y, button, toastBlocked())) {
        JPdragobject::notePressOrigin((float)x, (float)y);
        return;
    }
    if (releasePanelOpen) {
        if (button != OF_MOUSE_BUTTON_LEFT || !releaseViewport.inside(x,y)) return;
        if (releaseCloseButton.inside(x,y) && updates.status().state!=jp::UpdateState::Installing) { releasePanelOpen=false; return; }
        for (int i=0;i<9;++i) if (releaseButtons[i].inside(x,y)) { releaseAction(i); break; }
        return;
    }
    if ((!surfaces.modalOpen() || saveModalActive) && jp_text_input::controller().press(x,y,button)) {
        JPdragobject::notePressOrigin(-10000.f, -10000.f);
        return;
    }
    if (shaderNameFocused && !toastBlocked() && !getPreviewInspectorLayout().name.inside(x,y)) {
        if (!commitShaderName()) return;
    }
	if (!surfaces.modalOpen() && !releasePanelOpen && jp_hand_ui::press(x,y,button)) {JPdragobject::notePressOrigin(-10000,-10000);return;}
	// FIRST, before any early return below: the controls that actuate from
	// inside draw() ask where the press began, and a press swallowed by a modal
	// or a panel still has to be recorded or the next one inherits a stale one.
	JPdragobject::notePressOrigin((float)x, (float)y);
    if (!saveModalActive && pantallaActiva == SHADER_INDEX &&
        (getShaderBrowserLayout().panel.inside(x, y) || getPreviewInspectorLayout().panel.inside(x, y) ||
         (shaderContextMenuOpen && getShaderContextMenuBounds().inside(x, y))))
        shaderBrowserPointerButtons.insert(button);
    if (!saveModalActive && !releasePanelOpen && pantallaActiva == SHADER_INDEX && shaderContextMenuOpen) {
        if (getShaderContextMenuBounds().inside(x, y)) {
            pressShaderContextMenu(x, y, button);
            return;
        }
        closeShaderContextMenu();
        if (button == OF_MOUSE_BUTTON_LEFT) return;
    }
    if (!saveModalActive && !releasePanelOpen && pantallaActiva == SHADER_INDEX &&
        button == OF_MOUSE_BUTTON_LEFT && pressPreviewInspector(x, y)) return;

	// Save modal button clicks — consume before anything else when modal is active
	if (saveModalActive) {
		float w = ofGetWidth();
		float h = ofGetHeight();
		float boxW = 420;
		float boxH = 240;
		float boxX = (w - boxW) * 0.5f;
		float boxY = (h - boxH) * 0.5f;
		float pad = 20;
		float btnY = boxY + boxH - 42;
		float btnH = 28;
		float btnGap = 12;
		float totalBtnsW = boxW - pad * 2;
		float btnW = (totalBtnsW - btnGap * 2) / 3.0f;

		float saveBtnX = boxX + pad;
		float updateBtnX = saveBtnX + btnW + btnGap;
		float cancelBtnX = updateBtnX + btnW + btnGap;

		// SAVE button
		if (x >= saveBtnX && x <= saveBtnX + btnW &&
			y >= btnY && y <= btnY + btnH) {
			confirmSaveModal();
			return;
		}
		// UPDATE button
		if (x >= updateBtnX && x <= updateBtnX + btnW &&
			y >= btnY && y <= btnY + btnH) {
			updateSaveModal();
			return;
		}
		// CANCEL button
		if (x >= cancelBtnX && x <= cancelBtnX + btnW &&
			y >= btnY && y <= btnY + btnH) {
			cancelSaveModal();
			return;
		}
		// Click outside modal box → cancel
		if (x < boxX || x > boxX + boxW || y < boxY || y > boxY + boxH) {
			cancelSaveModal();
			return;
		}
		// A modal has to swallow everything it does not itself handle. Without
		// this, a click inside the box but off a button fell through to the
		// MIDI panel, the top bar and the node canvas - you could drag boxes
		// and switch screens straight through the "modal".
		return;
	}

    if (pantallaActiva == NODOS && !surfaces.modalOpen() && boxes.groupTabsMousePressed(x,y,button)) {
        JPdragobject::notePressOrigin(-10000.f,-10000.f);
        return;
    }

	// Clicking away commits an inline tab rename. It used to have no exit but
	// ENTER/ESC, so a stray click left it open swallowing every key. Clicks on
	// the tab being renamed are left alone so the field stays editable.
	if (boxes.tabRenaming &&
		boxes.getTabAtScreenPos(x, y) != boxes.tabRenameTabIndex) {
		boxes.commitTabRename();
	}

	if (pantallaActiva == MIDI_KEYMAP &&
		midiKeymap.mousePressed(x, y, button)) {
		return;
	}
	if (midiKeymap.captureFunctionClick(x, y, button)) {
		return;
	}

	// Screen tab click handling
	{
		const int tabScreen = getScreenTabAtPos(x, y);
		if (tabScreen == kCuePanelBarItem) {
            jp_perf::Scope event(boxes.hasCue() ? "event.cue.close" : "event.cue.open");
			if (boxes.getCuePreviewBox() != nullptr) {
				boxes.setCueBoxByIndex(-1);
			} else {
				boxes.setCueBoxByIndex(
					boxes.getCueEntryIndexForCurrentView());
			}
			return;
		}
		if (tabScreen == kMappingPanelBarItem) {
			boxes.toggleMappingEdit();
			return;
		}
		if (tabScreen == kFinalStackBarItem) {
			enterScreen(NODOS);
			boxes.toggleQuickImageEditor();
			return;
		}
		if (tabScreen >= 0) {
			// Same entry point the number keys use. This used to be a seventh
			// copy of the switch-screen boilerplate and had already drifted
			// from them.
			enterScreen(tabScreen);
			return;
		}
	}

	// Shader Editor clicks
	if (pantallaActiva == EDITOR && shaderEditor.isVisible()) {
		shaderEditor.mousePressed(x, y, button);
		if (!shaderEditor.isVisible()) {
			closeShaderEditorToMain();
		}
		return;
	}

	if (pantallaActiva == NODOS) {
		if (boxes.update_quickImageMousePressed(button)) {
			return;
		}
		if (boxes.update_mappingMousePressed(button)) {
			return;
		}
		if (boxes.update_paintMousePressed(button)) {
			return;
		}
		if (boxes.update_cueMousePressed(button)) {
			return;
		}
		jp_constants::set_mousePressedPos(ofVec2f(ofGetMouseX(), ofGetMouseY()));
		boxes.update_mousePressed(button);
	}
	if (pantallaActiva == TUTORIAL) {
		// Same layout the draw pass used - not a second copy of the numbers.
		// This was a hardcoded rect at panelY+13 with height 22 against a
		// button drawn at f.y+10 with height 24, so its top 3px was dead.
		const HelpLayout L = getHelpLayout();
		// The index owns its scrollbar and visible item region.
		if (button == OF_MOUSE_BUTTON_LEFT && !L.indexPanel.isEmpty()) {
			if (L.showIndexScrollbar &&
				L.indexScrollThumb.inside((float)x, (float)y)) {
				helpIndexScrollbarDragging = true;
				helpIndexScrollbarDragOffset = y - L.indexScrollThumb.y;
				return;
			}
			if (L.showIndexScrollbar &&
				L.indexScrollTrack.inside((float)x, (float)y)) {
				const float travel = std::max(1.0f,
					L.indexScrollTrack.height - L.indexScrollThumb.height);
				const float t = ofClamp(
					(y - L.indexScrollTrack.y -
						L.indexScrollThumb.height * 0.5f) / travel,
					0.0f, 1.0f);
				setHelpIndexScroll(t * L.indexMaxScroll, L);
				helpIndexScrollbarDragging = true;
				helpIndexScrollbarDragOffset =
					L.indexScrollThumb.height * 0.5f;
				return;
			}
			for (const HelpSection &section : L.sections) {
				if (section.bounds.isEmpty()) continue;
				if (!L.indexViewport.inside((float)x, (float)y)) continue;
				if (!section.bounds.inside((float)x, (float)y)) continue;
				// Land the heading at the top of the view. Clamped, so the last
				// sections - which cannot reach the top - still scroll as far as
				// they go instead of refusing to move.
				setHelpContentScroll(section.y, L);
				helpScrollbarDragging = false;
				return;
			}
		}
		if (button == OF_MOUSE_BUTTON_LEFT &&
			L.langBtn.inside((float)x, (float)y)) {
			setHelpLanguage(language == 0 ? 1 : 0);
			return;
		}
		if (button == OF_MOUSE_BUTTON_LEFT && L.showScrollbar &&
			L.scrollThumb.inside((float)x, (float)y)) {
			helpScrollbarDragging = true;
			helpScrollbarDragOffset = y - L.scrollThumb.y;
			return;
		}
		// Click anywhere on the scrollbar track jumps there.
		if (button == OF_MOUSE_BUTTON_LEFT && L.showScrollbar &&
			L.scrollTrack.inside((float)x, (float)y)) {
			const float t = ofClamp(
				(y - L.scrollTrack.y - L.scrollThumb.height * 0.5f) /
				std::max(1.0f, L.scrollTrack.height - L.scrollThumb.height),
				0.0f, 1.0f);
			setHelpContentScroll(t * L.maxScroll, L);
			helpScrollbarDragging = true;
			helpScrollbarDragOffset = L.scrollThumb.height * 0.5f;
			return;
		}
	}
	if (pantallaActiva == AUDIO_DEBUG) {
		if (handleAudioScreenClick(x, y, button)) return;
	}
	if (pantallaActiva == OPCIONES) {
		if (handleTransitionSettingsClick(x, y, button)) {
			return;
		}
		if (handleLiveOutputSettingsClick(x, y, button)) {
			return;
		}
		// Same layout the draw pass used - not a second copy of the numbers.
		const SettingsLayout L = getSettingsLayout();
		const float fieldX = L.fields[0].x;
		const float fieldW = L.fields[0].width;
		const float rowH = L.rowH;
		const float actionBtnW = L.autoTapButton.width;

		// Check if clicked inside any text field
		focusedOptionsField = -1;
		for (int i = 0; i < FIELD_OSC_IP_OUT; i++) {
			const float rowY = L.fields[i].y;
			if (x >= fieldX && x <= fieldX + fieldW &&
				y >= rowY && y <= rowY + rowH) {
				focusedOptionsField = i;
				optionsFieldCursor = optionsFieldText[i].size();
				return;
			}
			// AUTOTAP button next to BPM field
			if (i == FIELD_BPM) {
				float tapX = fieldX + fieldW + 10;
				if (x >= tapX && x <= tapX + actionBtnW &&
					y >= rowY && y <= rowY + rowH) {
					autoTap();
					return;
				}
			}
		}

		// Check toggle buttons
		int toggleRow = FIELD_OSC_IP_OUT;

#ifdef SPOUT
		{
			const float rowY = L.spoutToggle.y;
			if (x >= fieldX && x <= fieldX + actionBtnW &&
				y >= rowY && y <= rowY + rowH) {
				spoutActive = !spoutActive;
				return;
			}
		}
		toggleRow++;
#endif

#ifdef NDI
		{
			const float rowY = L.ndiToggle.y;
			if (x >= fieldX && x <= fieldX + actionBtnW &&
				y >= rowY && y <= rowY + rowH) {
				ndiActive = !ndiActive;
				return;
			}
		}
		toggleRow++;
#endif

		// Check OSC IP Out text field
		{
			const float rowY = L.fields[FIELD_OSC_IP_OUT].y;
			// Click on text field area
			if (x >= fieldX && x <= fieldX + fieldW &&
				y >= rowY && y <= rowY + rowH) {
				focusedOptionsField = FIELD_OSC_IP_OUT;
				optionsFieldCursor = optionsFieldText[FIELD_OSC_IP_OUT].size();
				return;
			}
		}
		toggleRow++;

		// Check Default Compo text field + BROWSE button
		{
			const float rowY = L.fields[FIELD_DEFAULT_COMPO].y;
			// Click on text field area
			if (x >= fieldX && x <= fieldX + fieldW &&
				y >= rowY && y <= rowY + rowH) {
				focusedOptionsField = FIELD_DEFAULT_COMPO;
				optionsFieldCursor = optionsFieldText[FIELD_DEFAULT_COMPO].size();
				return;
			}
			// Click on BROWSE button
			float browseX = fieldX + fieldW + 10;
			if (x >= browseX && x <= browseX + actionBtnW &&
				y >= rowY && y <= rowY + rowH) {
				// Launch system file dialog to select the XML
				ofFileDialogResult result = ofSystemLoadDialog("Select default composition XML", false);
                toastLastUpdate = ofGetElapsedTimef();
				if (result.bSuccess) {
					string path = result.getPath();
					optionsFieldText[FIELD_DEFAULT_COMPO] = path;
					defaultCompoPath = path;
					cout << "Default compo selected: " << path << endl;
				}
				return;
			}
		}
		toggleRow++;

		// Skip "Active Compo" row (read-only, not clickable)
		toggleRow++;

		// Check Save button
		{
			const float rowY = L.saveButton.y;
			float saveX = fieldX;
			if (x >= saveX && x <= saveX + fieldW &&
				y >= rowY && y <= rowY + rowH) {
                const bool saved = saveSettings();
                publishToast("settings", saved ? jp::ToastState::Success : jp::ToastState::Error,
                    saved ? (language == 0 ? "Settings saved." : "Ajustes guardados.") :
                    (language == 0 ? "Could not save settings. Check folder permissions and free space." :
                    "No se pudieron guardar los ajustes. Revisá los permisos y el espacio disponible."));
				return;
			}
		}
	}
	if (pantallaActiva == SHADER_INDEX && button == OF_MOUSE_BUTTON_RIGHT) {
		const ShaderBrowserLayout layout = getShaderBrowserLayout();
		if (!layout.panel.inside(x, y)) return;
		for (size_t i = 0; i < layout.folderTabs.size(); ++i) {
			if (!layout.folderTabs[i].inside(x, y)) continue;
			const int index = layout.folderTabIndices[i];
			if (index > 0 && shaderFolders[index - 1].isCustomFolder) {
				openShaderContextMenu("", (float)x, (float)y, shaderFolders[index - 1].customFolderId);
			}
			return;
		}
		for (const ShaderBrowserRow &row : getVisibleShaderBrowserRows(layout)) {
			if (!layout.list.inside(x, y) || !row.bounds.inside(x, y)) continue;
			if (row.folderHeader) {
				if (shaderFolders[row.folderIndex].isCustomFolder) {
					openShaderContextMenu("", (float)x, (float)y, shaderFolders[row.folderIndex].customFolderId);
				}
				return;
			}
			selectShaderForPreview(row.folderIndex, row.shaderIndex);
			openShaderContextMenu(shaderFolders[row.folderIndex].shaders[row.shaderIndex].path, (float)x, (float)y);
			return;
		}
		return;
	}
	if (pantallaActiva == SHADER_INDEX && button == 0) {
		const ShaderBrowserLayout layout = getShaderBrowserLayout();
		if (!layout.panel.inside(x, y)) return;
		shaderSearchFocused = layout.search.inside(x, y);
        if (shaderCuratedMode) for (int i=0;i<6;++i) if(layout.reviewFilters[i].inside(x,y)) {
            shaderReviewFilter=i;shaderScroll=0;
            if (!getSelectedShaderPath().empty() && !matchesShaderReviewFilter(shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex])) {
                selectedShaderFolder=-1;selectedShaderIndex=-1;previewPreset.reset();previewShaderLoaded=false;previewShaderPath.clear();
            }
            return;
        }

        if(layout.folderPrev.inside(x,y)){shaderFolderTabPage=std::max(0,shaderFolderTabPage-3);return;}
        if(layout.folderNext.inside(x,y)){if(layout.folderNextIndex<=int(shaderFolders.size()))shaderFolderTabPage=layout.folderNextIndex;return;}
        for(size_t i=0;i<layout.folderTabs.size();++i) if(layout.folderTabs[i].inside(x,y)) {
            const int index=layout.folderTabIndices[i];
            shaderFolderTab=index==0?string():shaderFolders[index-1].path;shaderScroll=0;
            if (!getSelectedShaderPath().empty() && !shaderFolderTab.empty() && shaderFolders[selectedShaderFolder].path!=shaderFolderTab) {
                selectedShaderFolder=-1;selectedShaderIndex=-1;previewPreset.reset();previewShaderLoaded=false;previewShaderPath.clear();
            }
            return;
        }
        const auto thumb = getShaderScrollbarThumb(layout);
        if (layout.scrollbar.inside(x, y) && thumb.height > 0.0f) {
            shaderScrollbarDragging = true;
            shaderScrollbarGrab = thumb.inside(x, y) ? y - thumb.y : thumb.height * 0.5f;
            dragShaderScrollbar(y);
            return;
        }


		if (layout.jseButton.inside(x, y)) {
			startJpshadereditorSync(false);
			return;
		}
		if (layout.favoritesModeButton.inside(x, y)) {
			toggleFavoritesDisplayMode();
			return;
		}
		if (!shaderSearchText.empty() && layout.searchClear.inside(x, y)) {
			clearShaderSearch();
			return;
		}
		if (layout.search.inside(x, y)) {
			const string searchLabel = language == 0 ? "Search:" : "Buscar:";
			const float textX = layout.search.x + 7.0f +
				font_p.stringWidth(searchLabel) + 5.0f;
			const float textMaxW = std::max(1.0f, layout.searchClear.x - 5.0f - textX);
			shaderSearchCursor = ofClamp(shaderSearchCursor, 0, (int)shaderSearchText.size());
			const jp_textfield::Window window = jp_textfield::visibleWindow(
				font_p, shaderSearchText, shaderSearchCursor, textMaxW);
			const string displayText =
				shaderSearchText.substr(window.start, window.end - window.start);
			shaderSearchCursor = ofClamp(window.start +
				jp_textfield::cursorFromX(font_p, displayText, textX, (float)x),
				0, (int)shaderSearchText.size());
			return;
		}

		if (!getSelectedShaderPath().empty()) {
			const string selectedPath = getSelectedShaderPath();
			const string selectedName =
				shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex].name;
			if (layout.loadButton.inside(x, y)) {
				loadSelectedShaderBox();
				return;
			}
			if (layout.bindButton.inside(x, y)) {
                if (selectedShaderLoadPath().empty() || !shaderFolders[selectedShaderFolder].shaders[selectedShaderIndex].metadata.groupPath.empty()) return;
				if (importBindWaiting || midiKeymap.isLearning()) {
					midiKeymap.cancelInlineLearn();
					importBindWaiting = false;
				} else {
					midiKeymap.beginAddShaderLearn(selectedName);
					importBindWaiting = true;
				}
				return;
			}
			if (layout.editButton.inside(x, y)) {
				shaderEditor.openShader(selectedPath, selectedName);
				return;
			}
		}

		for (const ShaderBrowserRow &row : getVisibleShaderBrowserRows(layout)) {
			if (!layout.list.inside(x, y) || !row.bounds.inside(x, y)) continue;
			if (row.folderHeader) {
				selectedShaderFolder = row.folderIndex;
				selectedShaderIndex = -1;
				if (shaderSearchText.empty()) {
					ShaderFolder &folder = shaderFolders[row.folderIndex];
					folder.expanded = !folder.expanded;
					if (folder.isFavorites) favoritesFolderExpanded = folder.expanded;
					if (folder.isCustomFolder) customFolderExpanded[folder.customFolderId] = folder.expanded;
					clampShaderScroll(layout);
				}
				return;
			}

			const float starCx =
				row.bounds.x + SHADER_ROW_INDENT + SHADER_STAR_OFFSET;
			if (x >= starCx - SHADER_STAR_HIT_HALF_WIDTH &&
				x <= starCx + SHADER_STAR_HIT_HALF_WIDTH) {
				toggleFavorite(shaderFolders[row.folderIndex].shaders[row.shaderIndex].path);
				clampShaderScroll(layout);
				return;
			}

			const float now = ofGetElapsedTimef();
			const bool doubleClick =
				lastShaderClickFolder == row.folderIndex &&
				lastShaderClickIndex == row.shaderIndex &&
				now - lastShaderClickTime < 0.35f;
			selectShaderForPreview(row.folderIndex, row.shaderIndex);
			if (doubleClick) {
				loadSelectedShaderBox();
				lastShaderClickTime = -1.0f;
			} else {
				lastShaderClickTime = now;
				lastShaderClickFolder = row.folderIndex;
				lastShaderClickIndex = row.shaderIndex;
			}
			return;
		}
	}
}
void ofApp::windowResized(int w, int h) {
    if (previewInspectorDrag >= 0) saveCuratedPreview();
    previewInspectorDrag = -1;
    previewInspectorScrollbarDrag = false;
    shaderScrollbarDragging = false;
    clampShaderScroll(getShaderBrowserLayout());

	// El resize lo hace solo para mover la interfaz. Los tamaos de render se mantienen igual
	boxes.update_resized(ofGetWidth(), ofGetHeight());
	clampSettingsScroll();
	clampAudioScreenScroll();
	helpScrollbarDragging = false;
	helpIndexScrollbarDragging = false;
	helpIndexFollowPending = true;
	helpCacheLang = -1;
	// InitGLtexture(sendertexture, ofGetWidth(), ofGetHeight()); //!?!??!!?
	//	boxes.update_resized(jp_constants::renderWidth, jp_constants::renderHeight);
}
void ofApp::keyReleased(int key) { }
void ofApp::mouseMoved(int x, int y) {
	hoveredShaderFolder = -1;
	hoveredShaderIndex = -1;
	if (pantallaActiva != SHADER_INDEX) return;

	const ShaderBrowserLayout layout = getShaderBrowserLayout();
	for (const ShaderBrowserRow &row : getVisibleShaderBrowserRows(layout)) {
		if (row.bounds.inside(x, y)) {
			hoveredShaderFolder = row.folderIndex;
			hoveredShaderIndex = row.shaderIndex;
			break;
		}
	}
}
void ofApp::mouseReleased(int x, int y, int button) {
    if (jp_hand_ui::release()) return;
    if (jp_text_input::controller().release(button)) return;
    reviewScrollbarDragging=false;
    if (toastView.release(x, y, button, toastBlocked(), toasts)) {
        JPdragobject::clearPressOrigin();
        dispatchToastActions();
        return;
    }
    if (button == OF_MOUSE_BUTTON_LEFT) {
        if (previewInspectorDrag >= 0) saveCuratedPreview();
        previewInspectorDrag = -1;
        previewInspectorScrollbarDrag = false;
    }
    if (button == OF_MOUSE_BUTTON_LEFT) shaderScrollbarDragging = false;
	JPdragobject::clearPressOrigin();
    if (shaderBrowserPointerButtons.erase(button)) return;
	if (audioDragRow >= 0) {
		// Ungated on the screen on purpose: a drag that started here has to be
		// let go even if something else switched screen mid-gesture.
		audioDragRow = audioDragCol = -1;
		saveSettings();
	}
	if (transitionDurationDragging) {
		transitionDurationDragging = false;
		saveSettings();
	}
	if (audioGateDragging) {
		audioGateDragging = false;
		saveSettings();
	}
	if (audioGainDragging) {
		audioGainDragging = false;
		saveSettings();
	}
	if (helpScrollbarDragging || helpIndexScrollbarDragging)
	{
		helpScrollbarDragging = false;
		helpIndexScrollbarDragging = false;
		return;
	}
	midiKeymap.mouseReleased(x, y, button);
	// Gate on the screen that owns the drag. This ran everywhere, so a drag
	// started on the node canvas still completed - and still wrote settings -
	// after the user had switched to HELP or SETTINGS mid-gesture.
	if (pantallaActiva == OPCIONES && handleLiveOutputSettingsRelease(x, y, button)) {
		return;
	}
	if (pantallaActiva == NODOS) {
		if (boxes.update_quickImageMouseReleased(button)) {
			saveSettings();
			return;
		}
		if (boxes.update_paintMouseReleased(button)) {
			saveSettings();
			return;
		}
		if (boxes.update_mappingMouseReleased(button)) {
			saveSettings();
			return;
		}
		if (boxes.update_cueMouseReleased(button)) {
			saveSettings();
			return;
		}
	}
	boxes.update_mouseReleased(button);
	if (button == 0) {
		// mouseButton_left = false;
	}
}

void ofApp::touchDown(ofTouchEventArgs &touch) {
	// Paint is single-pointer by design. The primary touch follows the same
	// interaction path as the mouse while preserving pressure for brush width.
	if (touch.id != 0) return;
	boxes.setPaintPointerOverride(touch.x, touch.y, true);
	boxes.setPaintInputPressure(touch.pressure);
	mousePressed((int)touch.x, (int)touch.y, OF_MOUSE_BUTTON_LEFT);
}

void ofApp::touchMoved(ofTouchEventArgs &touch) {
	if (touch.id != 0) return;
	boxes.setPaintPointerOverride(touch.x, touch.y, true);
	boxes.setPaintInputPressure(touch.pressure);
	mouseDragged((int)touch.x, (int)touch.y, OF_MOUSE_BUTTON_LEFT);
}

void ofApp::touchUp(ofTouchEventArgs &touch) {
	if (touch.id != 0) return;
	boxes.setPaintPointerOverride(touch.x, touch.y, true);
	boxes.setPaintInputPressure(touch.pressure);
	mouseReleased((int)touch.x, (int)touch.y, OF_MOUSE_BUTTON_LEFT);
	boxes.setPaintInputPressure(1.0f);
	boxes.setPaintPointerOverride(touch.x, touch.y, false);
}

void ofApp::mouseScrolled(int x, int y, float scrollX, float scrollY) {
    if(jp_hand_ui::contains(x,y)&&!surfaces.modalOpen()) return;
    if (pantallaActiva == NODOS && !releasePanelOpen && !surfaces.modalOpen() && boxes.groupMenuOpen) {
        boxes.groupMenuScroll(scrollY != 0 ? scrollY : -scrollX); return;
    }
    if (jp_text_input::controller().gesture()) return;
    if (!toastBlocked() && jp_text_input::controller().focused() && !jp_text_input::controller().finish()) return;
    if (audioMenuOpen && getAudioMenuBounds().inside(x, y)) {
        const int visible = int((getAudioMenuBounds().height - 4) / 24);
        const int maximum = std::max(0, int(jp_audio::getSourceDeviceIndices().size()) + 1 - visible);
        audioMenuScroll = ofClamp(audioMenuScroll + (scrollY > 0 ? -1 : scrollY < 0 ? 1 : 0), 0, maximum);
        return;
    }
    if(reviewPanelOpen && shaderCuratedMode && pantallaActiva==SHADER_INDEX && !toastBlocked() && getReviewLayout().panel.inside(x,y)){reviewScroll=std::max(0.f,reviewScroll-scrollY*40);return;}
    if (toastView.captures() || !toastView.hovered(x, y).empty()) return;
    if (releasePanelOpen) { releaseScroll -= scrollY*28.0f; return; }
	if (midiKeymap.mouseScrolled(x, y, scrollX, scrollY)) {
		return;
	}
	// Forward to the shader editor only while its screen is actually showing.
	if (pantallaActiva == EDITOR && shaderEditor.isVisible()) {
		shaderEditor.mouseScrolled(x, y, scrollX, scrollY);
		return;
	}
	if (pantallaActiva == TUTORIAL) {
		// Clamp against the layout's own measurement rather than numbers the
		// last draw pass happened to leave behind.
		const HelpLayout L = getHelpLayout();
		if (L.showIndexScrollbar &&
			L.indexPanel.inside((float)x, (float)y))
		{
			setHelpIndexScroll(helpIndexScroll - scrollY * 48.0f, L);
		}
		else
		{
			setHelpContentScroll(helpScroll - scrollY * 34.0f, L);
		}
		return;
	}
	if (pantallaActiva == MIDI_KEYMAP) {
		midiKeymap.mouseScrolled(x, y, scrollX, scrollY);
		return;
	}
	if (pantallaActiva == SHADER_INDEX) {
		if (shaderContextMenuOpen && getShaderContextMenuBounds().inside(x, y)) {
			const auto menuLayout = buildShaderContextMenuLayout(this);
			shaderContextMenuScroll = ofClamp(shaderContextMenuScroll - scrollY * 36.0f, 0.0f, menuLayout.maxScroll);
			return;
		}
        const auto inspector = getPreviewInspectorLayout();
        if (inspector.panel.width > 0 && inspector.panel.inside(x, y)) {
            const float maximum = std::max(0.0f, previewInspectorRows() * 30.0f - inspector.body.height);
            previewInspectorScroll = ofClamp(previewInspectorScroll - scrollY * 45.0f, 0.0f, maximum);
            return;
        }
		const ShaderBrowserLayout layout = getShaderBrowserLayout();
		if (layout.list.inside(x, y) || layout.scrollbar.inside(x, y)) {
			shaderScroll -= scrollY * 52.0f;
			clampShaderScroll(layout);
		}
		return;
	}
	if (pantallaActiva == OPCIONES)
	{
		const LiveOutputSettingsLayout layout =
			getLiveOutputSettingsLayout();
		if (liveOutputMenu != LIVE_OUTPUT_MENU_NONE &&
			(layout.popup.inside(x, y) ||
			 layout.sourceButton.inside(x, y) ||
			 layout.monitorButton.inside(x, y)))
		{
			const int optionCount =
				liveOutputMenu == LIVE_OUTPUT_MENU_SOURCE ?
					(int)getLiveOutputSourceOptions().size() :
					(int)liveOutputMonitors.size() + 1;
			liveOutputMenuScroll = ofClamp(
				liveOutputMenuScroll - (int)scrollY,
				0, std::max(0, optionCount - 8));
			return;
		}
		if (layout.list.inside(x, y))
		{
			const int visibleRows = std::max(
				1, (int)(layout.list.height / 31.0f));
			liveOutputListScroll = ofClamp(
				liveOutputListScroll - (int)scrollY,
				0, std::max(0,
					(int)liveOutputs.size() - visibleRows));
			return;
		}
		settingsScroll -= scrollY * 36.0f;
		clampSettingsScroll();
		return;
	}
	if (pantallaActiva == AUDIO_DEBUG) {
		audioScreenScroll -= scrollY * 36.0f;
		clampAudioScreenScroll();
		return;
	}
	if (pantallaActiva == NODOS) {
		boxes.mouseScrolled(x, y, scrollX, scrollY);
	}
}
void ofApp::mouseEntered(int x, int y) { }
void ofApp::mouseExited(int x, int y) { }
void ofApp::gotMessage(ofMessage msg) { }
void ofApp::dragEvent(ofDragInfo dragInfo) {
	if (dragInfo.files.empty()) return;

	// ESTO TIENE QUE COINCIDIR CON LOS TAMA�OS DE LAS CAJAS QUE ACTUALMENTE ESTA EN 80x80
	float sepx = 80 * 1.4;
	float sepy = 80 * 1.6;

	ofVec2f dropPosition = boxes.screenToCanvas(ofVec2f(dragInfo.position.x, dragInfo.position.y));
	ofVec2f dropSpacing = boxes.screenDeltaToCanvas(ofVec2f(sepx, sepy));
	float xx = dropPosition.x;
	float yy = dropPosition.y;

	int indexx = 0;
	int indexy = 0;
	for (int i = 0; i < dragInfo.files.size(); i++) {
		string path = dragInfo.files[i].string();
		if (dragInfo.files.size() > 1) {

			if (indexx >= ceil(sqrt(dragInfo.files.size()))) {
				indexx = 0;
				xx = dropPosition.x;
				yy += dropSpacing.y;
			}
			indexx++;
		}
		// A drop is an explicit file selection. Never redirect it to a profile
		// copy, or trim arbitrary parent names containing "data".
		path = std::filesystem::absolute(dragInfo.files[i]).lexically_normal().string();
		const bool composition = ofToLower(ofFilePath::getFileExt(path)) == "xml";
		if (composition && !loadAspreset) {
			queueSessionLoad(path);
		} else {
			if (composition && !boxes.validateGroupFile(path, &boxes.lastLoadErrorDetail)) {
				const string failedFile = boxes.lastLoadErrorDetail.empty() ?
					ofFilePath::getFileName(path) : ofFilePath::getFileName(boxes.lastLoadErrorDetail);
				publishToast("import-group-error", jp::ToastState::Error,
					failedFile + (language == 0 ? ": could not import group " : ": no se pudo importar el grupo ") +
					ofFilePath::getFileName(path) + ".");
				continue;
			}
			boxes.addBox(path, xx, yy);
		}

		xx += dropSpacing.x;
	}
}

void ofApp::loadSettings() {
	const auto settingsPath = jp::preferencePath("settings.xml");
	refreshLiveOutputMonitors();
	if (!ofFile(settingsPath).exists())
	{
		initializeDefaultLiveOutput();
		return;
	}

	ofXml xml;
	if (!xml.load(settingsPath))
	{
		initializeDefaultLiveOutput();
		return;
	}

	auto settings = xml.getChild("settings");
	if (!settings)
	{
		initializeDefaultLiveOutput();
		return;
	}
	auto intValue = [](const ofXml &parent, const string &name, int fallback) {
		auto child = parent.getChild(name);
		return child ? child.getIntValue() : fallback;
	};
	auto boolValue = [](const ofXml &parent, const string &name, bool fallback) {
		auto child = parent.getChild(name);
		return child ? child.getBoolValue() : fallback;
	};
	auto stringValue = [](const ofXml &parent, const string &name,
		const string &fallback) {
		auto child = parent.getChild(name);
		return child ? child.getValue() : fallback;
	};
	auto floatValue = [](const ofXml &parent, const string &name,
		double fallback) {
		auto child = parent.getChild(name);
		if (!child) return fallback;
		const double value = child.getDoubleValue();
		// A hand edited or truncated file must not hand a NaN to the crop
		// maths, where it would reach a division and emit NaN vertices.
		return std::isfinite(value) ? value : fallback;
	};

	auto languageaux = settings.getChild("language");
	if (languageaux)
	{
		setHelpLanguage(languageaux.getIntValue());
	}
	auto renderwidthaux = settings.getChild("renderwidth");
	auto renderheightaux = settings.getChild("renderheight");
	auto windowx = settings.getChild("window_x");
	auto windowy = settings.getChild("window_y");
	auto windowwidth = settings.getChild("window_width");
	auto windowheight = settings.getChild("window_height");
	auto windowopen = settings.getChild("window_open");
	auto window_fullscreenaux = settings.getChild("window_fullscreen");
#ifdef SPOUT
	auto spouton = settings.getChild("spouton");
#endif
	auto oscportin = settings.getChild("osc_port_in");
	auto oscportout = settings.getChild("osc_port_out");
	auto oscipout = settings.getChild("osc_ip_out");
	auto oscout1 = settings.getChild("oscout_mode1");
	auto oscout2 = settings.getChild("oscout_mode2");
	auto durationgallery = settings.getChild("durationgallery");
	auto transitionDuration = settings.getChild("transitionduration");
	auto transitionTypeNode = settings.getChild("transitiontype");
	auto defaultCompoChild = settings.getChild("defaultcompo");
	auto cuePanelX = settings.getChild("cue_panel_x");
	auto cuePanelY = settings.getChild("cue_panel_y");
	auto cuePanelW = settings.getChild("cue_panel_w");
	auto cuePanelH = settings.getChild("cue_panel_h");
	auto mappingPanelX = settings.getChild("mapping_panel_x");
	auto mappingPanelY = settings.getChild("mapping_panel_y");
	auto mappingPanelW = settings.getChild("mapping_panel_w");
	auto mappingPanelH = settings.getChild("mapping_panel_h");
	auto favoritesDisplayModeChild = settings.getChild("favorites_display_mode");
	auto wallModeChild = settings.getChild("wall_mode");
	wallMode = (wallModeChild && wallModeChild.getValue() == "spatial") ?
		WALL_MODE_SPATIAL : WALL_MODE_FREEFORM;

	const int graphWidth = renderwidthaux ?
		renderwidthaux.getIntValue() : jp_constants::renderWidth;
	const int graphHeight = renderheightaux ?
		renderheightaux.getIntValue() : jp_constants::renderHeight;
	const int legacyWidth = windowwidth ?
		windowwidth.getIntValue() : 1280;
	const int legacyHeight = windowheight ?
		windowheight.getIntValue() : 720;
	jp_constants::init(graphWidth, graphHeight, legacyWidth, legacyHeight);
	boxes.setDurationGalleryMs(durationgallery ?
		durationgallery.getFloatValue() : boxes.getDurationGalleryMs());
	// Absent in settings written before transitions were configurable; the
	// TransitionSR default (1500ms) then stands.
	if (transitionDuration)
		boxes.setTransitionDurationMs(transitionDuration.getFloatValue());
	if (transitionTypeNode)
		boxes.setTransitionType(transitionTypeNode.getIntValue());
    if(auto tx=settings.getChild("transitions")) {
        auto &tc=TransitionSR::preferences();
        tc.beats=tx.getAttribute("beats").getBoolValue();
        tc.start=jp_transition::Start(ofClamp(tx.getAttribute("start").getIntValue(),0,2));
        tc.quality=jp_transition::Quality(ofClamp(tx.getAttribute("quality").getIntValue(),0,3));
        tc.direction=ofClamp(tx.getAttribute("direction").getIntValue(),0,3);
        tc.centerX=ofClamp(tx.getAttribute("centerX").getFloatValue(),0.f,1.f);
        tc.centerY=ofClamp(tx.getAttribute("centerY").getFloatValue(),0.f,1.f);
        tc.softness=ofClamp(tx.getAttribute("softness").getFloatValue(),0.f,1.f);
        tc.plasmaScale=ofClamp(tx.getAttribute("scale").getFloatValue(),.25f,24.f);
        tc.intensity=ofClamp(tx.getAttribute("intensity").getFloatValue(),0.f,1.f);
        for(auto e:tx.getChildren("effect")) {
            int i=e.getAttribute("id").getIntValue();
            if(i>=0 && i<jp_transition::EffectCount) {tc.favorites[i]=e.getAttribute("favorite").getBoolValue();tc.randomEnabled[i]=e.getAttribute("random").getBoolValue();}
        }
    }
	if (cuePanelX && cuePanelY && cuePanelW && cuePanelH) {
		boxes.setCuePanelLayout(
			24.0f, // siempre izquierda
			ofGetHeight() - cuePanelH.getFloatValue() - 24.0f, // siempre abajo
			cuePanelW.getFloatValue(),
			cuePanelH.getFloatValue());
	}
	if (mappingPanelX && mappingPanelY && mappingPanelW && mappingPanelH) {
		boxes.setMappingPanelLayout(
			mappingPanelX.getFloatValue(),
			mappingPanelY.getFloatValue(),
			mappingPanelW.getFloatValue(),
			mappingPanelH.getFloatValue());
	}

#ifdef SPOUT
	if (spouton) spoutActive = spouton.getBoolValue();
#endif
#ifdef NDI
	{
		auto ndion = settings.getChild("ndion");
		if (ndion) ndiActive = ndion.getBoolValue();
	}
#endif
	if (oscout1) oscout_mode1 = oscout1.getBoolValue();
	if (oscout2) oscout_mode2 = oscout2.getBoolValue();

	if (defaultCompoChild) {
		defaultCompoPath = defaultCompoChild.getValue();
		cout << "defaultcompo: " << defaultCompoPath << endl;
	}
	if (favoritesDisplayModeChild) {
		favoritesDisplayMode = favoritesDisplayModeChild.getIntValue() == FAVORITES_IN_FOLDERS ?
			FAVORITES_IN_FOLDERS : FAVORITES_TOP;
	}

	receiver.setup(oscportin ? oscportin.getIntValue() : PORT);
	sender.setup(oscipout ? oscipout.getValue() : "127.0.0.1",
		oscportout ? oscportout.getIntValue() : 0);
	{
		// Audio: stored here only; jp_audio::setup() runs after loadSettings and
	// applies them when it opens the stream.
	jp_audio::setEnabled(boolValue(settings, "audio_enabled", true));
	jp_audio::setDevice(stringValue(settings, "audio_device", ""));
	jp_audio::setGain(floatValue(settings, "audio_gain", 1.0f));
	jp_audio::setAutoGain(boolValue(settings, "audio_auto_gain", true));
	jp_audio::setChannelMode(intValue(settings, "audio_channel_mode", jp_audio::CHANNEL_MIX));
	jp_audio::setNoiseGate(floatValue(settings, "audio_noise_gate", 0.015f));
	jp_audio::setShaderDiv(intValue(settings, "audio_shader_div", 0));
	// Per-source tuning. Nested and keyed by NAME, like live_outputs, so a row
	// reordered or appended in the enum cannot silently take another row's
	// numbers - and so `audio_low_gain` never sits one line from `audio_gain`,
	// which is the INPUT gain and a different thing entirely.
	//
	// Absent node, unknown name or missing field all fall back to the identity,
	// i.e. exactly today's behaviour on an older settings file.
	if (auto tuningNode = settings.getChild("audio_tuning"))
	{
		for (auto sourceNode : tuningNode.getChildren("source"))
		{
			const string name = stringValue(sourceNode, "name", "");
			for (int i = 0; i < jp_audio_internal::TunedSources; ++i)
			{
				if (name != jp_audio::tunedSourceLabel(i)) continue;
				jp_audio_internal::SourceTuning tuning;
				tuning.threshold = floatValue(sourceNode, "threshold", 0.0f);
				tuning.gain = floatValue(sourceNode, "gain", 1.0f);
				tuning.add = floatValue(sourceNode, "add", 0.0f);
				tuning.smoothMs = floatValue(sourceNode, "smooth_ms", 0.0f);
				jp_audio::setTuning(i, tuning);
				break;
			}
		}
		for (auto onsetNode : tuningNode.getChildren("onset"))
		{
			const string name = stringValue(onsetNode, "name", "");
			const int index = name == "kick" ? jp_audio_internal::ONSET_KICK :
				(name == "snare" ? jp_audio_internal::ONSET_SNARE : -1);
			if (index < 0) continue;
			jp_audio::setOnsetSensitivity(index, floatValue(onsetNode,
				"sensitivity", jp_audio::getOnsetSensitivity(index)));
			jp_audio::setOnsetRefractory(index, floatValue(onsetNode,
				"refractory_sec", jp_audio::getOnsetRefractory(index)));
		}
	}

	auto bpmaux = settings.getChild("bpm");
		if (bpmaux) jp_constants::setBpm((float)bpmaux.getIntValue());
	}
	liveOutputs.clear();
	nextLiveOutputId = 1;
	auto liveOutputsNode = settings.getChild("live_outputs");
	if (liveOutputsNode)
	{
		for (auto &outputNode : liveOutputsNode.getChildren("output"))
		{
			LiveOutputRuntime output;
			output.config.id = stringValue(outputNode, "id", "");
			if (output.config.id.empty())
			{
				output.config.id = makeLiveOutputId();
			}
			output.config.enabled = boolValue(outputNode, "enabled", false);
			const string sourceMode = stringValue(
				outputNode, "source_mode", "main_active");
			output.config.sourceMode = sourceMode == "fixed_box" ?
				LIVE_OUTPUT_FIXED_BOX : LIVE_OUTPUT_MAIN_ACTIVE;
			output.config.sourceBox = stringValue(
				outputNode, "source_box", "");
			// Absent in settings written before uids existed; resolveLiveOutputSource
			// then falls back to the name above and adopts the uid on the way.
			output.config.sourceUid = stringValue(
				outputNode, "source_uid", "");
			output.config.monitorName = stringValue(
				outputNode, "monitor_name", "");
			output.config.monitorIndex = intValue(
				outputNode, "monitor_index", 0);
			output.config.width = ofClamp(
				intValue(outputNode, "width", 1280), 64, 16384);
			output.config.height = ofClamp(
				intValue(outputNode, "height", 720), 64, 16384);
			output.config.x = intValue(outputNode, "x", 0);
			output.config.y = intValue(outputNode, "y", 0);
			output.config.hasPosition = boolValue(
				outputNode, "has_position", true);
			output.config.fullscreen = boolValue(
				outputNode, "fullscreen", false);
			// Absent in every settings.xml written before the wall existed,
			// which is exactly when untiled is the right answer.
			output.config.cropEnabled = boolValue(
				outputNode, "crop_enabled", false);
			output.config.cropW = ofClamp(
				floatValue(outputNode, "crop_w", 1.0), 0.0001, 1.0);
			output.config.cropH = ofClamp(
				floatValue(outputNode, "crop_h", 1.0), 0.0001, 1.0);
			output.config.cropX = ofClamp(
				floatValue(outputNode, "crop_x", 0.0), 0.0,
				1.0 - output.config.cropW);
			output.config.cropY = ofClamp(
				floatValue(outputNode, "crop_y", 0.0), 0.0,
				1.0 - output.config.cropH);
			// Deliberately not floored at zero: negative samples wider, which
			// is how CRT overscan is compensated.
			output.config.bezelPx = intValue(outputNode, "bezel_px", 0);
			output.config.physX = floatValue(outputNode, "phys_x", 0.0);
			output.config.physY = floatValue(outputNode, "phys_y", 0.0);
			output.config.physW = std::max(0.0,
				floatValue(outputNode, "phys_w", 0.0));
			output.config.physH = std::max(0.0,
				floatValue(outputNode, "phys_h", 0.0));
			// Snapped to a quarter turn: a hand edited file with anything
			// else would rotate the image off the window with no way to see
			// what happened.
			const int storedRotation = intValue(outputNode, "rotation", 0);
			output.config.rotationDegrees =
				((storedRotation / 90) % 4 + 4) % 4 * 90;
			output.config.testPattern = boolValue(
				outputNode, "test_pattern", false);
			output.config.virtualMonitor = boolValue(
				outputNode, "virtual_monitor", false);
			liveOutputs.push_back(output);
		}
	}
	else
	{
		LiveOutputRuntime output;
		output.config.id = makeLiveOutputId();
		output.config.enabled = windowopen ?
			windowopen.getBoolValue() : false;
		output.config.width = ofClamp(legacyWidth, 64, 16384);
		output.config.height = ofClamp(legacyHeight, 64, 16384);
		output.config.x = windowx ? windowx.getIntValue() : 0;
		output.config.y = windowy ? windowy.getIntValue() : 0;
		output.config.hasPosition = windowx && windowy;
		output.config.fullscreen = window_fullscreenaux ?
			window_fullscreenaux.getBoolValue() : false;

		const int centerX = output.config.x + output.config.width / 2;
		const int centerY = output.config.y + output.config.height / 2;
		int monitorMatch = -1;
		for (int i = 0; i < (int)liveOutputMonitors.size(); i++)
		{
			const LiveOutputMonitor &monitor = liveOutputMonitors[i];
			if (centerX >= monitor.x &&
				centerX < monitor.x + monitor.width &&
				centerY >= monitor.y &&
				centerY < monitor.y + monitor.height)
			{
				monitorMatch = i;
				break;
			}
			if (monitor.primary)
			{
				monitorMatch = i;
			}
		}
		if (monitorMatch >= 0)
		{
			output.config.monitorName =
				liveOutputMonitors[monitorMatch].name;
			output.config.monitorIndex =
				liveOutputMonitors[monitorMatch].index;
		}
		liveOutputs.push_back(output);
	}
	selectedLiveOutput = liveOutputs.empty() ? -1 : 0;
	// Crops are derived state in SPATIAL mode, so recompute them from the
	// measured layout before anything is drawn or a window is opened.
	applySpatialLayout();
	initLiveOutputFields();
	updateLiveOutputs();
}
std::string toXmlString(const bool value) {
	return value ? "true" : "false";
}
bool ofApp::saveSettings() {
	const auto settingsPath = jp::preferencePath("settings.xml");

	ofXml xml;
	float cuePanelX = 0.0f;
	float cuePanelY = 0.0f;
	float cuePanelW = 0.0f;
	float cuePanelH = 0.0f;
	boxes.getCuePanelLayout(cuePanelX, cuePanelY, cuePanelW, cuePanelH);
	float mappingPanelX = 0.0f;
	float mappingPanelY = 0.0f;
	float mappingPanelW = 0.0f;
	float mappingPanelH = 0.0f;
	boxes.getMappingPanelLayout(
		mappingPanelX, mappingPanelY, mappingPanelW, mappingPanelH);
	for (int i = 0; i < (int)liveOutputs.size(); i++)
	{
		LiveOutputRuntime &output = liveOutputs[i];
		if (!output.window || output.config.fullscreen ||
			output.recreatePending ||
			output.window->getWindowMode() != OF_WINDOW)
		{
			continue;
		}
		syncLiveOutputMonitorFromWindow(i);
		const glm::vec2 size = output.window->getWindowSize();
		output.config.width = std::max(64, (int)size.x);
		output.config.height = std::max(64, (int)size.y);
		output.config.hasPosition = true;
	}

	auto settings = xml.appendChild("settings");
	settings.appendChild("renderwidth").set(jp_constants::renderWidth);
	settings.appendChild("renderheight").set(jp_constants::renderHeight);
	settings.appendChild("durationgallery").set(boxes.getDurationGalleryMs());
	settings.appendChild("transitionduration").set(
		boxes.getTransitionDurationMs());
	settings.appendChild("transitiontype").set(boxes.getTransitionType());
    auto tx=settings.appendChild("transitions");
    auto &tc=TransitionSR::preferences();
    tx.setAttribute("version",1); tx.setAttribute("beats",tc.beats);
    tx.setAttribute("start",int(tc.start)); tx.setAttribute("quality",int(tc.quality));
    tx.setAttribute("direction",tc.direction); tx.setAttribute("centerX",tc.centerX); tx.setAttribute("centerY",tc.centerY);
    tx.setAttribute("softness",tc.softness); tx.setAttribute("scale",tc.plasmaScale); tx.setAttribute("intensity",tc.intensity);
    for(int i=0;i<jp_transition::EffectCount;++i) {
        auto e=tx.appendChild("effect"); e.setAttribute("id",i);
        e.setAttribute("favorite",tc.favorites[i]); e.setAttribute("random",tc.randomEnabled[i]);
    }
	// The HELP language. It used to reset to English on every launch, and the
	// ES/EN toggle exists on exactly one screen, so a Spanish reader had to find
	// and flip it again every single time.
	settings.appendChild("language").set(language);
	settings.appendChild("cue_panel_x").set(cuePanelX);
	settings.appendChild("cue_panel_y").set(cuePanelY);
	settings.appendChild("cue_panel_w").set(cuePanelW);
	settings.appendChild("cue_panel_h").set(cuePanelH);
	settings.appendChild("mapping_panel_x").set(mappingPanelX);
	settings.appendChild("mapping_panel_y").set(mappingPanelY);
	settings.appendChild("mapping_panel_w").set(mappingPanelW);
	settings.appendChild("mapping_panel_h").set(mappingPanelH);
	LiveOutputConfig legacyOutput;
	if (!liveOutputs.empty())
	{
		legacyOutput = liveOutputs.front().config;
	}
	settings.appendChild("window_x").set(legacyOutput.x);
	settings.appendChild("window_y").set(legacyOutput.y);
	settings.appendChild("window_width").set(legacyOutput.width);
	settings.appendChild("window_height").set(legacyOutput.height);
	settings.appendChild("window_fullscreen").set(
		toXmlString(legacyOutput.fullscreen));
	settings.appendChild("window_open").set(
		toXmlString(legacyOutput.enabled));
#ifdef SPOUT
	settings.appendChild("spouton").set(toXmlString(spoutActive));
#endif
#ifdef NDI
	settings.appendChild("ndion").set(toXmlString(ndiActive));
#endif
	settings.appendChild("osc_port_in").set(receiver.getPort());
	settings.appendChild("osc_port_out").set(sender.getPort());
	settings.appendChild("osc_ip_out").set(sender.getHost());
	settings.appendChild("oscout_mode1").set(toXmlString(oscout_mode1));
	settings.appendChild("oscout_mode2").set(toXmlString(oscout_mode2));
	settings.appendChild("defaultcompo").set(defaultCompoPath);
	settings.appendChild("bpm").set((int)jp_constants::bpm);
	settings.appendChild("audio_enabled").set(toXmlString(jp_audio::getEnabled()));
	settings.appendChild("audio_device").set(jp_audio::getDeviceName());
	settings.appendChild("audio_gain").set(jp_audio::getGain());
	settings.appendChild("audio_auto_gain").set(toXmlString(jp_audio::getAutoGain()));
	settings.appendChild("audio_channel_mode").set(jp_audio::getChannelMode());
	settings.appendChild("audio_noise_gate").set(jp_audio::getNoiseGate());
	settings.appendChild("audio_shader_div").set(jp_audio::getShaderDiv());
	{
		auto tuningNode = settings.appendChild("audio_tuning");
		for (int i = 0; i < jp_audio_internal::TunedSources; ++i)
		{
			const jp_audio_internal::SourceTuning tuning = jp_audio::getTuning(i);
			auto sourceNode = tuningNode.appendChild("source");
			sourceNode.appendChild("name").set(jp_audio::tunedSourceLabel(i));
			sourceNode.appendChild("threshold").set(tuning.threshold);
			sourceNode.appendChild("gain").set(tuning.gain);
			sourceNode.appendChild("add").set(tuning.add);
			sourceNode.appendChild("smooth_ms").set(tuning.smoothMs);
		}
		static const char *onsetNames[jp_audio_internal::Onsets] = {"kick", "snare"};
		for (int i = 0; i < jp_audio_internal::Onsets; ++i)
		{
			auto onsetNode = tuningNode.appendChild("onset");
			onsetNode.appendChild("name").set(onsetNames[i]);
			onsetNode.appendChild("sensitivity").set(
				jp_audio::getOnsetSensitivity(i));
			onsetNode.appendChild("refractory_sec").set(
				jp_audio::getOnsetRefractory(i));
		}
	}
	settings.appendChild("favorites_display_mode").set((int)favoritesDisplayMode);

	settings.appendChild("wall_mode").set(
		wallMode == WALL_MODE_SPATIAL ? "spatial" : "freeform");
	auto liveOutputsNode = settings.appendChild("live_outputs");
	for (const LiveOutputRuntime &output : liveOutputs)
	{
		const LiveOutputConfig &config = output.config;
		auto outputNode = liveOutputsNode.appendChild("output");
		outputNode.appendChild("id").set(config.id);
		outputNode.appendChild("enabled").set(
			toXmlString(config.enabled));
		outputNode.appendChild("source_mode").set(
			config.sourceMode == LIVE_OUTPUT_FIXED_BOX ?
				"fixed_box" : "main_active");
		outputNode.appendChild("source_box").set(config.sourceBox);
		outputNode.appendChild("source_uid").set(config.sourceUid);
		outputNode.appendChild("monitor_name").set(config.monitorName);
		outputNode.appendChild("monitor_index").set(config.monitorIndex);
		outputNode.appendChild("width").set(config.width);
		outputNode.appendChild("height").set(config.height);
		outputNode.appendChild("x").set(config.x);
		outputNode.appendChild("y").set(config.y);
		outputNode.appendChild("has_position").set(
			toXmlString(config.hasPosition));
		outputNode.appendChild("fullscreen").set(
			toXmlString(config.fullscreen));
		outputNode.appendChild("crop_enabled").set(
			toXmlString(config.cropEnabled));
		// Explicit precision: the default would round a normalized edge to
		// roughly four thousandths of a pixel at 8K.
		outputNode.appendChild("crop_x").set(ofToString(config.cropX, 9));
		outputNode.appendChild("crop_y").set(ofToString(config.cropY, 9));
		outputNode.appendChild("crop_w").set(ofToString(config.cropW, 9));
		outputNode.appendChild("crop_h").set(ofToString(config.cropH, 9));
		outputNode.appendChild("bezel_px").set(config.bezelPx);
		outputNode.appendChild("phys_x").set(ofToString(config.physX, 4));
		outputNode.appendChild("phys_y").set(ofToString(config.physY, 4));
		outputNode.appendChild("phys_w").set(ofToString(config.physW, 4));
		outputNode.appendChild("phys_h").set(ofToString(config.physH, 4));
		outputNode.appendChild("rotation").set(config.rotationDegrees);
		outputNode.appendChild("test_pattern").set(
			toXmlString(config.testPattern));
		outputNode.appendChild("virtual_monitor").set(
			toXmlString(config.virtualMonitor));
	}

	return jp::saveXml(xml, settingsPath);
}
bool ofApp::saveSession(string path, bool manual) {
    jp::recordEvent("session_save_requested");
    // Una sola ruta para las dos puntas. El diálogo nativo devuelve una ruta
    // absoluta dentro del binario y el guardado la remapea al perfil del
    // usuario; si savedirectory se quedaba con la del binario, el load de esa
    // misma composición buscaba un archivo que nunca se escribió ahí.
    const string target = jp_normalizePath(path);
    if (!boxes.save(target)) {
        jp::recordEvent("session_save_failed");
        toasts.close("composition-saved");
        publishToast("save-error", jp::ToastState::Error, language == 0 ?
            "Could not save. Check free space and folder permissions, then try again." :
            "No se pudo guardar. Revisá el espacio y los permisos de la carpeta e intentá de nuevo.");
        return false;
    }
    savedirectory = target;
    recovery.markSaved(boxes, recoveryCandidate.empty());
    toasts.close("save-error");
    if (!shaderFolders.empty() && !shaderCuratedMode && !shaderUserLibrary) {
        refreshSavedPresetsFolder();
    }
    if (manual) publishToast("composition-saved", jp::ToastState::Success,
        (language == 0 ? "Composition saved: " : "Composición guardada: ") + ofFilePath::getFileName(target));
    return true;
}
bool ofApp::loadSession(string path) {
	// Ruta de lectura: el archivo que existe. saveSession escribe en el perfil y
	// deja savedirectory ya apuntando ahí, así que guardar y volver a abrir la
	// misma composición cae siempre en el mismo archivo.
	const string target = jp_readablePath(path);
	sessionLoadResult = boxes.load(target);
	if (sessionLoadResult != JPboxgroup::LoadResult::Success)
	{
		notifySessionLoadError();
        jp::recordEvent("session_load_failed");
		return false;
	}
	savedirectory = target;
	toasts.close("load-error");
    recovery.markSaved(boxes, false);
	return true;
}

void ofApp::queueSessionLoad(string path, bool recovering)
{
    lastTransitionLoadPath=path;lastTransitionLoadRecovery=recovering;
    jp::Toast preparing;
    preparing.id="transition-preparing"; preparing.state=jp::ToastState::Info; preparing.duration=0;
    preparing.message=(language==0?"Preparing: ":"Preparando: ")+ofFilePath::getFileName(path);
    toasts.publish(std::move(preparing));
    const string resolved=jp_readablePath(path);
    boxes.requestSessionLoad(resolved,[this,resolved,recovering](JPboxgroup::LoadResult result) {
        sessionLoadResult=result; toasts.close("transition-preparing");
        if(result!=JPboxgroup::LoadResult::Success) {notifySessionLoadError();jp::recordEvent("session_load_failed");return;}
        savedirectory=recovering?"savefiles/recovered.xml":resolved;
        toasts.close("load-error"); recovery.markSaved(boxes,false);
        if(recovering) {
            recovery.dismiss(); recoveryCandidate.clear(); toasts.close("recovery");
            publishToast("recovered",jp::ToastState::Success,language==0?"Session recovered.":"Sesión recuperada.");
        }
    });
}

void ofApp::notifySessionLoadError()
{
	const bool readError = sessionLoadResult == JPboxgroup::LoadResult::ReadError;
	string message = language == 0 ?
		(readError ? "Could not open composition. Check the file and try again. Current composition kept." :
		 "This file is not a valid composition. Choose a Guipper composition. Current composition kept.") :
		(readError ? "No se pudo abrir la composición. Revisá el archivo e intentá de nuevo. Se conservó la composición actual." :
		 "El archivo no es una composición válida. Elegí una composición de Guipper. Se conservó la composición actual.");
    if (sessionLoadResult == JPboxgroup::LoadResult::UnsupportedVersion)
        message = language == 0 ? "This project needs a newer Guipper version. Current composition kept." :
            "Este proyecto requiere una versión más reciente de Guipper. Se conservó la composición actual.";
    if (sessionLoadResult == JPboxgroup::LoadResult::AssetError)
        message = language == 0 ? "A shader or group could not load. Check the source files. Current composition kept." :
            "No se pudo cargar un shader o grupo. Revisá sus archivos. Se conservó la composición actual.";
    if (!boxes.lastLoadErrorDetail.empty()) message = ofFilePath::getFileName(boxes.lastLoadErrorDetail) + ": " + message;
    jp::Toast error;error.id="load-error";error.state=jp::ToastState::Error;error.message=message;
    if(!lastTransitionLoadPath.empty()) error.actions={{"retry-transition",language==0?"Retry":"Reintentar"}};
    toasts.publish(std::move(error));
}

bool ofApp::toastBlocked() const {
    return releasePanelOpen || saveModalActive || surfaces.modalOpen();
}
void ofApp::publishToast(const string& id, jp::ToastState state, const string& message) {
    // Disk operations/native dialogs can block the UI. A new result must not
    // inherit that elapsed time and disappear before its first rendered frame.
    toastLastUpdate = ofGetElapsedTimef();
    jp::Toast toast; toast.id = id; toast.state = state; toast.message = message;
    toasts.publish(std::move(toast));
}
void ofApp::offerRecovery() {
    jp::Toast toast;
    toast.id = "recovery"; toast.state = jp::ToastState::Warning; toast.duration = 0;
    toast.message = language == 0 ? "Recovery available." : "Recuperación disponible.";
    toast.actions = {{"recover", language == 0 ? "Recover · F9" : "Recuperar · F9"},
                     {"discard-recovery", language == 0 ? "Discard · F8" : "Descartar · F8"}};
    toast.dismissAction = "discard-recovery";
    toast.dismissTooltip = language == 0 ? "Discard recovery" : "Descartar recuperación";
    toasts.publish(std::move(toast));
}
void ofApp::handleToastAction(const string& action) {
    if (toastBlocked()) return;
    if (action == "update") { releasePanelOpen = true; return; }
    if(action=="retry-transition") {queueSessionLoad(lastTransitionLoadPath,lastTransitionLoadRecovery);return;}
    if (recoveryCandidate.empty()) return;
    if (action == "recover") {
        if (!saveSession("savefiles/before-recovery.xml")) return;
        queueSessionLoad(recoveryCandidate, true);
        return;
    } else if (action != "discard-recovery") return;
    recovery.dismiss();
    recoveryCandidate.clear();
    toasts.close("recovery");
    if (action == "recover") publishToast("recovered", jp::ToastState::Success,
        language == 0 ? "Session recovered." : "Sesión recuperada.");
}
void ofApp::dispatchToastActions() {
    for (const auto& event : toasts.takeEvents()) handleToastAction(event.action);
}

void ofApp::updateOSC() {
	// hide old messages

	// RECEIVER
	//  check for waiting messages
	while (receiver.hasWaitingMessages()) {
		// get the next message
		ofxOscMessage m;
		receiver.getNextMessage(&m);
		boxes.listenToOsc(m.getAddress(), m.getArgAsFloat(0)); // ACA PROCESA TODO EL OSC DE LAS CAJAS BASICAMENTE TODO
		// cout << "ADDRES:" << m.getAddress() << endl;
		// cout << "VALUE:" << m.getArgAsFloat(0) << endl;
		cout << "LLEGA OSC  " << m.getAddress() << endl;
		if (m.getAddress().find("load") != std::string::npos) {
			cout << "ENCONTRO LOAD " << endl;
			string dir(m.getAddress(), 5, (m.getAddress().size()));
			cout << "DIR : " << dir << endl;

			string dirfinal = "savefiles/" + dir;
			cout << "DIR FINNAL : " << dirfinal << endl;
			queueSessionLoad(dirfinal);
		}
	}

	// SENDER
	// ESTO VA A HABER QUE CODEARLO MEJOR PERO VAMOS ASI POR AHORA:
	// FORMA 1 : MANDA CON NOMBRE DE CAJA TODO EL TIEMPO TODAS LAS VECESSSS
	if (oscout_mode1) {
		for (int i = 0; i < boxes.getBoxesSize(); i++) {
			for (int k = 0; k < boxes.boxes[i]->parameters.getSize(); k++) {
				ofxOscMessage m;
				string mensajefinal = boxes.boxes[i]->name + "/" + boxes.boxes[i]->parameters.getName(k);
				m.setAddress(mensajefinal);
				if (boxes.boxes[i]->parameters.getType(k) == boxes.boxes[i]->parameters.BOOL) {
					m.addBoolArg(boxes.boxes[i]->parameters.getBoolValue(k));
				} else {
					m.addFloatArg(boxes.boxes[i]->parameters.getFloatValue(k));
				}
				sender.sendMessage(m, false);
			}
		}
	}

	//FORMA 2: MANDA LOS NOMBRES COMO V1,V2,V3 Y SOLO DE LA CAJA DE LA INTERFAZ ACTIVA. :
	if (oscout_mode2) {
		if (boxes.openguinumber != -1) {
			for (int k = 0; k < boxes.boxes[boxes.openguinumber]->parameters.getSize(); k++) {
				ofxOscMessage m;
				string mensajefinal = "v" + ofToString(k);
				if (boxes.boxes[boxes.openguinumber]->parameters.getType(k) == boxes.boxes[boxes.openguinumber]->parameters.BOOL) {
					m.addBoolArg(boxes.boxes[boxes.openguinumber]->parameters.getBoolValue(k));
				} else {
					m.addFloatArg(boxes.boxes[boxes.openguinumber]->parameters.getFloatValue(k));
				}
				m.setAddress(mensajefinal);
				sender.sendMessage(m, false);
			}
		}
	}
}
// Shutting down has to be idempotent and reachable from either exit overload.
// ofBaseApp::exit(ofEventArgs&) is virtual and normally forwards to exit(), but
// we override the ofEventArgs version for the live output windows, which
// replaces that forwarder: OF routes the app's own exit event here too, so
// exit() alone never runs.
void ofApp::shutdownApp() {
	if (appShutdownDone) {
		return;
	}
	appShutdownDone = true;
    if (const char *report = std::getenv("GUIPPER_PROFILE_REPORT"))
        jp_perf::writeReport(report, {{"renderer",gpuRenderer},{"gl_version",gpuGlVersion},
            {"width",jp_constants::renderWidth},{"height",jp_constants::renderHeight}});
    if (jp_perf::enabled()) jp_perf::gpu().clear();
	// Stop the shared worker even when a preview or undo entry still owns it.
	jp_hand::shutdown();
	JPbox_kinect2::shutdownSharedCapture();
	JPbox_iphonelidar::shutdownSharedCapture();
#ifdef TARGET_LINUX
    JPbox_cam::shutdownCameraSources();
#endif
	jp_audio::shutdown();
	saveSettings();
	midiKeymap.exit();
	boxes.clear();
	closeAllLiveOutputWindows();
}
void ofApp::exit() {
    recovery.finish(false);
	shutdownApp();
}

// LISTENERS DE LAS VENTANAS:

#ifdef SPOUT
// ESTA FUNCION CORRE EN EL SPOUT Y HACE TODO LO QUE TENGA QUE VER CON DIBUJAR EL SPOUT SENDER:
void ofApp::drawSpout() {

	char str[256];
	ofSetColor(COL_TEXT_PRIMARY);
	// ====== SPOUT =====
	// A render window must be available for Spout initialization and might not be
	// available in "update" so do it now when there is definitely a render window.
	if (!bInitialized) {
		// Create the sender
		bInitialized = spoutsender.CreateSender(sendername, resolution_spoutext.x, resolution_spoutext.y);
	}

	//ofSetColor(255, 255, 0, 255);
	//ofDrawRectangle(0, 0, resolution_spoutext.x, resolution_spoutext.y);
	//ofSetColor(255, 255);
	//ofDrawRectangle(0, 0, ofGetWidth() * .9, ofGetHeight() * .9);
	//boxes.draw_activerender(resolution_spoutext.x, resolution_spoutext.y);

	// ====== SPOUT =====
	if (bInitialized) {
		if (ofGetWidth() > 0 && ofGetHeight() > 0) { // protect against user minimize
			ofFbo *output = boxes.getActiverender();
			if (!output || !output->isAllocated()) return;
			GLuint texID = output->getTexture().getTextureData().textureID;
			spoutsender.SendTexture(texID, GL_TEXTURE_2D, resolution_spoutext.x, resolution_spoutext.y);
		}
	}
}
#endif

bool ofApp::InitGLtexture(GLuint & texID, unsigned int width, unsigned int height) {
	if (texID != 0)
		glDeleteTextures(1, &texID);
	glGenTextures(1, &texID);
	glBindTexture(GL_TEXTURE_2D, texID);
	glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
	glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
	glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glBindTexture(GL_TEXTURE_2D, 0);
	return true;
}

// Save-as modal: draws a centered overlay with a text input field and
// SAVE / UPDATE / CANCEL buttons
void ofApp::drawSaveModal() {
	if (!saveModalActive) return;

	// Ensure CORNER rect mode — node editor (ventana 1) may leave CENTER set
	ofSetRectMode(OF_RECTMODE_CORNER);

	float w = ofGetWidth();
	float h = ofGetHeight();

	// Full scene overlay (dark translucent)
	ofSetColor(0, 0, 0, 180);
	ofDrawRectangle(0, 0, w, h);

	// Modal box dimensions — taller to fit buttons
	float boxW = 420;
	float boxH = 240;
	float boxX = (w - boxW) * 0.5f;
	float boxY = (h - boxH) * 0.5f;
	float corner = 10;

	// Rounded shadow behind modal
	ofSetColor(0, 0, 0, 100);
	ofDrawRectRounded(boxX + 5, boxY + 5, boxW, boxH, corner);

	// Panel background — same glassmorphism as draw_opciones
	ofSetColor(ofColor(COL_BG_DARK, 238));
	ofDrawRectRounded(boxX, boxY, boxW, boxH, corner);

	// Panel border — cyan with matching alpha
	ofNoFill();
	ofSetColor(ofColor(COL_ACCENT_CYAN, 80));
	ofSetLineWidth(1.5f);
	ofDrawRectRounded(boxX, boxY, boxW, boxH, corner);
	ofFill();
	ofSetLineWidth(1.0f);

	float pad = 20;

	// Title — cyan, same style as "SETTINGS.XML Configuration"
	ofSetColor(COL_ACCENT_CYAN);
	modalFont.drawString("SAVE COMPOSITION", boxX + pad, boxY + 34);

	// Thin separator
	ofSetColor(COL_SLIDER_FILL);
	ofDrawLine(boxX + pad, boxY + 45, boxX + boxW - pad, boxY + 45);

	// Input field
	float fieldX = boxX + pad;
	float fieldY = boxY + 58;
	float fieldW = boxW - pad * 2;
	float fieldH = 32;

	// Field background
	ofSetColor(COL_BG_TAB);
	ofDrawRectRounded(fieldX, fieldY, fieldW, fieldH, 4);

	// Field border — cyan (always focused while modal is active)
	ofNoFill();
	ofSetColor(COL_ACCENT_CYAN);
	ofSetLineWidth(2.0f);
	ofDrawRectRounded(fieldX, fieldY, fieldW, fieldH, 4);
	ofFill();
	ofSetLineWidth(1.0f);

	// Filename text inside the field — white with blinking cursor
	ofSetColor(COL_TEXT_PRIMARY);
    auto filename=jp_text_input::field("save-name","save",ofRectangle(fieldX,fieldY,fieldW,fieldH),modalFont,saveModalName,saveModalTextFocused);
    filename.layer=jp_pointer::kModal;
    filename.focus=[this]{saveModalTextFocused=true;};
    filename.cancel=[this]{saveModalTextFocused=false;};
    filename.validate=[](const string& v)->string {return v.empty() || v.find_first_of("/\\:*?\"<>|\n\r")!=string::npos ? jp_text_input::message("Invalid filename","Nombre de archivo inválido") : "";};
    filename.commit=[this]{saveModalTextFocused=false;return true;};
    filename.special=[this](int key){
        if(key!=OF_KEY_RETURN)return false;
        auto& input=jp_text_input::controller();
        if(input.validate()) {confirmSaveModal();if(!saveModalActive)input.finish();else input.model.error=jp_text_input::message("Could not save composition","No se pudo guardar la composición");}
        return true;
    };
    jp_text_input::controller().add(std::move(filename));
	jp_tooltip::draw("Enter composition filename", fieldX, fieldY, fieldW, fieldH);

	// Preview path below the field
	ofSetColor(100, 130, 160);
	string previewName = saveModalName.empty() ? string("composition") : saveModalName;
	string preview = "savefiles/" + previewName + ".xml";
	modalFont.drawString(preview, boxX + pad, fieldY + fieldH + 22);

	// ─── Buttons: SAVE | UPDATE | CANCEL ──────────────────────────────
	float btnY = boxY + boxH - 42;
	float btnH = 28;
	float btnGap = 12;

	// Three buttons, evenly spaced
	float totalBtnsW = boxW - pad * 2;
	float btnW = (totalBtnsW - btnGap * 2) / 3.0f;

	float saveBtnX = boxX + pad;
	float updateBtnX = saveBtnX + btnW + btnGap;
	float cancelBtnX = updateBtnX + btnW + btnGap;

	// --- SAVE button (cyan) ---
	ofSetColor(ofColor(COL_BOX_BORDER, 230));
	ofDrawRectRounded(saveBtnX, btnY, btnW, btnH, 4);
	ofSetColor(COL_BG_DARK);
	string saveLabel = "SAVE";
	float saveLabelW = modalFont.stringWidth(saveLabel);
	modalFont.drawString(saveLabel, saveBtnX + btnW / 2 - saveLabelW / 2, btnY + btnH / 2 + 5);
	jp_tooltip::draw("Save as new composition", saveBtnX, btnY, btnW, btnH);

	// --- UPDATE button (amber / gold) ---
	ofSetColor(220, 190, 50, 230);
	ofDrawRectRounded(updateBtnX, btnY, btnW, btnH, 4);
	ofSetColor(COL_BG_DARK);
	string updateLabel = "UPDATE";
	float updateLabelW = modalFont.stringWidth(updateLabel);
	modalFont.drawString(updateLabel, updateBtnX + btnW / 2 - updateLabelW / 2, btnY + btnH / 2 + 5);
	jp_tooltip::draw("Overwrite the selected composition", updateBtnX, btnY, btnW, btnH);

	// --- CANCEL button (gray) ---
	ofSetColor(ofColor(COL_TEXT_MUTED, 230));
	ofDrawRectRounded(cancelBtnX, btnY, btnW, btnH, 4);
	ofSetColor(COL_TEXT_SECONDARY);
	string cancelLabel = "CANCEL";
	float cancelLabelW = modalFont.stringWidth(cancelLabel);
	modalFont.drawString(cancelLabel, cancelBtnX + btnW / 2 - cancelLabelW / 2, btnY + btnH / 2 + 5);
	jp_tooltip::draw("Close without saving", cancelBtnX, btnY, btnW, btnH);
}

void ofApp::saveSessionAs() {
	// Suggest the file already open, so re-saving is one keystroke and Enter.
	string suggested = ofFilePath::getFileName(savedirectory);
	if (suggested.empty()) suggested = "composition.xml";

	ofFileDialogResult result =
		ofSystemSaveDialog(suggested, "Save composition");
    toastLastUpdate = ofGetElapsedTimef();
	// Cancel reports failure with an empty path, and is not an error.
	if (!result.bSuccess || result.getPath().empty()) {
		cout << "Save cancelled" << endl;
		return;
	}

	string path = result.getPath();
	// Typing a bare name in the dialog should still produce a composition, not
	// an extensionless file the loader will not recognise.
	if (ofFilePath::getFileExt(path).empty()) path += ".xml";

	cout << "Save as: " << path << endl;
	// saveSession normaliza y deja savedirectory apuntando al archivo REAL: la
	// sesión activa sigue al que se acaba de escribir, sin la ruta del binario.
	if (!saveSession(path, true)) return;
	// defaultCompoPath is deliberately NOT touched. Which composition the app
	// opens at startup is a settings-screen decision persisted by
	// saveSettings(); saving your work must never silently repoint it.
}

void ofApp::openSaveModal() {
    saveModalTextFocused=true;
	if (saveModalActive) return;
	saveModalActive = true;
	saveModalName = "";
	// Pre-fill with the active session filename (from savedirectory)
	string sessionFile = ofFilePath::getFileName(savedirectory);
	if (!sessionFile.empty()) {
		// Strip .xml extension for the text field
		if (sessionFile.size() > 4 &&
			sessionFile.substr(sessionFile.size() - 4) == ".xml") {
			sessionFile = sessionFile.substr(0, sessionFile.size() - 4);
		}
		saveModalName = sessionFile;
	}
	saveModalCursor = saveModalName.size();
	cout << "Save modal opened, name='" << saveModalName << "'" << endl;
}

void ofApp::confirmSaveModal() {
	if (saveModalName.empty()) return;

	string filename = saveModalName;
	// Ensure .xml extension
	if (filename.find(".xml") == string::npos) {
		filename += ".xml";
	}
	string path = "savefiles/" + filename;
	cout << "Save modal confirmed: " << path << endl;
	if (!saveSession(path, true)) return;
	saveModalActive = false;
	saveModalName = "";
}

void ofApp::cancelSaveModal() {
	cout << "Save modal cancelled" << endl;
	saveModalActive = false;
	saveModalName = "";
}

void ofApp::updateSaveModal() {
	cout << "Update save: " << savedirectory << endl;
	if (!saveSession(savedirectory, true)) return;
	saveModalActive = false;
	saveModalName = "";
}

vector<ofApp::ScreenBarItem> ofApp::buildScreenBar() const {
	const float tabH = 28;
	const float pad = 8;
	const float gap = 2;
	// Panel toggles are a different kind of button from screen switchers, so
	// they read as their own group behind a separator.
	const float groupGap = 20;

	vector<ScreenBarItem> items = {
		{"NODES", NODOS, "Edit the node graph"},
		{"SETTINGS", OPCIONES, "Configure ports, render size, BPM, and output"},
		{"HELP", TUTORIAL, "View keyboard and workflow help"},
		{"IMPORT", SHADER_INDEX, "Browse and preview shader boxes"},
		{"EDITOR", EDITOR, "Edit the selected shader source"},
		{"MIDI", MIDI_KEYMAP, "Bind MIDI controls to boxes and parameters"},
		{"AUDIO", AUDIO_DEBUG, "Tune and diagnose the audio analyser"},
		{"CUE", kCuePanelBarItem, "Cue preview panel"},
		{"MAP", kMappingPanelBarItem, "Projection mapping editor (needs a mapping shader selected)"},
		{"FINAL", kFinalStackBarItem, "Layers composited on top of the final output"}
	};

	// Every floating panel now has one discoverable home. Cue was only on 'z'
	// and mapping was buried in a button that appeared inside the inspector.
	ofApp *self = const_cast<ofApp *>(this);
	for (ScreenBarItem &item : items) {
		item.isPanelToggle = item.action < 0;
		switch (item.action) {
		case kCuePanelBarItem:
			item.lit = self->boxes.getCuePreviewBox() != nullptr;
			break;
		case kFinalStackBarItem:
			item.lit = boxes.isQuickImageEditorOpen();
			// Same reading as MAP: nothing sent to the final, nothing to open.
			// The `lit ||` matters - with the panel already up the button has to
			// stay clickable or there is no way to close it again.
			item.enabled = item.lit || boxes.finalStackSize() > 0;
			break;
		case kMappingPanelBarItem:
			item.lit = boxes.isMappingEditActive();
			// Only a mapping shader can be mapped, so say so by greying out
			// rather than by silently ignoring the click.
			item.enabled = item.lit ||
				self->boxes.isMappingShaderBox(self->boxes.getInspectorBox());
			break;
		default:
			item.lit = (pantallaActiva == item.action);
			break;
		}
	}

	float x = pad;
	bool separatorPlaced = false;
	for (int i = 0; i < (int)items.size(); i++) {
		if (items[i].isPanelToggle && !separatorPlaced) {
			x += groupGap - gap;
			separatorPlaced = true;
		}
		const float textW = jp_constants::p_font.stringWidth(items[i].label);
		const float tabW = max(items[i].isPanelToggle ? 66.0f : 90.0f, textW + 24);
		items[i].rect = ofRectangle(x, pad, tabW, tabH);
		x += tabW + gap;
	}
	return items;
}

void ofApp::drawScreenTabs() {
	const vector<ScreenBarItem> items = buildScreenBar();

	// The bar owns its own width, so the MIDI badge asks rather than guesses.
	if (!items.empty()) {
		midiKeymap.setChromeRightEdge(items.back().rect.getMaxX());
	}

	// Separator between the screen switchers and the panel toggles.
	for (int i = 1; i < (int)items.size(); i++) {
		if (!items[i].isPanelToggle || items[i - 1].isPanelToggle) continue;
		ofPushStyle();
		ofSetColor(ofColor(COL_BORDER_MUTED, 170));
		ofSetLineWidth(1);
		const float sx = (items[i - 1].rect.getMaxX() + items[i].rect.x) * 0.5f;
		ofDrawLine(sx, items[i].rect.y + 4, sx, items[i].rect.getMaxY() - 4);
		ofPopStyle();
	}

	for (int i = 0; i < (int)items.size(); i++) {
		const ScreenBarItem &item = items[i];
		const bool active = item.lit;
		// Cyan, not the tabs' green: an open panel is not "the screen you are
		// on", and the two should not read as the same kind of state.
		const ofColor activeFill =
			item.isPanelToggle ? COL_ACCENT_CYAN : COL_ACCENT_GREEN;
		const ofColor activeBorder =
			item.isPanelToggle ? COL_ACCENT_CYAN : COL_ACCENT_GREEN_BR;

		ofPushStyle();
		ofSetRectMode(OF_RECTMODE_CORNER);
		if (active) {
			ofSetColor(ofColor(activeFill, 235));
		} else {
			ofSetColor(ofColor(COL_TAB_INACTIVE_BG, 225));
		}
		ofDrawRectRounded(item.rect.x, item.rect.y,
			item.rect.width, item.rect.height, 3);

		// Border
		ofNoFill();
		ofSetLineWidth(1);
		if (active) {
			ofSetColor(activeBorder);
		} else {
			ofSetColor(ofColor(COL_BORDER_MUTED, 200));
		}
		ofDrawRectRounded(item.rect.x, item.rect.y,
			item.rect.width, item.rect.height, 3);
		ofFill();

		// Text
		const float textW = jp_constants::p_font.stringWidth(item.label);
		ofSetColor(!item.enabled ? COL_TEXT_MUTED :
			(active ? COL_TEXT_PRIMARY : COL_TEXT_SECONDARY));
		jp_constants::p_font.drawString(item.label,
			item.rect.x + (item.rect.width - textW) * 0.5f,
			item.rect.y + item.rect.height * 0.5f + 5);

		ofPopStyle();
		jp_tooltip::draw(item.tooltip, item.rect.x, item.rect.y,
			item.rect.width, item.rect.height);
	}
}

int ofApp::getScreenTabAtPos(int x, int y) {
	const vector<ScreenBarItem> items = buildScreenBar();
	for (int i = 0; i < (int)items.size(); i++) {
		if (!items[i].enabled) continue;
		if (items[i].rect.inside((float)x, (float)y)) {
			return items[i].action;
		}
	}
	return -1;
}
