#include <map>
#pragma once

#include <array>
#include <cstdint>
#include <chrono>
#include <functional>
#include <future>

#include "defines.h"
#include "ofMain.h"
#include "jp_box_shader.h"
#include "jp_box.h"
#include "jp_box_image.h"
#include "jp_box_video.h"
#include "jp_box_cam.h"
#include "jp_box_camdepth.h"
#include "jp_box_kinect2.h"
#include "jp_box_iphonelidar.h"
#include "jp_box_pointercloud.h"
#include "jp_box_kinectparticles.h"

class JPShaderEditor; // forward declaration

#ifdef SPOUT
#include "jp_box_spout.h"
#endif
#include "jp_box_preset.h"
#include "jp_box_retirement.h"
#include "jp_box_framedifference.h"
#include "jp_box_paint.h"
#include "../JPutils/jp_viewtransform.h"

#ifdef NDI
#include "jp_box_ndi.h"
#endif

#include "../JPgui/jp_slider.h"
#include "../JPgui/jp_bang.h"
#include "../JPgui/jp_toogle.h"
#include "../JPgui/jp_complexslider.h"
#include "jp_media.h"
#include "../JPgui/jp_exposebutton.h"
// Esta clase como que va a manejar todos los shaderboxs y esas cosas:
#include "../JPutils/jp_constants.h"
#include "../JPutils/TransitionSR.h"
#include "../JPutils/jp_graph_history.h"
class JPboxgroup : public JPGraphHistoryTarget
{

public:
	struct InspectorLayoutMetrics
	{
		float panelWidth = 450.0f;
		float outerInset = 10.0f;
		float contentPadding = 14.0f;
		float columnGap = 8.0f;
		float rowGap = 10.0f;
		float minControlHeight = 24.0f;
		float headerHeight = 56.0f;
		float titleFontSize = 18.0f;
		float bodyFontSize = 12.0f;
		float secondaryFontSize = 11.0f;
	};
	// How many parameter slots the MIDI keymap exposes per box. Bindings are
	// stored by index, so this has to stay fixed: growing it with the largest
	// box on screen silently remapped saved bindings.
	static constexpr int maxBindableParameters = 16;

	JPboxgroup();
	~JPboxgroup();
	string test;

	void setup(ofTrueTypeFont &_font, int &_activerender);
	void draw(bool showInspector = true);
	void draw_activerender(); // Dibuja el render activo. Esta es la <que corre en el ofApp.cpp
	void draw_activerender(float _width, float _height);
	// normCrop is the normalized sub-rectangle of the source to show, and
	// bezelCanvasPx is inset from it on all four sides. Defaults are the whole
	// frame with no inset, i.e. the pre-wall behaviour. outEffectiveNorm
	// receives the rect actually sampled after the inset and clamping - the
	// mapping overlay needs that, not the raw request.
	bool drawLiveOutputSource(bool followMainActive,
		const string &sourceBoxUid, float _width, float _height,
		const ofRectangle &normCrop = ofRectangle(0.0f, 0.0f, 1.0f, 1.0f),
		float bezelCanvasPx = 0.0f,
		ofRectangle *outEffectiveNorm = nullptr);
	// Real pixel size of the texture a live output samples. Used to convert a
	// normalized crop into pixels; nothing reallocates render FBOs at runtime,
	// so these can differ from jp_constants::renderWidth/Height.
	ofVec2f getMasterCanvasSize() const;
	void drawMappingOverlay(float _x, float _y, float _width, float _height);
	void drawMappingOverlayForSource(bool followMainActive,
		const string &sourceBoxUid, float _x, float _y,
		float _width, float _height);
	void drawNodeEditorBackground(float _width, float _height);
	bool isMappingEditActive() const;
	bool toggleMappingEdit();
	bool toggleMappingGuides();
	bool toggleMappingGrid();
	void endMappingEdit();
	// Box-less image composition. Both targets share the same editor; FINAL is
	// project-global, MAP addresses the selected Advanced Mapping layer.
	bool toggleQuickImageEditor();
	bool isQuickImageEditorOpen() const { return quickImagePanelOpen; }
	void closeQuickImageEditor() { clearQuickImageEditor(); }
	ofRectangle getQuickImagePanelBounds() const;
	bool update_quickImageMousePressed(int mouseButton);
	bool update_quickImageMouseDragged(int mouseButton);
	bool update_quickImageMouseReleased(int mouseButton);
	bool quickImageKeyPressed(int key);
	bool quickImageUndoShortcut(bool redo);
	bool update_quickImageMouseScrolled(int x, int y, float scrollY);

	void update();
	void setActiveOnlyBox(int _val);
	void update_paramswindow();
	void update_resized(int w, int h);		   // Lo que hace cuando pinta resize
	void update_mouseDragged(int mousebutton); // Lo que hace cuando arrastras en la pantalla.
	void update_mousePressed(int mouseButton); // Lo que hace cada vez que haces click(ponele).
	void update_mouseReleased(int mouseButton);
	// ---- paint editor (JPboxgroup_paint.cpp) ----
	//
	// The palette is public, unlike the rest of the panel's state, because it is
	// USER data with its own file on disk rather than composition data - and
	// because losing it silently is the failure worth a regression test.
	vector<ofFloatColor> paintPalette;
	void addPaintPaletteColor();
	void removePaintPaletteColor(int index);
	void loadPaintPalette();
	void savePaintPalette() const;

	bool isPaintEditActive() const;
	bool togglePaintEdit();
	void endPaintEdit();
	// What ESC calls. Dismisses the colour picker if it is open, otherwise the
	// whole panel, so one press peels one layer - the behaviour the picker would
	// need its own surface and z-order constant for otherwise.
	void dismissPaintTopLayer();
	ofRectangle getPaintPanelBounds() const;
	void drawPaintPanel();
	bool update_paintMousePressed(int mouseButton);
	bool update_paintMouseDragged(int mouseButton);
	bool update_paintMouseReleased(int mouseButton);
	bool update_paintMouseScrolled(int x, int y, float scrollY);
	// Pressure supplied by touch/stylus backends. Mouse input leaves it at 1.
	void setPaintInputPressure(float pressure);
	void setPaintPointerOverride(float x, float y, bool active);
	// True while the panel owns the keyboard. Without this the global DEL
	// branch in ofApp deletes the box being drawn on.
	bool paintWantsKeyCapture() const;
	void paintKeyPressed(int key);
	bool paintUndoShortcut(bool redo);

	// ------------------------------------------------------------- undo/redo
	//
	// Ctrl+Z reaches these in order - paint, then mapping, then the graph - and
	// each returns false when its panel is not the one being edited, so the
	// chord falls through to whichever surface actually owns it.
	bool mappingUndoShortcut(bool redo);
	bool graphUndoShortcut(bool redo);

	// Change the active render AS A USER EDIT: the same request the sequencer
	// and OSC make, plus the undo step they deliberately do not create.
	// Everything driven by a click goes through here.
	bool editActiveRenderForCurrentView(int index);

	// JPGraphHistoryTarget. `view` is the owning JPbox_preset *, null for the
	// main graph; the ring hands back whichever one it belongs to.
	bool applyGraphEdit(JPGraphEdit &edit) override;
	bool revertGraphEdit(JPGraphEdit &edit) override;
	void releaseGraphEdit(JPGraphEdit &edit, bool wasApplied) override;

	// Points every ring in the composition at this group. Called after load and
	// after any structural change that can introduce a preset the rings have not
	// seen, since a preset built by the XML reader has an unbound history.
	void bindHistories();
	// The stack for the view the user is looking at: the cue draft while a cue is
	// being staged, otherwise the active group's, otherwise the main graph's.
	JPGraphUndoRing &currentViewHistory();
	// Adding a box is deliberately not undoable, but it still has to drop the
	// redo tail - see jp_graph_history.h.
	void invalidateCurrentViewRedo();
	// Stamps the entry with the view it was recorded in, then files it.
	void pushEdit(JPGraphEdit &&edit);
	bool paintSelectAllShortcut();
	bool paintClipboardShortcut(char operation);
	bool paintTimelineClipboardShortcut(char operation);
	bool paintTimelineHasSelection() const;
	void clearPaintTimelineSelection();
	void copyPaintTimelineSelection(JPbox_paint *box, bool cut);
	void pastePaintTimelineSelection(JPbox_paint *box);
	void deletePaintTimelineSelection(JPbox_paint *box);
	bool paintLayerShortcut(char operation);
	bool paintExportShortcut(int format);
	// True while a field in this panel owns the keyboard. Every tool shortcut has
	// to stand down, or typing a hex digit would swap the brush - and ofApp reads
	// it through anyFieldFocused so the global chords stand down too.
	bool paintTextCaptureActive() const;
    bool textCaptureActive() const { return tabRenaming || mediaTimeFieldFocus != 0 || paintTextCaptureActive(); }
    void cancelTextCapture() {
        mediaTimeFieldFocus=0;mediaTimeFieldBuffer.clear();
        if(tabRenaming)cancelTabRename();
        if(paintTextCaptureActive())paintHandleTextKey(OF_KEY_ESC);
    }
	bool isPaintHelpOpen() const;
	void closePaintHelp();
	ofRectangle getPaintHelpRect() const;
	// The HELP screen's language lives on ofApp, so the panel asks for it the way
	// it asks for the text-capture state.
	void setPaintPanelLayout(float x, float y, float w, float h);
	void getPaintPanelLayout(float &x, float &y, float &w, float &h) const;

	bool update_mappingMousePressed(int mouseButton);
	bool update_mappingMouseDragged(int mouseButton);
	bool update_mappingMouseReleased(int mouseButton);
	bool update_cueMousePressed(int mouseButton);
	bool update_cueMouseDragged(int mouseButton);
	bool update_cueMouseReleased(int mouseButton);
	bool mouseScrolled(int x, int y, float scrollX, float scrollY);

	void updateTransition(int _i);
	bool requestSetActiveRender(int index, bool activeOnly = false);
	int getCurrentViewBoxCount() const;
	int getCurrentViewSelectedIndex() const;
	int getCurrentViewActiveRenderIndex() const;
	bool selectOpenBoxForCurrentView(int index);
	bool requestSetActiveRenderForCurrentView(int index, bool activeOnly = false);

	bool save(string _diroutput);
	ofXml snapshotXml();
    void openKinectBinding(JPParameter *parameter);
	void load2(string _dirinput);
	// Preflight failures leave the graph, cue, inspector and history intact.
	// Success does not yet guarantee all referenced assets were available.
	enum class LoadResult { Success, ReadError, InvalidComposition, UnsupportedVersion, AssetError };
	LoadResult load(string _dirinput);
    void requestSessionLoad(string path, std::function<void(LoadResult)> completion);
    void pollSessionLoad();
    bool sessionPreparing() const { return !requestedSessionPath.empty(); }

	string lastLoadErrorDetail;
    vector<string> loadWarnings;
    static bool validateGroupFile(const string& path, string* errorDetail = nullptr);

