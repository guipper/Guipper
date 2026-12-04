#include "JPutils/jp_review.h"
#include <future>
#include <map>
#include "JPutils/jp_shader_catalog.h"
#include "JPutils/jp_import_catalog.h"
#include "JPbox/jp_box_retirement.h"
#include "JPutils/jp_update_service.h"
#include "JPutils/jp_recovery.h"
#include "JPgui/jp_toast_view.h"
/*
	Made by JPUPPER vieja
	Ultima modificaci�n : 7/5/2021
	Cambios a hacer :
*/


#pragma once

// ADDONS :
// OTHERS:
#include "ofMain.h"
#include "defines.h"
#include "JPbox/jp_box.h"
#include "JPbox/jp_box_shader.h"
#include "JPbox/JPboxgroup.h"
#include "JPutils/jp_pointer.h"
#include "JPgui/jp_surfacestack.h"
#include "JPgui/jp_screen.h"
#include "JPgui/jp_gl_state.h"
//#include "JPbox/Shaderrender.h"
#include "JPutils/jp_fileloader.h"
#include "JPutils/jp_constants.h"
#include "JPutils/jp_media_stats.h"
#include "JPutils/jp_tooltip.h"
#include "JPutils/jp_debug_report.h"
#include "JPutils/jp_help_content.h"
#include "JPutils/jp_textwrap.h"
#include "JPutils/jp_keymap.h"
#include "JPutils/jp_audio.h"
#include "JPutils/jp_shader_globals.h"
#include "JPutils/jp_midi_keymap.h"
#include "JPgui/jp_shader_editor.h"
#include "JPgui/jp_shadereditor_sync.h"
#include "ofxOsc.h"
#ifdef NDI
#include "ofxNDI.h"
#endif

//#include "RenderWindowApp.h"

#define PORT 5000 


class ofApp : public ofBaseApp
{

public:
	void setup();
	void update();
	void draw();

	void draw_debugInfo();
	// One row of the debug readout: which section it belongs to, what it is
	// called, and its value already formatted.
	//
	// STRUCTURED rather than pre-joined strings because the two views want
	// different presentations of the same data - the plain readout prints
	// "label : value" in one column, the advanced panel groups by section and
	// aligns the values. Keeping one builder is what stops them drifting; the
	// tooltips in this codebase already showed what two copies of the same
	// content turn into.
	struct DebugRow
	{
		string section;   // empty means "carry on in the previous section"
		string label;
		string value;
		bool indent = false;
		// Drawn in red: this row is reporting something wrong, not merely
		// detailed. Its own field rather than reusing `indent`, which already
		// means "sub-line of the row above" - one flag with two meanings is how
		// a dead camera ends up looking like a nested label.
		bool alert = false;
	};
	vector<DebugRow> buildDebugRows();

	// Kept for the plain view: flattens the rows to the one-per-line form it has
	// always drawn. Index 0 is the line it puts at the BOTTOM, because it walks
	// upward from the window edge.
	vector<string> buildDebugLines();
	// The advanced panel, toggled with Ctrl+D. Replaces draw_debugInfo while it
	// is open rather than sitting alongside it: tables need the room, and
	// overlapping the plain readout made both unreadable.
	void draw_debugAdvanced();
	jp_debug::Report buildDebugReport();
	bool advancedDebug = false;

	void draw_instrucciones();

	void draw_opciones();

	void drawRender();

	void keyPressed(int key);
	void openRenderWindow();
	void keycodePressed(ofKeyEventArgs &e);
	void exit(ofEventArgs &e); // LISTENER FOR EXIT APP .

	void keyReleased(int key);
	void mouseMoved(int x, int y);
	void mouseDragged(int x, int y, int button);
	void mousePressed(int x, int y, int button);
	void mouseReleased(int x, int y, int button);
	void touchDown(ofTouchEventArgs &touch) override;
	void touchMoved(ofTouchEventArgs &touch) override;
	void touchUp(ofTouchEventArgs &touch) override;
	void mouseScrolled(int x, int y, float scrollX, float scrollY);
	void mouseEntered(int x, int y);
	void mouseExited(int x, int y);
	void windowResized(int w, int h);
	void dragEvent(ofDragInfo dragInfo);
	void gotMessage(ofMessage msg);
	
	void exit();
	void shutdownApp();
	bool appShutdownDone = false;
	// ofxKFW2::Device kinect;

	ofTrueTypeFont font_p; // Titulo de compo
	// JPGui gui;

	JPboxgroup boxes;
	float a;
	int activerender = 0;
	ofFbo output;
	bool isDebug = false;
	struct FrameProfile
	{
		float updateMs = 0.0f;
		float audioMs = 0.0f;
		float boxesMs = 0.0f;
		float midiMs = 0.0f;
		float outputsMs = 0.0f;
		float oscMs = 0.0f;
		float drawMs = 0.0f;
		float updatePeakMs = 0.0f;
		float drawPeakMs = 0.0f;
	};
	FrameProfile frameProfile;
	float lastProfileLogTime = -1.0f;
	void recordProfileValue(float &average, float &peak, float sampleMs);
	bool isRecording = false;

	int prevKey = 0;

	string savedirectory; // directorio en donde se guarda. Cambia si haces un save as.

	bool InitGLtexture(GLuint &texID, unsigned int width, unsigned int height);

	char sendername[256]; // Window name (Spout uses it as sender name)

#ifdef SPOUT
	// SPOUT SENDER:
	SpoutSender spoutsender; // A sender object
	GLuint sendertexture;	 // Local OpenGL texture used for sharing
	bool bInitialized;		 // Initialization result
	ofImage myTextureImage;	 // Texture image for the 3D demo
	float rotX, rotY;
	void drawSpout();
	bool spoutActive = false;
#endif

#ifdef NDI
	// NDI SENDER:
	ofxNDIsender ndiSender; // NDI sender
	ofFbo ndiFbo;			// Fbo used for graphics and sending
	bool sendNDIOutput(ofFbo &source);
	bool ndiActive = true;
#endif

