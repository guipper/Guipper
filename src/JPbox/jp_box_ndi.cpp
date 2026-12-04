

#include "defines.h"
#ifdef NDI
#include "jp_box_ndi.h"
#include "../JPgui/jp_button.h"
#include "../JPutils/jp_tooltip.h"
#include <algorithm>
#include <cstdio>

JPbox_ndi::JPbox_ndi() {}
JPbox_ndi::~JPbox_ndi() {}

void JPbox_ndi::setup(string _dir, string _name)
{

	JPbox::setup(_dir, _name);
	// parameters.coutData();
	name = _name;
	dir = "ndiReceiver";
	myTexture.allocate(int(jp_constants::renderWidth), int(jp_constants::renderHeight), GL_RGBA);
	// glClearTexImage needs GL 4.4 / ARB_clear_texture, which is unavailable
	// on macOS (and not guaranteed on Linux/Mesa), where it segfaults. The
	// freshly allocated texture does not need clearing here.

	parameters.addFloatValue(0.5, "scalex");
	parameters.addFloatValue(0.5, "scaley");
	parameters.addFloatValue(0.5, "offsetx");
	parameters.addFloatValue(0.5, "offsety");
	parameters.addBoolValue(true, "strech");
	// Keep the legacy slot for XML compatibility; the inspector uses names.
	parameters.addFloatValue(0.0, "reciever");
	// Appended LAST on purpose: JPboxgroup::load fills parameters positionally,
	// so inserting anywhere else would shift every parameter in every saved
	// composition. Files written before this existed simply stop short and the
	// zoom keeps its neutral 1.0.
	parameters.addFloatValue(1.0, "scale ratio");
	if (JPParameter *ratio = parameters.getJParameter(parameters.getSize()-1))
	{
		ratio->nativeMin = ratio->min = 0.1f;
		ratio->nativeMax = ratio->max = 4.0f;
		ratio->defaultFloatValue = 1.0f;
	}
	scaleRatioIndex = parameters.getSize()-1;
	tipo = NDIBOX;

	/************************************************************************************/

	bInitialized = false; // Spout receiver initialization
	SenderName[0] = 0;	  // the name will be filled when the receiver connects to a sender

	// Allocate a texture for shared texture transfers
	// An openFrameWorks texture is used so that it can be drawn.
	activesender = 0;
}
void JPbox_ndi::update()
{
	JPbox::update();
	refreshSources();
	if (legacySelectionPending && !sources.empty()) {
		const float value = parameters.getFloatValue(5);
		const int index = std::isfinite(value) ? std::min(int(ofClamp(value, 0.f, 1.f) * sources.size()), int(sources.size()) - 1) : 0;
		selectSource(sources[index]);
	}
	const bool available = !sourceName.empty() && std::find(sources.begin(), sources.end(), sourceName) != sources.end();
	if (available && getonoff()) {
		// The addon may clear its own name after the last source disappears.
		// Reassert the saved identity so it never falls back to another sender.
		ndiReceiver.SetSenderName(sourceName);
		if (ndiReceiver.ReceiveImage(myTexture)) { hasFrame = true; lastFrame = ofGetElapsedTimef(); }
		if (hasFrame && ofGetElapsedTimef() - lastFrame > 1.0) hasFrame = false;
	} else {
		if (ndiReceiver.ReceiverCreated()) ndiReceiver.ReleaseReceiver();
		hasFrame = false;
	}
	bInitialized = hasFrame && ndiReceiver.ReceiverConnected();

	// The scheduler drops us to the staggered preview rate when nothing on
	// screen depends on this box. The source above is pumped either way - only
	// the render is skipped, and the FBO keeps its last frame.
	if (shouldRenderThisFrame()) updateFBO();

	// movie.update();
}
void JPbox_ndi::updateFBO()
{

	if (onoff.boolValue && hasFrame)
	{
		// Shared with the camera box: identical transform, one implementation.
		// At ratio 1.0 this reproduces the previous ofMap maths exactly.
		const float zoom = scaleRatioIndex >= 0 ?
			parameters.getFloatValue(scaleRatioIndex) : 1.0f;
		const jp_media::JPMediaRect r = jp_media::legacyTransformRect(
			parameters.getFloatValue(0), parameters.getFloatValue(1),
			parameters.getFloatValue(2), parameters.getFloatValue(3),
			zoom, jp_constants::renderWidth, jp_constants::renderHeight);

		ofSetRectMode(OF_RECTMODE_CORNER);
		ofSetColor(255, 255);
		fbo.begin();

		if (!parameters.getBoolValue(4))
		{
			ofSetColor(0, 255);
			ofDrawRectangle(0, 0, jp_constants::renderWidth, jp_constants::renderHeight);
			ofSetColor(255, 255);
			myTexture.draw(r.x, r.y, r.width, r.height);
		}
		else
		{
			// Stretch fills the canvas, but the uniform zoom still applies -
			// same as Stretch in the media boxes' transformedRect.
			const float sw = jp_constants::renderWidth * zoom;
			const float sh = jp_constants::renderHeight * zoom;
			myTexture.draw((jp_constants::renderWidth - sw) * 0.5f,
				(jp_constants::renderHeight - sh) * 0.5f, sw, sh);
		}
		// ofSetColor(255, 0, 0);
		// ofDrawEllipse(fbo.getWidth() / 2, fbo.getHeight() / 2, 200, 200);
		fbo.end();
	}
	else
	{
		fbo.begin(); ofClear(0, 0, 0, 0); fbo.end();
	}
}
void JPbox_ndi::draw()
{
	ofSetRectMode(OF_RECTMODE_CORNER);
	ofSetColor(255);
	JPbox::draw();
	fbo.draw(x, y + padding_top / 2 - 3, fbowidth, fboheight);
	JPbox::draw_outlet();
	if (mouseOverOutlet())
	{
		ofSetColor(200, 200, 0, 150);
	}
	else
	{
		ofSetColor(0, 0, 200, 150);
	}
	ofSetColor(255, 255);
}
void JPbox_ndi::clear()
{
	JPbox::clear();
	// spoutreceiver.ReleaseReceiver();
	// spoutreceiver.UnBindSharedTexture();
	ndiReceiver.ReleaseReceiver();
	hasFrame = bInitialized = false;
	choosingSource = false;
	cout << "CORRE CLEAR NDI " << endl;
	fbo.clear();
	fbo.destroy();
	fbohandlergroup.clear();
}