	// Returns the box it created (nullptr when the directory maps to no box
	// type), so callers that need to keep a handle - the quick-image panel
	// links a layer to its source box by uid - do not have to guess which
	// entry of `boxes` is theirs.
	JPbox *addBox(string directory, float _x, float _y);

	JPbox *addBox(string dir);
	void triggerCodeOnActiveShader();
	void deleteSelectedShader();
	void keyPressed(int key); // Inline tab renaming and the media IN/OUT fields
	// True while a text surface owned by the boxgroup is accepting keystrokes.
	// ofApp must consult this before acting on any key of its own: the media
	// time fields take BACKSPACE and digits, which would otherwise fall through
	// to the global shortcuts and delete the selected box mid-edit.
	bool wantsKeyCapture() const;
	bool handleInspectorRangeShortcut(int key);
	bool handleMediaInspectorClick(int mouseButton);
	void commitTabRename();
	void cancelTabRename();

	// ACA ESTA TODO LO QUE TENGA QUE VER CON EL INSPECTOR PANEL DIGAMOS :
	// ESTO TE DICE QUE PANEL ESTA ABIERTO. SI EL PANEL QUE ESTA ABIERTO ES -1 ENTONCES EL PANEL NO ESTA ABIERTO

	/*ofColor CmouseOver;
	ofColor Cfront;
	ofColor Cback;
	ofColor Cactive;
	ofColor textcolor;
	*/
	ofFbo *getActiverender();
	int getActiverenderNum();
	void reloadActiveshader();
	void listenToOsc(string _dir, float _val);
	void setDurationGalleryMs(float _ms);
	float getDurationGalleryMs() const;
	// The MAIN crossfade. Duration is milliseconds for a full 0..1 fade; type
	// selects which shader blends the two frames. Both are global settings, so
	// the boxgroup only forwards them to its TransitionSR.
	void setTransitionDurationMs(float _ms);
	float getTransitionDurationMs() const;
	void setTransitionType(int _type);
	int getTransitionType() const;
    string transitionStatus(bool spanish) const;
    const jp_transition::Timeline &mainTransitionState() const;
    bool transitionCompatible(JPbox *a, JPbox *b) const;
    jp_transition::Capabilities transitionCapabilities(JPbox *outgoing, JPbox *incoming, bool seed, const ofFbo *seedSource = nullptr);

	// How far the main crossfade has run, 0..1. 1 means settled.
	float getTransitionLerp() const;
	vector<string> getBoxNames() const;
	bool hasBoxName(string boxName) const;

	// A box the user has marked "TO OUTPUT", addressed by uid rather than name
	// so a rename cannot break a live output bound to it.
	struct OutputCandidate
	{
		string uid;
		// Path-qualified for display, e.g. "gusanos / mirrorquad".
		string label;
	};
	// Marked boxes anywhere in the composition, group children included.
	vector<OutputCandidate> getOutputCandidates() const;
	// ---------------------------------------------------- GO TO FINAL overlays
	struct ResolvedOverlay
	{
		uint64_t layerId = 0;      // the FINAL stack layer this resolves
		JPbox *source = nullptr;   // the box the layer names
		JPbox *terminal = nullptr; // last box of its chain - what gets drawn
		// Null when the layer must not draw this frame: the box is paused, or
		// drawing it would be the final image over itself.
		const ofTexture *texture = nullptr;
	};
	// Rebuilt from scratch every frame, in update(), BEFORE the scheduler runs,
	// so the scheduler and the composite can never disagree within a frame.
	// Never cached across frames: invalidating it would mean hooking every
	// setFboPointer caller plus delete, paste, undo, group and ungroup, and the
	// recompute is a few hundred pointer compares. Holding raw JPbox* is safe
	// precisely because the vector does not outlive the frame.
	vector<ResolvedOverlay> frameOverlays;
	void collectFinalOverlays();
	// This layer's resolution for the current frame, or null when the layer is
	// not a box-backed FINAL layer. Answered from the frame's resolution
	// rather than by walking the graph again per draw call. A non-null entry
	// whose `texture` is null means "this layer must not draw right now".
	const ResolvedOverlay *finalOverlayFor(
		const JPQuickImageLayerState &layer) const;
	// Membership in the FINAL stack, which is what the inspector's FINAL
	// button toggles. A box can back more than one layer, so removing takes
	// them all.
	bool hasFinalLayerForBox(const JPbox *box) const;
	void addFinalLayerForBox(JPbox *box);
	// The stack panel is where a layer is placed, scaled and reordered, and
	// since the top bar no longer carries an entry for it, sending a box to the
	// final is what opens it.
	void openFinalStackPanel();
	void removeFinalLayersForBox(const JPbox *box);
	JPQuickImageLayerState *finalLayerForBox(const JPbox *box);
	JPQuickImageLayerState *finalLayerById(uint64_t id);
	size_t finalStackSize() const { return finalQuickImages.layers.size(); }
	// Read-only view of the stack. The list IS the draw order, so anything that
	// needs to know where a layer sits reads it from here rather than keeping a
	// position of its own.
	const JPQuickImageStackState &finalStack() const { return finalQuickImages; }
	// A box leaving the graph takes its FINAL layers with it, and undo brings
	// them back - the same contract as the severed inlets. Recursive into a
	// group: a layer naming a box INSIDE a deleted group is just as orphaned as
	// one naming the group itself.
	void captureFinalLayersForBox(const JPbox *box,
		vector<JPGraphDetachedFinalLayer> &out);
	void restoreFinalLayers(const vector<JPGraphDetachedFinalLayer> &saved);
	// For the deletes that destroy a box outright, with no history record to
	// hand the layers back from.
	void dropFinalLayersForDestroyedBox(const JPbox *box);
	// Drops every layer whose source box cannot be resolved. Only for the end of
	// load(): loadStack() runs before a single box exists, so a composition
	// saved with a stale row would otherwise reload it forever.
	void pruneOrphanFinalLayers();
	// Marks every box that is on screen this frame without being the active
	// render, so the scheduler keeps it at full rate: overlay chains, and the
	// boxes feeding quick-image layers.
	void applyRenderPins();
	// The list that CONTAINS this box - the main graph, or a preset's children.
	// Consumer scans and chain resolution are only meaningful within one list.
	const vector<JPbox *> *owningList(const JPbox *box) const;
	// Whether this box' pixels are already the final image, directly or as the
	// active render of a group that is itself the active render. Such a box
	// cannot be an overlay: it would be drawn over itself.
	bool feedsActiveRender(const JPbox *box) const;

	// These walk the whole tree, unlike their name-based counterparts which are
	// top-level-only and have callers that rely on that.
	JPbox *findBoxByUid(const string &boxUid) const;
	bool hasBoxUid(const string &boxUid) const;
	ofVec2f getBoxFboSizeByUid(const string &boxUid) const;
	// Re-mint any uid that is empty or duplicated, shallowest box wins. Call
	// after load and after paste, where a shared group file can arrive carrying
	// identities that already exist in this composition.
	void repairBoxUids();
	// Top-level lookup by name. Public only so the live-output config can heal a
	// legacy name-based binding into a uid once, on first resolve.
	JPbox *findTopLevelBoxByName(const string &boxName) const;
	bool toggleBypassForBox(string boxName);
	bool togglePauseForBox(string boxName);
	void pauseSelectedBoxes();
	bool setBypassForBox(string boxName, bool value);
	// FINAL stack, addressed by box name for MIDI.
	bool setFinalLayerForBoxName(const string &boxName, bool value);
	bool toggleFinalLayerForBoxName(const string &boxName);
	JPbox *liveBoxByName(const string &boxName);
	bool setPauseForBox(string boxName, bool value);
	bool selectOpenBoxByName(string boxName);
	bool selectOpenBoxByIndex(int index);
	bool setCueFromSelected();
	bool setCueByIndex(int index);
	bool toggleCueByIndex(int index);
	void clearCue();
	bool applyCue();
	bool hasCue() const;
	bool isCuePreparing() const;
	bool cueBlocksEdits() const;
	const string &cuePreparationError() const { return cueBuildError; }
	void advanceCueWork();
	size_t cueRetiredNodeCount() const { return cueRetirement.size(); }
	JPbox *getInspectorBox();
	JPbox *getCuePreviewBox();
	bool setCueBoxByIndex(int index);
	bool setCueBoxByName(string boxName);
	bool toggleCueBoxByIndex(int index);
	// The box index to cue for the graph currently on screen: the selected box
	// (groupInspectorIndex in group view, openguinumber in main), falling back
	// to that graph's active render when nothing is selected.
	int getCueEntryIndexForCurrentView() const;
	bool hasCueBox() const;
	bool promoteCueToActive();
	bool requestCueApply();
	bool beginCueDraftForActiveShader();
	void clearCueDraft();
	bool applyCueDraftToSource();
	void setCuePanelLayout(float x, float y, float w, float h);
	void getCuePanelLayout(float &x, float &y, float &w, float &h) const;
	// Surface-stack integration. The inspector, the cue panel and the mapping
	// panel are surfaces like any other, so each needs a rect to block clicks
	// with and the inspector needs a way to be dismissed from outside.
	bool isMappingShaderBox(JPbox *box) const;
	void closeInspector();
	ofRectangle getInspectorBounds() const;
	ofRectangle getInspectorHeaderBounds() const { return inspectorHeaderBounds; }
	ofRectangle getInspectorBodyViewport() const { return inspectorBodyViewport; }
	const InspectorLayoutMetrics &getInspectorLayoutMetrics() const
		{ return inspectorLayout; }
	float getInspectorContentHeight() const { return inspectorContentHeight; }
	float getInspectorScrollY() const { return inspectorScrollY; }
	float getInspectorMaxScrollY() const { return inspectorMaxScrollY; }
	void setInspectorScrollNormalized(float normalized);
	// Set by ofApp so the canvas also yields to surfaces this class does not
	// own - the MIDI panel, the shader editor, the save modal, dropdowns.
	void setExternalGuiHitTest(std::function<bool(float, float)> fn);
	void setExternalTextCaptureTest(std::function<bool()> fn);

	// --- Multi-select, the way every design program does it ----------------
	//
	// SHIFT while dragging a marquee ADDS to the selection instead of replacing
	// it. CTRL clicking a box toggles that one box and leaves the rest alone.
	// Named predicates rather than inline ofGetKeyPressed calls because the main
	// view and the group view both ask, and a mismatch between them would be
	// invisible until someone used whichever one was wrong.
	void setControllers();
	void clearSelection();
	bool selectionAddModifier() const;      // shift
	bool selectionToggleModifier() const;   // ctrl
	void toggleBoxSelection(int index);
	bool isBoxSelected(int index) const;
	const vector<int> &getSelectedBoxIndices() const { return selectedBoxIndices; }