	// LIVE OUTPUT WINDOW MANAGEMENT
	enum LiveOutputSourceMode
	{
		LIVE_OUTPUT_MAIN_ACTIVE = 0,
		LIVE_OUTPUT_FIXED_BOX = 1
	};

	struct LiveOutputMonitor
	{
		string name;
		int index = 0;
		int x = 0;
		int y = 0;
		int width = 0;
		int height = 0;
		bool primary = false;
	};

	struct LiveOutputConfig
	{
		string id;
		bool enabled = false;
		LiveOutputSourceMode sourceMode = LIVE_OUTPUT_MAIN_ACTIVE;
		// Legacy binding, kept for migration and for downgrades. sourceUid is
		// the source of truth; this is only consulted when the uid does not
		// resolve, and the uid is adopted the moment it does.
		string sourceBox;
		// Stable identity of the bound box. Survives renaming, and reaches
		// boxes nested inside groups, which a name never could.
		string sourceUid;
		string monitorName;
		int monitorIndex = 0;
		int width = 1280;
		int height = 720;
		int x = 0;
		int y = 0;
		bool hasPosition = false;
		bool fullscreen = false;
		// Screen wall. cropEnabled stays false by default so an untiled output
		// keeps using the plain full frame draw, which is the known good path.
		// The rect is normalized so it survives a render resolution change; it
		// is edited in canvas pixels and converted against the texture actually
		// being sampled, never against jp_constants.
		bool cropEnabled = false;
		double cropX = 0.0;
		double cropY = 0.0;
		double cropW = 1.0;
		double cropH = 1.0;
		// Canvas pixels inset on all four sides. Positive shrinks the sampled
		// rect, which is what two abutting screens need so the image stays
		// continuous across the seam their frames cover. NEGATIVE samples wider,
		// which is what a CRT needs: the tube overscans and cuts the edges, so
		// the signal has to be bigger than the region you want to see.
		int bezelPx = 0;
		// Where this screen's VISIBLE GLASS sits in the installation, in mm.
		// Measured with a tape, glass only - never the plastic case, so bezels
		// and the gaps between scattered screens are handled implicitly. Drives
		// the crop in SPATIAL mode; ignored in FREEFORM.
		double physX = 0.0;
		double physY = 0.0;
		double physW = 0.0;
		double physH = 0.0;
		// Quarter turns applied when drawing into this window, for a projector
		// or a screen mounted rotated. 0, 90, 180 or 270, clockwise. At 90 and
		// 270 the render is drawn at the window's height x width and turned
		// into place, so a 1080x1920 portrait output shows the full landscape
		// canvas instead of a cropped middle.
		int rotationDegrees = 0;
		// Alignment aid: replaces the content with a calibration pattern.
		bool testPattern = false;
		// Opens as an ordinary window at width x height with no matching
		// display attached, so a whole installation can be rehearsed on one
		// machine. Skips monitor resolution entirely.
		bool virtualMonitor = false;
	};

	// SPATIAL derives every crop from the measured physical layout; FREEFORM
	// keeps hand authored crop rects. Installation wide, not per output.
	enum WallLayoutMode
	{
		WALL_MODE_FREEFORM = 0,
		WALL_MODE_SPATIAL
	};

	struct LiveOutputRuntime
	{
		LiveOutputConfig config;
		shared_ptr<ofAppBaseWindow> window;
		bool recreatePending = false;
		bool closePending = false;
		bool createAttempted = false;
		bool ignoreMoveEvents = false;
	};

	struct RetiredLiveOutputWindow
	{
		shared_ptr<ofAppBaseWindow> window;
		int releaseCountdown = 2;
	};

	vector<LiveOutputMonitor> liveOutputMonitors;
	vector<LiveOutputRuntime> liveOutputs;
	vector<RetiredLiveOutputWindow> retiredLiveOutputWindows;
	float lastLiveOutputMonitorRefresh = -1.0f;
	std::shared_ptr<ofAppBaseWindow> mainWindow;
	int selectedLiveOutput = 0;
	int nextLiveOutputId = 1;
	void window_drawRender(ofEventArgs &args);
	void window_resized(ofResizeEventArgs &args);
	void window_moved(ofWindowPosEventArgs &args);
	void window_mouseMove(ofMouseEventArgs &e);
	void window_keyPressed(ofKeyEventArgs &e);
	void refreshLiveOutputMonitors();
	void updateLiveOutputs();
	void updateRetiredLiveOutputWindows();
	void createLiveOutputWindow(int index);
	void closeLiveOutputWindow(int index, bool intentional);
	void closeAllLiveOutputWindows();
	void requestLiveOutputRecreate(int index);
	int findLiveOutputByWindow(ofAppBaseWindow *window) const;
	int resolveLiveOutputMonitor(const LiveOutputConfig &config) const;
	void syncLiveOutputMonitorFromWindow(int index);
	void addLiveOutput();
	void removeSelectedLiveOutput();
	void initializeDefaultLiveOutput();
	string makeLiveOutputId();
	string getLiveOutputDisplayName(int index) const;

	void loadSettings();
	bool saveSettings();
	bool saveSession(string path, bool manual = false);
	jp::ToastManager toasts;
	jp::ToastView toastView;
	double toastLastUpdate = 0;
	bool toastBlocked() const;
	void publishToast(const string& id, jp::ToastState state, const string& message);
	void offerRecovery();
	void handleToastAction(const string& action);
	void dispatchToastActions();
	jp::RecoveryService recovery;
	string recoveryCandidate;
	bool recoveryChecked = false;
    jp::UpdateService updates{jp::platformUpdateBackend()};
    bool releasePanelOpen = false;
    std::string announcedUpdate;
    string releaseMessage;
    float releaseScroll = 0;
    float releaseScrollMax = 0;
    ofRectangle releaseCloseButton;
    ofRectangle releaseViewport;
    bool releaseActionEnabled(int action);
    std::array<ofRectangle,9> releaseButtons;
    void loadReleasePreferences();
    void saveReleasePreferences();
    void releaseAction(int action);
    void drawReleasePanel();
	bool loadSession(string path);
    void queueSessionLoad(string path, bool recovering = false);
    string lastTransitionLoadPath;
    bool lastTransitionLoadRecovery = false;
	JPboxgroup::LoadResult sessionLoadResult = JPboxgroup::LoadResult::Success;
	void notifySessionLoadError();

