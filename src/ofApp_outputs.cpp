#include "ofApp.h"
#include <algorithm>
#define GLFW_INCLUDE_NONE
#include <GLFW/glfw3.h>
#ifdef TARGET_WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

#ifdef NDI
bool ofApp::sendNDIOutput(ofFbo &source)
{
	if (!source.isAllocated() || !ndiSender.SenderCreated()) return false;
	const auto width = ndiSender.GetWidth();
	const auto height = ndiSender.GetHeight();
	if (width == 0 || height == 0) return false;

	// Keep the announced output size across node/transition FBOs and adaptive
	// render quality. ofxNDIsender::SendImage(texture) changes the NDI frame
	// dimensions without resizing its CPU buffers or draining its PBO ring.
	// A larger input can therefore overwrite memory during async readback.
	if (!ndiFbo.isAllocated() || ndiFbo.getWidth() != width || ndiFbo.getHeight() != height)
		ndiFbo.allocate(width, height, GL_RGBA);
	if (!ndiFbo.isAllocated()) return false;

	ndiFbo.begin();
	ofPushStyle();
	ofSetRectMode(OF_RECTMODE_CORNER);
	ofEnableBlendMode(OF_BLENDMODE_DISABLED);
	ofSetColor(255);
	ofClear(0, 0, 0, 0);
	source.draw(0, 0, width, height);
	ofPopStyle();
	ndiFbo.end();
	return ndiSender.SendImage(ndiFbo);
}
#endif

// Output window lifecycle, source resolution and window callbacks.
// Settings controls and XML persistence stay in ofApp. Events still target
// the same ofApp instance so listener registration and retirement are paired.
JPbox *ofApp::resolveLiveOutputSource(LiveOutputConfig &config)
{
	if (config.sourceMode != LIVE_OUTPUT_FIXED_BOX) return nullptr;
	if (!config.sourceUid.empty())
	{
		JPbox *box = boxes.findBoxByUid(config.sourceUid);
		if (box != nullptr) return box;
	}
	// Legacy binding: settings written before uids existed name the box. Heal
	// it the first time it resolves, so the binding survives the next rename
	// without anyone having to re-pick it. Top-level only, which is all a name
	// could ever address anyway.
	if (!config.sourceBox.empty())
	{
		JPbox *box = boxes.findTopLevelBoxByName(config.sourceBox);
		if (box != nullptr)
		{
			config.sourceUid = box->uid;
			return box;
		}
	}
	return nullptr;
}

void ofApp::refreshLiveOutputMonitors()
{
	liveOutputMonitors.clear();
	lastLiveOutputMonitorRefresh = ofGetElapsedTimef();
	int count = 0;
	GLFWmonitor **monitors = glfwGetMonitors(&count);
	GLFWmonitor *primary = glfwGetPrimaryMonitor();
	for (int i = 0; i < count; i++)
	{
		const GLFWvidmode *mode = glfwGetVideoMode(monitors[i]);
		if (mode == nullptr)
		{
			continue;
		}

		LiveOutputMonitor monitor;
		const char *name = glfwGetMonitorName(monitors[i]);
		monitor.name = name != nullptr && name[0] != '\0' ?
			name : "Monitor " + ofToString(i + 1);
		monitor.index = i;
		glfwGetMonitorPos(monitors[i], &monitor.x, &monitor.y);
		monitor.width = mode->width;
		monitor.height = mode->height;
		monitor.primary = monitors[i] == primary;
		liveOutputMonitors.push_back(monitor);
	}
}

int ofApp::resolveLiveOutputMonitor(const LiveOutputConfig &config) const
{
	// Índice primero, nombre de respaldo. El índice es la elección literal del
	// usuario; con dos pantallas del mismo modelo el nombre es idéntico en las
	// dos, y resolver por nombre devolvía siempre la primera -la principal-, que
	// es justo el monitor equivocado.
	for (int i = 0; i < (int)liveOutputMonitors.size(); i++)
	{
		if (liveOutputMonitors[i].index == config.monitorIndex)
		{
			return i;
		}
	}

	if (! config.monitorName.empty())
	{
		for (int i = 0; i < (int)liveOutputMonitors.size(); i++)
		{
			if (liveOutputMonitors[i].name == config.monitorName)
			{
				return i;
			}
		}
	}
	return -1;
}