	// Union of what a shift-drag kept and what the marquee is touching now.
	// Order-stable and DUPLICATE-FREE: the multi-drag walks this list and moves
	// each entry, so a box listed twice travels at double speed and slides out
	// of the group. Pure, so that invariant can be tested directly.
	static void mergeSelection(vector<int> &target, const vector<int> &base,
							   const vector<int> &marqueeHits);

	// The suppression half of the space-pan rule, without reading the keyboard.
	// Split out so it can be tested: whether space is physically down is trivial,
	// but "is a text field eating the keyboard right now" is where this goes
	// wrong, and panning the canvas while someone types a filename is the bug.
	bool spacePanAllowed() const;
	ofRectangle getCuePanelBounds();
	ofRectangle getMappingPanelBounds() const;
	void setMappingPanelLayout(float x, float y, float w, float h);
	void getMappingPanelLayout(float &x, float &y, float &w, float &h) const;
	// CUE target helpers (main boxes or preset boxes depending on context)
	vector<JPbox *>& getCueTargetBoxes();
	int getCueTargetBoxSize() const;
	JPbox *getCueTargetBoxAt(int index) const;
	int &getCueTargetActiveRender();
	// True when the active cue belongs to the graph currently on screen
	// (main graph in main view, or the active preset in group view).
	bool cueTargetsCurrentView() const;
	// Real index (within the current graph) of the selected/inspected box.
	int cueSelectedIndex() const;
	// Name lookup scoped to the cue's target graph (preset-aware findBoxIndexByName).
	int findCueTargetBoxIndexByName(const string &boxName) const;
	int getMaxParameterCount() const;
	int getOpenParameterCount() const;
	JPParameter *getOpenParameterAtIndex(int parameterIndex) const;
	// Maps a bind slot (what the MIDI panel calls "parameter N", counting from
	// the top of the inspector) onto an index into the box's parameter array.
	//
	// These are not the same thing for media boxes. The inspector deliberately
	// lays "scale ratio" out first, ahead of scalex, but the parameter array
	// keeps it last so saved compositions stay readable in order. Binding
	// straight to the array index therefore pointed knob 1 at the SECOND row on
	// screen. Slots now follow what you see.
	//
	// Order is: visible rows top to bottom, then any parameter the inspector
	// hides behind the transport card (speed/position/play/strech). Appending
	// rather than dropping them keeps those bindable instead of silently
	// removing four slots.
	vector<int> getBindableParameterOrder(JPbox *box) const;
	int resolveBindableParameterIndex(JPbox *box, int slot) const;
	bool setOpenBoxParameterAtIndex(int parameterIndex, float value);
	// Drive one named box directly. Used as the fallback when no inspector is
	// open, so a parameter bind still moves the box it was made against.
	bool setBoxParameterAtIndex(string boxName, int parameterIndex, float value);
	bool setLastBoxOnOff(bool value);

	bool mouseOverGui();
	ofVec2f screenToCanvas(const ofVec2f &screen) const;
	ofVec2f canvasToScreen(const ofVec2f &canvas) const;
	ofVec2f screenDeltaToCanvas(const ofVec2f &screenDelta) const;
	// Preserve a usable view; frame the graph only when every box is offscreen.
	bool ensureBoxesVisible(const ofRectangle &available);

	// void setVideoGrabberPointer(ofVideoGrabber &_ofvideograb);
	void clear();
	ofTexture *getActiveTexture();
	/***************GETTERS **************************/
	int getBoxesSize();

	bool draw_SelectionRect = false;
	ofVec2f lastMouseClick;
	float viewportZoom = 1.0f;
	ofVec2f viewportPan = ofVec2f(0, 0);
	bool viewportPanning = false;

	// Tab system - contextual navigation
	// activeTab: 0 = MAIN, 1+ = direct child presets of current context
	// activeGroupPath: empty = MAIN, [i] = preset at boxes[i], [i,j] = nested preset
	int activeTab = 0;
	vector<int> activeGroupPath;
	float tabBarOffsetY = 40; // Offset for screen-level tabs above the boxgroup tabs (clearance below the top screen-tab bar)
	struct GroupTabItem { int index; string name; ofRectangle bounds; };
	struct GroupTabLayout {
		ofRectangle bar, previous, next, search;
		vector<GroupTabItem> items;
		bool canPrevious = false, canNext = false;
	};
	string lastGroupTabClickUid;
	uint64_t lastGroupTabClickTime = 0;
	mutable int firstVisibleGroupTab = 1;
	mutable vector<int> tabLayoutPath;
	mutable string tabSelectionUid;
	mutable float tabAvailableWidth = -1;
	mutable string tabContextUid;
	mutable std::map<string, int> groupTabPages;
	struct GroupEntry { string uid, label; vector<int> path; };
	vector<GroupEntry> groupEntries() const;
	vector<GroupEntry> filteredGroups() const;
	bool navigateGroupUid(const string &uid, bool showBox = false);
	void openGroupSearch();
	void closeGroupMenu();
	void drawGroupMenu();
	bool groupTabsMousePressed(int x, int y, int button);
	bool groupMenuKeyPressed(int key);
	bool groupMenuScroll(float delta);
	ofRectangle groupMenuBounds() const;
	void performGroupMenuAction();
	bool groupMenuOpen = false, groupSearchMode = false, groupSearchFocused = false;
	string groupSearchText, groupMenuTargetUid;
	int groupMenuSelection = 0, groupMenuFirst = 0;
	ofVec2f groupMenuAnchor;
	bool handleGroupShortcut(int key, bool control, bool alt, bool shift);
	GroupTabLayout groupTabLayout() const;
	bool scrollGroupTabs(float delta);
	void drawTabs();
	int getTabAtScreenPos(int screenX, int screenY) const;
	bool handleTabClick();

	// Inline tab rename state
	bool tabRenaming = false;
	int tabRenameTabIndex = -1; // Which tab (0-based across all tabs) is being renamed
	string tabRenameBuffer;
	int tabRenameCursor = 0;

	// Get indices of direct child presets in the current context (MAIN or active preset)
	vector<int> getDirectChildPresetIndices() const;

	// Navigate into a child preset tab
	bool navigateToChildPreset(int childIndex);

	// Navigate back to a breadcrumb level (0 = MAIN, 1 = first level, etc.)
	bool navigateToBreadcrumbLevel(int level);

	JPbox_preset *getActivePreset() const;
	bool isGroupViewActive() const { return !activeGroupPath.empty(); }
	void ensureTabStateSize();

	// Max recursion depth for preset traversal (safety against infinite loops)
	static const int MAX_PRESET_DEPTH = 128;
	int groupPreviewBoxIndex = -1; // sub-box index for double-click preview in group view
	int groupInspectorIndex = -1; // sub-box index for inspector in group view (separate from openguinumber)

	// Boxes added INTO a group while a cue was active. They live in the preset's
	// boxes immediately, but are staged: removed on cancel, kept on apply. (Boxes
	// added to the MAIN graph use cueState.cueAddedRealIndices instead.)
	vector<std::pair<JPbox_preset *, JPbox *>> cueAddedGroupBoxes;

	// Per-tab zoom/pan state (index 0 = main, 1+ = preset tabs)
	vector<float> tabZooms;
	vector<ofVec2f> tabPans;

	vector<JPcontroller *> controllers; // ESTE ARRAY ES DINAMICO , QUIERE DECIR QUE DEPENDE DE CUANDO CAMBIEN LOS COSOS
										// ESTO ES SOLO PARA QUE LERPEE LOS VALORES HACIA ESTO.
	JPComplexSlider *audioShapingDragSlider = nullptr;
	int audioShapingDragControl = JPComplexSlider::AUDIO_SHAPING_NONE;
	JPComplexSlider *rangeDragSlider = nullptr;
	int rangeDragHandle = 0;
	vector<JPExposeButton *> exposeButtons; // Expose buttons for group view inspector
	// One per colour triple on the inspected box: a swatch showing what its
	// three 0..1 channels add up to. Built in setControllers beside the rows
	// and painted in the same clipped loop, like the lock and range buttons.
	//
	// Holds POINTERS to the three parameters, not indices: setControllers
	// reorders rows under usesCanonicalOrder, so controllers[i] does not
	// correspond to parameter i and an index would drift.
	struct InspectorColorSwatch
	{
		ofRectangle bounds;
		JPParameter *r = nullptr;
		JPParameter *g = nullptr;
		JPParameter *b = nullptr;
	};
	vector<InspectorColorSwatch> inspectorColorSwatches;

	// A small dim breadcrumb above each run of exposed rows, naming the group and
	// box they came from. The origin used to be jammed into every row's own label
	// as "group.box.param", which truncated to uselessness ("group12.edges...")
	// exactly when there was nesting to explain.
	struct ExposedOriginHeader
	{
		ofRectangle bounds;
		string text;
	};
	vector<ExposedOriginHeader> exposedOriginHeaders;

	vector<ofRectangle> parameterLockButtons;
	vector<ofRectangle> parameterRangeButtons;
	vector<JPbox *> boxes;				// TODOS LOS SHADERRENDERS QUE TIENE EL OBJETO.

	int openguinumber = -1;
	int controllerselected; // ME INDICA QUE VARIABLE ESTA AGARRADA
	bool activeSequence; //SECUENCIA ACTIVA
	// La secuencia se arma POR VISTA: vacío = grafo principal, si no la ruta
	// (misma convención que activeGroupPath) al boxgroup que la tiene armada.
	// Así un grupo puede ciclar sus hijos mientras el main hace otra cosa.
	vector<int> sequenceViewPath;
	struct ProfileEntry
	{
		string name;
		float averageMs = 0.0f;
		float peakMs = 0.0f;
	};
	struct ProfileSnapshot
	{
		float parametersMs = 0.0f;
		float groupViewMs = 0.0f;
		float mainGraphMs = 0.0f;
		float cueDraftMs = 0.0f;
		float transitionMs = 0.0f;
		vector<ProfileEntry> boxes;
	};
	void setProfilingEnabled(bool enabled) { profilingEnabled = enabled; }
	const ProfileSnapshot &getProfileSnapshot() const { return profileSnapshot; }
	void setRequiredRenderSources(const vector<string> &names)
	{
		requiredRenderSources = names;
	}
	void groupSelectedBoxes();
	// Dissolves every group in the selection back into the current view, as one
	// undo step. Returns false when the selection holds no group.
	bool ungroupSelectedBoxes();

	// Clipboard - copy/paste across main and group views
	string clipboardXml;
	void copySelectedBoxes();
	void pasteBoxes();

	// SECUENCIA / GALERÍA POR VISTA. Se arma en la vista que estás mirando:
	// 'e' dentro de un boxgroup cicla SUS hijos 1x1 (el resto queda apagado) y
	// sigue corriendo aunque navegues a otra pestaña; en MAIN cicla las cajas
	// de arriba. Es el mismo camino que /setactivecycle y el botón MIDI.
	void toggleSequenceForCurrentView();
	// Suelta la secuencia y devuelve a ON las cajas que apagó.
	void disarmSequence();
	bool isSequenceArmedOnCurrentView() const;
	// "MAIN" o el nombre del grupo armado, para el overlay de diagnóstico.
	string sequenceViewLabel() const;