	// OSC MANAGMENT
	ofxOscSender sender;
	ofxOscReceiver receiver;
	int current_msg_string;
	int mouseX, mouseY;
	char mouseButtonState[128];
	void updateOSC();
	JPMidiKeymap midiKeymap;

	// Esto ser�a mejor en uno tal vez ? por ahora lo dejamos con 2.
	OpenLoader openloader;
	// OpenSaveFileLoader opensavefile_loader;
	SaveAsSaver saveas_saver;
	ofImage outletimg;

	using ShaderEntry = jp_import::Entry;
	using ShaderFolder = jp_import::Folder;

	enum FavoritesDisplayMode {
		FAVORITES_TOP = 0,
		FAVORITES_IN_FOLDERS = 1
	};

	struct ShaderBrowserLayout {
		ofRectangle panel;
		ofRectangle favoritesModeButton;
		// Sync con la biblioteca online de jpshadereditor.
		ofRectangle jseButton;
		ofRectangle search;
		ofRectangle searchClear;
        std::array<ofRectangle,6> reviewFilters;
        vector<ofRectangle> folderTabs;
        vector<int> folderTabIndices;
        ofRectangle folderPrev, folderNext;
        int folderNextIndex=0;
		ofRectangle list;
        ofRectangle scrollbar;
		ofRectangle preview;
        ofRectangle details;
		ofRectangle loadButton;
		ofRectangle bindButton;
		ofRectangle editButton;
		float titleBaseline = 0.0f;
		float hintBaseline = 0.0f;
	};

	struct ShaderBrowserRow {
		bool folderHeader = false;
		int folderIndex = -1;
		int shaderIndex = -1;
		float height = 0.0f;
		ofRectangle bounds;
	};

	enum MENUACTIVO
	{
		NODOS,       // NODES
		OPCIONES,    // SETTINGS
		TUTORIAL,    // HELP
		SHADER_INDEX,// IMPORT
		EDITOR,      // SHADER EDITOR
		MIDI_KEYMAP, // MIDI keymap. Appended: the ordinals are not persisted,
		             // but keeping them stable keeps '1'-'5' meaning what they
		             // always meant.
		AUDIO_DEBUG  // Audio analyzer tuning and meters. Appended for the same
		             // reason.
	};
	int pantallaActiva;
	// HELP document and section index scroll independently. Their content/view
	// metrics live in HelpLayout rather than being measured as a draw side
	// effect, so resize and input clamps use the current frame's geometry.
	float helpScroll = 0.0f;
	bool helpScrollbarDragging = false;
	float helpScrollbarDragOffset = 0.0f;
	float helpIndexScroll = 0.0f;
	bool helpIndexScrollbarDragging = false;
	float helpIndexScrollbarDragOffset = 0.0f;
	// A content move requests one minimal adjustment that keeps the active
	// section visible. Manual index browsing clears this until content moves.
	bool helpIndexFollowPending = true;
	float midiScroll = 0.0f;

	// Every floating thing is a surface with a declared z-order, so "who is on
	// top", "what does ESC close" and "what blocks the click" are answered in
	// one place instead of by the order of early returns in the input handlers.
	// Values are the z-order; ids are the same numbers.
	enum SurfaceId
	{
		SURFACE_INSPECTOR = jp_pointer::kInspector,
		SURFACE_CUE_PANEL = jp_pointer::kCuePanel,
		SURFACE_MAPPING_PANEL = jp_pointer::kMappingPanel,
		SURFACE_PAINT_PANEL = jp_pointer::kPaintPanel,
		SURFACE_QUICK_IMAGES = jp_pointer::kQuickImages,
		SURFACE_PAINT_HELP = jp_pointer::kPrompt,
		SURFACE_SHADER_EDITOR = jp_pointer::kShaderEditor,
		SURFACE_SHADER_BROWSER = jp_pointer::kShaderBrowser,
		SURFACE_FIELD_EDIT = jp_pointer::kFieldEdit,
		SURFACE_DROPDOWN = jp_pointer::kDropdown,
		SURFACE_MIDI_CONFLICT = jp_pointer::kPrompt,
		SURFACE_SAVE_MODAL = jp_pointer::kModal
	};
	JPSurfaceStack surfaces;
	void registerSurfaces();
	// Drops focus from whichever text field currently has it.
	// ---------------------------------------------------------------- AUDIO
	// Layout for the audio analyser screen, computed once and read by BOTH the
	// draw pass and the click handler - the same rule SettingsLayout carries,
	// for the same reason: two private copies of the numbers is how a control
	// ends up painted somewhere other than where it responds.
	struct AudioScreenLayout
	{
		ofRectangle frame, leftColumn, rightColumn;
		// The input chain, moved here from the SETTINGS screen: device, level
		// and gating belong next to the analysis they feed, not three screens
		// away from it.
		ofRectangle audioEnable, audioDevice, audioCalibrate;
        ofRectangle audioInputSource, audioOutputSource, audioRefresh;
		ofRectangle audioAutoGain, audioChannel, audioDiv;
		ofRectangle audioGain, audioGate;
		// Per tuned source: the name/meter line and the four value cells.
		ofRectangle sourceName[jp_audio_internal::TunedSources];
		ofRectangle sourceMeter[jp_audio_internal::TunedSources];
		ofRectangle sourceCell[jp_audio_internal::TunedSources][4];
		ofRectangle sourceReset[jp_audio_internal::TunedSources];
		// Per onset: the flux plot and the two detector cells.
		ofRectangle onsetName[jp_audio_internal::Onsets];
		ofRectangle onsetPlot[jp_audio_internal::Onsets];
		ofRectangle onsetCell[jp_audio_internal::Onsets][2];
		ofRectangle inputMeter, spectrum, historyPlot;
		ofRectangle resetAllButton, selfTestButton;
		float contentHeight = 0.0f;
	};
	AudioScreenLayout getAudioScreenLayout() const;
	void draw_audio();
	bool handleAudioScreenClick(int x, int y, int button);
	void applyAudioTuningFromMouse(const AudioScreenLayout &layout, float mouseX);
	void clampAudioScreenScroll();
	float audioScreenScroll = 0.0f;
	// Which cell is being dragged: row (a tuned source, or Onsets offset by
	// TunedSources) and column. -1 == nothing.
	int audioDragRow = -1;
	int audioDragCol = -1;
	// Traces overlaid on the single history plot. One shared plot rather than a
	// ring per row, because the question is almost always "how does this row
	// compare with that one".
	bool audioTrace[jp_audio_internal::TunedSources] = {true, false, false,
		false, false, false};
	std::string audioSelfTestReport;

