
#include "defines.h"
#include "jp_box.h"
#include "../ofApp.h"
#include "../JPutils/jp_graph_index.h"
#include "../JPutils/jp_perf.h"

namespace
{
}

std::string jp_boxuid::mint()
{
	// Function-local statics: no static-initialisation-order problem, and the
	// salt is fixed for the process.
	static const uint64_t salt = (uint64_t)ofGetSystemTimeMillis();
	static uint64_t counter = 0;
	return "b" + ofToString(salt) + "_" + ofToString(++counter);
}

namespace jp_renderschedule
{
void apply(const std::vector<JPbox *> &boxes,
		   const std::vector<int> &roots,
		   uint64_t frame,
		   bool forceFullRate)
{
	jp_perf::Scope profile("graph.schedule");
	const int boxCount = (int)boxes.size();
	std::vector<bool> fullRate(boxCount, forceFullRate);
	const auto sourceIndices = forceFullRate ? std::unordered_map<ofFbo*, int>{} :
		jp_graph_index::firstIndices<ofFbo*>(boxes, [](JPbox* box) { return &box->fbo; });

	std::function<void(int)> mark = [&](int index)
	{
		if (index < 0 || index >= boxCount) return;
		if (fullRate[index]) return;          // also terminates cycles
		if (boxes[index] == nullptr) return;
		fullRate[index] = true;
		JPbox *consumer = boxes[index];
		for (int inlet = 0; inlet < consumer->fbohandlergroup.getSize(); ++inlet)
		{
			if (!consumer->fbohandlergroup.getisPointerSet(inlet)) continue;
			ofFbo *input =
				consumer->fbohandlergroup.getFboPointerReference(inlet);
			const auto source = sourceIndices.find(input);
			if (source != sourceIndices.end()) mark(source->second);
		}
	};

	for (int root : roots) mark(root);

	// Pins are roots the caller could not name by index: a GO TO FINAL overlay
	// or a quick-image source may sit at any depth, and only the box itself
	// knows. Marking it pulls its whole input chain up with it, exactly like a
	// named root, so this also covers boxes nested inside a group - the group's
	// own apply() call sees the pin its child carries.
	for (int i = 0; i < boxCount; ++i)
	{
		if (boxes[i] != nullptr && boxes[i]->isRenderPinned()) mark(i);
	}

	for (int i = 0; i < boxCount; ++i)
	{
		if (boxes[i] == nullptr) continue;
		const bool previewRefresh =
			(frame + (uint64_t)i) % (uint64_t)kPreviewInterval == 0;
		boxes[i]->setRenderThisFrame(fullRate[i] || previewRefresh);
	}
}
}

JPbox::JPbox() : instanceUid(jp_boxuid::mint())
{
	uid = instanceUid;
	// In the constructor, not setup(): a box can be linked by load or paste
	// before either setup overload runs, and &fbo is stable for its lifetime.
	fbohandlergroup.setOwnerFbo(&fbo);
}
JPbox::~JPbox() {}
const string &JPbox::shaderWatchPath()
{
    const auto &root = jp::AppPaths::current().data;
    if (shaderWatchAbsolutePath.empty() || shaderWatchDirectory != dir || shaderWatchDataRoot != root) {
        shaderWatchDirectory = dir;
        shaderWatchDataRoot = root;
        shaderWatchAbsolutePath = std::filesystem::path(ofToDataPath(dir, true)).lexically_normal().string();
    }
    return shaderWatchAbsolutePath;
}