	// Shader editor pointer (set by ofApp)
	JPShaderEditor* shaderEditor = nullptr;
private:
	bool viewportVisibilityPending = false;
	bool profilingEnabled = false;
	ProfileSnapshot profileSnapshot;
	void recordProfileValue(float &average, float &peak, float sampleMs);
	vector<string> requiredRenderSources;
	void scheduleTopLevelRenders();
	enum CueMode
	{
		CUE_NONE,
		CUE_NORMAL_PREVIEW,
		CUE_DRAFT_CHAIN,
		CUE_PREPARING,
		CUE_ERROR
	};
	enum CueMonitorMode
	{
		CUE_MONITOR_FINAL_OUTPUT,
		CUE_MONITOR_SELECTED_BOX
	};
	enum CueDirtyFlag
	{
		CUE_DIRTY_NONE = 0,
		CUE_DIRTY_PARAMS = 1 << 0,
		CUE_DIRTY_BYPASS_PAUSE = 1 << 1,
		CUE_DIRTY_LINKS = 1 << 2,
		CUE_DIRTY_ADDED = 1 << 3,
		CUE_DIRTY_DELETED = 1 << 4,
		CUE_DIRTY_STAGED_ACTIVE = 1 << 5,
		CUE_DIRTY_PRESET_ACTIVE = 1 << 6
	};

	struct CueState
	{
		CueMode mode = CUE_NONE;
		int sourceIndex = -1;
		int previewIndex = -1;
		int draftInspectorRealIndex = -1;
		vector<JPbox *> draftBoxes;
		vector<int> draftRealIndices;
		vector<int> dirtyDraftRealIndices;
		vector<unsigned int> draftDirtyFlags;
		vector<int> cueAddedRealIndices;
		vector<JPParameterGroup> draftBaselineParameters;
		vector<bool> draftBaselineOnOff;
		vector<bool> draftBaselineBypass;
		JPbox *draftSourceBox = nullptr;
		JPbox *draftOutputBox = nullptr;
		int draftOutputRealIndex = -1;
		int stagedActiveRenderIndex = -1;
		JPbox_preset *targetPreset = nullptr; // null = main boxes, non-null = preset boxes in group view
	};

	vector<JPTooglelist *> botones_modo;
	vector<JPToogle *> botones_speed;
	vector<JPSlider *> sliders_speed;

	int *activerender;

	void draw_cursorrect();
	vector<JPParameter *> getInspectorActionParameters() const;
	void rebuildControllersIfLayoutStale();
	// Exposing a parameter applies immediately and is never staged by the cue.
	void setExposedParamDirect(int childIndex, int controllerIndex, bool exposed);
	// Set when an expose toggle changed; consumed by rebuildControllersIfLayoutStale.
	bool exposedParamsDirty = false;
	void setupShaderRendersFromDataFolder(); // Esta es para que levante todos
	int findBoxIndexByName(string boxName) const;
	JPbox *findBoxByName(string boxName) const;

	ofTrueTypeFont *font_p;

	void setinspectorsetactiveparams();
	void draw_paramswindow(); // Dibuja la ventanita del inspector.
	struct InspectorInputRow
	{
		int linkIndex = -1;
		ofRectangle bounds;
		ofRectangle upButton;
		ofRectangle exposeButton;
		ofRectangle unlinkButton;
	};
	float layoutInspectorInputRows(JPbox *box, float startY);
	void drawInspectorInputRows(JPbox *box);
	bool handleInspectorInputClick(JPbox *box);
	// mouseButton is threaded in because the cycling chips (BPM rate, audio
	// source, audio division, automation pattern) step BACKWARDS on a right
	// click. Every other control in here stays left-only.
	bool handleInspectorAutomationClick(int mouseButton);
	bool handleInspectorLockClick();
	bool handleInspectorRangeClick();
	bool moveInspectorInputUp(JPbox *box, int linkIndex);
	bool unlinkInspectorInput(JPbox *box, int linkIndex);
	class JPbox_preset *getInspectorInputOwnerPreset() const;
	bool isInspectorTextureInputExposed(
		JPbox *box, int linkIndex) const;
	bool toggleInspectorTextureInputExposure(
		JPbox *box, int linkIndex);
	void drawCuePreview();
	// srcNorm is the normalized part of each texture to sample. It defaults to
	// the whole frame: this is also the main render screen, the node editor
	// background and the cue preview, and only the live output path crops.
	void drawLiveOutput(float x, float y, float w, float h,
		const ofRectangle &srcNorm = ofRectangle(0.0f, 0.0f, 1.0f, 1.0f));
	JPbox *getCueDraftSourceBox();
	JPbox *getCueDraftBoxForRealIndex(int index) const;
	// Draft counterpart of a node currently visible in MAIN or a nested group.
	JPbox *getCueDraftBoxForCurrentViewIndex(int index) const;
	JPbox *getEditableBoxForRealIndex(int index);
	bool beginCueDraftForBoxIndex(int index);
	bool buildCueDraftGraph(int sourceIndex);
	bool collectCueDraftPath(int currentIndex, int activeIndex, vector<int> &path, vector<bool> &visiting);
	JPbox *cloneBoxForCueDraft(int index);
	string makeNameFromDirectory(const string &directory) const;
	string makeUniqueBoxName(const string &baseName) const;
	string makeUniqueBoxName(const string &baseName, const vector<JPbox *> &checkBoxes) const;
	vector<JPbox *> *getCurrentViewBoxes();
	int *getCurrentViewActiveRenderPointer();
	void updateSequence();
	// Enciende sólo el render activo del grupo y su cadena de entrada.
	void applySequenceActiveOnly(JPbox_preset *preset, int activeIndex);
	JPbox_preset *presetAtPath(const vector<int> &path) const;
	vector<JPbox *> *boxesForPath(const vector<int> &path);
	int *activeRenderPointerForPath(const vector<int> &path);
	string makeNextGroupName(const vector<JPbox *> &siblings) const;
	int findCueDraftCloneIndexForRealIndex(int index) const;
	bool isCueSourceIndex(int index) const;
	bool isCueDraftRealIndex(int index) const;
	bool isCueAddedRealIndex(int index) const;
	bool isCueDeletedRealIndex(int index) const;
	bool isRealIndexDraftEditable(int index) const;
	bool isCueDraftDirty(int index) const;
	unsigned int getCueDraftDirtyFlags(int index) const;
	bool isCueDraftMode() const;
	bool isCueNormalPreviewMode() const;
	bool setCueStagedActiveRenderIndex(int index);
	void markCueDraftDirty(int index, unsigned int flags = CUE_DIRTY_PARAMS);
	void removeCueDraftDirty(int index, unsigned int flags = 0);
	void addCueAddedRealIndex(int index);
	bool revertCueDraftBox(int index);
	void removeCueAddedBoxesFromRealGraph();
	// Remove group-internal boxes added during a cue (cancel path). Deletes each
	// from its preset and fixes activeRender/selection.
	void removeCueAddedGroupBoxes();
	bool commitCueDraftLink(int targetRealIndex, int linkIndex, int sourceRealIndex);
	void copyCueDraftLinksToReal(int realIndex);
	vector<int> getCueDirtyIndices(unsigned int mask = 0) const;
	string getCueDirtySummary() const;
	void copyEditableBoxState(JPbox *destination, JPbox *source);
	struct PresetLinkAssignment
	{
		vector<string> presetPath;
		string boxName;
		string samplerName;
		string sourceName;
		bool connected = false;
	};
	void copyBoxLinksByName(JPbox *destination, JPbox *source,
		const vector<JPbox *> &destinationSiblings);
	void snapshotPresetLinks(class JPbox_preset *preset,
		vector<PresetLinkAssignment> &assignments,
		const vector<string> &presetPath = {}) const;
	void restorePresetLinks(class JPbox_preset *preset,
		const vector<PresetLinkAssignment> &assignments);
	// Recursively copy a preset's internal sub-box param/onoff/bypass/active state
	// (used to seed a preset draft clone from the live box, and to write staged
	// preset edits back on apply). Only mirrors editable state, not structure.
	void copyPresetInternalState(class JPbox_preset *destination, class JPbox_preset *source);
	bool synchronizeCuePresetStructure(
		class JPbox_preset *destination,
		class JPbox_preset *source);
	void snapshotPresetActiveRenders(class JPbox_preset *source, vector<int> &values) const;
	void restorePresetActiveRenders(class JPbox_preset *destination, const vector<int> &values, int &valueIndex) const;
	class JPbox_preset *getDraftPresetForCurrentView() const;
	void setPresetActiveOnlyBox(class JPbox_preset *preset, int index);
	// The draft-tree box the inspector currently edits (navigates the global cue
	// draft by activeGroupPath + the selected sub-box). Null when not cueing.
	JPbox *getDraftBoxForCurrentInspector();
	// Render a dirty preset draft: re-render its shader sub-boxes (so staged edits
	// preview) but mirror the LIVE output for source boxes (camera/video/spout/ndi/
	// image) instead of re-opening their devices, recursing into nested presets.
	void renderPresetDraftMirroringLive(class JPbox_preset *draftPreset, class JPbox_preset *livePreset);
	void processPendingCueApply();
	void requestCueRebuild();
	void processPendingCueRebuild();
	bool rebuildCueAfterGraphChange();
	void rewireCueDraftGraph();
	void updateCueDraftGraph();
	void copyParametersByNameOrIndex(JPParameterGroup &destination, JPParameterGroup &source);
	void setupGalleryDurationSlider();
	void drawGalleryDurationSlider();
	void setupDefaultCuePanelLayout();
	void clampCuePanelLayout();
	bool mouseOverCueHeader() const;
	bool mouseOverCueResizeHandle() const;
	bool mouseOverCueCloseIcon() const;
	bool mouseOverCueFullscreenIcon() const;
	bool mouseOverCueApplyIcon() const;
	bool mouseOverCueMonitorModeIcon() const;
	void updateBoxSelection();

	void zoomViewport(const ofVec2f &screenAnchor, float zoomFactor);
	void panViewport(const ofVec2f &screenDelta);
	bool boxIntersectsSelection(JPbox *box) const;
	// Removes a box from the main graph. With `detachedOut` the box is handed
	// over ALIVE for the history to hold; without it, it is destroyed as before.
	bool deleteBoxAtIndex(int index, JPGraphDetachedBox *detachedOut = nullptr);
	bool deleteSelectedBoxes();

	std::function<bool(float, float)> externalGuiHitTest;

	// Set by ofApp: "a text field owns the keyboard right now". The canvas needs
	// it because SPACE is a pan gesture here but a printable character in a
	// field, and JPboxgroup only knows about its own two fields
	// (wantsKeyCapture) - the options, live-output, split, save-modal and shader
	// search fields all live in ofApp.
	std::function<bool()> externalTextCaptureTest;