	// The single entry point for switching screen - see the comment on the
	// definition. Never set pantallaActiva directly.
	void enterScreen(int screen);
	void clearFieldFocus();
	bool anyFieldFocused() const;
    void drawOptionsTextInput(int index, const ofRectangle& bounds);
    void drawOutputTextInput(int index, const ofRectangle& bounds, bool split = false);
    bool saveModalTextFocused = true;

	// Top bar buttons. Most switch screen and carry their MENUACTIVO id;
	// kMidiPanelBarItem toggles the MIDI panel instead, so it is negative and
	// callers testing `>= 0` keep ignoring it.
	static constexpr int kMidiPanelBarItem = -2;
	static constexpr int kCuePanelBarItem = -3;
	static constexpr int kMappingPanelBarItem = -4;
	static constexpr int kFinalStackBarItem = -5;
	struct ScreenBarItem
	{
		string label;
		int action = -1;
		string tooltip;
		ofRectangle rect;
		// Panel toggles read as a separate group: cyan when open rather than
		// green, and greyed out when the panel cannot apply right now.
		bool isPanelToggle = false;
		bool lit = false;
		bool enabled = true;
	};
	// Single source of the bar layout - drawing and hit testing used to keep
	// their own copies of the list and the geometry.
	vector<ScreenBarItem> buildScreenBar() const;
	void drawScreenTabs();
	int getScreenTabAtPos(int x, int y);
	void closeShaderEditorToMain();
	bool loadAspreset; // ESTO ES PARA QUE TODO EL TIEMPO ME DIGA SI TENGO APRETADO EL BOTON DE LA IZQ O NO .

	bool oscout_mode1;
	bool oscout_mode2;

	ofVec2f resolution_spoutext;

	DirectoryManager dirmanager;

	// Shader index data
	float shaderScroll = 0.0f;
    bool shaderScrollbarDragging = false;
    float shaderScrollbarGrab = 0.0f;
	vector<ShaderFolder> shaderFolders;
    jp_import::Worker shaderCatalogWorker;
    jp_box_retirement::Queue importRetirement;
    uint64_t shaderCatalogGeneration=0, shaderCatalogFingerprint=0;
    bool shaderCatalogReady=false, shaderCatalogPending=false, shaderCatalogWorkerConfigured=false;
    string shaderCatalogError;
    size_t shaderCatalogFilesRead=0, shaderCatalogXmlParsed=0;
    void updateShaderCatalog();
    bool shaderCatalogLoading() const { return shaderCatalogPending; }
    void publishShaderCatalog(jp_import::Result result);
    void refreshPreviewDefaults(bool applyValues);
    void configureShaderCatalogWorker();
    jp_import::Request shaderCatalogRequest() const;
	// Sync con la biblioteca online de jpshadereditor. El boton vive en la
	// pantalla IMPORT; el trabajo de red corre en su propio hilo y la
	// compilacion de cada shader vuelve a este hilo en update().
	jp_shadereditor::Sync jseSync;
	string jseLastSummary;
	void startJpshadereditorSync(bool force);
    // Search is shared by rows, tab counts and pointer-occlusion layouts.
    mutable bool shaderFilterCacheValid = false;
    mutable string shaderFilterCacheQuery;
    mutable int shaderFilterCacheReview = -1;
    mutable bool shaderFilterCacheCurated = false;
    mutable vector<vector<int>> shaderFilteredIndices;
    const vector<vector<int>>& getFilteredShaderIndices() const;

	int selectedShaderFolder = -1;
	int selectedShaderIndex = -1;

	// Preview
	ofShader previewShader;
	ofFbo previewFbo;
	bool previewShaderLoaded = false;
	string previewShaderPath;
	float lastPreviewRenderTime = -1.0f;
	ofImage previewImg1, previewImg2;
    ofTexture previewEmptyFeedback;

	// Shader index hover state
	int hoveredShaderFolder = -1;
	int hoveredShaderIndex = -1;
	bool showShaderHitBoxes = false;