void JPbox::saveCustomState(ofXml &boxNode) const {}
void JPbox::loadCustomState(const ofXml &boxNode) {}
void JPbox::copyCustomStateFrom(const JPbox *source) {}
void JPbox::reloadShaderonly() {}
void JPbox::reload() {}
void JPbox::setup(ofTrueTypeFont &_font)
{
    shaderWatchAbsolutePath.clear();
	isactiverender = false;
	padding_top = 30;
	padding_leftright = 15;
	padding_bottom = 5;

	fbowidth = 80;
	fboheight = 80;

	triangleangle = 0;

	JPdragobject::setup(ofGetWidth() / 2, ofGetHeight() / 2,
						fbowidth + padding_leftright,
						fboheight + padding_top + padding_bottom);

	Cfront = ofColor(COL_BG_INPUT, 120);
	border = COL_BOX_BORDER;
	border_mouseover = COL_BOX_BORDER_HOVER;
	border_grab = COL_BOX_BORDER_GRAB;
	clearBackgroundOverride();

	// font_p = &_font;
	name = "Prueba";

	outlet_x = x + width / 2;
	outlet_y = y;
	outlet_size = 30;

	inlet_size = 20;

	float topButtonSize = outlet_size * 0.42;
	onoff.setup(outlet_x, outlet_y, topButtonSize, topButtonSize);
	onoff.boolValue = false;
	bypass.setup(outlet_x - topButtonSize, outlet_y, topButtonSize, topButtonSize);
	bypass.boolValue = false;
	bypass.value = false;
	bypass.activeFlag = false;
	bypass.paleta = 1;
	fbo.allocate(jp_constants::renderWidth, jp_constants::renderHeight);
}
void JPbox::setup(string _directory, string _name)
{
    shaderWatchAbsolutePath.clear();
	isactiverender = false;
	padding_top = 30;
	padding_leftright = 15;
	padding_bottom = 5;

	fbowidth = 80;
	fboheight = 80;

	triangleangle = 0;

	JPdragobject::setup(ofGetWidth() / 2, ofGetHeight() / 2,
						fbowidth + padding_leftright,
						fboheight + padding_top + padding_bottom);

	Cfront = ofColor(COL_BG_INPUT, 120);
	border = COL_BOX_BORDER;
	border_mouseover = COL_BOX_BORDER_HOVER;
	border_grab = COL_BOX_BORDER_GRAB;
	clearBackgroundOverride();

	outlet_x = x + width / 2;
	outlet_y = y;
	outlet_size = 30;

	inlet_size = 20;

	float topButtonSize = outlet_size * 0.42;
	onoff.setup(outlet_x, outlet_y, topButtonSize, topButtonSize);
	onoff.boolValue = false;
	bypass.setup(outlet_x - topButtonSize, outlet_y, topButtonSize, topButtonSize);
	bypass.boolValue = false;
	bypass.value = false;
	bypass.activeFlag = false;
	bypass.paleta = 1;
	fbo.allocate(jp_constants::renderWidth, jp_constants::renderHeight);

	name = _name;
	dir = _directory;
}
void JPbox::update()
{
	parameters.update();
	// onoff.update();
	float topButtonSize = outlet_size * 0.42;
	float topButtonGap = 4;
	float topButtonY = y - height / 2 + padding_top * 0.42;
	float rightButtonX = x + width / 2 - 8 - topButtonSize / 2;

	onoff.width = topButtonSize;
	onoff.height = topButtonSize;
	bypass.width = topButtonSize;
	bypass.height = topButtonSize;
	onoff.setPos(rightButtonX, topButtonY);
	bypass.setPos(rightButtonX - topButtonSize - topButtonGap, topButtonY);
	// The squares stay 12.6px; only the clickable area grows.
	//
	// Horizontally that is capped at HALF the gap between them - any more and
	// the two hit rects overlap, making which button you hit depend on the
	// order they happen to be tested in. Vertically there is no neighbour, so
	// it can be generous, and vertical slop is what a small target needs most
	// once the canvas is zoomed out.
	onoff.hitPaddingX = bypass.hitPaddingX = topButtonGap * 0.5f;
	onoff.hitPaddingY = bypass.hitPaddingY = topButtonSize * 0.5f;
	// updateFBO();

	outlet_x = x + width / 2 - outlet_size / 2;
	outlet_y = y;
}
void JPbox::draw()
{

	ofSetColor(Cfront);
	ofNoFill();

	if (mouseOver() || activeFlag)
	{
		if (activeFlag)
		{
			ofSetColor(border_grab);
		}
		else
		{
			ofSetColor(border_mouseover);
		}
	}
	else
	{
		ofSetColor(border);
	}

	if (!ofGetMousePressed())
	{
		activeFlag = false;
		outletActiveFlag = false;
	}

	// CAJA OSCURA (unified dark theme):
	ofSetRectMode(OF_RECTMODE_CENTER);
	ofSetLineWidth(useBackgroundOverride ? 2 : 3);
	ofSetColor(useBackgroundOverride ? backgroundBorderOverride : COL_BOX_BORDER);
	ofRectRounded(x, y, width, height, 10);
	if (useBackgroundOverride)
	{
		ofColor cueBg = backgroundOverride;
		if (mouseOver() || activeFlag)
		{
			cueBg = cueBg.getLerped(COL_TEXT_PRIMARY, 0.18);
		}
		ofSetColor(cueBg);
		ofFill();
	}
	else if (mouseOver() || activeFlag){
		ofSetColor(COL_BG_HOVER);
		ofFill(); 
	}
	else {
		ofSetColor(COL_BG_BOX);
		ofFill();
	}
	ofRectRounded(x, y, width, height, 10);
	ofSetColor(Cfront);
	ofSetColor(COL_BORDER_MUTED);
	float sepsize = 10; // SEPARACION ENTRE LA LINEA Y LA CAJA Y LA ALINEACION DEL TEXTO.
	float linewidth = width / 2 - sepsize;
	float lineheight = 2;
	float titleY = y - height / 2 + padding_top * 0.58;
	float dividerY = y - height / 2 + padding_top * 0.76;
	float nameX = x - width / 2 + sepsize;
	float nameMaxWidth = bypass.x - bypass.width / 2 - 4 - nameX;

	// LINEA DEBAJO DEL TEXTO :
	ofSetLineWidth(lineheight);
	ofSetColor(COL_BORDER_MUTED);
	ofDrawLine(x - linewidth, dividerY, x + linewidth, dividerY);

	// TEXTO :
	string shortname = name;
	if (jp_constants::p_font.stringWidth(shortname) > nameMaxWidth)
	{
		string dots = "...";
		while (!shortname.empty() && jp_constants::p_font.stringWidth(shortname + dots) > nameMaxWidth)
		{
			shortname.pop_back();
		}
		shortname += dots;
	}
	float nameTextWidth = jp_constants::p_font.stringWidth(shortname);
	float mouseX = JPdragobject::getMouseX();
	float mouseY = JPdragobject::getMouseY();
	// One rectangle for both the hover test and the tooltip anchor, so the label
	// can never appear against a different area than the one that triggered it.
	const float titleHeight = jp_constants::p_font.stringHeight(shortname);
	const ofRectangle titleBounds(nameX, titleY - titleHeight,
		nameTextWidth, titleHeight + 3.0f);
	// Canvas space, not screen space: mouseX/mouseY here come from
	// JPdragobject's mouse override, which is the pan/zoom inverse.
	const bool titleMouseOver = titleBounds.inside(mouseX, mouseY);
	ofSetColor(COL_TEXT_PRIMARY);
	jp_constants::p_font.drawString(shortname,
									nameX,
									titleY);
	// BOTON SET ACTIVE RENDER :
	// DIBUJAR CABLECITO.
	ofSetColor(COL_TEXT_PRIMARY);
	if (outletActiveFlag)
	{
		ofSetColor(COL_ACCENT_CYAN.getLerped(COL_TEXT_PRIMARY,sin(ofGetElapsedTimeMillis()*0.01)*.5+.5));
		ofDrawLine(outlet_x, outlet_y, mouseX, mouseY);
	}

	// JPbox::draw_outlet();
	ofSetRectMode(OF_RECTMODE_CENTER);
	bool bypassMouseOver = bypass.mouseOver();
	bool onoffMouseOver = onoff.mouseOver();

	// One drawing path for both header toggles, because only their COLOURS are
	// meant to differ and the two had drifted: bypass lerped its hover 0.35
	// against pause's 0.25, kept its outline lit while active where pause only
	// outlines on hover, and never set a line width of its own - so its border
	// inherited whatever the previous drawer had left behind.
	auto drawHeaderToggle = [](const JPToogle &toggle, bool hovered,
		const ofColor &onColor, const ofColor &offColor)
	{
		ofSetRectMode(OF_RECTMODE_CENTER);
		ofColor fill = toggle.boolValue ? onColor : offColor;
		if (hovered) fill = fill.getLerped(COL_TEXT_PRIMARY, 0.25);
		ofSetColor(fill);
		ofDrawRectangle(toggle.x, toggle.y, toggle.width, toggle.height);
		if (hovered)
		{
			ofNoFill();
			ofSetColor(toggle.boolValue ? ofColor(COL_TEXT_PRIMARY, 220) :
				ofColor(COL_BG_INPUT, 220));
			ofSetLineWidth(1);
			ofDrawRectangle(toggle.x, toggle.y, toggle.width, toggle.height);
			ofFill();
		}
	};

	bypass.draw();
	drawHeaderToggle(bypass, bypassMouseOver,
		COL_ACCENT_RED, COL_ACCENT_RED_DIM);
	onoff.draw();
	// Semantic: playing (onoff true) = green (live), paused = amber.
	drawHeaderToggle(onoff, onoffMouseOver,
		COL_ACCENT_GREEN, COL_ACCENT_GOLD_DIM);

	// Tooltips.
	//
	// drawFor rather than draw: these anchors are in CANVAS space and the hover
	// tests above already account for the pan/zoom, whereas draw()'s own test is
	// a screen-space rect check. jp_tooltip captures the matrix, so the anchors
	// go in exactly as computed here.
	//
	// The key is the box uid, not the rectangle: panning the canvas moves the
	// rectangle every frame, which would restart the hover timer forever and the
	// tooltip would never appear while the view was being moved into place.
	//
	// JPdragobject keeps x/y at the CENTRE, so the toggles convert to the corner
	// rect the tooltip API expects.
	auto toggleBounds = [](const JPToogle &toggle) {
		return ofRectangle(toggle.x - toggle.width * 0.5f,
			toggle.y - toggle.height * 0.5f, toggle.width, toggle.height);
	};
	jp_tooltip::drawFor(name, titleBounds, titleMouseOver, uid + ":title");
	jp_tooltip::drawFor("Bypass", toggleBounds(bypass), bypassMouseOver,
		uid + ":bypass");
	jp_tooltip::drawFor("Pause", toggleBounds(onoff), onoffMouseOver,
		uid + ":pause");
	ofSetColor(COL_TEXT_PRIMARY);
}
void JPbox::updateFBO()
{
	// Paused boxes hold their last rendered frame. Drawing an FBO into itself
	// is undefined feedback and, with alpha blending enabled, repeatedly
	// premultiplies soft edges and tints them with the UI text color.
}