	// True when space+drag should pan instead of doing whatever that button
	// normally does. Read only when a drag is ARMED, never mid-drag - see the
	// comment at the arm site.
	bool isSpacePanHeld() const;

	float inspectorwindow_width;
	float inspectorwindow_height;
	float inspectorwindow_x;
	float inspectorwindow_y;
	float inspectorwindow_sepy; // Esta es para el espacio que hay entre distintos sliders.
	InspectorLayoutMetrics inspectorLayout;
	float inspectorScrollY = 0.0f;
	float inspectorMaxScrollY = 0.0f;
	float inspectorContentHeight = 0.0f;
	ofRectangle inspectorHeaderBounds;
	ofRectangle inspectorBodyViewport;
	ofRectangle inspectorScrollbarTrack;
	ofRectangle inspectorScrollbarThumb;
	bool inspectorScrollbarDragging = false;
	float inspectorScrollbarDragOffset = 0.0f;
	JPbox *inspectorScrollOwner = nullptr;
	bool inspectorRelayoutForClamp = false;
	ofRectangle inspectorInputsHeaderBounds;
	bool inspectorInputsExpanded = true;
	vector<InspectorInputRow> inspectorInputRows;
	struct MediaInspectorLayout
	{
		ofRectangle card, fit, restart, previous, play, next, direction,
			loop, speed, timeline, inButton, inField, outButton, outField,
			mute, volume;
		void clear() { *this = MediaInspectorLayout(); }
	} mediaInspector;
	bool mediaInspectorPlayableBuilt = false;
	int mediaTimeFieldFocus = 0;
	string mediaTimeFieldBuffer;

	bool mediaTimelineDragging = false;
	int mediaRangeDragging = 0;
	void layoutMediaInspector(JPMediaInspectable *media, float &cursorY);
	void drawMediaInspector(JPMediaInspectable *media);
	// FINAL card: the layer's opacity and whether it follows the chain, plus
	// which box is actually being drawn. Placement and stacking order live in
	// the FINAL panel, which owns the stack. Only laid out while the box is in
	// the stack, so every other box' panel is unchanged.
	struct FinalOverlayInspectorLayout
	{
		ofRectangle card, follow, opacityBar;
		void clear() { *this = FinalOverlayInspectorLayout(); }
	} finalOverlayInspector;
	bool finalOverlayOpacityDragging = false;
	void layoutFinalOverlayInspector(JPbox *box, float &cursorY);
	void drawFinalOverlayInspector(JPbox *box);
	bool handleFinalOverlayInspectorClick();
	struct InspectorParameterGroupHeader
	{
		int layerIndex = -1;
		ofRectangle bounds;
	};
	vector<InspectorParameterGroupHeader>
		advancedMappingParameterHeaders;
	bool inspectorBodyContains(float x, float y) const;
	bool handleInspectorScrollbarPressed(float x, float y);

	JPBang inspectorsetactive;			 // ESTE BANG ES PARA SETEAR QUE EL QUE ESTA ABIERTO EN EL INSPECTOR PONGA COMO ACTIVE EN EL RENDER DE SALIDA
	JPBang inspectorreload;				 // ESTE BANG ES PARA SETEAR QUE EL QUE ESTA ABIERTO EN EL INSPECTOR PONGA COMO ACTIVE EN EL RENDER DE SALIDA
	JPBang inspectorrandom;              // Randomiza todos los parametros del shader en el inspector
	JPBang inspectordefault;
	JPBang inspectorsavedefault;
	JPBang editbutton;                   // Boton EDIT para abrir el shader en el editor de codigo
	JPBang mappingbutton;                // Enters the corner-pin mapping editor
	JPBang paintbutton;                  // Opens the paint canvas editor
	JPBang camerarefreshbutton;          // Re-enumerates camera capture devices
	JPBang tooutputbutton;               // Marks the box selectable as a live output source
	JPBang finaloverlaybutton;           // GO TO FINAL: composites this chain over the final image
	std::array<ofRectangle, 3> kinectStreamButtons;
	std::array<ofRectangle, 2> captureSourceButtons;
	ofRectangle screenDisplayModeButton, screenWindowModeButton;
	ofRectangle particlesStatusRect;
	ofRectangle screenSelectButton, screenResumeButton, screenStopButton, screenStatusRect;
	ofRectangle youtubeUrlField, youtubeStreamButton, youtubeCacheButton, youtubeStatusRect;
	std::vector<ofRectangle> screenMonitorButtons;
	float inspectorwindow_setactivesize; // Para el size del setactive:

	void draw_conections();
	struct MappingParameterIndices
	{
		int topLeftX = -1;
		int topLeftY = -1;
		int topRightX = -1;
		int topRightY = -1;
		int bottomRightX = -1;
		int bottomRightY = -1;
		int bottomLeftX = -1;
		int bottomLeftY = -1;
		int feather = -1;
		bool valid() const;
	};
	struct MappingQuad
	{
		ofVec2f topLeft;
		ofVec2f topRight;
		ofVec2f bottomRight;
		ofVec2f bottomLeft;
	};
	MappingParameterIndices getMappingParameterIndices(JPbox *box) const;
	bool isAdvancedMappingShaderBox(JPbox *box) const;
	bool mappingTargetMatchesCurrentView() const;
	JPbox *getMappingEditBox();
	JPbox_shader *getAdvancedMappingEditBox();
	MappingQuad getMappingQuad(JPbox *box) const;
	bool isValidMappingQuad(const MappingQuad &quad) const;
	ofVec2f projectMappingPoint(const MappingQuad &quad, const ofVec2f &uv) const;
	ofRectangle getMappingPreviewRect(float width, float height) const;
	ofRectangle getMappingPanelPreviewRect() const;
	void drawMappingGrid(const MappingQuad &quad, float x, float y,
		float width, float height);
	void drawMappingHandles(const MappingQuad &quad, float x, float y,
		float width, float height, bool visible);
	void drawMappingPanel();
	void setupDefaultMappingPanelLayout();
	void clampMappingPanelLayout();
	enum MappingPanelAction
	{
		MAPPING_PANEL_GUIDES = 0,
		MAPPING_PANEL_GRID,
		MAPPING_PANEL_RENDER_GUIDES,
		MAPPING_PANEL_CLOSE
	};
	ofRectangle getMappingPanelActionBounds(
		MappingPanelAction action) const;
	bool mouseOverMappingPanel() const;
	bool mouseOverMappingPanelHeader() const;
	bool mouseOverMappingPanelResizeHandle() const;
	bool mouseOverMappingPanelCloseIcon() const;
	bool toggleMappingRenderGuides();
	bool updateMappingCorner(int corner, float x, float y, float width, float height);
	void markMappingParameterChanged();
	int getAdvancedMappingParameterLayer(const string &name) const;
	void drawAdvancedMappingParameterHeaders(JPbox *box);
	bool handleAdvancedMappingParameterHeaderClick(JPbox *box);

	enum AdvancedMappingTool
	{
		ADVANCED_MAPPING_PEN = 0,
		ADVANCED_MAPPING_MESH,
		ADVANCED_MAPPING_ELLIPSE,
		ADVANCED_MAPPING_MOVE
	};
	// Which shape the move tool is acting on. Persists across drags so the
	// bounding box stays on screen between a move and a resize.
	enum AdvancedMappingMoveTarget
	{
		ADVANCED_MAPPING_TARGET_SURFACE = 0,
		ADVANCED_MAPPING_TARGET_MASK
	};
	enum AdvancedMappingDragKind
	{
		ADVANCED_MAPPING_DRAG_NONE = 0,
		ADVANCED_MAPPING_DRAG_MASK_ANCHOR,
		ADVANCED_MAPPING_DRAG_MASK_IN,
		ADVANCED_MAPPING_DRAG_MASK_OUT,
		ADVANCED_MAPPING_DRAG_SURFACE_CORNER,
		ADVANCED_MAPPING_DRAG_SURFACE_HANDLE,
		ADVANCED_MAPPING_DRAG_MOVE_SHAPE,
		ADVANCED_MAPPING_DRAG_SCALE_SHAPE,
		ADVANCED_MAPPING_DRAG_ROTATE_SHAPES,
		ADVANCED_MAPPING_DRAG_MASK_MARQUEE,
		ADVANCED_MAPPING_DRAG_CREATE_ELLIPSE
	};
	// Toolbar order is the grouping the user sees: pick a layer, pick a tool,
	// shape what the tool selected, reference image, file in/out. Layers must
	// stay first and contiguous - the click and draw code identifies them by
	// index alone.
	enum AdvancedMappingToolbarAction
	{
		ADVANCED_MAPPING_LAYER_1 = 0,
		ADVANCED_MAPPING_LAYER_2,
		ADVANCED_MAPPING_LAYER_3,
		ADVANCED_MAPPING_LAYER_4,
		ADVANCED_MAPPING_TOOL_MESH,
		ADVANCED_MAPPING_TOOL_PEN,
		ADVANCED_MAPPING_TOOL_ELLIPSE,
		ADVANCED_MAPPING_TOOL_MOVE,
		ADVANCED_MAPPING_BEZIER,
		ADVANCED_MAPPING_SMOOTH,
		ADVANCED_MAPPING_BOOLEAN_UNION,
		ADVANCED_MAPPING_BOOLEAN_DIFFERENCE,
		ADVANCED_MAPPING_FIT,
		ADVANCED_MAPPING_GUIDE,
		ADVANCED_MAPPING_SVG_IMPORT,
		ADVANCED_MAPPING_SVG_EXPORT,
		ADVANCED_MAPPING_TOOLBAR_COUNT
	};
	ofRectangle getAdvancedMappingToolbarBounds(
		AdvancedMappingToolbarAction action) const;
	ofRectangle getAdvancedMappingHeaderActionBounds(bool newShape) const;
	bool advancedMappingBezierActive(
		const JPbox_shader::AdvancedMappingLayer &layer) const;
	// Bounding box of the move tool's current target, in normalized space, and
	// its four corner handles in screen space. Returns false when the target
	// has no usable outline (an empty or two node mask).
	bool getAdvancedMappingMoveBox(
		const JPbox_shader::AdvancedMappingLayer &layer,
		ofRectangle &box) const;
	ofVec2f getAdvancedMappingRotationHandle(
		const ofRectangle &box, const ofRectangle &preview) const;
	void syncAdvancedMappingMaskSelection(
		const JPbox_shader::AdvancedMappingLayer &layer);
	bool advancedMappingBooleanSelectionValid(
		const JPbox_shader::AdvancedMappingLayer &layer) const;
	void applyAdvancedMappingBoolean(JPbox_shader *box,
		JPMappingBooleanOperation operation);
	void drawAdvancedMappingPanel();
	// interactive: only the editor panel passes true. The render window draws
	// the same overlay in another GL context, where editor chrome (move box,
	// handles, hover highlight) has no meaning and the mouse is not ours.
	void drawAdvancedMappingOverlay(float x, float y,
		float width, float height, bool includeHandles,
		bool interactive = false);
	bool updateAdvancedMappingMousePressed(int mouseButton);
	bool updateAdvancedMappingMouseDragged(int mouseButton);
	bool updateAdvancedMappingMouseReleased(int mouseButton);
	bool updateAdvancedMappingMouseScrolled(int x, int y, float scrollY);
	void clampAdvancedMappingView();
	ofVec2f projectAdvancedMappingPoint(
		const JPbox_shader::AdvancedMappingLayer &layer,
		const ofVec2f &uv) const;
	void markAdvancedMappingChanged(JPbox_shader *box,
		int layerIndex, bool maskChanged);