void JPbox_ndi::refreshSources(bool force) {
    const double now = ofGetElapsedTimef();
    if (!force && now < nextDiscovery) return;
    nextDiscovery = now + .5;
    ndiReceiver.FindSenders();
    sources = ndiReceiver.GetSenderList();
    if (choosingSource && menuSources.size() == 1 && !sources.empty()) {
        menuSources.insert(menuSources.end(), sources.begin(), sources.end());
    }
}

void JPbox_ndi::selectSource(const string &name) {
    legacySelectionPending = false;
    if (sourceName == name) return;
    sourceName = name;
    ndiReceiver.ReleaseReceiver();
    ndiReceiver.SetSenderName(sourceName);
    hasFrame = bInitialized = false;
    std::snprintf(SenderName, sizeof(SenderName), "%s", sourceName.c_str());
    if (fbo.isAllocated()) { fbo.begin(); ofClear(0, 0, 0, 0); fbo.end(); }
}

void JPbox_ndi::saveCustomState(ofXml &node) const {
    // An empty element is an intentional unselected box, not an old index.
    if (!legacySelectionPending) node.appendChild("ndi_source").set(sourceName);
}
void JPbox_ndi::loadCustomState(const ofXml &node) {
    const auto source = node.getChild("ndi_source");
    selectSource(source ? source.getValue() : "");
    legacySelectionPending = !source;
}
void JPbox_ndi::copyCustomStateFrom(const JPbox *source) {
    if (const auto *ndi = dynamic_cast<const JPbox_ndi *>(source)) {
        selectSource(ndi->sourceName);
        legacySelectionPending = ndi->legacySelectionPending;
    }
}

void JPbox_ndi::openSourceSelector() {
    refreshSources(true);
    menuSources = {""};
    menuSources.insert(menuSources.end(), sources.begin(), sources.end());
    const auto selected = std::find(menuSources.begin(), menuSources.end(), sourceName);
    menuCursor = selected == menuSources.end() ? 0 : int(selected - menuSources.begin());
    menuPage = menuCursor / 6;
    choosingSource = true;
}

float JPbox_ndi::inspectorHeight() const {
    return 100.f + (choosingSource ? 34.f * std::min(6, int(menuSources.size())) + (menuSources.size() > 6 ? 34.f : 0.f) : 0.f);
}
void JPbox_ndi::layoutInspector(float x, float y, float width) {
    sourceButton.set(x, y + 20, width - 98, 30);
    refreshButton.set(x + width - 92, y + 20, 92, 30);
    float top = y + 56;
    sourceRows.clear(); previousButton.set(0,0,0,0); nextButton.set(0,0,0,0);
    if (choosingSource) {
        for (int i = menuPage * 6; i < std::min(int(menuSources.size()), menuPage * 6 + 6); ++i) {
            sourceRows.emplace_back(x, top, width, 30); top += 34;
        }
        if (menuSources.size() > 6) {
            previousButton.set(x, top, (width - 6) / 2, 30);
            nextButton.set(x + (width + 6) / 2, top, (width - 6) / 2, 30); top += 34;
        }
    }
    statusRect.set(x, top, width, 36);
    laidOutHeight = inspectorHeight();
}