void ofApp::syncLiveOutputMonitorFromWindow(int index)
{
	if (index < 0 || index >= (int)liveOutputs.size())
	{
		return;
	}
	LiveOutputRuntime &output = liveOutputs[index];
	if (!output.window || output.config.virtualMonitor || output.config.fullscreen)
	{
		return;
	}
	auto *glfwWindow = (GLFWwindow *)output.window->getWindowContext();
	if (glfwWindow == nullptr)
	{
		return;
	}
	if (liveOutputMonitors.empty())
	{
		refreshLiveOutputMonitors();
	}
	int wx = 0, wy = 0, ww = 0, wh = 0;
	glfwGetWindowPos(glfwWindow, &wx, &wy);
	glfwGetWindowSize(glfwWindow, &ww, &wh);
	if (ww <= 0 || wh <= 0)
	{
		return;
	}
	output.config.x = wx;
	output.config.y = wy;
	output.config.hasPosition = true;

	const int cx = wx + ww / 2;
	const int cy = wy + wh / 2;
	int bestMonitor = -1;
	for (int i = 0; i < (int)liveOutputMonitors.size(); i++)
	{
		const LiveOutputMonitor &m = liveOutputMonitors[i];
		if (cx >= m.x && cx < m.x + m.width &&
			cy >= m.y && cy < m.y + m.height)
		{
			bestMonitor = i;
			break;
		}
	}
	if (bestMonitor < 0)
	{
		long long bestArea = 0;
		for (int i = 0; i < (int)liveOutputMonitors.size(); i++)
		{
			const LiveOutputMonitor &m = liveOutputMonitors[i];
			const int ix0 = std::max(wx, m.x);
			const int iy0 = std::max(wy, m.y);
			const int ix1 = std::min(wx + ww, m.x + m.width);
			const int iy1 = std::min(wy + wh, m.y + m.height);
			if (ix1 > ix0 && iy1 > iy0)
			{
				const long long area = (long long)(ix1 - ix0) * (long long)(iy1 - iy0);
				if (area > bestArea)
				{
					bestArea = area;
					bestMonitor = i;
				}
			}
		}
	}
	if (bestMonitor >= 0)
	{
		output.config.monitorIndex = liveOutputMonitors[bestMonitor].index;
		output.config.monitorName = liveOutputMonitors[bestMonitor].name;
	}
}

string ofApp::makeLiveOutputId()
{
	while (true)
	{
		const string candidate = "output_" + ofToString(nextLiveOutputId++);
		bool used = false;
		for (const LiveOutputRuntime &output : liveOutputs)
		{
			if (output.config.id == candidate)
			{
				used = true;
				break;
			}
		}
		if (!used)
		{
			return candidate;
		}
	}
}

string ofApp::getLiveOutputDisplayName(int index) const
{
	if (index >= 0 && index < (int)liveOutputs.size())
	{
		const string &id = liveOutputs[index].config.id;
		const string prefix = "output_";
		if (id.rfind(prefix, 0) == 0 &&
			id.size() > prefix.size())
		{
			return "Output " + id.substr(prefix.size());
		}
	}
	return "Output " + ofToString(index + 1);
}

void ofApp::initializeDefaultLiveOutput()
{
	if (liveOutputMonitors.empty())
	{
		refreshLiveOutputMonitors();
	}

	LiveOutputRuntime output;
	output.config.id = makeLiveOutputId();
	for (const LiveOutputMonitor &monitor : liveOutputMonitors)
	{
		if (monitor.primary)
		{
			output.config.monitorName = monitor.name;
			output.config.monitorIndex = monitor.index;
			break;
		}
	}
	if (output.config.monitorName.empty() && !liveOutputMonitors.empty())
	{
		output.config.monitorName = liveOutputMonitors[0].name;
		output.config.monitorIndex = liveOutputMonitors[0].index;
	}
	liveOutputs.push_back(output);
	selectedLiveOutput = (int)liveOutputs.size() - 1;
	initLiveOutputFields();
}