	bool mappingEditActive = false;
	bool mappingGuidesVisible = true;
	bool mappingGridVisible = false;
	bool mappingRenderGuidesVisible = false;
	int mappingTargetIndex = -1;
	vector<int> mappingTargetGroupPath;
	int mappingDraggedCorner = -1;
	float mappingPanelX = 24.0f;
	float mappingPanelY = 96.0f;
	float mappingPanelW = 560.0f;
	float mappingPanelH = 350.0f;
	bool mappingPanelDragging = false;
	bool mappingPanelResizing = false;
	bool mappingPanelPointerCaptured = false;
	ofVec2f mappingPanelDragStartMouse;
	ofVec2f mappingPanelDragStartPos;
	ofVec2f mappingPanelResizeStartSize;
	AdvancedMappingTool advancedMappingTool = ADVANCED_MAPPING_MESH;
	AdvancedMappingDragKind advancedMappingDragKind =
		ADVANCED_MAPPING_DRAG_NONE;
	int advancedMappingDragIndex = -1;
	int advancedMappingSelectedMaskContour = -1;
	int advancedMappingSelectedMaskNode = -1;
	vector<int> advancedMappingSelectedMaskContours;
	vector<JPMappingMaskItem> advancedMappingSelectedMaskItems;
	// Bezier edge handles are off until asked for, so a fresh surface is a
	// plain corner-pin quad. See advancedMappingBezierActive for how a layer
	// that already carries a curve overrides this.
	bool advancedMappingBezierEnabled = false;
	AdvancedMappingMoveTarget advancedMappingMoveTarget =
		ADVANCED_MAPPING_TARGET_SURFACE;
	// A move or scale writes snapshot + offset rather than accumulating a per
	// frame delta, so a dropped or replayed mouse frame lands in the same
	// place. The preview rect is captured too: clampMappingPanelLayout can
	// resize the panel mid drag, which would otherwise teleport the shape.
	JPbox_shader::AdvancedMappingLayer advancedMappingDragSnapshot;
	ofRectangle advancedMappingDragPreview;
	ofVec2f advancedMappingDragStartUv;
	ofVec2f advancedMappingScaleAnchor;
	ofVec2f advancedMappingScaleHandle;
	ofVec2f advancedMappingRotationPivot;
	float advancedMappingRotationStartAngle = 0.0f;
	vector<int> advancedMappingDragContours;
	ofVec2f advancedMappingMarqueeStart;
	ofVec2f advancedMappingMarqueeEnd;
	bool advancedMappingMarqueeAdditive = false;
	bool advancedMappingEllipseValid = false;
	int advancedMappingDragLayer = -1;
	int advancedMappingDragContour = -1;
	float advancedMappingViewZoom = 1.0f;
	ofVec2f advancedMappingViewCenter = ofVec2f(0.5f, 0.5f);
	bool advancedMappingViewPanning = false;
	bool advancedMappingRightPanPending = false;
	int advancedMappingPendingDeleteContour = -1;
	int advancedMappingPendingDeleteNode = -1;
	ofVec2f advancedMappingViewPanStartMouse;
	ofVec2f advancedMappingViewPanStartCenter;

    struct PreparedSession {
        struct LegacyOverlay { JPbox *box; float opacity; int order; };
        string path, error;
        uint64_t ticket = 0;
        ofXml xml;
        vector<ofXml> declarations, loaded;
        vector<int> originalIndices;
        vector<string> skipped;
        vector<std::shared_ptr<PreparedSession>> groups;
        bool presetContext = false;
        vector<JPbox *> nodes;
        vector<LegacyOverlay> legacy;
        JPQuickImageStackState finalLayers;
        LoadResult result = LoadResult::Success;
        size_t cursor = 0;
        bool linked = false;
        ~PreparedSession() { for(auto *node:nodes) { node->clear(); delete node; } }
    };
    static std::shared_ptr<PreparedSession> parseSession(const string &path);
    LoadResult buildSessionNode(PreparedSession &candidate, ofXml box, PreparedSession *group = nullptr);
    LoadResult buildNextSessionResource(PreparedSession &candidate);
    void linkPreparedSession(PreparedSession &candidate);
    LoadResult commitPreparedSession(PreparedSession &candidate);
    std::shared_ptr<PreparedSession> pendingSession;
    std::future<std::shared_ptr<PreparedSession>> parsingSession;
    string requestedSessionPath;
    uint64_t sessionRequestTicket = 0;
    double sessionPreparationStarted = 0.;
    std::function<void(LoadResult)> sessionCompletion;

	// ------------------------------------------------------ quick image editor
	enum QuickImageDrag
	{
		QUICK_IMAGE_DRAG_NONE = 0,
		QUICK_IMAGE_DRAG_PANEL,
	};
	JPQuickImageStackState finalQuickImages;
	JPQuickImageRenderer finalQuickImageRenderer;
	ofFbo finalQuickImageFbo;
	// Render-only outgoing graph: no second editor, event listeners or audio engine.
    struct RetainedScene {
        vector<JPbox *> nodes;
        JPQuickImageStackState finalLayers;
        ofFbo finalOutput;
        int active = 0;
        ~RetainedScene() { for (auto *node : nodes) { node->clear(); delete node; } }
    };
    std::unique_ptr<RetainedScene> outgoingScene;
    void renderOutgoingScene();
    void retireRenderScene(std::unique_ptr<RetainedScene> &scene);
    bool commitCueDraftToSource(std::unique_ptr<RetainedScene> scene);
    std::unique_ptr<RetainedScene> cuePreparedOutgoing;
    void applyTransitionQuality();
    float appliedTransitionScale = 1.f;
    bool restoringTransitionScale = false;
    double transitionRenderMilliseconds = 0.;

    // Interruptions deliberately retain the last displayed mix instead.

	ofFbo sessionFadeSnapshot;
	ofFbo sessionFadeOutput;
	TransitionSR sessionFadeMixer;
	bool sessionFadeActive = false;
	bool sessionFadeStarted = false;
	double sessionFadeStartSeconds = 0.0;
	float sessionFadeDurationSeconds = 1.5f;
	ofFbo captureSessionOutput();
	void updateSessionFade();
	ofFbo *sceneOutputFbo();

	// True once renderFinalComposite has actually produced a frame. The five
	// consumers used to each ask "are there quick-image layers?", which claimed
	// a composite existed from the moment a layer was added - one frame before
	// anything had been drawn into the FBO.
	bool finalCompositeActive = false;
	// The one place that answers "is there a composed final image, and where".
	// Null means every consumer falls back to the active render's own FBO, as
	// it did before this existed.
	ofFbo *finalCompositeFboOrNull();
	const ofFbo *finalCompositeFboOrNull() const;


	bool quickImagePanelOpen = false;
	float quickImagePanelX = 610.0f;
	float quickImagePanelY = 96.0f;
	float quickImagePanelW = 620.0f;
	float quickImagePanelH = 540.0f;
	int quickImageListScroll = 0;
	uint64_t quickImageSelectedId = 0;
	QuickImageDrag quickImageDrag = QUICK_IMAGE_DRAG_NONE;
	ofVec2f quickImageDragMouse;
	ofVec2f quickImagePanelDragOrigin;
	vector<JPQuickImageStackState> finalQuickImageHistory;
	size_t finalQuickImageHistoryCursor = 0;
	static constexpr size_t kMaxQuickImageHistory = 100;
	void drawQuickImagePanel();
	int quickImageVisibleRows() const;
	void renderFinalComposite();
	JPQuickImageStackState *quickImageStack();
	const JPQuickImageStackState *quickImageStack() const;
	ofRectangle quickImagePreviewRect() const;
	void pushFinalQuickImageHistory(const JPQuickImageStackState &before);
	// Throws away the panel's own undo ring. Its entries are whole-stack
	// snapshots naming boxes by uid, so once the graph loses a box any snapshot
	// still holding its layer would replay a row that can never draw.
	void forgetFinalStackHistory();
	void clearQuickImageEditor();

	// ------------------------------------------------------------ paint editor
	enum PaintAction
	{
		PAINT_ACTION_UNDO = 0,
		PAINT_ACTION_REDO,
		PAINT_ACTION_COUNT
	};
	enum PaintTransport
	{
		PAINT_TRANSPORT_PREV = 0,
		PAINT_TRANSPORT_PLAY,
		PAINT_TRANSPORT_NEXT,
		PAINT_TRANSPORT_DIRECTION,
		PAINT_TRANSPORT_FPS,
		PAINT_TRANSPORT_LOOP,
		PAINT_TRANSPORT_ONION,
		PAINT_TRANSPORT_SYMMETRY,
		PAINT_TRANSPORT_REFERENCE,
		PAINT_TRANSPORT_COUNT
	};
	// What a drag in flight is doing. One int rather than a bool per gesture,
	// the same shape mediaRangeDragging uses.
	enum PaintDrag
	{
		PAINT_DRAG_NONE = 0,
		PAINT_DRAG_STROKE,
		PAINT_DRAG_SIZE,
		PAINT_DRAG_FPS,
		PAINT_DRAG_CEL,
		PAINT_DRAG_PICKER_SV,
		PAINT_DRAG_PICKER_HUE,
		PAINT_DRAG_PICKER_ALPHA,
		PAINT_DRAG_LAYER,
		PAINT_DRAG_LAYER_OPACITY
	};