	// Shader index search
	string shaderSearchText;
    int shaderFolderTabPage=0;
    string folderTabLabel(int index) const;
    string shaderFolderTab; // empty: all folders
    int shaderReviewFilter = 0; // all, user-visible, hidden, needs parameters, improve, ask Pupper
    bool selectedShaderHasInputs() const;
    bool matchesShaderReviewFilter(const ShaderEntry& entry) const;
    ofJson curatedShaderNames = ofJson::object();
    bool shaderUserLibrary = false;
    string shaderReviewFile;
    int curatedReviewRows() const;
    int previewInspectorRows() const;
    bool saveShaderReview(const string& path, const ofJson& changes);
    bool assignShaderGroup(const string& path, const string& group);
    void pressShaderReviewRow(int row, float x, const ofRectangle& bounds);
    void drawShaderReviewRow(int row, const ofRectangle& bounds);
    string selectedShaderLoadPath() const;
    std::shared_ptr<JPbox_preset> previewPreset;
    struct ReviewResult { jp_review::Config config; jp_review::Snapshot snapshot; string error; bool connected=false; };
    jp_review::Config reviewConfig;
    jp_review::Snapshot reviewSnapshot;
    std::future<ReviewResult> reviewTask;
    bool reviewInitialized=false, reviewEnabled=false, reviewPanelOpen=false, reviewHistory=false;
    bool reviewCommentFocused=false, reviewScrollbarDragging=false;
    bool reviewForceRefresh=false, reviewPendingApply=false;
    string reviewStatus, reviewCommentText, reviewCommentPath, reviewSourcePath, reviewSourceHash;
    int reviewCommentCursor=0, reviewCommentKind=0;
    float reviewLastPoll=-10, reviewScroll=0, reviewContentHeight=0, reviewScrollGrab=0;
    ofJson reviewRead=ofJson::object(), reviewDrafts=ofJson::object();
    bool reviewLocalDirty=false;
    struct ReviewLayout { ofRectangle panel, close, reviewer, create, open, disconnect, refresh, comments, history, body, track, thumb, editor, publish; std::array<ofRectangle,4> kinds; };
    vector<std::pair<ofRectangle,ofJson>> reviewChoices;
    void updateReview();
    void connectReview(bool create);
    void persistReviewPreferences();
    bool submitReviewChanges(const string& path,const ofJson& changes);
    bool queueReviewEvent(const ofJson& event);
    void publishReviewComment();
    void applyReviewSnapshot();
    string reviewSummary(const string& path) const;
    ReviewLayout getReviewLayout() const;
    void drawReviewPanel();
    bool pressReviewPanel(int x,int y);
    void reviewKeyPressed(int key);
    void dragReviewScrollbar(float y);
    bool shaderNameFocused = false;
    string shaderNameText, shaderNamePath;
    int shaderNameCursor = 0, shaderNameLanguage = 0, shaderOrderLanguage = -1;
    void loadCuratedShaderNames();
    bool commitShaderName();
    void handleShaderNameKey(int key);
    void drawShaderNameField(const ofRectangle& field);
	bool shaderSearchFocused = false;
    bool shaderCuratedMode = false;
    string shaderCuratedError;
    std::set<int> shaderBrowserPointerButtons;
	int shaderSearchCursor = 0;
	// Preview random values for RDM button
	vector<string> previewUniformNames;
    vector<string> previewInputNames;
	vector<float> previewUniformMins;
	vector<float> previewUniformMaxs;
	vector<float> previewRdmValues;
	bool previewRdmActive = false;
    vector<float> previewDefaultValues;
    vector<float> previewSourceDefaults;
    vector<string> previewBoolNames;
    vector<bool> previewBoolValues, previewBoolDefaults;
    vector<bool> previewSourceBoolDefaults;
    ofJson curatedPreviewSettings;
    bool curatedPreviewSettingsLoaded = false;
    string curatedPreviewNotice;
    float previewInspectorScroll = 0.0f;
    int previewInspectorDrag = -1;
    bool previewInspectorScrollbarDrag = false;
    float previewInspectorGrab = 0.0f;
    struct PreviewInspectorLayout { ofRectangle panel, body, reset, random, saveDefault, track, name; };
    PreviewInspectorLayout getPreviewInspectorLayout() const;
    ofRectangle getPreviewInspectorThumb(const PreviewInspectorLayout& layout) const;
    void drawPreviewInspector();
    bool pressPreviewInspector(int x, int y);
    void dragPreviewInspector(float x, float y);
    void saveCuratedPreview(bool publishDefault=false);
    void restoreCuratedPreview();


	// LOAD distribution counter
	int loadBoxCount = 0;

	// Favorites & custom folders (persisted to shader_favorites.xml). Paths of starred
	// shaders and folder/category assignments; display placement is controlled in settings.xml.
	vector<string> favoritePaths;
	struct CustomShaderFolder {
		string id;
		string name;
	};
	vector<CustomShaderFolder> customShaderFolders;
	std::map<string, vector<string>> shaderFolderAssignments; // item path -> target folder paths ("custom:<id>" or folder.path)
	std::map<string, bool> customFolderExpanded;

	bool shaderContextMenuOpen = false;
	string shaderContextMenuPath;       // shader/preset path when right-clicking an item
	string shaderContextMenuFolderId;   // custom folder id when right-clicking a custom folder header/tab
	ofPoint shaderContextMenuPos;
	float shaderContextMenuScroll = 0.0f;
	bool shaderContextMenuInputFocused = false;
	string shaderContextMenuInputText;
	string shaderContextMenuEditingFolderId; // non-empty when renaming an existing custom folder

	FavoritesDisplayMode favoritesDisplayMode = FAVORITES_TOP;
	bool favoritesFolderExpanded = true;
	vector<vector<int>> shaderFolderOrder;
	void loadFavorites();
	void saveFavorites();
	bool isFavorite(const string &path) const;
	void toggleFavorite(const string &path);
	string createCustomShaderFolder(const string &name);
	bool renameCustomShaderFolder(const string &id, const string &newName);
	bool deleteCustomShaderFolder(const string &id);
	bool isShaderAssignedToFolder(const string &shaderPath, const string &targetFolderPath) const;
	void toggleShaderFolderAssignment(const string &shaderPath, const string &targetFolderPath);
	void openShaderContextMenu(const string &shaderPath, float x, float y, const string &customFolderId = "");
	void closeShaderContextMenu();
	ofRectangle getShaderContextMenuBounds() const;
	void drawShaderContextMenu();
	bool pressShaderContextMenu(int x, int y, int button);
	void rebuildFavoritesFolder();
	void rebuildShaderFolderOrder();
	void toggleFavoritesDisplayMode();
	void refreshSavedPresetsFolder();

	ShaderBrowserLayout getShaderBrowserLayout() const;
	const vector<int> &getOrderedShaderIndices(int folderIndex) const;
	vector<ShaderBrowserRow> buildShaderBrowserRows() const;
	vector<ShaderBrowserRow> getVisibleShaderBrowserRows(const ShaderBrowserLayout &layout) const;
	vector<ShaderBrowserRow> getVisibleShaderBrowserRows(
		const ShaderBrowserLayout &layout,
		const vector<ShaderBrowserRow> &rows) const;
	ofRectangle getShaderScrollbarThumb(const ShaderBrowserLayout &layout) const;
    void dragShaderScrollbar(float y);
    float getMaxShaderScroll(const vector<ShaderBrowserRow> &rows, float viewportHeight) const;
	void clampShaderScroll(const ShaderBrowserLayout &layout);
	void clearShaderSearch();
	string getSelectedShaderPath() const;