void ofApp::addLiveOutput()
{
	initializeDefaultLiveOutput();
	// Before the save, not after: the bounding box just changed, so every
	// derived crop has too and the file must hold the new ones.
	applySpatialLayout();
	initLiveOutputFields();
	saveSettings();
}

void ofApp::removeSelectedLiveOutput()
{
	if (selectedLiveOutput < 0 ||
		selectedLiveOutput >= (int)liveOutputs.size())
	{
		return;
	}
	closeLiveOutputWindow(selectedLiveOutput, true);
	liveOutputs.erase(liveOutputs.begin() + selectedLiveOutput);
	selectedLiveOutput = liveOutputs.empty() ? -1 :
		ofClamp(selectedLiveOutput, 0, (int)liveOutputs.size() - 1);
	clearLiveOutputInteractionState();
	applySpatialLayout();
	initLiveOutputFields();
	saveSettings();
}

int ofApp::findLiveOutputByWindow(ofAppBaseWindow *window) const
{
	if (window == nullptr)
	{
		return -1;
	}
	for (int i = 0; i < (int)liveOutputs.size(); i++)
	{
		if (liveOutputs[i].window.get() == window)
		{
			return i;
		}
	}
	return -1;
}

void ofApp::closeLiveOutputWindow(int index, bool intentional)
{
	if (index < 0 || index >= (int)liveOutputs.size())
	{
		return;
	}
	LiveOutputRuntime &output = liveOutputs[index];
	if (!output.window)
	{
		output.closePending = false;
		return;
	}

	(void)intentional;
	ofRemoveListener(output.window->events().draw,
		this, &ofApp::window_drawRender);
	ofRemoveListener(output.window->events().exit,
		this, &ofApp::exit);
	ofRemoveListener(output.window->events().keyPressed,
		this, &ofApp::window_keyPressed);
	ofRemoveListener(output.window->events().mouseMoved,
		this, &ofApp::window_mouseMove);
	ofRemoveListener(output.window->events().windowResized,
		this, &ofApp::window_resized);
	ofRemoveListener(output.window->events().windowMoved,
		this, &ofApp::window_moved);
	output.window->setWindowShouldClose();
	RetiredLiveOutputWindow retired;
	retired.window = output.window;
	retiredLiveOutputWindows.push_back(retired);
	output.window.reset();
	output.closePending = false;
}

// The live outputs are separate windows owned by the main loop, so closing the
// GUI does not remove them: the loop keeps spinning on the leftovers and the
// process survives with orphaned output windows on screen. Tear them all down
// when the app exits. This deliberately leaves config.enabled alone, so the
// outputs come back on the next launch.
void ofApp::closeAllLiveOutputWindows()
{
	for (int i = 0; i < (int)liveOutputs.size(); i++)
	{
		liveOutputs[i].recreatePending = false;
		liveOutputs[i].closePending = false;
		if (liveOutputs[i].window)
		{
			closeLiveOutputWindow(i, true);
		}
	}
	// Nothing will drain the retired list after exit, so release it here
	// instead of holding the windows alive until ofApp is destroyed.
	retiredLiveOutputWindows.clear();
}