void JPbox::resetFeedbackFrame()
{
	feedbackTexture = nullptr;
	feedbackHasRenderedFrame = false;
	if (feedbackFrame.isAllocated()) feedbackFrame.destroy();
}

bool JPbox::seedFeedbackFrame(const ofShader &shader, const ofFbo &source)
{
    if (!shader.isLoaded() || shader.getUniformLocation("feedback") < 0 ||
        !source.isAllocated() || !fbo.isAllocated()) return false;
    feedbackFrame.allocate(fbo.getWidth(), fbo.getHeight(), GL_RGBA);
    feedbackFrame.begin();
    ofPushStyle(); ofSetRectMode(OF_RECTMODE_CORNER);
    ofEnableBlendMode(OF_BLENDMODE_DISABLED); ofSetColor(255);
    ofClear(0,0,0,0); source.draw(0,0,feedbackFrame.getWidth(),feedbackFrame.getHeight());
    ofPopStyle(); feedbackFrame.end();
    // On the next render prepareFeedbackFrame consumes this seed once instead
    // of copying the destination's old FBO over it. No ordinary input changes.
    feedbackHasRenderedFrame = false;
    feedbackTexture = &feedbackFrame.getTexture();
    return true;
}

void JPbox::prepareFeedbackFrame(const ofShader &shader)
{
	feedbackTexture = nullptr;
	if (!shader.isLoaded() || shader.getUniformLocation("feedback") < 0 ||
		!fbo.isAllocated())
	{
		return;
	}

	const bool sizeChanged = !feedbackFrame.isAllocated() ||
		feedbackFrame.getWidth() != fbo.getWidth() ||
		feedbackFrame.getHeight() != fbo.getHeight();
	if (sizeChanged)
	{
		feedbackFrame.allocate(fbo.getWidth(), fbo.getHeight());
		feedbackFrame.begin();
		ofClear(0, 0, 0, 255);
		feedbackFrame.end();
		feedbackHasRenderedFrame = false;
	}

	if (feedbackHasRenderedFrame)
	{
		ofPushStyle();
		ofSetRectMode(OF_RECTMODE_CORNER);
		feedbackFrame.begin();
		ofEnableBlendMode(OF_BLENDMODE_DISABLED);
		ofSetColor(255, 255, 255, 255);
		fbo.draw(0, 0, feedbackFrame.getWidth(), feedbackFrame.getHeight());
		feedbackFrame.end();
		ofEnableAlphaBlending();
		ofPopStyle();
	}
	feedbackTexture = &feedbackFrame.getTexture();
	// On the first pass the allocated black texture is the previous frame. The
	// next pass snapshots the output produced after this call.
	feedbackHasRenderedFrame = true;
}
void JPbox::draw_outlet()
{
	float bordersizemult = 0.6;

	float trianglesize = outlet_size * 5.0; // ESTO LO MODIFICO ACA PARA NO MODIFICAR EL DRAGOBJECT
	float spheresize = outlet_size * 1.0;

	float bordertrianglesize = trianglesize * (1.0 + bordersizemult);
	float borderoffsetx = trianglesize * (bordersizemult / 2);

	float xtri = outlet_size / 2;
	float ytri = 0;

	ofSetLineWidth(3);

	// DIBUJAR TRIANGULO BORDE:
	/*ofPushMatrix();
	ofTranslate(outlet_x + trianglesize / 2, outlet_y);
	ofRotate(ofRadToDeg(triangleangle));

	ofSetColor(0);
	ofTranslate(-trianglesize / 2, -trianglesize / 2);
	ofTranslate( (trianglesize / 2)*0.6, trianglesize / 2);
	ofScale(1.08);
	ofTranslate(-trianglesize / 2 * 0.6, -trianglesize / 2);
	ofNoFill();
	ofDrawTriangle(xtri, ytri,
		outlet_size + xtri, outlet_size / 2 + ytri,
		0 + xtri, outlet_size + ytri);
	//ofDrawEllipse(0, 0, spheresize, spheresize);
	ofPopMatrix();*/

	ofFill();

	// DIBUJAR TRIANGULO EXTERNO
	ofPushMatrix();
	ofTranslate(outlet_x + outlet_size / 2, outlet_y);
	ofRotate(ofRadToDeg(triangleangle) + 90);
	if (mouseOverOutlet()){
		ofSetColor(COL_ACCENT_CYAN_DIM.getLerped(COL_TEXT_PRIMARY, 0.75));
	}
	else{
		ofSetColor(COL_ACCENT_CYAN_DIM);
	}

	//DIBUJO TRIANGULO SIN IMAGEN. ESTE CODIGO SIRVE PARA DEBUGEAR : 
	//ofTranslate(-outlet_size / 2, -outlet_size / 2);
	/*ofDrawTriangle(xtri, ytri,
		outlet_size+ xtri, outlet_size/2+ytri,
		0+ xtri, outlet_size+ ytri);*/
	// ofDrawEllipse(outlet_size / 2, outlet_size / 2, spheresize, spheresize);

	float gotasize = 0.2;
	jp_constants_img::outlet_img.draw(0, 0,
									  jp_constants_img::outlet_img.getWidth() * gotasize,
									  jp_constants_img::outlet_img.getHeight() * gotasize);

	ofPopMatrix();

	ofFill();
	ofSetColor(COL_TEXT_PRIMARY);
}