void JPbox_ndi::drawInspector(bool pointerAllowed) {
    auto &font = jp_constants::inspector_media_font;
    ofPushStyle(); ofSetRectMode(OF_RECTMODE_CORNER);
    ofSetColor(COL_TEXT_SECONDARY); font.drawString("Señal NDI", sourceButton.x, sourceButton.y - 7);
    auto drawChoice = [&](const ofRectangle &rect, const string &name, bool active, bool arrow) {
        const bool hover = pointerAllowed && rect.inside(ofGetMouseX(), ofGetMouseY());
        ofSetColor(hover ? COL_BG_HOVER : COL_BG_INPUT); ofDrawRectRounded(rect, 4);
        ofNoFill(); ofSetColor(active ? COL_ACCENT_CYAN : COL_BORDER_MUTED); ofDrawRectRounded(rect, 4); ofFill();
        string label = name;
        const float room = rect.width - (arrow ? 30 : 16);
        if (font.stringWidth(label) > room) {
            while (!label.empty() && font.stringWidth(label + "…") > room) {
                auto cut = label.size() - 1;
                while (cut > 0 && (static_cast<unsigned char>(label[cut]) & 0xc0) == 0x80) --cut;
                label.resize(cut);
            }
            label += "…";
        }
        ofSetColor(COL_TEXT_PRIMARY); font.drawString(label, rect.x + 8, rect.y + 20);
        if (arrow) {
            const float ax = rect.getRight() - 15, ay = rect.getCenter().y;
            ofDrawLine(ax - 4, ay - 2, ax, ay + 2); ofDrawLine(ax, ay + 2, ax + 4, ay - 2);
        }
        if (pointerAllowed) jp_tooltip::draw(name, rect);
    };
    drawChoice(sourceButton, sourceName.empty() ? "Seleccionar señal" : sourceName, choosingSource, true);
    jp_button::draw(refreshButton, "Actualizar", false);
    for (int row = 0; row < (int)sourceRows.size(); ++row) {
        const int index = menuPage * 6 + row;
        drawChoice(sourceRows[row], index == 0 ? "Sin selección" : menuSources[index], index == menuCursor, false);
    }
    if (!previousButton.isEmpty()) {
        jp_button::draw(previousButton, "Anterior", false, menuPage > 0);
        jp_button::draw(nextButton, "Siguiente", false, (menuPage + 1) * 6 < (int)menuSources.size());
    }
    const string status = bInitialized ? "Recibiendo señal" : sourceName.empty() ?
        (sources.empty() ? "No se encontraron señales NDI." : "Elegí una señal para recibir video.") :
        (!getonoff() ? "Caja pausada" : "Esperando la señal seleccionada…");
    ofSetColor(COL_TEXT_SECONDARY); font.drawString(status, statusRect.x, statusRect.y + 17);
    ofPopStyle();
}

bool JPbox_ndi::clickInspector(float x, float y, int button) {
    if (button != OF_MOUSE_BUTTON_LEFT && button != OF_MOUSE_BUTTON_RIGHT) return false;
    if (sourceButton.inside(x, y)) {
        if (button == OF_MOUSE_BUTTON_RIGHT) {
            refreshSources(true);
            if (!sources.empty()) {
                auto current = std::find(sources.begin(), sources.end(), sourceName);
                int index = current == sources.end() ? 0 : int(current - sources.begin());
                selectSource(sources[(index + sources.size() - 1) % sources.size()]);
            }
            choosingSource = false;
        } else if (choosingSource) choosingSource = false;
        else openSourceSelector();
        return true;
    }
    if (button != OF_MOUSE_BUTTON_LEFT) return false;
    if (refreshButton.inside(x,y)) { ndiReceiver.ReleaseFinder(); openSourceSelector(); return true; }
    if (!choosingSource) return false;
    for (int row = 0; row < (int)sourceRows.size(); ++row) if (sourceRows[row].inside(x,y)) {
        selectSource(menuSources[menuPage * 6 + row]); choosingSource = false; return true;
    }
    if (previousButton.inside(x,y)) { menuPage = std::max(0, menuPage - 1); menuCursor = menuPage * 6; return true; }
    if (nextButton.inside(x,y)) { menuPage = std::min(int(menuSources.size() - 1) / 6, menuPage + 1); menuCursor = menuPage * 6; return true; }
    choosingSource = false;
    return false;
}
bool JPbox_ndi::keyInspector(int key) {
    if (!choosingSource) return false;
    if (key == OF_KEY_ESC || key == OF_KEY_TAB) choosingSource = false;
    if (key == OF_KEY_UP || key == OF_KEY_DOWN) {
        menuCursor = ofClamp(menuCursor + (key == OF_KEY_UP ? -1 : 1), 0, int(menuSources.size()) - 1);
        menuPage = menuCursor / 6;
    }
    if (key == OF_KEY_RETURN || key == '\r') { selectSource(menuSources[menuCursor]); choosingSource = false; }
    return true;
}

#endif