	// Import-page inline MIDI bind: true while waiting for a MIDI message to
	// bind the selected shader's add-shader command.
	bool importBindWaiting = false;

	// Shared preview-selection + keyboard navigation for the shader index.
	void ensurePreviewFbo();
	void renderShaderPreview(bool useLiveMouse);
	void selectShaderForPreview(int f, int s);
	void moveShaderSelection(int dir); // -1 = up, +1 = down
	void ensureShaderSelectionVisible();
	void loadSelectedShaderBox(); // add the selected shader to the canvas

	// Double-click detection for the shader list (load on double-click).
	float lastShaderClickTime = -1.0f;
	int lastShaderClickFolder = -1;
	int lastShaderClickIndex = -1;

	void scanShaders(bool blockingForTest=false);
	void draw_shaderindex();





	//ACA PARA AGREGAR MAS LENGUAJES EVENTUALMENTE SUPONGO : 
	//0 INSTRUCCIONES EN INGLES.
	//1 INSTRUCCIONES EN ESPAÑOL.
	int language = 0;

	// Options screen text fields
	enum { FIELD_OSC_PORT_IN = 0, FIELD_OSC_PORT_OUT, FIELD_RENDER_WIDTH, FIELD_RENDER_HEIGHT, FIELD_BPM, FIELD_OSC_IP_OUT, FIELD_DEFAULT_COMPO, OPTIONS_FIELD_COUNT };

	// One layout for the settings screen, computed once and read by both the
	// draw pass and the click handler. They used to keep private copies of the
	// same constants under a comment saying they had to match by hand, which is
	// how a control ends up painted somewhere other than where it is clickable.
	struct SettingsLayout
	{
		ofRectangle panel;
		ofRectangle fields[OPTIONS_FIELD_COUNT];
		ofRectangle autoTapButton;
		ofRectangle spoutToggle;   // empty when built without SPOUT
		ofRectangle ndiToggle;     // empty when built without NDI
		ofRectangle browseButton;
		ofRectangle saveButton;
		ofRectangle activeCompoRow;
		// Audio input. Deliberately NOT text fields: keeping them out of the
		// FIELD_* enum avoids touching labels[], fieldTooltips[], the
		// initOptionsFields/applyOptionsField switch and the numeric-field
		// hit-test loop, all of which key off FIELD_OSC_IP_OUT as a count.
		// MAIN crossfade controls. Global, so they live with the other
		// app-wide settings rather than per box.
		ofRectangle transitionDurationSlider;
		ofRectangle transitionTypeButton;
		float labelX = 0.0f;
		float labelWidth = 0.0f;
		float rowH = 28.0f;
	};
	SettingsLayout getSettingsLayout() const;
	// Width of the SETTINGS panel, measured from its own widest label rather
	// than assumed. getLiveOutputSettingsLayout places the OUTPUTS panel
	// immediately to the right of this one, so both must read the same number:
	// two independent constants is how they end up overlapping.
	float getSettingsPanelWidth() const;
	// The box a live output is bound to, or nullptr. Resolves by uid first and
	// falls back to the legacy name, adopting the uid when the name resolves -
	// so a composition saved before uids binds exactly as it used to and
	// becomes rename-proof from that point on. Non-const: healing writes back.
	bool transitionDurationDragging = false;
    struct TransitionControl { ofRectangle bounds; std::function<void()> action; };
    std::vector<TransitionControl> transitionControls;
    TransitionSR transitionPreview;
    ofFbo transitionPreviewA, transitionPreviewB;
    bool transitionPreviewRunning = false;
    int transitionFamily = 0;
    bool transitionSettingsExpanded = false;
    string lastTransitionQualityNotice;

	void applyTransitionDurationFromMouse(float mouseX,
		const SettingsLayout &L);
	JPbox *resolveLiveOutputSource(LiveOutputConfig &config);
	vector<string> getLiveOutputSourceUids() const;
	string liveOutputSourceLabel(const LiveOutputConfig &config) const;
	float getSettingsPanelHeight() const;
	bool settingsUseTwoColumns() const;
	// Audio device dropdown state (SETTINGS). Registered with SURFACE_DROPDOWN
	// so it blocks the rows it covers.
	bool audioMenuOpen = false;
	int audioMenuScroll = 0;
    int audioMenuCursor = 0;
	bool audioGainDragging = false;
	bool audioGateDragging = false;
	ofRectangle getAudioMenuBounds() const;
	// The transition rows are all that is left of the old audio block on the
	// SETTINGS screen; the input chain lives on the AUDIO screen now.
	void drawTransitionSettings(const SettingsLayout &L);
    void updateTransitionPreview();
	bool handleTransitionSettingsClick(int x, int y, int button);
	void drawAudioInput(const AudioScreenLayout &L);
	bool handleAudioInputClick(const AudioScreenLayout &L, const ofVec2f &m,
		int button);