	JPbox_paint *getPaintEditBox();
	const JPbox_paint *getPaintEditBox() const;
	bool isPaintBox(JPbox *box) const;
	bool paintPanKeyHeld() const;
	ofVec2f paintPointerPosition() const;
	bool mouseOverPaintPanel() const;
	bool mouseOverPaintPanelHeader() const;
	bool mouseOverPaintPanelResizeHandle() const;
	void setupDefaultPaintPanelLayout();
	void clampPaintPanelLayout();
	void clampPaintView();
	JPViewTransform paintView() const;
	ofRectangle getPaintCanvasArea() const;
	ofRectangle getPaintToolBounds(int tool) const;
	ofRectangle getPaintActionBounds(int action) const;
	ofRectangle getPaintTransportBounds(int slot) const;
	ofRectangle getPaintSizeSliderBounds() const;
	ofRectangle getPaintBrushPropertyBounds() const;
	ofRectangle getPaintBrushValueBounds() const;
	ofRectangle getPaintBrushSettingsBounds() const;
	ofRectangle getPaintBrushSettingsPreviewBounds() const;
	ofRectangle getPaintBrushSettingRowBounds(int mode) const;
	ofRectangle getPaintBrushSettingValueBounds(int mode) const;
	ofRectangle getPaintColorSwatchBounds() const;
	ofRectangle getPaintQuickSwatchBounds(int index) const;
	// How many palette swatches fit between the colour swatch and the action
	// group at the current panel width.
	int paintQuickSwatchCount() const;
	ofRectangle getPaintLayerDeleteBounds(int row) const;
	ofRectangle getPaintPickerBounds() const;
	void endSelectionDrawing(JPbox_paint *box);
	void clearPaintSelection();
	void moveSelectedStrokes(JPbox_paint *box, const ofVec2f &offset);
	void rotateSelectedStrokes(JPbox_paint *box, float angle);
	void scaleSelectedStrokes(JPbox_paint *box, const ofVec2f &scale);
	void flipSelectedStrokes(JPbox_paint *box, bool horizontal);
	void duplicateSelectedStrokes(JPbox_paint *box);
	void deleteSelectedStrokes(JPbox_paint *box);
	// The timeline: an Aseprite style grid with layers down the left gutter and
	// frames across the grid. It replaced a separate filmstrip and layer column,
	// which meant layer state read from two places at once.
	float paintTimelineHeight() const;
	float paintLayerRowsTop() const;
	ofRectangle getPaintTimelineBounds() const;
	ofRectangle getPaintTimelineGutterBounds() const;
	ofRectangle getPaintTimelineGridBounds() const;
	ofRectangle getPaintFrameHeaderBounds(int frame) const;
	ofRectangle getPaintCompositeCellBounds(int frame) const;
	ofRectangle getPaintCellBounds(int frame, int row) const;
	// Visual row order: 0 is the TOP of the stack, which is the last document
	// index. paintLayerAtRow converts back.
	ofRectangle getPaintGutterRowBounds(int row) const;
	ofRectangle getPaintLayerEyeBounds(int row) const;
	ofRectangle getPaintLayerLabelBounds(int row) const;
	ofRectangle getPaintLayerBlendBounds(int row) const;
	ofRectangle getPaintLayerLockBounds(int row) const;
	ofRectangle getPaintLayerBadgeBounds(int row) const;
	ofRectangle getPaintLayerOpacityBounds(int row) const;
	ofRectangle getPaintLayerAddBounds() const;
	ofRectangle getPaintLayerNameBounds(int row) const;
	ofRectangle getPaintHexFieldBounds() const;
	void commitPaintHex();
	void cancelPaintHex();
	void beginPaintLayerRename(int layerIndex);
	void commitPaintLayerRename();
	void cancelPaintLayerRename();
	bool paintHandleTextKey(int key);
	int paintLayerAtRow(int row) const;
	int paintLayerRowAtScreen(const ofVec2f &mouse) const;
	bool paintCellAtScreen(const ofVec2f &mouse, int &frame, int &row) const;
	void drawPaintTimeline(JPbox_paint *box);
	ofRectangle getPaintAddCelBounds() const;
	ofRectangle getPaintPanelCloseBounds() const;
	void drawPaintCanvas(JPbox_paint *box);
	void drawPaintToolbar(JPbox_paint *box);
	void drawPaintTransport(JPbox_paint *box);
	void drawPaintPicker();
	void drawPaintHelp();
	ofRectangle getPaintHelpCloseBounds() const;
	ofRectangle getPaintHelpIconBounds() const;
	bool handlePaintPickerPressed(const ofVec2f &mouse);
	void updatePaintPickerFromDrag(const ofVec2f &mouse);
	void applyPaintPickerColor();
	ofRectangle getPaintSwatchBounds(int index) const;
	ofRectangle getPaintPaletteAddBounds() const;
	// Keeps the picker's HSB controls showing the colour it is editing. One
	// helper rather than the same three assignments at every site that changes
	// the brush colour from outside the picker - eyedropper, quick swatch.
	void syncPaintPickerFromColor();
	void setPaintBrushColor(const ofFloatColor &color);
	// ----------------------------------------------- export options popover
	ofRectangle getPaintDocIconBounds() const;
	ofRectangle getPaintDocPropsBounds() const;
	ofRectangle getPaintDocScaleBounds(int index) const;
	ofRectangle getPaintDocRangeBounds() const;
	ofRectangle getPaintDocSheetBounds() const;
	void drawPaintDocProps();
	bool handlePaintDocPropsPressed(const ofVec2f &mouse);
	void beginPaintStroke(JPbox_paint *box, const ofVec2f &uv);
	void extendPaintStroke(JPbox_paint *box, const ofVec2f &uv);
	void endPaintStroke(JPbox_paint *box);
	void markPaintChanged();
	int paintCelAtScreen(const ofVec2f &mouse) const;
	void clampPaintTimelineScroll();

	bool paintEditActive = false;
	int paintTargetIndex = -1;
	vector<int> paintTargetGroupPath;
	float paintPanelX = 24.0f;
	float paintPanelY = 96.0f;
	float paintPanelW = 640.0f;
	float paintPanelH = 520.0f;
	bool paintPanelDragging = false;
	bool paintPanelResizing = false;
	bool paintPanelPointerCaptured = false;
	ofVec2f paintPanelDragStartMouse;
	ofVec2f paintPanelDragStartPos;
	ofVec2f paintPanelResizeStartSize;
	// Holds a JPPaintTool. There is no second tool enum: this used to shadow
	// JPPaintTool and was assigned straight into the persisted stroke.tool, so
	// the two could never be rearranged independently without corrupting saves.
	int paintTool = (int)JPPaintTool::Brush;
	// The bucket's region tolerance. The brush-size slider edits this instead of
	// the size while the Fill tool is selected - one slider, two meanings, the
	// way a paint program's context-sensitive slider works.
	float paintFillTolerance = 0.12f;
	ofFloatColor paintColor = ofFloatColor(1.0f, 1.0f, 1.0f, 1.0f);
	float paintBrushSize = 0.012f;
	float paintBrushOpacity = 1.0f;
	float paintBrushHardness = 1.0f;
	float paintBrushStabilizer = 0.0f;
	float paintInputPressure = 1.0f;
	bool paintPointerOverrideActive = false;
	ofVec2f paintPointerOverride;
	// 0 size, 1 opacity, 2 hardness, 3 stabilizer. Captured on press.
	int paintBrushSliderMode = 0;
	// Export options. Editor state rather than document state: they describe one
	// export, not the drawing.
	float paintExportScale = 1.0f;
	bool paintExportUseRange = false;
	bool paintBrushSettingsOpen = false;
	int paintBrushSettingsDragMode = -1;
	bool paintReferenceVisible = true;
	float paintViewZoom = 1.0f;
	ofVec2f paintViewCenter = ofVec2f(0.5f, 0.5f);
	bool paintViewPanning = false;
	// Which button armed the pan. A pan must not be ended by a release of some
	// other button, and Ctrl+drag pans on LEFT while middle-drag pans on MIDDLE,
	// so "the matching button" is no longer a constant.
	int paintViewPanButton = -1;
	ofVec2f paintViewPanStartMouse;
	ofVec2f paintViewPanStartCenter;
	int paintDragMode = PAINT_DRAG_NONE;
	int paintDragCelFrom = -1;
	int paintDragCelTo = -1;
	int paintDragLayerFrom = -1;
	int paintDragLayerTo = -1;
	float paintDragLayerStartOpacity = 1.0f;
	// A shape tool needs the press point for its whole drag; the brush needs it
	// only for the first sample.
	ofVec2f paintStrokeStartUv;
	// Horizontal scroll over frames, vertical over layers.
	float paintFilmstripScroll = 0.0f;
	float paintTimelineScrollY = 0.0f;
	bool paintPickerOpen = false;
	bool paintDocPropsOpen = false;
	bool paintHelpOpen = false;
	// The hex field and the layer rename are the only text entry in this panel.
	// Both go through paintHandleTextKey, and both make paintTextCaptureActive
	// true so the tool shortcuts stand down.
	bool paintHexFocus = false;
	string paintHexBuffer;
	int paintHexCursor = 0;

	int paintRenamingLayer = -1;
	string paintRenameBuffer;
	int paintRenameCursor = 0;

	// The panel consumes its own presses, so JPboxgroup::isDoubleClick never gets
	// computed for them - it needs its own.
	uint64_t paintLastClickMillis = 0;
	int paintLastClickRow = -1;
	float paintHelpScroll = 0.0f;
	float paintPickerHue = 0.0f;
	float paintPickerSat = 0.0f;
	float paintPickerVal = 1.0f;

	// Selection state
	bool paintSelectionActive = false;
	std::vector<ofVec2f> paintSelectionPath;
	ofRectangle paintSelectionBounds;
	std::vector<int> paintSelectedStrokeIndices;
	std::vector<JPPaintStroke> paintClipboard;
	std::vector<ofVec2f> paintClipboardPath;
	ofRectangle paintClipboardBounds;
	int paintClipboardPasteSerial = 0;
	// Timeline cells use document layer indices (not visual row indices).
	std::vector<std::pair<int, int>> paintTimelineSelection;
	int paintTimelineAnchorFrame = -1;
	int paintTimelineAnchorLayer = -1;
	std::vector<JPPaintLayer> paintTimelineClipboard;
	std::vector<std::pair<int, int>> paintTimelineClipboardOffsets;
	bool paintTimelineMoveArmed = false;
	int paintTimelineMoveTargetFrame = -1;
	int paintTimelineMoveTargetLayer = -1;
	bool paintSelectionDragging = false;
	ofVec2f paintSelectionDragStartUv;
	ofVec2f paintSelectionDragOffset;
	bool paintSelectionRotating = false;
	float paintSelectionRotation = 0.0f;
	float paintSelectionRotateStartAngle = 0.0f;
	bool paintSelectionScaling = false;
	ofVec2f paintSelectionScale = ofVec2f(1.0f, 1.0f);
	ofVec2f paintSelectionScaleStartDist = ofVec2f(1.0f, 1.0f);
	int paintSelectionScaleHandle = -1;
	// 0 replaces, 1 adds and 2 subtracts. Captured on mouse-down so releasing a
	// modifier halfway through a lasso cannot change the operation.
	int paintSelectionCombineMode = 0;


	// ofFbo boxesdrawing;

	float offsetx;
	float offsety;

	// FOR RANDOMISIN THE VALUES :
	int randomcnt = 0; // si supera este numero 5 veces los parametros se randomizan.