void ofApp::createLiveOutputWindow(int index)
{
	if (index < 0 || index >= (int)liveOutputs.size())
	{
		return;
	}
	LiveOutputRuntime &output = liveOutputs[index];
	if (!output.config.enabled || output.window)
	{
		return;
	}

	output.createAttempted = true;
	refreshLiveOutputMonitors();
	// A virtual screen stands in for hardware that is not here: it opens as an
	// ordinary window at its configured resolution so a whole installation can
	// be built and rehearsed on one machine, then deployed.
	const bool virtualScreen = output.config.virtualMonitor;
	int resolvedMonitor = virtualScreen ? -1 :
		resolveLiveOutputMonitor(output.config);
	if (!virtualScreen && resolvedMonitor < 0)
	{
		return;
	}
	if (virtualScreen)
	{
		// Land it on the primary display, or on whatever exists.
		for (int i = 0; i < (int)liveOutputMonitors.size(); i++)
		{
			if (liveOutputMonitors[i].primary) { resolvedMonitor = i; break; }
		}
		if (resolvedMonitor < 0 && !liveOutputMonitors.empty())
			resolvedMonitor = 0;
		if (resolvedMonitor < 0) return;
	}
	const LiveOutputMonitor &monitor = liveOutputMonitors[resolvedMonitor];
	if (!virtualScreen)
	{
		output.config.monitorIndex = monitor.index;
		output.config.monitorName = monitor.name;
	}
	// Never fullscreen a virtual screen: it would swallow a real display.
	const bool wantFullscreen = output.config.fullscreen && !virtualScreen;

	ofGLFWWindowSettings settings;
	settings.setGLVersion(3, 2);
	settings.shareContextWith = mainWindow;
	settings.monitor = monitor.index;
	settings.decorated = !wantFullscreen;
	settings.resizable = !wantFullscreen;
	// Always initialize as OF_WINDOW so ofAppGLFWWindow::update() does not call
	// ofAppGLFWWindow::setFullscreen(true) on frame 1 (which queries
	// getCurrentMonitor() and snaps back to Monitor 0 on Windows).
	settings.windowMode = OF_WINDOW;
	settings.title = "Guipper - " + getLiveOutputDisplayName(index) +
		(virtualScreen ? " (virtual)" : "");
	if (wantFullscreen)
	{
		settings.setSize(monitor.width, monitor.height);
		settings.setPosition(ofVec2f(monitor.x, monitor.y));
	}
	else
	{
		output.config.width = ofClamp(output.config.width, 64, 16384);
		output.config.height = ofClamp(output.config.height, 64, 16384);
		settings.setSize(output.config.width, output.config.height);
		bool validSavedPosition = output.config.hasPosition;
		if (validSavedPosition && !virtualScreen)
		{
			const int cx = output.config.x + output.config.width / 2;
			const int cy = output.config.y + output.config.height / 2;
			if (cx < monitor.x || cx >= monitor.x + monitor.width ||
				cy < monitor.y || cy >= monitor.y + monitor.height)
			{
				validSavedPosition = false;
			}
		}
		if (!validSavedPosition)
		{
			output.config.x = monitor.x +
				(monitor.width - output.config.width) / 2;
			output.config.y = monitor.y +
				(monitor.height - output.config.height) / 2;
			output.config.hasPosition = true;
		}
		settings.setPosition(ofVec2f(output.config.x, output.config.y));
	}

	// ofCreateWindow changes both OF's current renderer and the native GL
	// context. Restore both before loading/updating any more graph resources:
	// ofFbo retains its allocating renderer, so startup boxes otherwise keep
	// the output renderer while subsequent draws use the main window's matrices.
	// In particular, capture textures then render upside down into their FBOs.
	struct RestoreCallingWindow
	{
		std::shared_ptr<ofAppBaseWindow> window = ofGetCurrentWindow();
		~RestoreCallingWindow()
		{
			if (!window) return;
			ofGetMainLoop()->setCurrentWindow(window);
			window->makeCurrent();
		}
	} restoreCallingWindow;
	output.ignoreMoveEvents = true;
	output.window = ofCreateWindow(settings);
	if (!output.window)
	{
		output.ignoreMoveEvents = false;
		return;
	}
	output.createAttempted = false;
	output.window->setWindowTitle(settings.title);
	if (auto *glfwWindow = (GLFWwindow *)output.window->getWindowContext())
	{
		if (wantFullscreen)
		{
			glfwSetWindowAttrib(glfwWindow, GLFW_DECORATED, GLFW_FALSE);
			glfwSetWindowAttrib(glfwWindow, GLFW_RESIZABLE, GLFW_FALSE);
			glfwShowWindow(glfwWindow);
			glfwSetWindowPos(glfwWindow, monitor.x, monitor.y);
			glfwSetWindowSize(glfwWindow, monitor.width, monitor.height);
#ifdef TARGET_LINUX
			// A monitor-sized borderless window is still a normal window to the
			// desktop shell, so its panels stay on top. Request WM fullscreen
			// after placing it on the selected monitor (also works on XWayland).
			output.window->setFullscreen(true);
#endif
#ifdef TARGET_WIN32
			if (HWND hwnd = glfwGetWin32Window(glfwWindow))
			{
				SetWindowLongPtrW(hwnd, GWL_EXSTYLE, 0);
				SetWindowLongPtrW(hwnd, GWL_STYLE, WS_POPUP | WS_CLIPCHILDREN | WS_CLIPSIBLINGS);
				SetWindowPos(hwnd, HWND_TOPMOST,
					monitor.x, monitor.y, monitor.width, monitor.height,
					SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
			}
#endif
		}
		else
		{
			glfwSetWindowAttrib(glfwWindow, GLFW_DECORATED, GLFW_TRUE);
			glfwSetWindowAttrib(glfwWindow, GLFW_RESIZABLE, GLFW_TRUE);
			glfwShowWindow(glfwWindow);
			glfwSetWindowPos(glfwWindow, output.config.x, output.config.y);
			glfwSetWindowSize(glfwWindow, output.config.width, output.config.height);
		}
	}
	output.ignoreMoveEvents = false;
#ifdef TARGET_LINUX
	auto glfwWindow = dynamic_pointer_cast<ofAppGLFWWindow>(output.window);
	if (glfwWindow)
	{
		ofImage appIcon;
		if (appIcon.load("guipper.png"))
		{
			appIcon.setImageType(OF_IMAGE_COLOR_ALPHA);
			glfwWindow->setWindowIcon(appIcon.getPixels());
		}
	}
#endif

	ofAddListener(output.window->events().draw,
		this, &ofApp::window_drawRender);
	ofAddListener(output.window->events().exit,
		this, &ofApp::exit);
	ofAddListener(output.window->events().keyPressed,
		this, &ofApp::window_keyPressed);
	ofAddListener(output.window->events().mouseMoved,
		this, &ofApp::window_mouseMove);
	ofAddListener(output.window->events().windowResized,
		this, &ofApp::window_resized);
	ofAddListener(output.window->events().windowMoved,
		this, &ofApp::window_moved);
}

void ofApp::requestLiveOutputRecreate(int index)
{
	if (index < 0 || index >= (int)liveOutputs.size())
	{
		return;
	}
	liveOutputs[index].recreatePending = true;
	liveOutputs[index].createAttempted = false;
}

void ofApp::updateLiveOutputs()
{
	for (int i = 0; i < (int)liveOutputs.size(); i++)
	{
		LiveOutputRuntime &output = liveOutputs[i];
		if (output.recreatePending)
		{
			if (output.window)
			{
				closeLiveOutputWindow(i, true);
			}
			output.recreatePending = false;
			output.createAttempted = false;
		}
		else if (output.closePending || (!output.config.enabled && output.window))
		{
			closeLiveOutputWindow(i, true);
			continue;
		}

		if (output.config.enabled && !output.window &&
			!output.createAttempted)
		{
			createLiveOutputWindow(i);
		}
	}
}

void ofApp::updateRetiredLiveOutputWindows()
{
	for (int i = (int)retiredLiveOutputWindows.size() - 1;
		i >= 0; i--)
	{
		RetiredLiveOutputWindow &retired =
			retiredLiveOutputWindows[i];
		if (retired.releaseCountdown > 0)
		{
			retired.releaseCountdown--;
			continue;
		}
		retiredLiveOutputWindows.erase(
			retiredLiveOutputWindows.begin() + i);
	}
}

void ofApp::openRenderWindow() {
	if (liveOutputs.empty())
	{
		initializeDefaultLiveOutput();
	}
	selectedLiveOutput = 0;
	liveOutputs[0].config.enabled = true;
	if (!liveOutputs[0].window)
	{
		liveOutputs[0].recreatePending = true;
	}
	updateLiveOutputs();
	saveSettings();
}
void ofApp::window_drawRender(ofEventArgs & args) {
	const int index = findLiveOutputByWindow(ofGetWindowPtr());
	if (index < 0 || !liveOutputs[index].window)
	{
		return;
	}

	const LiveOutputConfig &config = liveOutputs[index].config;
#ifndef TARGET_LINUX
	// Linux's window manager owns the fullscreen geometry. Repositioning it
	// every draw would fight its configure events, particularly with scaling.
	if (config.fullscreen && !config.virtualMonitor)
	{
		const int monIdx = resolveLiveOutputMonitor(config);
		if (monIdx >= 0 && monIdx < (int)liveOutputMonitors.size())
		{
			const LiveOutputMonitor &mon = liveOutputMonitors[monIdx];
			if (auto *glfwWindow = (GLFWwindow *)liveOutputs[index].window->getWindowContext())
			{
				int wx = 0, wy = 0, ww = 0, wh = 0;
				glfwGetWindowPos(glfwWindow, &wx, &wy);
				glfwGetWindowSize(glfwWindow, &ww, &wh);
				if (wx != mon.x || wy != mon.y || ww != mon.width || wh != mon.height)
				{
					liveOutputs[index].ignoreMoveEvents = true;
					glfwSetWindowPos(glfwWindow, mon.x, mon.y);
					glfwSetWindowSize(glfwWindow, mon.width, mon.height);
#ifdef TARGET_WIN32
					if (HWND hwnd = glfwGetWin32Window(glfwWindow))
					{
						SetWindowPos(hwnd, HWND_TOPMOST,
							mon.x, mon.y, mon.width, mon.height,
							SWP_FRAMECHANGED | SWP_NOACTIVATE | SWP_SHOWWINDOW);
					}
#endif
					liveOutputs[index].ignoreMoveEvents = false;
				}
			}
		}
	}
#endif
	const float windowW = liveOutputs[index].window->getWidth();
	const float windowH = liveOutputs[index].window->getHeight();
	jp_gl::resetWindowDrawState(windowW, windowH);
	ofClear(0, 0, 0, 255);
	ofSetColor(255);

	// Everything below draws into a WIDTH x HEIGHT frame that is then turned
	// into the window. On a quarter turn the two swap, so a portrait window
	// gets the whole landscape canvas rather than a cropped middle. The
	// rotation wraps the mapping overlay and the test pattern too: a guide that
	// did not turn with its image would be worse than none.
	const int rotation = ((config.rotationDegrees / 90) % 4 + 4) % 4 * 90;
	const bool quarterTurn = rotation == 90 || rotation == 270;
	const float width = quarterTurn ? windowH : windowW;
	const float height = quarterTurn ? windowW : windowH;
	ofPushMatrix();
	if (rotation != 0)
	{
		ofTranslate(windowW * 0.5f, windowH * 0.5f);
		ofRotateDeg((float)rotation);
		ofTranslate(-width * 0.5f, -height * 0.5f);
	}
	struct MatrixGuard { ~MatrixGuard() { ofPopMatrix(); } } matrixGuard;
	if (config.testPattern)
	{
		// Alignment mode: the pattern replaces the content entirely, so what
		// you measure is not confused by whatever the composition is doing.
		drawLiveOutputTestPattern(ofRectangle(0.0f, 0.0f, width, height),
			index);
		return;
	}
	const bool followMain =
		config.sourceMode == LIVE_OUTPUT_MAIN_ACTIVE;
	const ofRectangle crop = config.cropEnabled ?
		ofRectangle(config.cropX, config.cropY, config.cropW, config.cropH) :
		ofRectangle(0.0f, 0.0f, 1.0f, 1.0f);
	const float bezel = config.cropEnabled ? (float)config.bezelPx : 0.0f;
	ofRectangle effective(0.0f, 0.0f, 1.0f, 1.0f);
	const bool sourceAvailable = boxes.drawLiveOutputSource(
		followMain, config.sourceUid, width, height, crop, bezel, &effective);
	if (sourceAvailable)
	{
		// The overlay is authored across the whole canvas, so hand it a virtual
		// rect big enough that the visible tile lands on this window. Derived
		// from the effective rect, not the raw crop: otherwise the bezel inset
		// shows up as a constant misalignment.
		float overlayX = 0.0f, overlayY = 0.0f;
		float overlayW = width, overlayH = height;
		if (effective.width > 0.0f && effective.height > 0.0f)
		{
			overlayW = width / effective.width;
			overlayH = height / effective.height;
			overlayX = -effective.x / effective.width * width;
			overlayY = -effective.y / effective.height * height;
		}
		boxes.drawMappingOverlayForSource(followMain, config.sourceUid,
			overlayX, overlayY, overlayW, overlayH);
	}
	else
	{
		const string message = followMain ?
			"No active source" : "Missing source";
		ofSetColor(COL_TEXT_MUTED);
		const float textWidth = font_p.stringWidth(message);
		font_p.drawString(message,
			(width - textWidth) * 0.5f, height * 0.5f);
	}
}
void ofApp::exit(ofEventArgs & e) {
	const int index = findLiveOutputByWindow(ofGetWindowPtr());
	if (index < 0)
	{
		// Not one of the live outputs, so this is the main window closing:
		// shut the whole app down, which also takes the output windows with it.
		recovery.finish(false);
		shutdownApp();
		if (auto loop = ofGetMainLoop())
		{
			loop->shouldClose(0);
		}
		return;
	}
	LiveOutputRuntime &output = liveOutputs[index];
	output.config.enabled = false;
	output.closePending = false;
	RetiredLiveOutputWindow retired;
	retired.window = output.window;
	retiredLiveOutputWindows.push_back(retired);
	output.window.reset();
	saveSettings();
}
void ofApp::window_mouseMove(ofMouseEventArgs & e) {
	// Live outputs are display-only. Their pointer state is intentionally local.
}
void ofApp::window_resized(ofResizeEventArgs & args) {
	const int index = findLiveOutputByWindow(ofGetWindowPtr());
	if (index < 0 || liveOutputs[index].config.fullscreen ||
		liveOutputs[index].recreatePending ||
		liveOutputs[index].ignoreMoveEvents ||
		!liveOutputs[index].window ||
		liveOutputs[index].window->getWindowMode() != OF_WINDOW)
	{
		return;
	}
	liveOutputs[index].config.width = std::max(64, args.width);
	liveOutputs[index].config.height = std::max(64, args.height);
	// The split fields live outside the per output array, but
	// initLiveOutputFields seeds them, so guard on both focus variables.
	if (selectedLiveOutput == index && focusedLiveOutputField < 0 &&
		focusedSplitField < 0)
	{
		initLiveOutputFields();
	}
}
void ofApp::window_moved(ofWindowPosEventArgs &args) {
	(void)args;
	const int index = findLiveOutputByWindow(ofGetWindowPtr());
	if (index < 0 || liveOutputs[index].config.fullscreen ||
		liveOutputs[index].recreatePending ||
		liveOutputs[index].ignoreMoveEvents ||
		!liveOutputs[index].window ||
		liveOutputs[index].window->getWindowMode() != OF_WINDOW)
	{
		return;
	}
	auto *glfwWindow = (GLFWwindow *)liveOutputs[index].window->getWindowContext();
	if (glfwWindow == nullptr || !glfwGetWindowAttrib(glfwWindow, GLFW_VISIBLE))
	{
		return;
	}
	syncLiveOutputMonitorFromWindow(index);
}
void ofApp::window_keyPressed(ofKeyEventArgs & e) {
	if (e.key == 'f' || e.key == 'F')
	{
		const int index = findLiveOutputByWindow(ofGetWindowPtr());
		if (index < 0)
		{
			return;
		}
		if (!liveOutputs[index].config.fullscreen)
		{
			syncLiveOutputMonitorFromWindow(index);
			liveOutputs[index].config.fullscreen = true;
		}
		else
		{
			liveOutputs[index].config.fullscreen = false;
			liveOutputs[index].config.hasPosition = false;
		}
		requestLiveOutputRecreate(index);
		updateLiveOutputs();
		saveSettings();
	}
}