void JPbox::draw_inlet(int index)
{
	if (index < 0 || index >= fbohandlergroup.getSize()) return;

	const float inletX = fbohandlergroup.getPosX(index);
	const float inletY = fbohandlergroup.getPosY(index);
	const bool linked = fbohandlergroup.getisPointerSet(index);
	const bool hovered = fbohandlergroup.mouseOver(index);
	const ofColor idleColor = linked ? ofColor(0, 120, 0) :
		ofColor(200, 0, 0);
	const ofColor hoverColor = linked ? COL_ACCENT_GREEN : COL_ACCENT_RED;

	ofPushStyle();
	if (hovered)
	{
		const float pulse = 0.5f + 0.5f *
			sin(ofGetElapsedTimef() * 7.0f);
		ofFill();
		ofSetColor(ofColor(hoverColor, 45 + (int)(pulse * 45.0f)));
		ofDrawCircle(inletX, inletY,
			inlet_size * (0.68f + pulse * 0.08f));
	}

	const float diameter = inlet_size * (hovered ? 1.12f : 1.0f);
	ofFill();
	ofSetColor(hovered ? hoverColor : idleColor);
	ofDrawEllipse(inletX, inletY, diameter, diameter);

	ofNoFill();
	ofSetLineWidth(hovered ? 2.0f : 1.0f);
	ofSetColor(hovered ? ofColor(COL_TEXT_PRIMARY, 235) : ofColor(0, 230));
	ofDrawEllipse(inletX, inletY, diameter, diameter);
	ofPopStyle();
}