	// HELP, same idea. One layout feeds the draw pass, the language button's
	// hit test and the wheel clamp, so those cannot drift apart again - the
	// button used to be drawn from jp_screen::actionSlot and hit-tested from a
	// second hardcoded rect three pixels away.
	struct HelpRow
	{
		jp_help::Kind kind = jp_help::Kind::Entry;
		jp_help::Scope scope = jp_help::Scope::Global;
		string keys;
		vector<string> desc;      // already word-wrapped to the content width
		float y = 0.0f;           // top of the row, before scrolling
		float h = 0.0f;
		// Key label wider than the gutter: description drops to the next line
		// at full width instead of colliding with it.
		bool keysOwnLine = false;
		// The opening orientation section is rendered as a richer card layout;
		// its source rows remain here so section/key indexing stays exact.
		bool customDrawn = false;
	};
	struct HelpIntroCard
	{
		ofRectangle bounds;       // x is screen-space; y is document-space
		ofRectangle bodyArea;
		ofRectangle diagram;
		string number;
		string title;
		vector<string> body;
		int kind = 0;             // box, signal flow, active output
	};
	struct HelpIntroLayout
	{
		bool active = false;
		float y = 0.0f;
		float h = 0.0f;
		float titleY = 0.0f;
		float leadY = 0.0f;
		string title;
		vector<string> lead;
		vector<HelpIntroCard> cards;
	};
	struct HelpQuickStep
	{
		ofRectangle bounds;       // x is screen-space; y is document-space
		string number;
		string title;
		vector<string> body;
		int kind = 0;
	};
	struct HelpQuickLayout
	{
		bool active = false;
		float y = 0.0f;
		float h = 0.0f;
		float titleY = 0.0f;
		string title;
		vector<HelpQuickStep> steps;
	};
	// One clickable entry in the section index. Sections are not part of the
	// content model - a Heading opens one and the next closes it - so they are
	// derived here rather than stored, and nothing in jp_help_content.h has to
	// know the index exists.
	// One key cap on the map, already positioned. `label` is what a lit key
	// does; empty means the key exists but this section does not use it.
	struct HelpKeyCap
	{
		ofRectangle bounds;
		string cap;
		string label;
		bool lit = false;
	};
	struct HelpSection
	{
		string title;
		float y = 0.0f;        // top of its heading row, before scrolling
		float indexY = 0.0f;   // top of its item inside the index content
		ofRectangle bounds;    // screen-space index item after index scrolling
		// This section's keyboard, laid out just under its heading and scrolling
		// with it. Empty when the section names no keys at all.
		vector<HelpKeyCap> caps;
		float keyboardX = 0.0f;
		float keyboardW = 0.0f;
		float keyboardY = 0.0f;
		float keyboardKeysH = 0.0f;
		float keyboardH = 0.0f;
	};
	struct HelpLayout
	{
		ofRectangle frame, body, langBtn, scrollTrack, scrollThumb;
		// Empty when the window is too narrow to afford the column.
		ofRectangle indexPanel, indexViewport;
		ofRectangle indexScrollTrack, indexScrollThumb;
		vector<HelpSection> sections;
		HelpIntroLayout intro;
		HelpQuickLayout quick;
		float contentX = 0.0f, contentW = 0.0f, keysW = 0.0f, descX = 0.0f;
		float contentH = 0.0f, viewH = 0.0f, maxScroll = 0.0f;
		float indexContentH = 0.0f, indexViewH = 0.0f;
		float indexMaxScroll = 0.0f, indexItemH = 22.0f;
		bool showScrollbar = false;
		bool showIndexScrollbar = false;
		vector<HelpRow> rows;
	};
	HelpLayout getHelpLayout() const;
	int helpSectionAtScroll(const HelpLayout &l) const;
	void buildHelpKeyboards(HelpLayout &l) const;
	void drawHelpIntro(const HelpLayout &l) const;
	void drawHelpQuickStart(const HelpLayout &l) const;
	void setHelpLanguage(int selected);
	void setHelpContentScroll(float value, const HelpLayout &l);
	void setHelpIndexScroll(float value, const HelpLayout &l);
	void keepActiveHelpSectionVisible(const HelpLayout &l);
	// Wrapping every description measures a lot of strings; rebuild only when
	// the language or the available width actually changes.
	mutable HelpLayout helpLayoutCache;
	mutable int helpCacheLang = -1;
	string optionsFieldText[OPTIONS_FIELD_COUNT];
	int focusedOptionsField = -1;
	int optionsFieldCursor = 0;
	void applyOptionsField();
	void initOptionsFields();

	enum LiveOutputMenu
	{
		LIVE_OUTPUT_MENU_NONE = 0,
		LIVE_OUTPUT_MENU_SOURCE,
		LIVE_OUTPUT_MENU_MONITOR
	};

	enum LiveOutputSettingsTab
	{
		LO_TAB_OUTPUTS = 0,
		LO_TAB_WALL,
		LO_TAB_COUNT
	};

	// Per output numeric fields. The commit path switches on these, so a new
	// entry must be added to applyLiveOutputField's switch as well - it used to
	// end in an else that wrote height, which would silently swallow new ids.
	enum LiveOutputField
	{
		LO_FIELD_WIDTH = 0,
		LO_FIELD_HEIGHT,
		LO_FIELD_CROP_X,
		LO_FIELD_CROP_Y,
		LO_FIELD_CROP_W,
		LO_FIELD_CROP_H,
		LO_FIELD_BEZEL,
		LO_FIELD_COUNT
	};

	struct LiveOutputSettingsLayout
	{
		ofRectangle panel;
		vector<ofRectangle> tabs;
		ofRectangle list;
		vector<ofRectangle> rows;
		vector<int> rowIndices;
		// Y of the divider that separates this output's own settings from the
		// ones that apply to the whole installation.
		float globalSectionY = 0.0f;
		ofRectangle addButton;
		ofRectangle deleteButton;
		ofRectangle enabledToggle;
		ofRectangle sourceButton;
		ofRectangle monitorButton;
		ofRectangle windowModeButton;
		ofRectangle fullscreenModeButton;
		ofRectangle rotationButtons[4];
		ofRectangle widthField;
		ofRectangle heightField;
		// Wall tab. fieldRects is indexed by LiveOutputField so the draw code,
		// the hit test and the caret all read the same geometry.
		ofRectangle tiledToggle;
		ofRectangle modeToggle;
		ofRectangle viewToggle;
		ofRectangle patternToggle;
		ofRectangle fieldRects[LO_FIELD_COUNT];
		ofRectangle splitColsField;
		ofRectangle splitRowsField;
		ofRectangle splitButton;
		ofRectangle bezelSignButton;
		ofRectangle matchAspectButton;
		ofRectangle matchResolutionButton;
		ofRectangle preview;
		ofRectangle popup;
		vector<ofRectangle> popupRows;
		vector<int> popupOptionIndices;
		bool twoColumns = false;
	};