	// COSAS DE AGARRE
	bool shaderboxagarrado;
	bool ouletagarrado;
	int cualestaagarrado = -1;
	int outlet_cualestaagarrado = -1;
	// True from a press that began inside the inspector until its release. The
	// graph still contains legacy pressed+hover polling, so it needs this capture
	// bit to avoid grabbing a box behind the panel during a slider drag.
	bool inspectorOwnsPointer = false;

	// ---------------------------------------------------------------- history
	//
	// One ring per view. The main graph's lives here; each group carries its own
	// (JPbox_preset::history); the cue draft gets a third, cleared whenever the
	// cue is applied or dropped, so staging edits never leak into the real graph's
	// stack.
	JPGraphUndoRing graphHistory;
	JPGraphUndoRing cueDraftHistory;

	// Which box list an edit's uids resolve against, and where its activeRender
	// lives. `view` is the JPbox_preset * the ring belongs to, null for the main
	// graph - the same handle JPGraphUndoRing hands back.
	// An entry names its own view (JPGraphEdit::viewUid), so these resolve from
	// the entry rather than from the ring that holds it.
	vector<JPbox *> *historyBoxesForEdit(const JPGraphEdit &edit);
	JPbox_preset *historyPresetForEdit(const JPGraphEdit &edit);
	int *historyActiveRenderForEdit(const JPGraphEdit &edit);
	string currentViewUid() const;
	// Index path to the preset with this uid, same convention getActivePreset()
	// walks. Empty uid yields an empty path, which is the main graph.
	bool findViewPath(const string &viewUid, vector<int> &outPath) const;
	bool navigateToView(const vector<int> &path);
	bool navigateToEditView(const JPGraphEdit &edit);
	void focusInspectorOnEditBox(const JPGraphEdit &edit, bool applying);
	JPbox *findBoxInView(const vector<JPbox *> &list, const string &boxUid) const;
	JPbox *findBoxAnywhere(const string &boxUid) const;
	JPbox *findBoxForEdit(const vector<JPbox *> &list,
		const string &boxUid) const;
	// Everything an undo/redo has to put back in order: the inspector holds raw
	// JPParameter pointers that a restored or removed box would dangle.
	void afterHistoryChange(const JPGraphEdit &edit, bool applying,
		bool structural, bool retargetTransition = true);

	// --- gesture capture -------------------------------------------------
	//
	// A drag is only one undo step once it ENDS, so the "before" side has to be
	// taken when the gesture starts. Sliders make this mandatory rather than
	// tidy: JPSlider writes the parameter from draw(), every frame of the drag,
	// so by mouseReleased the original value is long gone.
	struct PendingMove
	{
		string uid;
		float fromX = 0.0f;
		float fromY = 0.0f;
	};
	vector<PendingMove> pendingMoves;
	void beginMoveCapture();
	void commitMoveCapture();

	// The on/off and bypass squares are legacy JPToogle widgets that flip
	// themselves from draw() when clicked, so there is no call site to hook.
	// Snapshotting both flags per box around the gesture catches every one of
	// them - the box header's and the inspector's alike.
	struct PendingBoxState
	{
		string uid;
		bool onoff = false;
		bool bypass = false;
	};
	vector<PendingBoxState> pendingBoxStates;
	void beginBoxStateCapture();
	void commitBoxStateCapture();

	// The mapping panel keeps its own stack, on the box being mapped, so Ctrl+Z
	// there walks back mapping work and never the graph. One capture at the top
	// of the panel's press handler covers both mapping tiers.
	bool pendingMappingValid = false;
	JPbox_shader *pendingMappingBox = nullptr;
	JPbox_shader::MappingSnapshot pendingMappingBefore;
	void beginMappingCapture();
	void commitMappingCapture();

	// Every inspector widget the user could be about to drag, with the value it
	// held before the press. Captured wholesale rather than per-widget because a
	// slider writes its parameter from JPSlider::draw(), on every frame of the
	// drag - by the time the mouse is released the original value is long gone.
	struct PendingParam
	{
		JPParameter *parameter = nullptr;
		string uid;
		int index = -1;
		JPGraphParamState before;
	};
	vector<PendingParam> pendingParams;
	void beginParameterCapture();
	void commitParameterCapture();
	// Which box owns this JPParameter, walking groups too: an exposed slider on a
	// group points straight at a child's parameter.
	bool resolveParameterOwner(JPParameter *parameter, string &uid,
		int &index) const;

	// MIDI-driven edits. Coalesced in pushEdit so a knob sweep is one step.
	void recordExternalParameterChange(JPParameter *parameter,
		const JPGraphParamState &before);
	void recordBoxStateChange(JPbox *box, bool onoffBefore, bool bypassBefore);
	JPGraphParamState captureParamState(JPParameter *parameter) const;

	void recordConnectionChange(JPbox *consumer, int inlet,
		const string &producerBefore, const string &producerAfter);
	void recordInputReorder(JPbox *consumer, int first, int second);
	// The active render as the current view sees it, or -1 when the view has
	// none. Read before a change so recordActiveRenderChange can be handed it.
	int currentViewActiveRender();
	void recordActiveRenderChange(int beforeIndex);
	bool applyActiveRenderEdit(vector<JPbox *> &list, const JPGraphEdit &edit,
		const string &boxUid, int fallbackIndex);

	// The single place a box leaves a view alive. Returns the detached record;
	// the caller either hands it to the history or destroys it.
	// Which box currently feeds this inlet, as a uid. Matched on the FBO pointer
	// rather than the name, because names are not unique.
	string producerUidForInlet(const vector<JPbox *> &list, JPbox *consumer,
		int inlet) const;
	bool applyConnectionEdit(vector<JPbox *> &list, const JPGraphEdit &edit,
		const string &producerUid);
	// The exposed-parameter arrays run parallel to a group's box list, so they
	// have to gain and lose slots in lockstep with it.
	void eraseParentSlots(JPbox_preset *owner, int index);
	void insertParentSlots(JPbox_preset *owner, int index, int parameterCount);
	bool applyGroupPayload(vector<JPbox *> &list,
		JPGraphEdit::GroupPayload &payload, JPbox_preset *owner);
	bool revertGroupPayload(vector<JPbox *> &list,
		JPGraphEdit::GroupPayload &payload, JPbox_preset *owner);
	bool applyGroupEdit(vector<JPbox *> &list, JPGraphEdit &edit,
		JPbox_preset *owner);
	bool revertGroupEdit(vector<JPbox *> &list, JPGraphEdit &edit,
		JPbox_preset *owner);

	JPGraphDetachedBox detachBoxFromView(vector<JPbox *> &list, int index,
		JPbox_preset *owner);
	void reattachBoxToView(vector<JPbox *> &list, JPGraphDetachedBox &detached,
		JPbox_preset *owner);
	void destroyDetachedBox(JPGraphDetachedBox &detached);

	struct CueBuildNode {
        JPbox *source = nullptr;
        JPbox *draft = nullptr; // owned by draftBoxes / its parent's children
        int parent = -1, rootIndex = -1;
        string uid, instanceUid, name, directory;
        int type = -1;
        int width = 0, height = 0;
        std::filesystem::file_time_type fileStamp;
        JPParameterGroup parameters;
        bool on = false, bypass = false;
        ofVec2f position;
        ofXml custom;
        vector<string> samplers;
        vector<int> inputNodes;
        vector<const ofFbo *> inputFbos;
        int activeRender = 0;
        vector<vector<bool>> exposed;
        vector<vector<pair<int,int>>> exposedOrigins;
        vector<JPbox_preset::ExposedTextureInput> exposedInputs;
        float zoom = 1.f;
        ofVec2f pan;
    };
    enum class CueBuildStage { Create, Storage, Links, FirstFrame, Publish };
    vector<CueBuildNode> cueBuildNodes;
    size_t cueBuildCursor = 0, cueStorageCursor = 0;
    CueBuildStage cueBuildStage = CueBuildStage::Create;
    uint64_t cueBuildGeneration = 0, cueWorkGeneration = 0;
    uint64_t cueLastUpdateFrame = ~uint64_t(0);
    bool cueUpdateRequested = false;
    bool retiringCueHistory = false;
    string cueBuildError;
    std::chrono::steady_clock::time_point cueBuildStarted;
    jp_box_retirement::Queue cueRetirement;
    bool cueBuildForApply = false;
    bool snapshotCueBuildSources(const vector<JPbox *> &target);
    bool startCuePreparation(int sourceIndex);
    bool cuePreparationSourcesMatch() const;
    JPbox *cloneCueNode(JPbox *source, bool includeChildren, bool preserveSourceType = false);
    void failCuePreparation(const string &reason);
    void updateCueDraftGraphNow();
	CueState cueState;
	float cuePanelX = 24.0f;
	float cuePanelY = 360.0f;
	float cuePanelW = 420.0f;
	float cuePanelH = 270.0f;
	bool cueFullscreenPreview = false;
	CueMonitorMode cueMonitorMode = CUE_MONITOR_FINAL_OUTPUT;
	bool cuePanelDragging = false;
	bool cuePanelResizing = false;
	bool cuePanelApplyArmed = false;
	bool pendingCueApply = false;
	bool pendingCueRebuild = false;
	bool cueApplyingCommit = false;
	ofVec2f cuePanelDragStartMouse;
	ofVec2f cuePanelDragStartPos;
	ofVec2f cuePanelResizeStartSize;
	ofVec2f selectionEnd;
	vector<int> selectedBoxIndices;
	// What was selected when the current marquee started. Empty for a plain
	// drag, so the marquee replaces; populated for a shift drag, so the marquee
	// unions on top. It has to be remembered separately because
	// updateBoxSelection runs every frame of the drag and rebuilds from the
	// rectangle - there is nothing left to add to by then.
	vector<int> selectionBase;

	// Vamos a ver si podemos emular un doble click.
	bool isDoubleClick;
	float lasttime_mouseclick;
	float duration_mouseclick;
	

	//PARA LO DEL SHADER 
	TransitionSR transition;
	// The two boxes whose parameters are currently morphing into each other,
	// or nullptr. Raw pointers because they are boxes this group owns; every
	// use re-checks membership so a deletion mid-fade cannot dangle.
	vector<std::pair<JPbox *,JPbox *>> morphPairs;
    void armSceneMorph();
    void configureSceneTransition();
    void addMorphPair(JPbox *outgoing, JPbox *incoming);
	void armParameterMorph(JPbox *outgoing, JPbox *incoming);
	void updateParameterMorph();
	void clearParameterMorph();

	//MODO SECUENCIA 

	float	lasttime_sequence;
	float durationGalleryMs;
	//Transition shader render : 
	JPParameter galleryDurationParam;
	JPSlider galleryDurationSlider;

	// Exposed slider dragging state
	int draggedExposedBoxIndex = -1;
	int draggedExposedParamIndex = -1;

	// Mapping from controller index to (childIndex, paramIndex) for exposed sliders in MAIN view
	// When openguinumber selects a PRESETBOX, these controllers link to the child's real parameters
	vector<pair<int, int>> exposedControllerMapping;
};