void JPbox::draw_inlets()
{
	for (int index = 0; index < fbohandlergroup.getSize(); ++index)
	{
		draw_inlet(index);
	}
}

void JPbox::clear()
{
	//cout << "JP_BOX clear" << endl;
	parameters.clear();
	fbohandlergroup.clear();

	fbo.destroy();
	resetFeedbackFrame();
	// fbo = nullptr;
}
ofRectangle JPbox::outletBounds() const
{
	// Centred on the DOT, which draw_outlet puts at outlet_x + outlet_size/2 -
	// not at outlet_x. The original inline test used outlet_x, so the clickable
	// region sat half an outlet to the LEFT of the thing being aimed at: it
	// still covered the dot, but with no margin at all on its outer side and
	// 45px of dead area reaching back into the box, where it competed with the
	// box's own drag area.
	const float centreX = outlet_x + outlet_size * 0.5f;
	// Comfortably larger than the dot without reaching so far past the box edge
	// that it starts catching clicks meant for a neighbouring box's inlet -
	// boxes are dropped about 112px apart.
	const float half = outlet_size * 0.75f;
	return ofRectangle(centreX - half, outlet_y - half, half * 2.0f, half * 2.0f);
}

bool JPbox::mouseOverOutlet()
{
	// Does not go through mouseOver(), so it needs the same occlusion guard.
	if (!jp_pointer::available()) return false;
	return outletBounds().inside(
		JPdragobject::getMouseX(), JPdragobject::getMouseY());
}