	LiveOutputMenu liveOutputMenu = LIVE_OUTPUT_MENU_NONE;
	LiveOutputSettingsTab liveOutputTab = LO_TAB_OUTPUTS;
	int focusedLiveOutputField = -1;
	string liveOutputFieldText[LO_FIELD_COUNT];
	int liveOutputFieldCursor = 0;

	// The split cols/rows live outside the per output array on purpose:
	// initLiveOutputFields runs on every selection change and on every output
	// window resize, so anything in that array is wiped mid edit.
	string splitFieldText[2];
	int focusedSplitField = -1;
	int splitFieldCursor = 0;



	// Dragging tiles in the wall preview. Snapshot based like the mapping MOVE
	// tool: the crop is written as snapshot + delta so a dropped mouse frame
	// cannot accumulate drift.
	enum WallDragMode
	{
		WALL_DRAG_NONE = 0,
		WALL_DRAG_MOVE,
		WALL_DRAG_RESIZE
	};
	WallLayoutMode wallMode = WALL_MODE_FREEFORM;
	// The wall preview shows either the canvas and its crops, or the room and
	// the screens standing in it.
	bool wallRoomView = false;
	WallDragMode wallDragMode = WALL_DRAG_NONE;
	int wallDragOutput = -1;
	int wallDragCorner = -1;   // 0 TL, 1 TR, 2 BL, 3 BR; opposite is 3 - i
	ofVec2f wallDragStartMouse;
	ofRectangle wallDragStartCrop;
	float settingsScroll = 0.0f;
	int liveOutputListScroll = 0;
	int liveOutputMenuScroll = 0;
	LiveOutputSettingsLayout getLiveOutputSettingsLayout() const;
	void drawLiveOutputSettings();
	void drawLiveOutputWallTab(const LiveOutputSettingsLayout &layout,
		float editorX);
	bool handleLiveOutputSettingsClick(int x, int y, int button);
	bool handleLiveOutputSettingsDrag(int x, int y, int button);
	bool handleLiveOutputSettingsRelease(int x, int y, int button);
	// A tile's rect inside the wall preview, shared by the draw code, the hit
	// test and the drag so they cannot disagree.
	ofRectangle getWallTileRect(const LiveOutputSettingsLayout &layout,
		int outputIndex) const;
	// Bounding box of every tiled output's measured glass, in mm. Empty when
	// nothing has been measured yet.
	ofRectangle getInstallationBounds() const;
	// Rewrites every tiled output's crop from its measured position. No-op in
	// FREEFORM mode.
	void applySpatialLayout();
	// Screen rect inside the room view, scaled to fit the preview.
	ofRectangle getRoomScreenRect(const LiveOutputSettingsLayout &layout,
		int outputIndex) const;
	void drawWallCanvasView(const LiveOutputSettingsLayout &layout);
	void drawWallRoomView(const LiveOutputSettingsLayout &layout);
	// Alignment pattern: labelled rings at 2/4/6/8 percent, a grid and the
	// screen number, drawn into an arbitrary rect so the output window and the
	// room view can share it.
	void drawLiveOutputTestPattern(const ofRectangle &bounds,
		int outputIndex);
	void initLiveOutputFields();
	void applyLiveOutputField();
	void applySplitField();
	void applyWallSplit();
	void clearLiveOutputInteractionState();
	void focusAdjacentLiveOutputField(bool backwards);
	void setSelectedLiveOutput(int index);
	void setLiveOutputTab(LiveOutputSettingsTab tab);
	vector<string> getLiveOutputSourceOptions() const;
	void clampSettingsScroll();
	// One definition of the panel height, shared by the layout and the scroll
	// clamp; they used to carry duplicate copies of the same expression.
	float getLiveOutputPanelHeight(LiveOutputSettingsTab tab) const;
	float getSettingsContentHeight() const;
	// Canvas size a crop is measured against. Falls back to jp_constants when
	// the source texture is not resolvable yet.
	ofVec2f getLiveOutputCanvasSize(const LiveOutputConfig &config) const;
	// Current output size. Fullscreen outputs use their live window or monitor
	// dimensions without overwriting the saved windowed size.
	ofVec2f getLiveOutputTargetSize(const LiveOutputRuntime &output) const;
	ofRectangle getLiveOutputSourceRect(const LiveOutputConfig &config) const;

	// AutoTap for BPM
	vector<float> tapTimestamps;
	void autoTap();

	// Save feedback


	// Track if options fields have been initialized to avoid reset on tab switch
	bool optionsFieldsInitialized = false;

	// Default composition path (loaded at startup)
	string defaultCompoPath;

	// Which GPU the GL context actually landed on. Queried once - these strings
	// are fixed for the life of a context - and logged at startup as well as
	// shown in the debug overlay, so a report from another machine carries it
	// without needing the overlay open.
	//
	// Worth having: on a hybrid-graphics laptop the driver can hand the app the
	// integrated GPU while a discrete one sits idle, which looks like "the app
	// is slow" and nothing else.
	string gpuVendor;
	string gpuRenderer;
	string gpuGlVersion;
	string gpuGlslVersion;
	void queryGpuInfo();

	// Ctrl+S / Cmd+S. Opens the OS save dialog so a composition can be written
	// anywhere on disk, not only into bin/data/savefiles. Never writes
	// defaultCompoPath - which composition the app opens at startup is a
	// settings-screen decision, not a side effect of saving.
	void saveSessionAs();
	// Ctrl+Shift+S. The in-app modal, kept as a fallback: ofSystemSaveDialog is
	// a GTK/Cocoa dialog this project has never shipped (the one other call,
	// ofSystemLoadDialog, is commented out with a note asking whether it even
	// works on Mac). If it misbehaves there, this is still a way to save.
	void openSaveModal();

	// Save-as modal state
	bool saveModalActive = false;
	string saveModalName = "";
	int saveModalCursor = 0;
	void drawSaveModal();
	void confirmSaveModal();
	void updateSaveModal();
	void cancelSaveModal();
	ofTrueTypeFont modalFont; // Larger font for modal text

	// Shader Editor
	JPShaderEditor shaderEditor;

};