void JPbox::drawStateOverlay()
{
	const bool bypassed = bypass.boolValue;
	const bool paused = !onoff.boolValue;
	if (!bypassed && !paused) return;

	// The rect every box type draws its preview into.
	const float previewX = x;
	const float previewY = y + padding_top / 2 - 3;
	ofPushStyle();
	ofSetRectMode(OF_RECTMODE_CENTER);
	ofFill();
	ofSetColor(COL_BG_DARK, 170);
	ofDrawRectangle(previewX, previewY, fbowidth, fboheight);

	// Bypass wins when both are set, and that is not a preference: updateFBO
	// runs tryPassThroughFBO BEFORE it looks at onoff, so a bypassed box passes
	// its input through whether or not it is paused. The icon says what the box
	// is actually doing.
	const float size = std::min(fbowidth, fboheight) * 0.34f;
	ofSetColor(COL_TEXT_PRIMARY, 225);
	if (bypassed)
	{
		// An arrow, not a triangle: a triangle here would read as PLAY next to
		// the pause icon below.
		const float head = size * 0.42f;
		ofSetLineWidth(std::max(2.0f, size * 0.13f));
		ofDrawLine(previewX - size * 0.5f, previewY,
			previewX + size * 0.5f - head * 0.7f, previewY);
		ofDrawTriangle(previewX + size * 0.5f, previewY,
			previewX + size * 0.5f - head, previewY - head * 0.62f,
			previewX + size * 0.5f - head, previewY + head * 0.62f);
	}
	else
	{
		const float barW = size * 0.28f;
		const float barH = size * 0.86f;
		const float gap = size * 0.22f;
		ofDrawRectangle(previewX - (barW + gap) * 0.5f, previewY, barW, barH);
		ofDrawRectangle(previewX + (barW + gap) * 0.5f, previewY, barW, barH);
	}
	ofPopStyle();
}

void JPbox::drawHitboxDebug()
{
	if (!jp_hitbox::debugEnabled()) return;
	// Drawn from JPboxgroup AFTER the box has painted itself, so the outlines
	// sit on top of the dots and squares they describe rather than under them.
	//
	// The box's own selectable/draggable area.
	jp_hitbox::draw(hitBounds(), mouseOver());
	// The two top-right toggles.
	jp_hitbox::draw(bypass.hitBounds(), bypass.mouseOver());
	jp_hitbox::draw(onoff.hitBounds(), onoff.mouseOver());
	// Texture OUT.
	jp_hitbox::draw(outletBounds(), mouseOverOutlet());
	// Texture IN, one per inlet. Drawn from the base class because the dots
	// themselves are drawn by each box type - repeating this in every one of
	// them is how an overlay ends up missing exactly the box you are debugging.
	for (int i = 0; i < fbohandlergroup.getSize(); i++)
	{
		jp_hitbox::draw(fbohandlergroup.getHitBounds(i),
			fbohandlergroup.mouseOver(i));
	}
}
int JPbox::getTipo()
{
	return tipo;
}
// Declared since forever but never defined, because every box type has always
// assigned the protected member from inside its own setup(). A group built by
// transplanting live boxes has no such setup() to run - it is deliberately never
// read from disk - so it needs the setter the header already promised.
void JPbox::setTipo(int _tipo)
{
	tipo = _tipo;
}
void JPbox::setonoff(bool _val)
{
	onoff.boolValue = _val;
	onoff.value = _val;
}
bool JPbox::getonoff()
{
	return onoff.boolValue;
}
void JPbox::setBypass(bool _val)
{
	bypass.boolValue = _val;
	bypass.value = _val;
	bypass.activeFlag = false;
}
bool JPbox::getBypass()
{
	return bypass.boolValue;
}
void JPbox::setOutputCandidate(bool _val)
{
	outputCandidate = _val;
}
bool JPbox::getOutputCandidate() const
{
	return outputCandidate;
}
jp_finaloverlay::Legacy jp_finaloverlay::readLegacy(const ofXml &boxNode)
{
	Legacy legacy;
	auto flag = boxNode.getChild("finaloverlay");
	if (!flag || !flag.getBoolValue()) return legacy;
	legacy.present = true;
	auto opacity = boxNode.getChild("finaloverlayopacity");
	if (opacity) legacy.opacity = ofClamp(opacity.getFloatValue(), 0.0f, 1.0f);
	auto order = boxNode.getChild("finaloverlayorder");
	if (order) legacy.order = order.getIntValue();
	return legacy;
}

bool JPbox::tryPassThroughFBO()
{
	if (!bypass.boolValue)
	{
		return false;
	}
	for (int i = 0; i < fbohandlergroup.getSize(); i++)
	{
		if (fbohandlergroup.getisPointerSet(i))
		{
			ofPushStyle();
			ofSetRectMode(OF_RECTMODE_CORNER);
			ofSetColor(255, 255, 255, 255);
			fbo.begin();
			ofClear(0, 0, 0, 0);
			ofEnableBlendMode(OF_BLENDMODE_DISABLED);
			fbohandlergroup.getFboPointer(i).draw(0, 0, fbo.getWidth(), fbo.getHeight());
			fbo.end();
			ofEnableAlphaBlending();
			ofPopStyle();
			return true;
		}
	}
	return false;
}
