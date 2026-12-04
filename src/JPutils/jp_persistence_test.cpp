#include <filesystem>
#include <fstream>
#include "jp_parameter_xml.h"
#include <thread>
#include "jp_persistence_test.h"
#include "jp_text_input_test.h"

#include "../ofApp.h"
#include "jp_perf_graph_visual_test.h"
#include "jp_audio.h"
#include "jp_parameter_xml.h"
#include "../JPbox/jp_box_factory.h"
#include "../JPbox/jp_box_image.h"
#include "../JPbox/jp_box_cam.h"
#include "../JPbox/jp_box_screen.h"
#include "../JPbox/jp_box_youtube.h"
#include "../JPbox/jp_box_webrender.h"
#include "../JPbox/jp_box_text.h"
#include "jp_image_fixture.h"
#include "../JPbox/jp_box_analogcolor.h"
#include "../JPbox/jp_box_iphonelidar.h"
#include "../JPgui/jp_hand_panel.h"
#include "../JPbox/jp_box_pointercloud.h"
#include "../JPbox/jp_box_dvd.h"
#include <set>
#include "jp_font.h"
#include "jp_text_input.h"
#include "jp_app_paths.h"
#include "../JPbox/jp_box_video.h"
#include "../JPbox/jp_media.h"
#include "../JPbox/jp_box_paint.h"
#include "../JPbox/jp_quick_image.h"
#include "../JPbox/jp_graph_walk.h"
#include "../JPgui/jp_knob.h"
#include "../JPgui/jp_gl_state.h"

#include <cmath>
#include <cstdlib>
#ifdef _WIN32
static int setenv(const char* key,const char* value,int overwrite) { if(!overwrite && std::getenv(key))return 0;return _putenv_s(key,value); }
static int unsetenv(const char* key) {return _putenv_s(key,"");}
#endif

#undef near
#undef far
#undef small

namespace
{
	bool near(float a, float b) { return std::abs(a - b) < 0.002f; }

	class FeedbackProbe : public JPbox
	{
	public:
		using JPbox::getFeedbackTexture;
		using JPbox::prepareFeedbackFrame;
		using JPbox::resetFeedbackFrame;
	};

	bool feedbackFramesWork(const ofShader &shader)
	{
		if (!shader.isLoaded() || shader.getUniformLocation("feedback") < 0)
			return false;

		FeedbackProbe probe;
		probe.fbo.allocate(4, 4, GL_RGBA);
		auto fillOutput = [&](const ofColor &color)
		{
			probe.fbo.begin();
			ofClear(color);
			probe.fbo.end();
		};
		auto feedbackIs = [&](const ofColor &expected, int width, int height)
		{
			const ofTexture *texture = probe.getFeedbackTexture();
			if (texture == nullptr || int(texture->getWidth()) != width ||
				int(texture->getHeight()) != height)
			{
				return false;
			}
			ofPixels pixels;
			texture->readToPixels(pixels);
			if (!pixels.isAllocated()) return false;
			const ofColor actual = pixels.getColor(width / 2, height / 2);
			return std::abs(int(actual.r) - int(expected.r)) <= 2 &&
				std::abs(int(actual.g) - int(expected.g)) <= 2 &&
				std::abs(int(actual.b) - int(expected.b)) <= 2;
		};

		// Even if the box's output already contains data, its first previous
		// frame must be the freshly allocated black buffer.
		fillOutput(ofColor::red);
		probe.prepareFeedbackFrame(shader);
		const bool firstFrameBlack = feedbackIs(ofColor::black, 4, 4);

		// Every later pass snapshots the completed output, never the FBO while it
		// is being written. Two colours catch a stale one-frame or self-binding bug.
		fillOutput(ofColor::red);
		probe.prepareFeedbackFrame(shader);
		const bool previousRed = feedbackIs(ofColor::red, 4, 4);
		fillOutput(ofColor::green);
		probe.prepareFeedbackFrame(shader);
		const bool previousGreen = feedbackIs(ofColor::green, 4, 4);

		// Reload calls this same reset path.
		probe.resetFeedbackFrame();
		probe.prepareFeedbackFrame(shader);
		const bool reloadBlack = feedbackIs(ofColor::black, 4, 4);

		// A resolution change reallocates lazily and must not copy scaled data
		// from the old render target.
		probe.fbo.allocate(7, 3, GL_RGBA);
		fillOutput(ofColor::blue);
		probe.prepareFeedbackFrame(shader);
		const bool resizeBlack = feedbackIs(ofColor::black, 7, 3);

		return firstFrameBlack && previousRed && previousGreen && reloadBlack &&
			resizeBlack;
	}

	bool sameParameterOrder(JPbox *box, const std::vector<std::string> &names)
	{
		if (box == nullptr || box->parameters.getSize() != int(names.size())) return false;
		for (int i = 0; i < box->parameters.getSize(); ++i)
			if (box->parameters.getName(i) != names[i]) return false;
		return true;
	}

	// A press only counts for a control if it STARTED on it.
	//
	// Without this, holding the button anywhere - dragging a cable out of a
	// box' OUT, moving a box, sweeping a marquee - and passing over a knob or a
	// toggle fired it, because the test was just "pressed AND hovered". The
	// origin belongs to the GESTURE, so it lives in JPdragobject rather than in
	// each widget: an inspector click rebuilds every controller, which would
	// destroy a per-object latch before it could ever fire.
	bool pressOriginGatingWorks()
	{
		JPParameter probe;
		probe.setup(0.5f, "press-origin-probe");
		JPKnob knob;
		knob.setParametersPointer(&probe);
		knob.setup(100.0f, 100.0f, 34.0f, 34.0f, 0.0f, 1.0f, 0.3f);

		JPdragobject::clearPressOrigin();
		if (knob.pressStartedHere()) return false;

		JPdragobject::notePressOrigin(600.0f, 600.0f);
		if (knob.pressStartedHere()) return false;   // began far away
		JPdragobject::notePressOrigin(100.0f, 100.0f);
		if (!knob.pressStartedHere()) return false;  // began on the knob

		// Canvas space. Box headers are drawn under the mouse override, so
		// their bounds are canvas coordinates: testing a screen-space origin
		// against them silently stops matching as soon as the canvas is panned,
		// and the header toggles go dead. The origin has to follow the same
		// rule getMouseX() does.
		JPdragobject::notePressOrigin(600.0f, 600.0f);
		JPdragobject::notePressOriginCanvas(100.0f, 100.0f);
		JPdragobject::setMouseOverride(ofVec2f(100.0f, 100.0f));
		const bool canvasOrigin = knob.pressStartedHere();
		JPdragobject::clearMouseOverride();
		const bool screenOrigin = knob.pressStartedHere();
		JPdragobject::clearPressOrigin();
		return canvasOrigin && !screenOrigin;
	}

	// The three ways the audio modulator can move a pattern's speed away from
	// the knob. Pure maths, so it is testable without an audio device - which
	// is the reason it was pulled out of update() in the first place.
	bool speedDirectionsWork()
	{
		using P = JPParameter;
		auto at = [](int dir, float knob, float shaped) {
			return P::applySpeedDirection(dir, knob, shaped, 1.0f);
		};

		// DOWN: the knob is the ceiling. Silence stops it, a hit runs at knob.
		if (!near(at(P::SPEED_DOWN, 0.6f, 0.0f), 0.0f)) return false;
		if (!near(at(P::SPEED_DOWN, 0.6f, 1.0f), 0.6f)) return false;

		// UP: the knob is the floor. Silence runs at knob, a hit goes to full.
		if (!near(at(P::SPEED_UP, 0.6f, 0.0f), 0.6f)) return false;
		if (!near(at(P::SPEED_UP, 0.6f, 1.0f), 1.0f)) return false;

		// CENTRE: the knob is the middle and the swing is symmetric about it.
		if (!near(at(P::SPEED_CENTRE, 0.5f, 0.5f), 0.5f)) return false;
		if (!near(at(P::SPEED_CENTRE, 0.5f, 0.0f), 0.0f)) return false;
		if (!near(at(P::SPEED_CENTRE, 0.5f, 1.0f), 1.0f)) return false;
		// Off centre it must stay symmetric rather than clip on the near side:
		// at 0.1 the room below is 0.1, so the swing is 0.0 .. 0.2.
		if (!near(at(P::SPEED_CENTRE, 0.1f, 0.0f), 0.0f)) return false;
		if (!near(at(P::SPEED_CENTRE, 0.1f, 1.0f), 0.2f)) return false;

		// Amount 0 bypasses the modulator whichever way it points.
		for (int dir = P::SPEED_DOWN; dir <= P::SPEED_CENTRE; dir++)
		{
			if (!near(P::applySpeedDirection(dir, 0.4f, 0.0f, 0.0f), 0.4f))
				return false;
			if (!near(P::applySpeedDirection(dir, 0.4f, 1.0f, 0.0f), 0.4f))
				return false;
		}
		// Everything stays inside the knob's own 0..1 domain, including for a
		// direction value a hand-edited file could invent.
		const float wild = P::applySpeedDirection(99, 2.0f, 5.0f, 5.0f);
		return wild >= 0.0f && wild <= 1.0f;
	}

	void removeAudioFields(ofXml &xml)
	{
		static const char *fields[] = {"audiosource", "audiodiv", "audiobase",
			"audioamount", "audioinvert", "audiothreshold", "audiocurve",
			"audioattackms", "audioreleasems", "audiodrivesspeed",
			"audiospeeddirection", "randomlocked",
			"defaultvalue", "defaultbool", "rangeenabled"};
		for (auto &box : xml.getChildren("box"))
			for (auto &param : box.getChild("parameters").getChildren("param"))
			{
				for (const char *field : fields) param.removeChild(field);
				param.removeChild("lastmovtype");
			}
	}

	// Image decoding moved to a worker thread, so a box is NOT ready on the
	// frame it is created. Anything that reads its pixels has to pump update()
	// until the decode lands, exactly as the app does - otherwise the assertion
	// runs against an empty FBO and passes for the wrong reason.
	bool waitForMedia(JPMediaInspectable *media, JPbox *box)
	{
		if (media == nullptr || box == nullptr) return false;
		const uint64_t deadline = ofGetElapsedTimeMillis() + 5000;
		while (!media->mediaReady())
		{
			if (ofGetElapsedTimeMillis() > deadline) return false;
			box->update();
		}
		box->update();
		return true;
	}

	// The worker-thread decode has to land on exactly the same pixels the
	// blocking ofImage::loadImage produced, and the box has to end up allocated
	// at the file's real size - not at whatever an empty ofImage reports.
	bool asyncImageLoadMatches(const std::string &path)
	{
		ofPixels reference;
		if (!ofLoadImage(reference, path)) return false;

		auto future = jp_quick_image::requestImage(path);
		if (future.wait_for(std::chrono::seconds(5)) != std::future_status::ready)
			return false;
		std::shared_ptr<const ofPixels> decoded = future.get();
		if (!decoded || !decoded->isAllocated()) return false;
		if (decoded->getWidth() != reference.getWidth() ||
			decoded->getHeight() != reference.getHeight()) return false;
		for (size_t y = 0; y < reference.getHeight(); ++y)
			for (size_t x = 0; x < reference.getWidth(); ++x)
				if (decoded->getColor(x, y) != reference.getColor(x, y))
					return false;

		// A path that cannot be decoded must report failure, not hang: the box
		// counts attempts on that answer and would otherwise retry forever.
		auto missing = jp_quick_image::requestImage(path + ".not-an-image");
		if (missing.wait_for(std::chrono::seconds(5)) != std::future_status::ready)
			return false;
		return missing.get() == nullptr;
	}

	bool automationModeMemoryWorks()
	{
		JPParameter parameter;
		parameter.setup(0.5f, "memory-test");
		parameter.bpmEligible = true;
		const int modes[] = {JPParameter::OSC, JPParameter::GODER,
			JPParameter::GOIZQ, JPParameter::RANDOM, JPParameter::BPM,
			JPParameter::AUDIO};
		for (int mode : modes)
		{
			parameter.setAutomationMode(mode);
			parameter.toggleAutomation();
			if (parameter.movtype != JPParameter::STANDART ||
				parameter.lastMovtype != mode)
			{
				return false;
			}
			parameter.toggleAutomation();
			if (parameter.movtype != mode) return false;
		}
		parameter.setAutomationMode(JPParameter::OSC);
		const int patternCycle[] = {JPParameter::RANDOM, JPParameter::GODER,
			JPParameter::GOIZQ, JPParameter::OSC};
		for (int expected : patternCycle)
		{
			parameter.cycleAutomationPattern();
			if (parameter.movtype != expected || parameter.lastMovtype != expected)
				return false;
		}
		parameter.setLastAutomationMode(999);
		return parameter.lastMovtype == JPParameter::OSC;
	}

	// Right click walks a cycling chip backwards. The risk is entirely in the
	// arithmetic: C++'s % keeps the sign of the dividend, so a naive step of -1
	// at the bottom of a ring lands on -1 instead of the last value.
	bool cycleStepBackWorks()
	{
		JPParameter parameter;
		parameter.setup(0.5f, "cycle-back-test");

		// Bottom of each ring must wrap to its top, not to -1.
		parameter.audioSource = jp_audio::SRC_LOW;
		parameter.cycleAudioSource(-1);
		if (parameter.audioSource != int(jp_audio::SRC_COUNT) - 1) return false;
		parameter.audioDiv = 0;
		parameter.cycleAudioDiv(-1);
		if (parameter.audioDiv != int(jp_audio::DIV_COUNT) - 1) return false;
		parameter.bpmRate = JPParameter::BPM_RATE_QUARTER;
		parameter.cycleBpmRate(-1);
		if (parameter.bpmRate != JPParameter::BPM_RATE_QUADRUPLE) return false;
		parameter.setAutomationMode(JPParameter::OSC);
		parameter.cycleAutomationPattern(-1);
		if (parameter.movtype != JPParameter::GOIZQ) return false;

		// Forward then back is the identity, from every value of every ring.
		for (int i = 0; i < int(jp_audio::SRC_COUNT); ++i)
		{
			parameter.audioSource = i;
			parameter.cycleAudioSource(1);
			parameter.cycleAudioSource(-1);
			if (parameter.audioSource != i) return false;
		}
		for (int i = 0; i < int(jp_audio::DIV_COUNT); ++i)
		{
			parameter.audioDiv = i;
			parameter.cycleAudioDiv(1);
			parameter.cycleAudioDiv(-1);
			if (parameter.audioDiv != i) return false;
		}
		for (int i = JPParameter::BPM_RATE_QUARTER;
			i <= JPParameter::BPM_RATE_QUADRUPLE; ++i)
		{
			parameter.bpmRate = i;
			parameter.cycleBpmRate(1);
			parameter.cycleBpmRate(-1);
			if (parameter.bpmRate != i) return false;
		}
		const int patterns[] = {JPParameter::OSC, JPParameter::RANDOM,
			JPParameter::GODER, JPParameter::GOIZQ};
		for (int pattern : patterns)
		{
			parameter.setAutomationMode(pattern);
			parameter.cycleAutomationPattern(1);
			parameter.cycleAutomationPattern(-1);
			if (parameter.movtype != pattern) return false;
		}

		// Off the pattern ring, either direction enters it at OSC - the modes
		// with their own buttons must not be reachable by walking backwards.
		parameter.setAutomationMode(JPParameter::STANDART);
		parameter.cycleAutomationPattern(-1);
		if (parameter.movtype != JPParameter::OSC) return false;

		// Loop mode is the same ring shape, in another file.
		JPMediaState media;
		media.loopMode = JPMediaLoopMode::Once;
		jp_media::cycleLoopMode(media, -1);
		if ((int)media.loopMode != 2) return false;
		jp_media::cycleLoopMode(media, 1);
		return media.loopMode == JPMediaLoopMode::Once;
	}

	bool rangeCaptureWorks()
	{
		JPParameter parameter;
		parameter.setup(0.75f, "range-test");
		parameter.nativeMin = -180.0f;
		parameter.nativeMax = 180.0f;
		parameter.min = -90.0f;
		parameter.max = 0.5f;
		parameter.setRangeEnabled(true);
		parameter.floatValue = parameter.floatLerpValue = 0.75f;
		parameter.captureRangeStart();
		if (!near(parameter.min, 0.75f) || !near(parameter.max, 0.75f))
			return false;
		parameter.floatValue = parameter.floatLerpValue = -45.0f;
		parameter.captureRangeEnd();
		if (!near(parameter.min, -45.0f) || !near(parameter.max, -45.0f) ||
			!near(parameter.floatValue, -45.0f)) return false;
		parameter.setRangeEnabled(false);
		if (!near(parameter.effectiveMin(), -180.0f) ||
			!near(parameter.effectiveMax(), 180.0f) ||
			!near(parameter.min, -45.0f)) return false;
		parameter.floatValue = parameter.floatLerpValue = 90.0f;
		parameter.setRangeEnabled(true);
		return near(parameter.floatValue, -45.0f) &&
			std::isfinite(parameter.floatValue) &&
			std::isfinite(parameter.floatLerpValue);
	}

	bool lockAndDefaultWork()
	{
		JPParameter floatParameter;
		floatParameter.setup(0.25f, "default-float-test");
		floatParameter.floatValue = floatParameter.floatLerpValue = 0.6f;
		floatParameter.captureDefaultValue();
		floatParameter.floatValue = floatParameter.floatLerpValue = 0.9f;
		floatParameter.randomLocked = true;
		floatParameter.restoreDefaultValue();
		if (!near(floatParameter.floatValue, 0.9f)) return false;
		floatParameter.randomLocked = false;
		floatParameter.restoreDefaultValue();
		if (!near(floatParameter.floatValue, 0.6f) ||
			!near(floatParameter.floatLerpValue, 0.6f)) return false;

		JPParameter boolParameter;
		boolParameter.setup(true, "default-bool-test");
		boolParameter.captureDefaultValue();
		boolParameter.boolValue = false;
		boolParameter.randomLocked = true;
		boolParameter.restoreDefaultValue();
		if (boolParameter.boolValue) return false;
		boolParameter.randomLocked = false;
		boolParameter.restoreDefaultValue();
		return boolParameter.boolValue;
	}
}

namespace
{
	bool checkUniformReload()
	{
		const string directory = ofToDataPath("uishots/persistence/uniform-parser/", true);
		ofDirectory::createDirectory(directory, true, true);
		const string path = directory + "reload.frag";
		auto write = [&](const string &uniforms) {
			const string source = "#version 150\n" + uniforms +
				"\nout vec4 fragColor; void main(){fragColor=vec4(0.5);}";
			return ofBufferToFile(path, ofBuffer(source.data(), source.size()));
		};
		if (!write("uniform float amount=0.2; // @color r tone\nuniform bool visible;\n"
			"uniform sampler2D source;\nuniform float time;\nuniform float audio_trigger;")) return false;
		JPbox_shader box;
		box.setup(path, "parser-reload");
		if (!box.shader.isLoaded() || box.parameters.getSize() != 3 ||
			box.parameters.getName(2) != "time") return false;
		box.parameters.setmovetype(JPParameter::AUDIO, 0);
		box.parameters.setAudioBase(0.31f, 0);
		box.parameters.setAudioAmount(0.62f, 0);
		box.parameters.setAudioSource(jp_audio::SRC_SNARE, 0);
		box.parameters.setAudioThreshold(0.23f, 0);
		box.parameters.setAudioAttackMs(35.0f, 0);
		box.parameters.setAudioReleaseMs(550.0f, 0);
		box.parameters.setFloatValue(0.37f, 0);
		box.parameters.setFloatLerpValue(0.37f, 0);
		box.parameters.getJParameter(0)->randomLocked = true;
		box.parameters.setBoolValue(true, 1);
		ofFbo input;
		input.allocate(4, 4, GL_RGBA);
		string inputName = "input-source";
		// Simulate names emitted by the legacy fixed-offset parser.
		box.parameters.getJParameter(0)->name = "amount ";
		box.fbohandlergroup.clear();
		box.fbohandlergroup.addFbohandler("source ");
		box.fbohandlergroup.setFboPointer(&input, &inputName, 0);
		if (!write("uniform bool visible;\nuniform float fresh=0.8;\n"
			"  uniform highp\n float amount=0.9; // @color b tone\n"
			"uniform sampler2D spare, source;\nuniform float time;")) return false;
		box.reload();
		const int amount = box.parameters.indexOfName("amount");
		const int source = box.fbohandlergroup.findIndexByName("source");
		if (amount != 2 || source != 1 || !box.shader.isLoaded()) return false;
		JPParameter *kept = box.parameters.getJParameter(amount);
		bool passed = near(kept->floatValue, 0.37f) && near(kept->floatLerpValue, 0.37f) &&
			kept->randomLocked && kept->colorChannel == JPParameter::COLOR_B &&
			kept->colorGroup == "tone" && kept->movtype == JPParameter::AUDIO &&
			near(kept->audioBase, 0.31f) && near(kept->audioAmount, 0.62f) &&
			kept->audioSource == jp_audio::SRC_SNARE && near(kept->audioThreshold, 0.23f) &&
			near(kept->audioAttackMs, 35.0f) && near(kept->audioReleaseMs, 550.0f) &&
			box.parameters.getBoolValue(0) && near(box.parameters.getFloatValue(1), 0.8f) &&
			box.fbohandlergroup.getFboPointerReference(source) == &input &&
			!box.fbohandlergroup.getisPointerSet(0);
		passed = passed && box.fbohandlergroup.findIndexByName("source ") == source;
		JPParameterGroup legacy;
		legacy.addBoolValue(false, "first");
		legacy.addBoolValue(false, "second");
		ofXml legacyXml;
		legacyXml.parse("<parameters><param><name>second </name><value>1</value></param></parameters>");
		jp_parameter_xml::load(legacyXml, legacy, jp_parameter_xml::LoadContext::Composition);
		passed = passed && !legacy.getBoolValue(0) && legacy.getBoolValue(1);
		const auto program = box.shader.getProgram();
		auto retained = [&]() {
			return !box.uniformDiagnostics.empty() &&
				box.parameters.getSize() == 4 && box.parameters.getJParameter(amount) == kept &&
				box.shader.getProgram() == program && box.shader.isLoaded() &&
				box.fbohandlergroup.getFboPointerReference(source) == &input;
		};
		if (!write("uniform float broken = ;")) return false;
		box.reload();
		passed = retained() && passed;
		if (!ofBufferToFile(path, ofBuffer())) return false;
		box.reload();
		passed = retained() && passed;
		ofFile::removeFile(path, false);
		box.reload();
		passed = retained() && passed;
        // Valid uniforms, invalid main: compilation must also be transactional.
        if (!write("uniform float amount=0.1;\nvoid invalid(){ unknown_function(); }")) return false;
        box.reload();
        passed = retained() && passed;
		// Same name with a new type must use the new default, never read an
		// unrelated bool/float field from the previous parameter object.
		if (!write("uniform bool amount=true;")) return false;
		box.reload();
		passed = passed && box.shader.isLoaded() && box.parameters.getSize() == 1 &&
			box.parameters.getType(0) == JPParameter::BOOL && box.parameters.getBoolValue(0);
		if (!write("")) return false;
		box.reload();
		passed = passed && box.shader.isLoaded() && box.parameters.getSize() == 0 &&
			box.fbohandlergroup.getSize() == 0;
		ofLogNotice("uniform-reload") << "passed=" << passed;
		return passed;
	}

	bool writeUniformInventory()
	{
		vector<string> paths;
		const string root = ofToDataPath("shaders", true);
		for (const auto &entry : std::filesystem::recursive_directory_iterator(root))
			if (entry.is_regular_file() && entry.path().extension() == ".frag")
				paths.push_back(entry.path().string());
		std::sort(paths.begin(), paths.end());
		ofJson inventory = ofJson::object();
		for (const string &path : paths)
		{
			JPbox_shader box;
			ofSeedRandom(12345);
			box.setUniforms(box.parameters, box.fbohandlergroup, path, "inventory");
			ofJson row;
			row["parameters"] = ofJson::array();
			row["inputs"] = ofJson::array();
			for (int i = 0; i < box.parameters.getSize(); ++i)
			{
				JPParameter *parameter = box.parameters.getJParameter(i);
				ofJson param;
				param["name"] = parameter->name;
				param["type"] = parameter->variabletype;
				param["value"] = parameter->variabletype == JPParameter::FLOAT ?
					parameter->floatValue : float(parameter->boolValue);
				param["colorChannel"] = parameter->colorChannel;
				param["colorGroup"] = parameter->colorGroup;
				row["parameters"].push_back(param);
			}
			for (int i = 0; i < box.fbohandlergroup.getSize(); ++i)
				row["inputs"].push_back(box.fbohandlergroup.getName(i));
			inventory[std::filesystem::relative(path, root).generic_string()] = row;
		}
		const string destination = ofToDataPath("uishots/persistence/uniform_inventory.json", true);
		ofFilePath::createEnclosingDirectory(destination);
		const string text = inventory.dump(2);
		const bool saved = ofBufferToFile(destination, ofBuffer(text.data(), text.size()));
		ofLogNotice("uniform-inventory") << "files=" << paths.size() << " saved=" << saved;
		return saved;
	}

	bool checkPersistenceModules()
	{
		using Context = jp_parameter_xml::LoadContext;
		ofXml fixture;
		if (!fixture.parse(R"xml(<box><parameters>
<param><name>first</name><min>0</min><max>1</max><value>0.7</value><movtype>0</movtype><speed>0.2</speed><audioamount>0.6</audioamount><randomlocked>1</randomlocked><defaultvalue>0.4</defaultvalue></param>
<param><name>second</name><min>0</min><max>1</max><value>0.3</value><movtype>0</movtype><speed>0.1</speed></param>
<param><name>enabled</name><value>1</value><defaultbool>1</defaultbool></param>
</parameters></box>)xml")) return false;
		bool passed = true;
		for (Context context : {Context::Composition, Context::Preset, Context::Clipboard})
		{
			JPParameterGroup group;
			group.addFloatValue(0.11f, "second");
			group.addFloatValue(0.22f, "first");
			group.addBoolValue(false, "enabled");
			jp_parameter_xml::load(fixture.getChild("box"), group, context);
			const int first = context == Context::Composition ? 1 : 0;
			const int second = 1 - first;
			JPParameter *a = group.getJParameter(first);
			JPParameter *b = group.getJParameter(second);
			passed = passed && near(a->floatLerpValue, 0.7f) &&
				near(b->floatLerpValue, 0.3f) && near(a->audioAmount, 0.6f) &&
				a->randomLocked && near(a->defaultFloatValue, 0.4f) &&
				!b->randomLocked && group.getBoolValue(2) &&
				group.getJParameter(2)->defaultBoolValue;
			passed = passed && near(a->floatValue, 0.7f) && near(b->floatValue, 0.3f);

			ofXml saved;
			jp_parameter_xml::save(saved, group);
			JPParameterGroup restored;
			restored.addFloatValue(0.0f, "second");
			restored.addFloatValue(0.0f, "first");
			restored.addBoolValue(false, "enabled");
			jp_parameter_xml::load(saved, restored, Context::Composition);
			for (int i = 0; i < 2; ++i)
			{
				passed = passed && near(restored.getFloatValue(i), group.getFloatValue(i)) &&
					near(restored.getAudioAmount(i), group.getAudioAmount(i)) &&
					restored.getJParameter(i)->randomLocked == group.getJParameter(i)->randomLocked;
			}
			passed = passed && restored.getBoolValue(2) && restored.getJParameter(2)->defaultBoolValue;
		}

		using Kind = jp_box_factory::Kind;
		using FactoryContext = jp_box_factory::Context;
		const std::pair<const char *, Kind> kinds[] = {
			{"effect.frag", Kind::Shader}, {"photo.png", Kind::Image},
			{"clip.mp4", Kind::Video}, {"group.xml", Kind::Preset},
			{"sarv", Kind::Sarv}, {"kinectParticles", Kind::KinectParticles}, {"iphoneLidar", Kind::IPhoneLidar}, {"kinect2", Kind::Kinect2}, {"pointercloud", Kind::PointerCloud},
			{"webRender", Kind::WebRender},
			{"camdepth", Kind::CameraDepth}, {"cam", Kind::Camera},
			{"framedifference", Kind::FrameDifference}, {"paint", Kind::Paint},
			{"unrecognized", Kind::Unknown}};
		for (const auto &entry : kinds)
			for (FactoryContext context : {FactoryContext::Interactive, FactoryContext::Stored})
				passed = passed && jp_box_factory::classify(entry.first, context) == entry.second;
		// Precedence remains deliberately compatible, rather than fixing old
		// filename interpretation as an incidental side effect of moving code.
		passed = passed && jp_box_factory::classify("cam.xml", FactoryContext::Interactive) == Kind::Preset &&
			jp_box_factory::classify("cam.xml", FactoryContext::Stored) == Kind::Camera;
#ifdef NDI
		passed = passed && jp_box_factory::classify("ndiReceiver", FactoryContext::Stored) == Kind::Ndi;
#else
		passed = passed && jp_box_factory::classify("ndiReceiver", FactoryContext::Stored) == Kind::Unknown;
#endif
#ifdef SPOUT
		passed = passed && jp_box_factory::classify("spoutReceiver", FactoryContext::Stored) == Kind::Spout;
#else
		passed = passed && jp_box_factory::classify("spoutReceiver", FactoryContext::Stored) == Kind::Unknown;
#endif
		// Construction is separate from setup: these checks open no devices.
		std::unique_ptr<JPbox> depth(jp_box_factory::create("camdepth", FactoryContext::Stored));
		std::unique_ptr<JPbox> preset(jp_box_factory::create("group.xml", FactoryContext::Interactive));
		std::unique_ptr<JPbox> unknown(jp_box_factory::create("unrecognized", FactoryContext::Stored));
		passed = passed && dynamic_cast<JPbox_camdepth *>(depth.get()) &&
			dynamic_cast<JPbox_preset *>(preset.get()) && !unknown;
		ofLogNotice("persistence-modules") << "passed=" << passed;
		return passed;
	}

    bool checkCuratedPreviewInspector(ofApp& app) {
        ofSetWindowShape(1440, 840);
        app.shaderCuratedMode = true;
        app.pantallaActiva = app.SHADER_INDEX;
        app.shaderFolders.clear();
        ofApp::ShaderFolder folder; folder.name = "Preview test"; folder.expanded = true;
        for (const string path : {"shaders/generative/solidcolor.frag", "shaders/generative/simplelines.frag", "shaders/imageprocessing/transform.frag"}) {
            ofApp::ShaderEntry entry; entry.path = path; entry.name = ofFilePath::getBaseName(path);
            folder.shaders.push_back(entry);
        }
        app.shaderFolders.push_back(folder);
        app.rebuildShaderFolderOrder();
        app.registerSurfaces();
        const auto graphCount = app.boxes.boxes.size();
        app.selectShaderForPreview(0, 0);
        bool passed = app.previewShaderLoaded;
        auto findFloat = [&](const string& name) {
            for (int i = 0; i < (int)app.previewUniformNames.size(); ++i)
                if (app.previewUniformNames[i] == name) return i;
            return -1;
        };
        const int red = findFloat("r");
        if (red < 0) return false;
        auto layout = app.getPreviewInspectorLayout();
        const float y = layout.body.y + (app.curatedReviewRows() + red) * 30 + 14;
        app.mousePressed(layout.body.getCenter().x, y, OF_MOUSE_BUTTON_LEFT);
        app.mouseDragged(layout.body.getRight() + 200, y + 100, OF_MOUSE_BUTTON_LEFT);
        passed = near(app.previewRdmValues[red], 1.0f) && passed;
        app.mouseReleased(layout.body.getRight() + 200, y + 100, OF_MOUSE_BUTTON_LEFT);
        passed = app.previewInspectorDrag == -1 && app.shaderBrowserPointerButtons.empty() && passed;
        app.renderShaderPreview(false);
        ofPixels pixels; app.previewFbo.readToPixels(pixels);
        passed = pixels.getColor(pixels.getWidth()/2, pixels.getHeight()/2).r > 245 && passed;
        // The inspector must survive both selection changes and a fresh settings read.
        app.selectShaderForPreview(0, 1);
        if (app.previewBoolNames.empty()) return false;
        layout = app.getPreviewInspectorLayout();
        const float by = layout.body.y + (app.curatedReviewRows() + app.previewUniformNames.size()) * 30 + 14;
        const bool before = app.previewBoolValues[0];
        app.mousePressed(layout.body.getCenter().x, by, OF_MOUSE_BUTTON_LEFT);
        app.mouseReleased(layout.body.getCenter().x, by, OF_MOUSE_BUTTON_LEFT);
        passed = app.previewBoolValues[0] != before && passed;
        app.curatedPreviewSettingsLoaded = false;
        app.selectShaderForPreview(0, 0);
        passed = near(app.previewRdmValues[findFloat("r")], 1.0f) && passed;
        layout = app.getPreviewInspectorLayout();
        app.mousePressed(layout.reset.getCenter().x, layout.reset.getCenter().y, OF_MOUSE_BUTTON_LEFT);
        app.mouseReleased(layout.reset.getCenter().x, layout.reset.getCenter().y, OF_MOUSE_BUTTON_LEFT);
        passed = near(app.previewRdmValues[findFloat("r")], app.previewDefaultValues[findFloat("r")]) && passed;
        app.selectShaderForPreview(0, 1);
        passed = app.previewBoolValues[0] != before && passed;
        app.selectShaderForPreview(0, 2);
        passed = app.selectedShaderHasInputs() && app.getShaderBrowserLayout().preview.width > 0 && passed;
        const int scale = findFloat("scaleratio");
        passed = scale >= 0 && near(app.previewUniformMins[scale], 0.1f) &&
            near(app.previewUniformMaxs[scale], 4.0f) && near(app.previewRdmValues[scale], 1.0f) && passed;
        ofSetWindowShape(400, 430);
        layout = app.getPreviewInspectorLayout();
        passed = layout.panel.width > 0 && layout.body.height > 0 && passed;
        app.mouseScrolled(layout.body.x + 5, layout.body.y + 5, 0, -10);
        passed = app.previewInspectorScroll > 0 && passed;
        auto thumb = app.getPreviewInspectorThumb(layout);
        app.mousePressed(thumb.getCenter().x, thumb.getCenter().y, OF_MOUSE_BUTTON_LEFT);
        passed = app.previewInspectorScrollbarDrag && passed;
        app.mouseDragged(thumb.x, layout.track.y - 100, OF_MOUSE_BUTTON_LEFT);
        app.mouseReleased(thumb.x, layout.track.y - 100, OF_MOUSE_BUTTON_LEFT);
        passed = near(app.previewInspectorScroll, 0) && !app.previewInspectorScrollbarDrag && passed;
        passed = graphCount == app.boxes.boxes.size() && passed;
        app.selectShaderForPreview(0,1);
        app.previewBoolValues[0]=false;
        app.loadSelectedShaderBox();
        auto& imported=app.boxes.boxes.back()->parameters;
        const int boolIndex=imported.indexOfName(app.previewBoolNames[0]);
        passed=boolIndex>=0 && !imported.getBoolValue(boolIndex) && passed;
        // Feedback-only generators must not sample demo images, while explicit inputs do.
        const string fixture=ofToDataPath("preview-feedback-test.frag",true);
        ofPixels demo;demo.allocate(2,2,OF_PIXELS_RGB);demo.setColor(ofColor(255,0,0));app.previewImg1.setFromPixels(demo);
        auto probe=[&](bool external){
            const string source="#version 150\nuniform sampler2D feedback;\n"+string(external?"uniform sampler2D source;\n":"")+
                "out vec4 outputColor;void main(){outputColor=texture(feedback,vec2(0.5))"+string(external?"+texture(source,vec2(0.5))":"")+";}";
            ofBufferToFile(fixture,ofBuffer(source.data(),source.size()));
            ofApp::ShaderEntry entry;entry.path=fixture;entry.name="feedback probe";
            app.shaderFolders[0].shaders.push_back(entry);app.previewShaderPath.clear();
            app.selectShaderForPreview(0,app.shaderFolders[0].shaders.size()-1);app.renderShaderPreview(false);
            ofPixels result;app.previewFbo.readToPixels(result);const auto color=result.getColor(result.getWidth()/2,result.getHeight()/2);
            return external ? color.r>245 && color.g<5 : color.r<5 && color.g<5 && color.b<5;
        };
        passed=probe(false) && passed;
        passed=probe(true) && passed;
        passed=probe(false) && passed; // input -> generator cannot leak the prior texture.
        ofFile::removeFile(fixture);
        app.shaderCuratedMode = false;
        passed = app.getPreviewInspectorLayout().panel.width > 0 && app.curatedReviewRows()==0 && passed;
        ofLogNotice("curated-preview-inspector") << "passed=" << passed;
        return passed;
    }


    bool checkImportScroll(ofApp& app) {
        ofSetWindowShape(1440, 840);
        app.pantallaActiva = app.SHADER_INDEX;
        app.shaderFolders.clear();
        ofApp::ShaderFolder folder;
        folder.name = "Scroll regression";
        folder.path = "test";
        folder.expanded = true;
        for (int i = 0; i < 80; ++i) {
            ofApp::ShaderEntry entry;
            entry.name = "Shader " + ofToString(i);
            entry.path = "shaders/generative/solidcolor.frag";
            folder.shaders.push_back(entry);
        }
        app.shaderFolders.push_back(folder);
        app.rebuildShaderFolderOrder();
        app.registerSurfaces();
        app.shaderSearchText.clear();
        app.shaderScroll = 0.0f;
        auto layout = app.getShaderBrowserLayout();
        const float maximum = app.getMaxShaderScroll(app.buildShaderBrowserRows(), layout.list.height);
        bool passed = maximum > 0.0f;
        // Fractional trackpad deltas must move the list; details must not.
        app.mouseScrolled(layout.list.x + 30, layout.list.y + 30, 0, -0.25f);
        passed = near(app.shaderScroll, 13.0f) && passed;
        app.mouseScrolled(layout.details.x + 10, layout.details.y + 10, 0, -1);
        passed = near(app.shaderScroll, 13.0f) && passed;
        auto thumb = app.getShaderScrollbarThumb(layout);
        const int tx = thumb.getCenter().x, ty = thumb.getCenter().y;
        app.mousePressed(tx, ty, OF_MOUSE_BUTTON_LEFT);
        passed = app.shaderScrollbarDragging && passed;
        app.mouseDragged(tx + 200, layout.scrollbar.getBottom() + 200, OF_MOUSE_BUTTON_LEFT);
        passed = near(app.shaderScroll, maximum) && passed;
        app.mouseReleased(tx + 200, layout.scrollbar.getBottom() + 200, OF_MOUSE_BUTTON_LEFT);
        passed = !app.shaderScrollbarDragging && app.shaderBrowserPointerButtons.empty() && passed;
        const auto visible = app.getVisibleShaderBrowserRows(layout);
        passed = !visible.empty() && visible.back().shaderIndex == app.getOrderedShaderIndices(0).back() &&
            near(visible.back().bounds.getBottom(), layout.list.getBottom()) && passed;
        app.mousePressed(layout.scrollbar.getCenter().x, layout.scrollbar.y + 1, OF_MOUSE_BUTTON_LEFT);
        app.mouseReleased(layout.scrollbar.getCenter().x, layout.scrollbar.y + 1, OF_MOUSE_BUTTON_LEFT);
        passed = near(app.shaderScroll, 0.0f) && passed;
        app.shaderSearchFocused = false;
        app.keyPressed(OF_KEY_END);
        passed = near(app.shaderScroll, maximum) && passed;
        app.keyPressed(OF_KEY_HOME);
        app.keyPressed(OF_KEY_PAGE_DOWN);
        passed = app.shaderScroll > 0 && app.shaderScroll < maximum && passed;
        app.selectedShaderFolder = 0; app.selectedShaderIndex = app.getOrderedShaderIndices(0).back();
        app.ensureShaderSelectionVisible();
        layout = app.getShaderBrowserLayout();
        passed = near(app.shaderScroll, app.getMaxShaderScroll(app.buildShaderBrowserRows(),layout.list.height)) && passed;
        app.shaderSearchText = "no matching shader";
        app.clampShaderScroll(layout);
        passed = near(app.shaderScroll, 0) && app.getShaderScrollbarThumb(layout).height == 0 && passed;
        app.shaderSearchText.clear();
        app.shaderFolders[0].expanded = false;
        app.shaderScroll = 400;
        app.clampShaderScroll(layout);
        passed = near(app.shaderScroll, 0) && passed;
        // Geometry stays separated at both desktop and small-window sizes.
        for (const auto& size : {ofVec2f(1440,840), ofVec2f(600,600), ofVec2f(400,430)}) {
            ofSetWindowShape(size.x, size.y);
            layout = app.getShaderBrowserLayout();
            passed = layout.list.height > 0 && layout.details.height > 0 &&
                layout.preview.height > 0 && layout.list.getBottom() < layout.details.y &&
                layout.preview.getBottom() < layout.loadButton.y && passed;
        }
        ofLogNotice("import-scroll") << "passed=" << passed;
        return passed;
    }

    bool checkNestedParameterLoad(ofApp& app) {
        const string directory = ofToDataPath("uishots/persistence/nested-parameters/", true);
        ofDirectory::createDirectory(directory, true, true);
        const string innerPath = directory + "inner.xml";
        const string outerPath = directory + "outer.xml";
        const string sessionPath = directory + "session.xml";
        app.boxes.clear();
        if (!app.boxes.addBox("shaders/generative/simplelines.frag", 100, 100) ||
            !app.boxes.save(innerPath)) return false;
        app.boxes.clear();
        if (!app.boxes.addBox(innerPath, 100, 100) || !app.boxes.save(outerPath)) return false;
        app.boxes.clear();
        if (!app.boxes.addBox(outerPath, 100, 100)) return false;
        auto leaf = [&]() -> JPbox* {
            if (app.boxes.boxes.size() != 1) return nullptr;
            auto* outer = dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]);
            if (!outer || outer->boxes.size() != 1) return nullptr;
            auto* inner = dynamic_cast<JPbox_preset*>(outer->boxes[0]);
            return inner && inner->boxes.size() == 1 ? inner->boxes[0] : nullptr;
        };
        auto* node = leaf();
        if (!node) return false;
        for (int i = 0; i < node->parameters.getSize(); ++i) {
            auto* parameter = node->parameters.getJParameter(i);
            if (parameter->variabletype == JPParameter::FLOAT) {
                parameter->floatValue = parameter->floatLerpValue = 0.13f + i * 0.17f;
                parameter->movtype = JPParameter::STANDART;
            } else parameter->boolValue = true;
        }
        app.savedirectory = sessionPath;
        if (!app.saveSession(sessionPath)) return false;
        app.pantallaActiva = app.NODOS;
        app.clearFieldFocus();
        bool passed = true;
        for (int cycle = 0; cycle < 3; ++cycle) {
            node = leaf();
            if (!node) return false;
            for (int i = 0; i < node->parameters.getSize(); ++i) {
                auto* parameter = node->parameters.getJParameter(i);
                if (parameter->variabletype == JPParameter::FLOAT)
                    parameter->floatValue = parameter->floatLerpValue = 0.99f;
                else parameter->boolValue = false;
            }
            app.keyPressed('l'); // Same session reload used by the user's shortcut.
            node = leaf();
            if (!node) return false;
            for (int tick = 0; tick < 3; ++tick) {
                for (int i = 0; i < node->parameters.getSize(); ++i) {
                    auto* parameter = node->parameters.getJParameter(i);
                    if (parameter->variabletype == JPParameter::FLOAT)
                        passed = near(parameter->floatValue, 0.13f + i * 0.17f) &&
                            near(parameter->floatLerpValue, 0.13f + i * 0.17f) && passed;
                    else passed = parameter->boolValue && passed;
                }
                node->parameters.update();
            }
            if (!app.saveSession(sessionPath)) return false;
        }
        app.boxes.clear();
        ofLogNotice("nested-parameters") << "passed=" << passed;
        return passed;
    }

    bool checkSaveShortcut(ofApp &app) {
        const string directory=ofToDataPath("uishots/persistence/save-shortcut/",true);
        ofDirectory::createDirectory(directory,true,true);
        app.boxes.clear();
        JPbox* original=app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag",120,120);
        if (!original) return false;
        const string originalPath=directory+"original.xml";
        app.savedirectory=originalPath;
        app.boxes.save(originalPath);
        bool passed=true;
        // Exercise the actual event dispatch: legacy and detailed callbacks
        // must not both save when Ctrl+Shift+S opens the in-app Save As modal.
        app.registerSurfaces(); // normal setup registers these after the test hook
        const auto savedBytes = ofBufferFromFile(originalPath).getText();
        const int previousScreen = app.pantallaActiva;
        app.pantallaActiva = app.NODOS;
        original->parameters.setFloatValue(0, 0.81f);
        auto& events = ofGetWindowPtr()->events();
        events.notifyKeyPressed(OF_KEY_CONTROL);
        events.notifyKeyPressed(OF_KEY_SHIFT);
        ofKeyEventArgs saveEvent(ofKeyEventArgs::Pressed, 's', -1, -1, 0, OF_KEY_CONTROL | OF_KEY_SHIFT);
        events.notifyKeyEvent(saveEvent);
        events.notifyKeyReleased('s');
        events.notifyKeyReleased(OF_KEY_SHIFT);
        events.notifyKeyReleased(OF_KEY_CONTROL);
        passed = app.saveModalActive &&
            ofBufferFromFile(originalPath).getText() == savedBytes && passed;
        events.notifyKeyPressed(OF_KEY_ESC);
        events.notifyKeyReleased(OF_KEY_ESC);
        passed = !app.saveModalActive &&
            ofBufferFromFile(originalPath).getText() == savedBytes && passed;
        original->parameters.setFloatValue(0, 0.37f);
        app.pantallaActiva = previousScreen;
        ofLogNotice("save-shortcut") << "passed=" << passed;
        return passed;
    }

    bool checkImportPointer(ofApp& app) {
        app.registerSurfaces();
        const int before=app.pantallaActiva;
        app.pantallaActiva=app.SHADER_INDEX;
        const auto panel=app.getShaderBrowserLayout().panel;
        const int x=panel.x+8, y=panel.y+panel.height/2;
        bool passed=true;
        {
            jp_pointer::Scope canvas(jp_pointer::kCanvas);
            passed=!jp_pointer::available(x,y);
        }
        for(int button:{OF_MOUSE_BUTTON_LEFT,OF_MOUSE_BUTTON_RIGHT})app.mousePressed(x,y,button);
        // Switching screens mid-gesture must not hand the press to the nodes.
        app.pantallaActiva=app.NODOS;
        {
            jp_pointer::Scope inspector(jp_pointer::kInspector);
            passed=passed&&!jp_pointer::available(ofGetWidth()-2,ofGetHeight()-2);
        }
        app.mouseDragged(ofGetWidth()-2,ofGetHeight()-2,OF_MOUSE_BUTTON_LEFT);
        app.mouseReleased(x,y,OF_MOUSE_BUTTON_LEFT);
        passed=passed&&app.shaderBrowserPointerButtons.size()==1;
        app.mouseReleased(x,y,OF_MOUSE_BUTTON_RIGHT);
        passed=passed&&app.shaderBrowserPointerButtons.empty();
        {
            jp_pointer::Scope canvas(jp_pointer::kCanvas);
            passed=passed&&jp_pointer::available(ofGetWidth()-2,ofGetHeight()-2);
        }
        app.pantallaActiva=before;
        ofLogNotice("import-pointer")<<"passed="<<passed;
        return passed;
    }

	bool checkLoadSafety(ofApp &app)
	{
		using Result = JPboxgroup::LoadResult;
		const string directory = ofToDataPath("uishots/persistence/load-safety/", true);
		ofDirectory::createDirectory(directory, true, true);
		app.boxes.clear();
		JPbox *original = app.boxes.addBox(
			"shaders/imageprocessing/feedback_advance.frag", 120, 180);
		if (!original || original->parameters.getSize() == 0) return false;
		original->parameters.setFloatValue(0.37f, 0);
		app.boxes.selectOpenBoxForCurrentView(0);
		const string originalPath = directory + "original.xml";
		app.savedirectory = originalPath;
		app.boxes.save(originalPath);
		const int active = app.activerender;
        bool passed = true;
		const auto controllers = app.boxes.controllers;
		const int inspector = app.boxes.openguinumber;
		auto reject = [&](const string &path, Result expected)
		{
			const bool loaded = app.loadSession(path);
			const bool retained = !loaded && app.sessionLoadResult == expected &&
				app.savedirectory == originalPath && app.activerender == active &&
				app.boxes.openguinumber == inspector &&
				app.boxes.controllers == controllers &&
				app.boxes.boxes.size() == 1 && app.boxes.boxes.front() == original &&
				near(original->parameters.getFloatValue(0), 0.37f);
			if (!retained) ofLogError("load-safety") << "Failed preservation: " << path;
			passed = passed && retained;
		};
		const string missing = directory + "missing.xml";
		if (ofFile::doesFileExist(missing)) ofFile::removeFile(missing, false);
		reject(missing, Result::ReadError);
		const std::pair<string, string> invalid[] = {
			{"truncated.xml", "<activerender>0</activerender><box><directory>broken"},
			{"empty.xml", ""},
			{"settings.xml", "<settings><renderwidth>600</renderwidth></settings>"},
			{"missing-source.xml", "<activerender>0</activerender><box><nombre>broken</nombre></box>"}};
		for (const auto &fixture : invalid)
		{
			const string path = directory + fixture.first;
			if (!ofBufferToFile(path, ofBuffer(fixture.second.data(), fixture.second.size()))) return false;
			reject(path, fixture.first == "truncated.xml" || fixture.first == "empty.xml" ?
				Result::ReadError : Result::InvalidComposition);
		}
        const std::pair<string, string> rejectedAssets[] = {
            {"future.xml", "<guipper_format>99</guipper_format><activerender>0</activerender>"},
            {"asset.xml", "<activerender>0</activerender><box><directory>shaders/not-present.frag</directory></box>"},
            {"cycle.xml", "<activerender>0</activerender><box><directory>" + directory + "cycle.xml</directory></box>"}};
        for (const auto& fixture : rejectedAssets) {
            const auto path = directory + fixture.first;
            if (!ofBufferToFile(path, ofBuffer(fixture.second.data(),fixture.second.size()))) return false;
            reject(path, fixture.first=="future.xml"?Result::UnsupportedVersion:
                (fixture.first=="cycle.xml"?Result::InvalidComposition:Result::AssetError));
        }
        passed = !app.boxes.save(directory) && passed;
		// Capture just the notice: the harness runs before normal screen setup.
		if (std::getenv("GUIPPER_LOAD_ERROR_CAPTURE"))
		{
			const int language = app.language;
			for (int value = 0; value < 2; ++value)
			{
				app.language = value;
				ofFbo capture;
				capture.allocate(ofGetWidth(), ofGetHeight(), GL_RGBA);
				capture.begin();
				ofClear(COL_BG_DARK);
				app.notifySessionLoadError();
                app.toasts.update(.2);
                app.toastView.layout(app.toasts, app.modalFont, ofGetWidth(), ofGetHeight());
                app.toastView.draw(app.toasts, app.modalFont, false, value != 0);
				capture.end();
				ofPixels pixels;
				capture.readToPixels(pixels);
				ofSaveImage(pixels, directory + (value == 0 ? "error-en.png" : "error-es.png"));
			}
            app.releasePanelOpen = true;
            ofFbo panel; panel.allocate(ofGetWidth(), ofGetHeight(), GL_RGBA);
            panel.begin(); ofClear(COL_BG_DARK);
            ofPushStyle();
            ofSetRectMode(OF_RECTMODE_CENTER);
            app.drawReleasePanel();
            passed = (ofGetStyle().rectMode == OF_RECTMODE_CENTER) && passed;
            ofPopStyle(); panel.end();
            ofPixels panelPixels; panel.readToPixels(panelPixels);
            ofSaveImage(panelPixels, directory + "release-panel.png");
            const int oldWidth = ofGetWidth(), oldHeight = ofGetHeight();
            ofSetWindowShape(400, 360);
            ofFbo narrow; narrow.allocate(ofGetWidth(), ofGetHeight(), GL_RGBA);
            narrow.begin(); ofClear(COL_BG_DARK); app.drawReleasePanel(); narrow.end();
            ofPixels narrowPixels; narrow.readToPixels(narrowPixels);
            ofSaveImage(narrowPixels, directory + "release-panel-narrow.png");
            ofSetWindowShape(oldWidth, oldHeight);
            app.releasePanelOpen = false;
			app.language = language;
		}
		// A legacy file without activerender still opens, and only success
		// changes the save destination. Do not dereference original after this.
		ofXml legacy;
		if (!legacy.load(originalPath)) return false;
		legacy.removeChild("activerender");
		const string legacyPath = directory + "legacy.xml";
		if (!legacy.save(legacyPath)) return false;
		passed = app.loadSession(legacyPath) && passed;
		passed = passed && app.savedirectory == legacyPath &&
			app.sessionLoadResult == JPboxgroup::LoadResult::Success && app.boxes.boxes.size() == 1 &&
			near(app.boxes.boxes.front()->parameters.getFloatValue(0), 0.37f);
        {
            const auto savedPaths = jp::AppPaths::current();
            jp::AppPaths::current().state = directory + "profile-state";
            jp::RecoveryService recovery;
            recovery.tick(app.boxes, 121.0);
            recovery.finish(false);
            const auto snapshot = recovery.pending();
            passed = !snapshot.empty() && app.loadSession(snapshot) && passed;
            recovery.dismiss();
            passed = recovery.pending().empty() && passed;
            jp::AppPaths::current() = savedPaths;
        }
		// Saving/loading an intentionally empty composition is valid.
		app.boxes.clear();
		const string emptyPath = directory + "empty-project.xml";
		app.boxes.save(emptyPath);
		passed = app.loadSession(emptyPath) && passed;
		passed = passed && app.boxes.boxes.empty() && app.activerender == 0 &&
			app.savedirectory == emptyPath;
		ofLogNotice("load-safety") << "passed=" << passed;
		return passed;
	}
    bool checkToasts(ofApp& app) {
        using jp::ToastState;
        namespace fs = std::filesystem;
        bool passed = true;
        auto check = [&](bool ok, const char* label) {
            if (!ok) ofLogError("toast-integration") << label;
            passed = ok && passed;
        };
        app.registerSurfaces();
        app.clearFieldFocus(); app.saveModalActive = false; app.releasePanelOpen = false;
        app.toasts = jp::ToastManager{};
        app.boxes.clear();
        auto* box = app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag", 120, 180);
        if (!box) return false;
        const string directory = ofToDataPath("uishots/persistence/toasts/", true);
        fs::create_directories(directory);
        jp::AppPaths::current().state = directory + "profile-state";
        app.savedirectory = directory + "manual.xml";
        app.recovery.tick(app.boxes, 121);
        app.recovery.finish(false);
        app.recoveryCandidate = app.recovery.pending();
        check(!app.recoveryCandidate.empty(), "recovery snapshot created");
        const string snapshot = app.recoveryCandidate;
        app.offerRecovery();
        check(app.saveSession(app.savedirectory, true), "manual save succeeds");
        check(app.recovery.pending() == snapshot && app.recoveryCandidate == snapshot &&
            app.toasts.find("recovery"), "manual save retains recovery marker and notice");
        check(app.toasts.find("composition-saved"), "manual save confirmation");
        app.pantallaActiva=app.NODOS;
        app.keyPressed('s');
        check(app.toasts.items().size() == 2 && app.recovery.pending()==snapshot, "S deduplicates and retains recovery");
        app.toasts = jp::ToastManager{};
        check(app.saveSession(app.savedirectory) && app.toasts.items().empty(), "internal save silent");
        app.offerRecovery();
        const string backup = ofToDataPath("savefiles/before-recovery.xml", true);
        fs::remove_all(backup); fs::create_directories(backup);
        app.handleToastAction("recover");
        check(app.recoveryCandidate == snapshot && app.toasts.find("save-error") &&
            !app.toasts.find("recovered"), "failed backup preserves pending recovery");
        fs::remove_all(backup);
        app.recoveryCandidate = directory + "missing.xml";
        app.handleToastAction("recover");
        for(int i=0;i<2000&&app.boxes.sessionPreparing();++i){app.boxes.update();app.boxes.pollSessionLoad();ofSleepMillis(1);}
        check(!app.recoveryCandidate.empty() && app.toasts.find("load-error") &&
            app.toasts.find("recovery") && app.recovery.pending() == snapshot,
            "failed recovery load preserves notice and marker");
        app.recoveryCandidate = snapshot;
        app.keyPressed(OF_KEY_F9);
        for(int i=0;i<2000&&app.boxes.sessionPreparing();++i){app.boxes.update();app.boxes.pollSessionLoad();ofSleepMillis(1);}
        check(app.recoveryCandidate.empty() && app.recovery.pending().empty() &&
            app.toasts.find("recovered") && fs::is_regular_file(backup), "F9 recovers with backup");
        check(app.savedirectory == "savefiles/recovered.xml", "recovered target separate from snapshot");
        for (int method=0; method<3; ++method) {
            app.recoveryCandidate = snapshot; app.offerRecovery();
            if (method==0) app.keyPressed(OF_KEY_F8);
            else { app.toasts.activate("recovery", method==1 ? "discard-recovery" : "close"); app.dispatchToastActions(); }
            check(app.recoveryCandidate.empty() && app.toasts.find("recovery")->closing,
                "F8, discard action and close action equivalent");
        }
        app.recoveryCandidate=snapshot; app.offerRecovery();
        app.toasts.activate("recovery", "recover"); app.dispatchToastActions();
        for(int i=0;i<2000&&app.boxes.sessionPreparing();++i){app.boxes.update();app.boxes.pollSessionLoad();ofSleepMillis(1);}
        check(app.recoveryCandidate.empty() && app.toasts.find("recovered"), "recover button matches F9");
        app.toasts = jp::ToastManager{};
        check(!app.saveSession(directory, true) && app.toasts.find("save-error") &&
            !app.toasts.find("composition-saved"), "write failure never reports success");
        app.saveModalActive=true; app.saveModalName="still-open"; app.savedirectory=directory;
        app.updateSaveModal(); check(app.saveModalActive, "failed update leaves save modal open");
        app.saveModalActive=false;
        auto oldConfig=jp::AppPaths::current().config;
        jp::AppPaths::current().config=directory + "not-a-directory";
        ofBufferToFile(jp::AppPaths::current().config.string(), ofBuffer("blocked", 7));
        check(!app.saveSettings(), "settings write result reports failure");
        jp::AppPaths::current().config=oldConfig;
        check(app.saveSettings(), "settings write succeeds");
        app.toasts = jp::ToastManager{};
        app.recoveryCandidate=snapshot; app.offerRecovery(); app.toasts.update(.2);
        app.toastView.layout(app.toasts, app.modalFont, ofGetWidth(), ofGetHeight());
        // Find the card through its public hit test; test real pointer routing.
        ofRectangle card;
        for (int y=0;y<ofGetHeight();++y) for (int x=0;x<ofGetWidth();++x)
            if (app.toastView.hovered(x,y)=="recovery") {
                if (card.width==0) card={float(x),float(y),1,1};
                else {card.width=std::max(card.width,float(x)-card.x+1);card.height=std::max(card.height,float(y)-card.y+1);}
            }
        check(card.width>0,"toast has hit region");
        const int closeX=card.getRight()-19, closeY=card.y+19;
        for (int screen : {app.NODOS, app.SHADER_INDEX}) {
            app.pantallaActiva=screen;
            const auto count=app.boxes.boxes.size();
            app.mousePressed(closeX, closeY, OF_MOUSE_BUTTON_LEFT);
            { jp_pointer::Scope scope(jp_pointer::kCanvas);
              check(!jp_pointer::available(10,10), "captured gesture blocks underlying canvas everywhere"); }
            app.mouseDragged(10,10,OF_MOUSE_BUTTON_LEFT);
            app.mouseReleased(10,10,OF_MOUSE_BUTTON_LEFT);
            check(!app.recoveryCandidate.empty() && !app.toastView.captures() && app.boxes.boxes.size()==count,
                "drag off toast cancels action and consumes gesture");
        }
        app.mousePressed(closeX,closeY,OF_MOUSE_BUTTON_LEFT);
        app.mousePressed(10,10,OF_MOUSE_BUTTON_RIGHT);
        app.mouseReleased(10,10,OF_MOUSE_BUTTON_LEFT);
        check(app.toastView.captures(), "secondary button remains captured outside toast");
        app.mouseReleased(10,10,OF_MOUSE_BUTTON_RIGHT);
        check(!app.toastView.captures() && !app.recoveryCandidate.empty(), "complete multi-button gesture consumed");
        app.saveModalActive=true;
        app.keyPressed(OF_KEY_F8); app.keyPressed(OF_KEY_F9);
        app.mousePressed(closeX,closeY,OF_MOUSE_BUTTON_LEFT);
        app.mouseReleased(closeX,closeY,OF_MOUSE_BUTTON_LEFT);
        check(!app.recoveryCandidate.empty(),"modal disables recovery shortcuts and toast close");
        app.saveModalActive=false;
        app.mousePressed(closeX,closeY,OF_MOUSE_BUTTON_LEFT);
        app.mouseReleased(closeX,closeY,OF_MOUSE_BUTTON_LEFT);
        check(app.recoveryCandidate.empty(),"click close discards recovery");
        const char* captureRoot=std::getenv("GUIPPER_TOAST_CAPTURE");
        if (captureRoot) {
            fs::create_directories(captureRoot);
            for (int lang=0;lang<2;++lang) for (int narrow=0;narrow<2;++narrow) {
                app.language=lang; app.toasts=jp::ToastManager{}; app.offerRecovery();
                app.publishToast("composition-saved",ToastState::Success,
                    (lang==0 ? "Composition saved: " : "Composición guardada: ") + string("composicion_con_un_nombre_muy_largo_para_comprobar_el_ajuste_de_lineas.xml"));
                app.publishToast("load-error",ToastState::Error,lang==0 ?
                    "Could not open composition. Check the file and try again. Current composition kept." :
                    "No se pudo abrir la composición. Revisá el archivo e intentá de nuevo. Se conservó la composición actual.");
                app.toasts.update(.2);
                int width=narrow?400:1440,height=narrow?430:840;
                ofFbo fbo; fbo.allocate(width,height,GL_RGBA); fbo.begin(); ofClear(COL_BG_DARK);
                app.toastView.layout(app.toasts,app.modalFont,width,height);
                app.toastView.draw(app.toasts,app.modalFont,false,lang!=0);
                fbo.end(); ofPixels pixels;fbo.readToPixels(pixels);
                ofSaveImage(pixels,string(captureRoot)+"/toast-"+std::to_string(lang)+"-"+std::to_string(narrow)+".png");
            }
        }
        ofLogNotice("toast-integration") << "passed=" << passed;
        return passed;
    }

    bool checkShaderNames(ofApp& app) {
        bool passed=true;
        auto check=[&](bool ok,const char* label){if(!ok)ofLogError("shader-names")<<label;passed=ok&&passed;};
        const auto savedConfig=jp::AppPaths::current().config;
        const auto directory=ofToDataPath("uishots/persistence/shader-names",true);
        std::filesystem::create_directories(directory);
        jp::AppPaths::current().config=directory;
        app.shaderCuratedMode=true;app.language=0;app.pantallaActiva=app.SHADER_INDEX;
        app.shaderFolders.clear();
        ofApp::ShaderFolder folder;folder.name="Effects";folder.expanded=true;
        for (const auto& row : std::vector<std::pair<string,string>>{{"z.frag","Apple"},{"a.frag","Zebra"},{"b.frag","Árbol"}}) {
            ofApp::ShaderEntry entry;entry.path="shaders/imageprocessing/"+row.first;entry.name=row.first;
            entry.catalogued=true;entry.metadata.name={row.second,row.second};folder.shaders.push_back(entry);
        }
        app.shaderFolders.push_back(folder);app.selectedShaderFolder=0;app.selectedShaderIndex=1;
        app.rebuildShaderFolderOrder();
        check(app.shaderFolderOrder[0]==std::vector<int>({0,2,1}),"sorts displayed labels, folds accents");
        app.shaderNameFocused=true;app.shaderNamePath=folder.shaders[1].path;app.shaderNameLanguage=0;
        app.shaderNameText="  Aardvark  ";app.shaderNameCursor=app.shaderNameText.size();
        check(app.commitShaderName(),"saves rename");
        check(app.shaderFolderOrder[0]==std::vector<int>({1,0,2}),"rename immediately reorders");
        check(app.shaderFolders[0].shaders[1].name=="a.frag" && app.getSelectedShaderPath()==folder.shaders[1].path,"identity and selection unchanged");
        check(app.shaderFolders[0].shaders[1].metadata.name.es=="Zebra","other language retained");
        app.curatedShaderNames=ofJson::object();app.loadCuratedShaderNames();
        check(app.curatedShaderNames[folder.shaders[1].path]["en"]=="Aardvark","reloads persisted name");
        app.shaderNameFocused=true;app.shaderNameText="Árbol";app.shaderNameCursor=2;jp_text_input::controller().beginFrame(); app.drawShaderNameField(ofRectangle(10,10,300,30)); jp_text_input::controller().model.select(2);
        app.handleShaderNameKey(OF_KEY_BACKSPACE);check(app.shaderNameText=="rbol","backspace removes complete accented character");
        app.handleShaderNameKey(OF_KEY_ESC);check(!app.shaderNameFocused,"escape cancels");
        app.shaderNameFocused=true;app.shaderNameText="   ";
        check(!app.commitShaderName() && app.shaderNameFocused,"empty name rejected");
        app.shaderNameText="Failure";
        jp::AppPaths::current().config=std::filesystem::path(directory)/"blocker";
        ofBufferToFile(jp::AppPaths::current().config.string(),ofBuffer("x",1));
        check(!app.commitShaderName() && app.shaderFolders[0].shaders[1].displayName(false)=="Aardvark","failed write leaves visible name unchanged");
        app.shaderNameFocused=false;jp::AppPaths::current().config=savedConfig;
        ofLogNotice("shader-names")<<"passed="<<passed;return passed;
    }

    bool checkCuration(ofApp& app) {
        bool passed=true;
        auto check=[&](bool ok,const char* label){if(!ok)ofLogError("curation")<<label;passed=ok&&passed;};
        const auto dir=std::filesystem::temp_directory_path()/ ("guipper-curation-"+ofToString(ofGetSystemTimeMicros()));
        std::filesystem::create_directories(dir);
        const auto file=(dir/"selection.json").string();
        const string path="shaders/generative/solidcolor.frag";
        ofJson entry={{"path",path},{"category","generative"},{"name",{{"en","Solid"},{"es","Color"}}},
            {"description",{{"en","Test"},{"es","Prueba"}}},{"tags",ofJson::array()},{"inputs",ofJson::array()},
            {"user_visible",true},{"needs_parameters",false},{"group_path",""}};
        jp::atomicWrite(file,ofJson({{"format",1},{"entries",ofJson::array({entry})}}).dump());
        setenv("GUIPPER_CURATED_LIST",file.c_str(),1);unsetenv("GUIPPER_USER_LIST");
        app.scanShaders(true);
        auto count=[&](){int n=0;for(const auto& f:app.shaderFolders)if(!f.isFavorites)n+=f.shaders.size();return n;};
        check(count()>400,"full recursive library");
        app.shaderFolderTab="catalog:generative";
        const auto folderRows=app.buildShaderBrowserRows();
        check(!folderRows.empty(),"folder tab has items");
        for(const auto& row:folderRows)check(!row.folderHeader && app.shaderFolders[row.folderIndex].category=="generative","folder tab isolates category");
        app.shaderFolderTab.clear();
        auto filteredCount=[&](){int n=0;for(const auto& row:app.buildShaderBrowserRows())if(!row.folderHeader && !app.shaderFolders[row.folderIndex].isFavorites)++n;return n;};
        app.shaderReviewFilter=1;check(filteredCount()==1,"visible filter");
        app.shaderReviewFilter=2;check(filteredCount()==count()-1,"hidden filter");
        app.shaderReviewFilter=3;check(filteredCount()==0,"parameter filter initially empty");
        app.shaderReviewFilter=0;

        check(app.saveShaderReview(path,{{"needs_parameters",true},{"user_visible",false}}),"persist flags");
        auto saved=ofJson::parse(jp::readBytes(file));
        check(saved["entries"][0]["needs_parameters"]==true && saved["entries"][0]["user_visible"]==false,"independent flags saved");
        app.shaderReviewFilter=4;check(filteredCount()==0,"improve filter initially empty");
        app.shaderReviewFilter=5;check(filteredCount()==0,"Pupper filter initially empty");
        check(app.saveShaderReview(path,{{"needs_improvement",true},{"ask_pupper",true}}),"save new review marks");
        app.shaderReviewFilter=4;check(filteredCount()==1,"improve filter follows mark");
        app.shaderReviewFilter=5;check(filteredCount()==1,"Pupper filter follows mark");
        app.shaderSearchText="does-not-exist";check(filteredCount()==0,"Pupper filter intersects search");app.shaderSearchText.clear();
        app.shaderReviewFilter=3;check(filteredCount()==1,"parameter filter follows persisted mark");
        app.shaderSearchText="does-not-exist";check(filteredCount()==0,"search intersects review filter");
        app.shaderSearchText.clear();app.shaderReviewFilter=0;

        unsetenv("GUIPPER_CURATED_LIST");setenv("GUIPPER_USER_LIST",file.c_str(),1);app.scanShaders(true);
        check(count()==0,"excluded shaders do not leak into user library");
        setenv("GUIPPER_CURATED_LIST",file.c_str(),1);app.scanShaders(true);
        check(app.saveShaderReview(path,{{"user_visible",true},{"name",{{"en","A renamed shader"}}}}),"shared rename");
        check(!app.assignShaderGroup(path,(dir/"missing.xml").string()),"invalid group rejected");
        // Save two real nodes as a group recipe, then preview without touching the graph.
        app.boxes.addBox(path,20,20);app.boxes.addBox("shaders/generative/basic2.frag",200,20);
        const auto group=(dir/"group.xml").string();app.boxes.snapshotXml().save(group);
        const auto before=app.boxes.boxes.size();
        check(app.assignShaderGroup(path,group),"valid group associated");
        for(int f=0;f<(int)app.shaderFolders.size();++f)for(int i=0;i<(int)app.shaderFolders[f].shaders.size();++i)
            if(app.shaderFolders[f].shaders[i].path==path && !app.shaderFolders[f].isFavorites)app.selectShaderForPreview(f,i);
        check(app.previewPreset && app.previewPreset->boxes.size()==before,"group preview contains nodes");
        check(app.boxes.boxes.size()==before && app.selectedShaderLoadPath()==group,"preview preserves graph and LOAD resolves group");
        app.renderShaderPreview(false);
        check(app.previewFbo.isAllocated(),"group rendered");
        app.loadSelectedShaderBox();
        auto* loaded=dynamic_cast<JPbox_preset*>(app.boxes.boxes.back());
        check(app.boxes.boxes.size()==before+1 && loaded && loaded->boxes.size()==before,"LOAD inserts complete group");
        app.selectShaderForPreview(app.selectedShaderFolder,app.selectedShaderIndex);
        check(app.assignShaderGroup(path,"" ) && !app.previewPreset && app.previewShaderLoaded,"removing group restores shader preview");
        check(!app.selectedShaderHasInputs() && app.getShaderBrowserLayout().preview.width>0,"generator retains image preview");

        const auto validFile=app.shaderReviewFile;app.shaderReviewFile=(dir/"missing"/"catalog.json").string();
        check(!app.saveShaderReview(path,{{"user_visible",false}}),"write failure reported");app.shaderReviewFile=validFile;
        for(size_t i=0;i<app.previewRdmValues.size();++i)app.previewRdmValues[i]=0.23f;
        const auto beforeDraft=jp::readBytes(file);
        app.saveCuratedPreview();
        check(jp::readBytes(file)==beforeDraft,"draft does not publish defaults");
        const auto saveLayout=app.getPreviewInspectorLayout();
        app.pressPreviewInspector(saveLayout.saveDefault.getCenter().x,saveLayout.saveDefault.getCenter().y);
        const auto sharedDefaults=ofJson::parse(jp::readBytes(file))["entries"][0]["preview_defaults"];
        check(sharedDefaults["r"]==app.previewRdmValues[0],"curator preview saved into shared catalog");
        unsetenv("GUIPPER_CURATED_LIST");app.scanShaders(true);
        check(count()==1,"user library contains exactly chosen item");
        for(const auto& f:app.shaderFolders)for(const auto& e:f.shaders)check(e.displayName(false)=="A renamed shader","shared display name available to user");
        ofSetWindowShape(1440,840);app.pantallaActiva=app.SHADER_INDEX;app.registerSurfaces();
        for(int f=0;f<(int)app.shaderFolders.size();++f)if(!app.shaderFolders[f].isFavorites)app.selectShaderForPreview(f,0);
        check(!app.shaderCuratedMode && app.getPreviewInspectorLayout().panel.width>0 && app.curatedReviewRows()==0,"user inspector visible without curation controls");
        for(float value:app.previewRdmValues)check(near(value,.23f),"user receives curator defaults");
        auto inspector=app.getPreviewInspectorLayout();
        app.pressPreviewInspector(inspector.random.getCenter().x,inspector.random.getCenter().y);
        check(ofJson::parse(jp::readBytes(file))["entries"][0]["preview_defaults"]==sharedDefaults,"user random cannot overwrite curator defaults");
        app.loadSelectedShaderBox();
        auto& params=app.boxes.boxes.back()->parameters;
        for(size_t i=0;i<app.previewUniformNames.size();++i)check(near(params.getFloatValue(params.indexOfName(app.previewUniformNames[i])),app.previewRdmValues[i]),"LOAD uses current preview values");
        app.pressPreviewInspector(inspector.reset.getCenter().x,inspector.reset.getCenter().y);
        for(float value:app.previewRdmValues)check(near(value,.23f),"user reset restores curator defaults");
        check(ofJson::parse(jp::readBytes(file))["entries"][0]["preview_defaults"]==sharedDefaults,"user reset cannot overwrite defaults");
        const auto retainedProgram=app.previewShader.getProgram();
        for(auto& value:app.previewRdmValues)value=.61f;
        app.scanShaders(true);
        check(app.previewShader.getProgram()==retainedProgram,"unchanged catalog retains the linked preview program");
        for(float value:app.previewRdmValues)check(near(value,.61f),"catalog refresh preserves current preview edits");
        for(float value:app.previewDefaultValues)check(near(value,.23f),"catalog refresh preserves published reset defaults");
        unsetenv("GUIPPER_USER_LIST");app.previewPreset.reset();std::filesystem::remove_all(dir);
        ofLogNotice("curation")<<"passed="<<passed;return passed;
    }

    bool checkSharedReview(ofApp& app) {
        bool passed=true;
        auto check=[&](bool ok,const char* label){if(!ok)ofLogError("shared-review")<<label;passed=ok&&passed;};
        const auto dir=std::filesystem::temp_directory_path()/("guipper-shared-ui-"+jp_review::uuid());
        const auto oldConfig=jp::AppPaths::current().config;jp::AppPaths::current().config=dir/"preferences";
        const string path="shaders/generative/solidcolor.frag",file=(dir/"catalog.json").string();
        ofJson entry={{"path",path},{"category","generative"},{"name",{{"en","Solid"},{"es","Color"}}},
            {"description",{{"en","Test"},{"es","Prueba"}}},{"tags",ofJson::array()},{"inputs",ofJson::array()},{"user_visible",true}};
        ofJson catalog={{"format",1},{"entries",ofJson::array({entry})}};
        jp::atomicWrite(file,catalog.dump());std::filesystem::create_directories(dir/"shared");jp_review::create(dir/"shared",catalog);
        app.reviewConfig={dir/"shared",dir/"nico",file,"Nico"};jp_review::open(app.reviewConfig);
        jp_review::Config peer{dir/"shared",dir/"pupper",dir/"peer.json","JPupper"};jp_review::open(peer);
        app.reviewInitialized=true;app.reviewEnabled=true;app.reviewSnapshot=jp_review::synchronize(app.reviewConfig);
        setenv("GUIPPER_CURATED_LIST",file.c_str(),1);unsetenv("GUIPPER_USER_LIST");app.scanShaders(true);
        for(int f=0;f<int(app.shaderFolders.size());++f)if(!app.shaderFolders[f].isFavorites)for(int i=0;i<int(app.shaderFolders[f].shaders.size());++i)if(app.shaderFolders[f].shaders[i].path==path)app.selectShaderForPreview(f,i);
        check(app.previewShaderLoaded,"preview loaded");
        auto settle=[&]{app.reviewForceRefresh=true;for(int i=0;i<500;++i){app.updateReview();if(!app.reviewTask.valid() && !app.reviewPendingApply && !app.reviewForceRefresh)return;ofSleepMillis(10);}check(false,"worker completed");};
        const auto original=app.reviewSnapshot;
        jp_review::enqueue(peer,jp_review::change(original,path,"name.en","Pupper name","JPupper","different"));jp_review::synchronize(peer);
        check(app.saveShaderReview(path,{{"name",{{"en","Nico name"}}}}),"local name queued");settle();
        check(app.reviewSnapshot.fields[path]["name.en"].conflict,"simultaneous names conflict");
        check(app.reviewSnapshot.fields[path]["name.en"].value=="Solid","common name retained");
        app.reviewPanelOpen=true;app.reviewCommentPath=path;app.reviewCommentText="Primera línea\nProponer modificar, sin borrar.";app.reviewCommentKind=2;
        app.publishReviewComment();settle();auto received=jp_review::synchronize(peer);bool found=false;
        for(const auto& e:received.events)if(e.second.at("type")=="comment")found=e.second.at("kind")=="modify" && e.second.at("text").get<string>().find('\n')!=string::npos && e.second.at("source_hash")!="missing";
        check(found && app.reviewCommentText.empty(),"multiline comment delivered and draft cleared");
        app.reviewHistory=true;ofFbo target;target.allocate(ofGetWidth(),ofGetHeight(),GL_RGBA);target.begin();app.drawReviewPanel();target.end();
        check(!app.reviewChoices.empty(),"conflict choices rendered");
        if(!app.reviewChoices.empty()){const auto button=app.reviewChoices.front().first;app.pressReviewPanel(button.getCenter().x,button.getCenter().y);settle();}
        check(!app.reviewSnapshot.fields[path]["name.en"].conflict,"button resolves conflict");
        for(auto& value:app.previewRdmValues)value=.27f;
        app.saveCuratedPreview(false);check(jp_review::synchronize(peer).fields[path]["preview_defaults"].value.empty(),"draft stays local");
        app.saveCuratedPreview(true);settle();received=jp_review::synchronize(peer);
        check(!received.fields[path]["preview_defaults"].value.empty(),"explicit defaults published");
        check(ofJson::parse(jp::readBytes(file))["entries"][0]["preview_defaults"]==received.fields[path]["preview_defaults"].value,"resolved defaults materialized for users");
        app.reviewEnabled=false;app.reviewPanelOpen=false;app.previewPreset.reset();unsetenv("GUIPPER_CURATED_LIST");jp::AppPaths::current().config=oldConfig;std::filesystem::remove_all(dir);
        ofLogNotice("shared-review")<<"passed="<<passed;return passed;
    }

    bool checkShaderAlphaChain(ofApp& app) {
        bool passed=true;
        auto check=[&](bool ok,const string& label){if(!ok)ofLogError("shader-alpha-chain")<<label;passed=ok&&passed;};
        const int oldW=jp_constants::renderWidth,oldH=jp_constants::renderHeight;
        jp_constants::renderWidth=64;jp_constants::renderHeight=64;
        const float oldTransition=app.boxes.getTransitionDurationMs();
        app.boxes.setTransitionDurationMs(1.0f);app.boxes.clear();
        for(const auto& path:{"shaders/imageprocessing/gameboyfy.frag","shaders/imageprocessing/transform.frag",
                "shaders/imageprocessing/mirrorquad.frag","shaders/generative/solidcolor.frag"})app.boxes.addBox(path,100,100);
        if(app.boxes.boxes.size()!=4){check(false,"fixture creation");app.boxes.clear();app.boxes.setTransitionDurationMs(oldTransition);jp_constants::renderWidth=oldW;jp_constants::renderHeight=oldH;return false;}
        ofFbo input;input.allocate(64,64,GL_RGBA);string sourceName="alpha-fixture";
        for(int i=0;i<3;++i) {
            auto* box=app.boxes.boxes[i];box->setonoff(true);
            auto* shader=dynamic_cast<JPbox_shader*>(box);
            check(shader && shader->shader.isLoaded(),"shader compiles");
            for(int j=0;j<box->parameters.getSize();++j) {
                auto* parameter=box->parameters.getJParameter(j);
                if(parameter->variabletype==JPParameter::FLOAT){parameter->floatValue=.5f;parameter->floatLerpValue=.5f;}
                else if(parameter->variabletype==JPParameter::BOOL)parameter->boolValue=false;
            }
            const int scale=box->parameters.indexOfName("scaleratio");
            if(scale>=0){box->parameters.setFloatValue(1,scale);box->parameters.setFloatLerpValue(1,scale);}
            box->fbohandlergroup.setFboPointer(i?&app.boxes.boxes[i-1]->fbo:&input,
                i?&app.boxes.boxes[i-1]->name:&sourceName,0);
        }
        app.activerender=3;auto* background=app.boxes.boxes[3];
        background->setonoff(true);
        for(const auto& value:std::vector<std::pair<string,float>>{{"r",20/255.f},{"g",40/255.f},{"b",200/255.f}}){
            const int i=background->parameters.indexOfName(value.first);background->parameters.setFloatValue(value.second,i);background->parameters.setFloatLerpValue(value.second,i);
        }
        background->updateFBO();
        app.boxes.addFinalLayerForBox(app.boxes.boxes[0]);
        for(int alpha:{0,128,255})for(float mix:{0.f,.5f,1.f})for(float opacity:{.5f,1.f}) {
            app.boxes.finalLayerForBox(app.boxes.boxes[0])->opacity=opacity;
            input.begin();ofClear(200,80,20,alpha);input.end();
            auto& params=app.boxes.boxes[0]->parameters;const int index=params.indexOfName("effect_mix");
            check(index>=0,"effect_mix exists");if(index<0)continue;
            params.setFloatValue(mix,index);params.setFloatLerpValue(mix,index);
            for(int i=0;i<3;++i) {
                app.boxes.boxes[i]->updateFBO();ofPixels pixels;app.boxes.boxes[i]->fbo.readToPixels(pixels);
                check(pixels.isAllocated() && std::abs(int(pixels.getColor(32,32).a)-alpha)<=2,
                    "node "+ofToString(i)+" alpha="+ofToString(alpha)+" mix="+ofToString(mix));
            }
            ofPixels foreground;app.boxes.boxes[2]->fbo.readToPixels(foreground);
            app.boxes.collectFinalOverlays();ofSleepMillis(2);app.boxes.update();
            auto* composite=app.boxes.getActiverender();check(composite!=nullptr,"FINAL composite exists");
            if(composite) {
                ofPixels pixels;composite->readToPixels(pixels);auto result=pixels.getColor(32,32),fg=foreground.getColor(32,32);
                const float a=alpha/255.f*opacity;const ofColor bg(20,40,200);
                for(int c=0;c<3;++c)check(std::abs(result[c]-(fg[c]*a+bg[c]*(1-a)))<=3,"FINAL color channel "+ofToString(c));
                check(result.a>=253,"FINAL opaque background alpha");
            }
        }
        // Transparent PNGs can contain white RGB: displacement must retain alpha.
        for(const string name:{"mixdisplace","mixdisplace2","mixdisplacescalefalopa"}) {
            JPbox_shader effect;effect.setup("shaders/blending/"+name+".frag",name);effect.setonoff(true);
            check(effect.shader.isLoaded(),name+" compiles");
            effect.fbohandlergroup.setFboPointer(&input,&sourceName,0);
            effect.fbohandlergroup.setFboPointer(&input,&sourceName,1);
            for(int alpha:{0,128,255}) {
                input.begin();ofClear(255,255,255,alpha);input.end();effect.updateFBO();
                ofPixels pixels;effect.fbo.readToPixels(pixels);
                check(pixels.isAllocated()&&std::abs(int(pixels.getColor(32,32).a)-alpha)<=2,name+" preserves PNG alpha "+ofToString(alpha));
            }
            effect.clear();
        }
        app.boxes.clear();app.boxes.setTransitionDurationMs(oldTransition);jp_constants::renderWidth=oldW;jp_constants::renderHeight=oldH;
        ofLogNotice("shader-alpha-chain")<<"passed="<<passed;return passed;
    }


    bool checkLegacyComposition(ofApp& app) {
        bool passed = true;
        auto check = [&](bool ok, const char* label) {
            if (!ok) ofLogError("legacy-composition") << label << " " << app.boxes.lastLoadErrorDetail;
            passed = ok && passed;
        };
        app.boxes.clear();
        const auto oldRoot = std::filesystem::path(ofToDataPath("", true));
        const auto assets = oldRoot / "uishots/legacy-profile/assets";
        std::filesystem::create_directories(assets);
        std::filesystem::copy(oldRoot / "shaders", assets / "shaders",
            std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
        // Unlike bin/data, a profile root does not recognize the legacy data/ prefix.
        ofSetDataPathRoot(assets.string() + "/");
        const auto fixture = oldRoot / "savefiles/tommy/3.xml";
        const bool oldMode = app.loadAspreset;
        app.loadAspreset = true;
        ofDragInfo drop; drop.position = glm::vec2(100,100); drop.files.push_back(fixture);
        app.dragEvent(drop);
        auto* group = app.boxes.boxes.size() == 1 ? dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]) : nullptr;
        check(group && group->boxes.size() == 9, "tommy/3 imports all nine nodes");
        if (group) {
            group->setonoff(false); group->update();
            group->setonoff(true); group->update();
            check(group->getonoff(), "tommy group resumes");
        }
        app.loadAspreset = false; app.dragEvent(drop);
        for(int i=0;i<2000&&app.boxes.sessionPreparing();++i){app.boxes.update();app.boxes.pollSessionLoad();ofSleepMillis(1);}
        check(app.boxes.boxes.size() == 9, "tommy/3 loads as full composition");
        check(jp_normalizePath("data/shaders/test.frag") == "shaders/test.frag", "legacy relative path");
        check(jp_normalizePath("./data/shaders/test.frag") == "shaders/test.frag", "dot relative path");
        check(jp_normalizePath("metadata/shaders/test.frag") == "metadata/shaders/test.frag", "unrelated prefix unchanged");
        app.boxes.clear(); app.loadAspreset = oldMode;
        ofSetDataPathRoot(oldRoot.string() + "/");
        ofLogNotice("legacy-composition") << "passed=" << passed;
        return passed;
    }

    bool checkXmlDrop(ofApp& app) {
        bool passed = true;
        auto check = [&](bool ok, const char* label) {
            if (!ok) ofLogError("xml-drop") << label;
            passed = ok && passed;
        };
        app.boxes.clear();
        const auto previousPaths = jp::AppPaths::current();
        const auto root = std::filesystem::path(ofToDataPath("uishots/drop-metadata/", true));
        const auto bundle = root / "Guipper/bin/data";
        const auto file = bundle / "savefiles/solo en instalacion.xml";
        std::filesystem::create_directories(file.parent_path());
        check(app.boxes.addBox("shaders/generative/solidcolor.frag", 100, 100) != nullptr, "fixture node");
        app.activerender = 0;
        check(app.boxes.save(file.string()), "save installation-only fixture");
        app.boxes.clear();
        auto& paths = jp::AppPaths::current();
        paths.bundle = bundle;
        paths.data = root / "profile/data";
        std::filesystem::create_directories(paths.data / "savefiles");
        // Deliberately conflicting profile copy must never replace the selection.
        jp::atomicWrite(paths.data / "savefiles/solo en instalacion.xml", "<invalid/>");
        const bool oldMode = app.loadAspreset;
        check(jp_box_factory::classify("group.XML", jp_box_factory::Context::Interactive) ==
            jp_box_factory::Kind::Preset, "uppercase XML extension is supported");
        app.loadAspreset = true;
        ofDragInfo event;
        event.position = glm::vec2(120, 120);
        event.files.push_back(file);
        app.dragEvent(event);
        check(app.boxes.boxes.size() == 1, "drop creates one group");
        auto* group = app.boxes.boxes.empty() ? nullptr : dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]);
        check(group && group->boxes.size() == 1, "group contains the selected file's nodes");
        if (group) {
            check(group->getonoff(), "group starts enabled");
            group->setonoff(false); group->update();
            group->setonoff(true); group->update();
            check(group->getonoff() && group->boxes.size() == 1, "group can resume after pause");
        }
        const auto count = app.boxes.boxes.size();
        event.files[0] = bundle / "savefiles/missing.xml";
        app.dragEvent(event);
        check(app.boxes.boxes.size() == count, "missing XML does not add an empty paused group");
        event.files.clear(); app.dragEvent(event);
        check(app.boxes.boxes.size() == count, "empty drop is harmless");
        app.loadAspreset = false; event.files.push_back(file);
        app.dragEvent(event);
        for(int i=0;i<2000&&app.boxes.sessionPreparing();++i){app.boxes.update();app.boxes.pollSessionLoad();ofSleepMillis(1);}
        check(app.boxes.boxes.size() == 1 && dynamic_cast<JPbox_shader*>(app.boxes.boxes[0]),
            "session mode also loads the exact dropped file");
        app.boxes.clear(); app.loadAspreset = oldMode;
        jp::AppPaths::current() = previousPaths;
        ofLogNotice("xml-drop") << "passed=" << passed;
        return passed;
    }

    bool checkPresetsAndCustomFolders(ofApp& app) {
        bool passed = true;
        auto check = [&](bool ok, const string& label) {
            if (!ok) ofLogError("presets-custom-folders") << label;
            passed = ok && passed;
        };

        app.boxes.clear();
        const auto previousPaths = jp::AppPaths::current();
        const auto oldDataRoot = std::filesystem::path(ofToDataPath("", true));
        const auto root = std::filesystem::temp_directory_path() /
            ("guipper-presets-folders-" + ofToString(std::chrono::steady_clock::now().time_since_epoch().count()));
        const auto bundleDir = root / "bundle";
        const auto dataDir = root / "profile/data";
        const auto configDir = root / "profile/config";
        const auto stateDir = root / "profile/state";
        const auto cacheDir = root / "profile/cache";

        std::filesystem::create_directories(bundleDir / "shaders");
        std::filesystem::create_directories(dataDir / "savefiles");
        std::filesystem::create_directories(dataDir / "groups");
        std::filesystem::create_directories(configDir);
        std::filesystem::create_directories(stateDir);
        std::filesystem::create_directories(cacheDir);
        std::filesystem::copy(oldDataRoot / "shaders", dataDir / "shaders",
            std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);
        std::filesystem::copy(oldDataRoot / "shaders", bundleDir / "shaders",
            std::filesystem::copy_options::recursive | std::filesystem::copy_options::overwrite_existing);

        auto& paths = jp::AppPaths::current();
        paths.bundle = bundleDir;
        paths.data = dataDir;
        paths.config = configDir;
        paths.state = stateDir;
        paths.cache = cacheDir;
        ofSetDataPathRoot(dataDir.string() + "/");

        // 1. Cross-OS path normalization and portable path serialization
        check(jp_normalizePath("data/groups/group_1.xml") == "groups/group_1.xml", "normalize data/groups/");
        check(jp_normalizePath("bin/data/shaders/generative/solidcolor.frag") == "shaders/generative/solidcolor.frag", "normalize bin/data/");
        // Foreign-path fallback deliberately applies only to absent files.
        // Nico's actual profile may contain solidcolor.frag on this machine.
        const auto foreignHome="/home/"+root.filename().string();
        const auto foreignShader=foreignHome+"/.local/share/guipper/shaders/generative/solidcolor.frag";
        check(!std::filesystem::exists(foreignShader),"foreign path fixture is absent");
        check(jp_normalizePath(foreignShader) == "shaders/generative/solidcolor.frag", "normalize linux xdg path");
        check(jp_normalizePath(foreignHome+"/.local/share/guipper/data/groups/group_1.xml") == "groups/group_1.xml", "normalize linux xdg data path");
        check(jp_normalizePath("C:\\Users\\test\\AppData\\Local\\Guipper\\data\\groups\\group_1.xml") == "groups/group_1.xml", "normalize windows localappdata path");
        check(jp_normalizePath("/Users/test/Library/Application Support/Guipper/data/savefiles/demo.xml") == "savefiles/demo.xml", "normalize macos path");
        const auto normalizeFavorite=app.shaderCatalogRequest().normalizePath;
        check(normalizeFavorite("data/shaders/generative/solidcolor.frag")=="shaders/generative/solidcolor.frag","worker normalizes data prefix");
        check(normalizeFavorite("bin/data/shaders/generative/solidcolor.frag")=="shaders/generative/solidcolor.frag","worker normalizes bin/data prefix");
        check(normalizeFavorite(foreignShader)=="shaders/generative/solidcolor.frag","worker normalizes foreign Linux favorites");
        check(normalizeFavorite("C:\\Users\\test\\AppData\\Local\\Guipper\\data\\groups\\group_1.xml")=="groups/group_1.xml","worker normalizes Windows favorites");
        check(jp_portablePath((dataDir / "groups/group_1.xml").string()) == "groups/group_1.xml", "portable path strips paths.data");
        check(jp_portablePath((bundleDir / "shaders/generative/solidcolor.frag").string()) == "shaders/generative/solidcolor.frag", "portable path strips paths.bundle");

        // 2. Grouping writes clean groups/ path on session save (not during gesture)
        check(app.boxes.addBox("shaders/generative/solidcolor.frag", 100, 100) != nullptr, "add solidcolor box");
        check(app.boxes.addBox("shaders/imageprocessing/transform.frag", 260, 100) != nullptr, "add transform box");
        if (app.boxes.boxes.size() == 2) {
            app.boxes.clearSelection();
            app.boxes.toggleBoxSelection(0);
            app.boxes.toggleBoxSelection(1);
            app.boxes.groupSelectedBoxes();
        }
        auto* grouped = app.boxes.boxes.size() == 1 ? dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]) : nullptr;
        check(grouped != nullptr && grouped->dir.rfind("groups/group_", 0) == 0, "group dir uses groups/ prefix without data/");
        check(grouped != nullptr && !ofFile::doesFileExist(grouped->dir), "group gesture does not write before save");
        const string groupRelPath = grouped ? grouped->dir : string();
        check(app.saveSession("savefiles/grouped_preset.xml", false), "saveSession saves session and group xml");
        check(ofFile::doesFileExist("savefiles/grouped_preset.xml"), "saved session xml exists");
        check(!groupRelPath.empty() && ofFile::doesFileExist(groupRelPath), "saved group xml exists at groups/");

        if (!groupRelPath.empty() && ofFile::doesFileExist(groupRelPath)) {
            ofXml savedSessionXml;
            check(savedSessionXml.load("savefiles/grouped_preset.xml"), "load saved session xml");
            auto firstBox = savedSessionXml.getChild("box");
            check(firstBox && firstBox.getChild("directory").getValue() == groupRelPath, "session stores portable relative group dir");
        }
        check(app.loadSession("savefiles/grouped_preset.xml"), "reload saved session with group");
        check(app.boxes.boxes.size() == 1 && dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]) &&
            dynamic_cast<JPbox_preset*>(app.boxes.boxes[0])->boxes.size() == 2, "reloaded session has 2-box preset group");

        // 3. Preset indexing in IMPORT
        unsetenv("GUIPPER_CURATED_LIST");
        unsetenv("GUIPPER_USER_LIST");
        app.scanShaders(true);
        int presetsFolderIdx = -1;
        int groupedEntryIdx = -1;
        int solidFolderIdx = -1;
        int solidEntryIdx = -1;
        string extraCategoryTarget;
        for (int f = 0; f < (int)app.shaderFolders.size(); ++f) {
            const auto& folder = app.shaderFolders[f];
            if (folder.path == "presets") {
                presetsFolderIdx = f;
                for (int i = 0; i < (int)folder.shaders.size(); ++i) {
                    if (folder.shaders[i].path == "savefiles/grouped_preset.xml") groupedEntryIdx = i;
                }
            } else if (!folder.isFavorites && !folder.isCustomFolder) {
                for (int i = 0; i < (int)folder.shaders.size(); ++i) {
                    if (folder.shaders[i].path == "shaders/generative/solidcolor.frag" && solidFolderIdx < 0) {
                        solidFolderIdx = f;
                        solidEntryIdx = i;
                    }
                }
                if (extraCategoryTarget.empty() && folder.path != "shaders/generative" && folder.path != "catalog:generative") {
                    extraCategoryTarget = folder.path;
                }
            }
        }
        check(presetsFolderIdx >= 0 && groupedEntryIdx >= 0, "presets folder indexes savefiles/grouped_preset.xml");
        if (presetsFolderIdx >= 0) {
            const auto& entry = app.shaderFolders[presetsFolderIdx].shaders[groupedEntryIdx];
            check(entry.metadata.category == "presets" && entry.metadata.groupPath == "savefiles/grouped_preset.xml", "preset metadata is populated");
            check(app.folderTabLabel(presetsFolderIdx + 1).rfind("Presets (", 0) == 0, "presets folder tab label");
            app.shaderSearchText = "grouped_preset";
            const auto& filtered = app.getFilteredShaderIndices();
            check(!filtered[presetsFolderIdx].empty(), "preset search finds grouped_preset");
            app.shaderSearchText.clear();

            app.boxes.clear();
            app.selectShaderForPreview(presetsFolderIdx, groupedEntryIdx);
            app.loadSelectedShaderBox();
            check(app.boxes.boxes.size() == 1 && dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]) != nullptr, "loading indexed preset adds JPbox_preset");
        }

        // 4. Custom folders & right-click context menu assignment & persistence
        check(solidFolderIdx >= 0 && solidEntryIdx >= 0 && !extraCategoryTarget.empty(), "found solidcolor and extra category");
        app.enterScreen(app.SHADER_INDEX);
        app.openShaderContextMenu("shaders/generative/solidcolor.frag", 120.0f, 120.0f);
        check(app.shaderContextMenuOpen, "context menu opened");
        const auto menuBounds = app.getShaderContextMenuBounds();
        check(menuBounds.width > 0 && menuBounds.height > 0, "context menu bounds computed");

        // Toggle favorite via context menu click on favorite row (right under header)
        app.pressShaderContextMenu((int)(menuBounds.x + 20.0f), (int)(menuBounds.y + 8.0f + 26.0f + 4.0f + 12.0f), OF_MOUSE_BUTTON_LEFT);
        check(app.isFavorite("shaders/generative/solidcolor.frag"), "favorite toggled via context menu");
        check(app.shaderContextMenuOpen, "context menu stays open after toggling favorite");

        // Create custom folder through context menu input + '+' button click
        app.shaderContextMenuInputText = "VJ Set";
        app.pressShaderContextMenu((int)(menuBounds.getRight() - 16.0f), (int)(menuBounds.y + 8.0f + 26.0f + 4.0f + 26.0f + 4.0f + 14.0f), OF_MOUSE_BUTTON_LEFT);
        check(!app.customShaderFolders.empty(), "custom folder created via context menu");
        const string customId = app.customShaderFolders.empty() ? string() : app.customShaderFolders.back().id;
        check(!customId.empty() && app.isShaderAssignedToFolder("shaders/generative/solidcolor.frag", "custom:" + customId),
            "new custom folder automatically assigned to target shader");
        check(app.renameCustomShaderFolder(customId, "Club Set"), "rename custom folder");

        // Also assign preset & extra category tab
        app.toggleShaderFolderAssignment("savefiles/grouped_preset.xml", "custom:" + customId);
        app.toggleShaderFolderAssignment("shaders/generative/solidcolor.frag", extraCategoryTarget);

        // Persist & reload favorites/folders/assignments
        app.customShaderFolders.clear();
        app.shaderFolderAssignments.clear();
        app.favoritePaths.clear();
        app.loadFavorites();
        app.rebuildFavoritesFolder();
        check(app.isFavorite("shaders/generative/solidcolor.frag"), "favorite reloaded from shader_favorites.xml");
        check(!app.customShaderFolders.empty() && app.customShaderFolders[0].name == "Club Set", "custom folder name reloaded");
        check(app.isShaderAssignedToFolder("shaders/generative/solidcolor.frag", "custom:" + customId), "shader custom folder assignment reloaded");
        check(app.isShaderAssignedToFolder("savefiles/grouped_preset.xml", "custom:" + customId), "preset custom folder assignment reloaded");
        check(app.isShaderAssignedToFolder("shaders/generative/solidcolor.frag", extraCategoryTarget), "category tab assignment reloaded");

        bool foundInCustomFolder = false;
        bool foundInExtraCat = false;
        for (const auto& folder : app.shaderFolders) {
            if (folder.isCustomFolder && folder.customFolderId == customId) {
                for (const auto& e : folder.shaders) {
                    if (e.path == "savefiles/grouped_preset.xml") foundInCustomFolder = true;
                }
            }
            if (folder.path == extraCategoryTarget) {
                for (const auto& e : folder.shaders) {
                    if (e.path == "shaders/generative/solidcolor.frag" && e.assignedCopy) foundInExtraCat = true;
                }
            }
        }
        check(foundInCustomFolder, "custom folder contains assigned preset");
        check(foundInExtraCat, "extra category folder contains assigned copy of shader");

        check(app.deleteCustomShaderFolder(customId), "delete custom folder");
        check(app.customShaderFolders.empty(), "custom folder removed");

        app.closeShaderContextMenu();
        app.shaderSearchText.clear();
        app.shaderFolderTab.clear();
        app.enterScreen(app.NODOS);
        app.boxes.clear();
        jp::AppPaths::current() = previousPaths;
        ofSetDataPathRoot(oldDataRoot.string() + "/");
        std::error_code rmErr;
        std::filesystem::remove_all(root, rmErr);
        ofLogNotice("presets-custom-folders") << "passed=" << passed;
        return passed;
    }

    bool checkStartupCaptureOrientation(ofApp &app) {
        bool passed=true;
        auto check=[&](bool ok,const string &why) {
            if(!ok) ofLogError("startup-orientation") << why;
            passed=ok && passed;
        };
        const auto owner=ofGetCurrentWindow();
        const auto renderer=ofGetCurrentRenderer();
        // Reproduce loadSettings opening outputs BEFORE the saved graph is built.
        for(int pass=0;pass<2;++pass) {
            ofApp::LiveOutputRuntime output;
            output.config.enabled=true; output.config.virtualMonitor=true;
            output.config.width=160; output.config.height=120;
            app.liveOutputs.push_back(output);
            const int index=int(app.liveOutputs.size())-1;
            app.createLiveOutputWindow(index);
            check(bool(app.liveOutputs[index].window),"output window created");
            check(ofGetCurrentWindow()==owner && ofGetCurrentRenderer()==renderer,
                "opening output restores the calling window and renderer");
            // Camera and Kinect both upload top-down pixels then draw into a
            // box FBO. Allocate here, exactly where the startup graph does.
            ofFbo capture; capture.allocate(80,48,GL_RGBA);
            ofPixels pattern; pattern.allocate(80,48,OF_PIXELS_RGBA);
            for(int y=0;y<48;++y) for(int x=0;x<80;++x)
                pattern.setColor(x,y,y<24?ofColor::red:ofColor::blue);
            ofTexture texture; texture.loadData(pattern);
            // The main loop selects the main window on the first update.
            ofGetMainLoop()->setCurrentWindow(owner); owner->makeCurrent();
            capture.begin(); ofPushStyle(); ofSetRectMode(OF_RECTMODE_CORNER);
            ofSetColor(255); ofEnableBlendMode(OF_BLENDMODE_DISABLED);
            ofClear(0,0,0,0); texture.draw(0,0); ofPopStyle(); capture.end();
            ofPixels pixels; capture.readToPixels(pixels);
            const auto top=pixels.getColor(40,12), bottom=pixels.getColor(40,36);
            check(top.r>200 && top.b<20 && bottom.b>200 && bottom.r<20,
                "first captured frame keeps top and bottom after output creation");
            app.closeLiveOutputWindow(index,true);
        }
        ofLogNotice("startup-orientation") << (passed?"PASS":"FAIL");
        return passed;
    }

    bool checkTransitionOrientation(ofApp &app) {
        bool passed = true;
        auto check = [&](bool ok, const string &why) {
            if (!ok) ofLogError("transition-orientation") << why;
            passed = passed && ok;
        };
        const auto original = TransitionSR::preferences();
        const int oldType = app.boxes.getTransitionType();
        const float oldDuration = app.boxes.getTransitionDurationMs();
        const string folder = ofToDataPath("uishots/orientation/", true);
        ofDirectory::createDirectory(folder, true, true);
        ofPixels pattern; pattern.allocate(80,48,OF_PIXELS_RGBA);
        for (int y=0;y<48;++y) for (int x=0;x<80;++x)
            pattern.setColor(x,y,y<24?ofColor(240,10,10,180):ofColor(10,10,240,180));
        ofSaveImage(pattern,folder+"source.png");
        ofTexture texture; texture.loadData(pattern);
        ofFbo source, output; source.allocate(80,48,GL_RGBA); output.allocate(80,48,GL_RGBA);
        source.begin(); ofPushStyle(); ofSetRectMode(OF_RECTMODE_CORNER);
        ofSetColor(255); ofEnableBlendMode(OF_BLENDMODE_DISABLED);
        texture.draw(0,0); ofPopStyle(); source.end();
        auto oriented = [&](ofFbo *fbo, const string &why) {
            if (!fbo || !fbo->isAllocated()) { check(false,why+" (missing FBO)"); return; }
            glFinish(); ofPixels pixels; fbo->readToPixels(pixels);
            const auto top=pixels.getColor(pixels.getWidth()/2,pixels.getHeight()/4);
            const auto bottom=pixels.getColor(pixels.getWidth()/2,pixels.getHeight()*3/4);
            check(top.r>top.b+80 && bottom.b>bottom.r+80,why+" top="+ofToString(top)+" bottom="+ofToString(bottom));
        };
        oriented(&source,"uploaded source");
        for (int effect : {TransitionSR::TYPE_MIX,TransitionSR::TYPE_DITHER,
            TransitionSR::TYPE_PALETTE_ECHO,TransitionSR::TYPE_PALETTE_MOSH,TransitionSR::TYPE_SPECTRAL_GLITCH}) {
            for (float intensity : {0.f,.25f}) {
                TransitionSR::preferences()=jp_transition::Config();
                TransitionSR::preferences().intensity=intensity;
                TransitionSR mixer; mixer.setup(&source,&source); mixer.setType(effect);
                // Repeated progress and a restart exercise temporal feedback.
                for (float progress : {0.f,.1f,.5f,.5f,.9f,1.f,0.f,.5f,1.f}) {
                    ofSetRectMode(OF_RECTMODE_CENTER); ofSetColor(12,34,56); ofNoFill();
                    const auto before=ofGetCurrentMatrix(OF_MATRIX_PROJECTION);
                    check(mixer.renderStraightMix(&source,&source,progress,output),"mix renders");
                    check(ofGetStyle().rectMode==OF_RECTMODE_CENTER && !ofGetStyle().bFill,
                        "mix restores drawing style");
                    check(ofGetCurrentMatrix(OF_MATRIX_PROJECTION)==before,"mix restores projection");
                    oriented(&output,"effect "+ofToString(effect)+" progress "+ofToString(progress));
                }
                // The node-output wrapper and interruption snapshot use the same contract.
                mixer.setDurationMs(1000); mixer.setLerpValue(0.f);
                mixer.advance(.4f); mixer.update(false); oriented(mixer.getOutput(),"node transition");
                mixer.captureInterruption(); mixer.setLerpValue(0.f);
                mixer.advance(.4f); mixer.update(false); oriented(mixer.getOutput(),"interrupted transition");
                mixer.freezeOutgoing(); mixer.advance(.2f); mixer.update(false);
                oriented(mixer.getOutput(),"frozen outgoing transition");
            }
        }
        ofFill(); ofSetColor(255); ofSetRectMode(OF_RECTMODE_CORNER);
        auto waitForImages = [&]() {
            bool ready = false;
            for (int attempt=0;attempt<500 && !ready;++attempt) {
                ready = true;
                for (auto *node : app.boxes.boxes) {
                    node->setRenderPinned(true); node->setRenderThisFrame(true); node->update();
                    if (auto *media=dynamic_cast<JPMediaInspectable *>(node)) ready=media->mediaReady() && ready;
                }
                if (!ready) ofSleepMillis(2);
            }
            check(ready,"image decode completes");
            app.boxes.update();
        };
        app.boxes.clear();
        auto *image=dynamic_cast<JPbox_image *>(app.boxes.addBox(folder+"source.png",100,100));
        check(image!=nullptr,"image fixture");
        if (image) {
            image->media.fitMode=JPMediaFitMode::Stretch;
            image->setonoff(true); app.activerender=0; waitForImages();
            check(app.boxes.save(folder+"scene.xml"),"save orientation scene");
            for (int effect : {TransitionSR::TYPE_PALETTE_ECHO,TransitionSR::TYPE_PALETTE_MOSH,
                TransitionSR::TYPE_SPECTRAL_GLITCH}) {
                app.boxes.clear();
                TransitionSR::preferences().intensity=0.f;
                app.boxes.setTransitionType(effect); app.boxes.setTransitionDurationMs(200);
                // No outgoing scene: this is the first-load path, not a crossfade.
                check(app.boxes.load(folder+"scene.xml")==JPboxgroup::LoadResult::Success,"first load");
                waitForImages(); oriented(app.boxes.getActiverender(),"first valid frame");
                check(app.boxes.load(folder+"scene.xml")==JPboxgroup::LoadResult::Success,"second load");
                app.boxes.update(); ofSleepMillis(60); app.boxes.update();
                oriented(app.boxes.getActiverender(),"composition fade");
                check(app.boxes.load(folder+"scene.xml")==JPboxgroup::LoadResult::Success,"interrupt load");
                app.boxes.update(); ofSleepMillis(60); app.boxes.update();
                oriented(app.boxes.getActiverender(),"interrupted composition fade");
                ofSleepMillis(220); app.boxes.update();
                oriented(app.boxes.getActiverender(),"completed composition fade");
                auto *second=dynamic_cast<JPbox_image *>(app.boxes.addBox(folder+"source.png",200,100));
                if (second) second->media.fitMode=JPMediaFitMode::Stretch;
                waitForImages();
                app.boxes.clearSelection(); app.boxes.toggleBoxSelection(0); app.boxes.toggleBoxSelection(1);
                app.boxes.groupSelectedBoxes();
                auto *group=app.boxes.boxes.size()==1?dynamic_cast<JPbox_preset *>(app.boxes.boxes[0]):nullptr;
                check(group && group->boxes.size()==2,"group fixture");
                if (group && group->boxes.size()==2) {
                    group->setonoff(true); group->activeRender=0; group->update();
                    group->activeRender=1; group->update(); ofSleepMillis(60); group->update();
                    oriented(&group->fbo,"group transition");
                    ofSleepMillis(220); group->update(); oriented(&group->fbo,"completed group transition");
                }
            }
        }
        app.boxes.clear(); app.boxes.setTransitionType(oldType); app.boxes.setTransitionDurationMs(oldDuration);
        TransitionSR::preferences()=original;
        ofLogNotice("transition-orientation") << (passed?"PASS":"FAIL");
        return passed;
    }

    bool checkTransitionCatalog(ofApp &app) {
        bool passed=true;
        auto check=[&](bool ok,const string &why){if(!ok)ofLogError("transition-catalog")<<why;passed=ok&&passed;};
        const auto original=TransitionSR::preferences();
        const auto oldType=app.boxes.getTransitionType();
        const float oldDuration=app.boxes.getTransitionDurationMs();
        TransitionSR::preferences()=jp_transition::Config();
        const string folder=ofToDataPath("uishots/transitions/",true);
        ofDirectory::createDirectory(folder,true,true);
        ofFbo a,b,result; a.allocate(80,48,GL_RGBA);b.allocate(80,48,GL_RGBA);result.allocate(80,48,GL_RGBA);
        a.begin();ofClear(220,10,20,90);a.end();b.begin();ofClear(5,210,50,200);b.end();
        // These headless frames do not swap a window; finish GPU work before
        // inspecting pixels. No extra render or synchronization in production.
        auto pixel=[&](ofFbo &fbo){glFinish();ofPixels pixels;fbo.readToPixels(pixels);return pixels.getColor(40,24);};
        auto same=[](ofColor a,ofColor b){return abs(int(a.r)-b.r)<3&&abs(int(a.g)-b.g)<3&&abs(int(a.b)-b.b)<3&&abs(int(a.a)-b.a)<3;};
#ifdef NDI
        // Exercise the real async NDI path: the old direct SendImage(source)
        // overruns CPU buffers when a transition replaces a smaller source.
        {
            const auto senderName=app.ndiSender.GetSenderName();
            const auto senderWidth=app.ndiSender.GetWidth(), senderHeight=app.ndiSender.GetHeight();
            app.ndiSender.ReleaseSender();
            const bool created=app.ndiSender.CreateSender("Guipper transition regression",80,48);
            check(created,"NDI regression sender created");
            if(created) {
                ofFbo large;large.allocate(640,360,GL_RGBA);
                large.begin();ofClear(25,85,175,90);large.end();
                ofFbo empty;
                check(!app.sendNDIOutput(empty),"NDI ignores unallocated output");
                TransitionSR ndiTransition;ndiTransition.setup(&a,&large);
                ndiTransition.setLerpValue(0.f);
                for(int cycle=0;cycle<4;++cycle) {
                    for(ofFbo *source:{&a,&large,ndiTransition.getOutput(),&b}) {
                        bool sent=false;
                        for(int frame=0;frame<6;++frame) {
                            ndiTransition.advance(.02f);ndiTransition.update(false);
                            ofSetRectMode(OF_RECTMODE_CENTER);ofSetColor(12);ofEnableAlphaBlending();
                            sent=app.sendNDIOutput(*source)||sent;
                            check(ofGetStyle().rectMode==OF_RECTMODE_CENTER,"NDI restores drawing style");
                        }
                        check(sent,"NDI async ring sends resized source");
                        check(app.ndiSender.GetWidth()==80 && app.ndiSender.GetHeight()==48,
                            "NDI size stable during active-render transitions");
                        check(same(pixel(app.ndiFbo),pixel(*source)),"NDI preserves full frame and alpha");
                    }
                }
                ofSetColor(255);ofSetRectMode(OF_RECTMODE_CORNER);
            }
            app.ndiSender.ReleaseSender();
            if(senderWidth && senderHeight)check(app.ndiSender.CreateSender(senderName.c_str(),senderWidth,senderHeight),"NDI sender restored");
        }
#endif
        // An existing development profile is migrated only once and therefore
        // lacks newly shipped internal shaders. Match normal startup's data root.
        {
            const string bundleRoot=ofToDataPath("",true);
            const auto previousBundle=jp::AppPaths::current().bundle;
            const string legacyRoot=folder+"legacy-profile/";
            ofDirectory::createDirectory(legacyRoot+"shaders/private",true,true);
            for(const string &asset:{string("shaders/default.vert"),string("shaders/common.frag"),string("shaders/private/mix.frag")})
                ofBufferToFile(legacyRoot+asset,ofBufferFromFile(ofFilePath::join(bundleRoot,asset)));
            jp::AppPaths::current().bundle=bundleRoot;
            ofSetDataPathRoot(legacyRoot);
            TransitionSR profileMixer;
            profileMixer.setType(TransitionSR::TYPE_MIX);
            profileMixer.renderStraightMix(&a,&b,.5f,result);
            check(profileMixer.shader.getShader(GL_FRAGMENT_SHADER)!=0,"existing profile loads complete internal transition program");
            const auto mixed=pixel(result);
            check(same(mixed,ofColor(112,110,35,145)),"existing profile transition produces the expected RGBA mixture");
            // Even an incomplete installation must reject a vertex-only program
            // and use the remaining legacy crossfade, rather than output black.
            jp::AppPaths::current().bundle=legacyRoot;profileMixer.reload();
            profileMixer.renderStraightMix(&a,&b,.5f,result);
            check(profileMixer.shader.getShader(GL_FRAGMENT_SHADER)!=0 &&
                same(pixel(result),ofColor(112,110,35,145)),"missing catalog uses a complete visible crossfade fallback");
            ofSetDataPathRoot(bundleRoot);jp::AppPaths::current().bundle=previousBundle;
        }
        TransitionSR mixer;
        for(int effect=0;effect<TransitionSR::TYPE_COUNT;++effect) {
            mixer.setType(effect);
            for(float progress:{0.f,.5f,1.f}) {
                check(mixer.renderStraightMix(&a,&b,progress,result),"compositor renders "+ofToString(effect));
                if(progress==0)check(same(pixel(result),pixel(a)),"exact A including alpha "+ofToString(effect));
                if(progress==1)check(same(pixel(result),pixel(b)),"exact B including alpha "+ofToString(effect));
                if(progress==.5f) {ofPixels pixels;result.readToPixels(pixels);ofSaveImage(pixels,folder+"effect-"+ofToString(effect)+".png");}
            }
        }
        check(mixer.shader.isLoaded(),"catalog shader linked");
        // Patterned compositions exercise palette-driven displacement and
        // real temporal memory, rather than only testing flat-color endpoints.
        {
            ofFbo colorA,colorB,canvas; colorA.allocate(320,180,GL_RGBA);
            colorB.allocate(320,180,GL_RGBA);canvas.allocate(320,180,GL_RGBA);
            auto paint=[&](ofFbo &target,bool cool) {
                target.begin();ofPushStyle();ofSetRectMode(OF_RECTMODE_CORNER);
                ofEnableBlendMode(OF_BLENDMODE_DISABLED);ofFill();ofClear(0,0,0,0);
                for(int y=0;y<180;y+=10)for(int x=0;x<320;x+=10) {
                    ofSetColor(cool?ofColor(10+x/3,35+y,230-x/2):ofColor(220-y/2,20+x/2,30+y/3));
                    ofDrawRectangle(x,y,10,10);
                }
                ofSetColor(cool?ofColor(100,255,185):ofColor(255,220,55));
                ofDrawCircle(cool?220:95,90,55);ofPopStyle();target.end();
            };
            paint(colorA,false);paint(colorB,true);
            for(int effect:{TransitionSR::TYPE_PALETTE_ECHO,TransitionSR::TYPE_PALETTE_MOSH,TransitionSR::TYPE_SPECTRAL_GLITCH}) {
                TransitionSR visual;visual.setType(effect);
                auto render=[&](TransitionSR &renderer,float p) {
                    check(renderer.renderStraightMix(&colorA,&colorB,p,canvas),"palette compositor renders");
                    glFinish();
                };
                for(int frame=0;frame<=60;++frame) {
                    render(visual,frame/60.f);
                    if(frame%15==0) {
                        ofPixels shot;canvas.readToPixels(shot);
                        ofSaveImage(shot,folder+"palette-"+ofToString(effect)+"-"+ofToString(frame)+".png");
                    }
                }
                render(visual,0.f);render(visual,.5f);
                paint(colorA,true);render(visual,.5f);ofPixels remembered;canvas.readToPixels(remembered);
                TransitionSR fresh;fresh.setType(effect);render(fresh,.5f);ofPixels clean;canvas.readToPixels(clean);
                size_t changed=0;for(size_t i=0;i<clean.size();++i)if(std::abs(int(clean[i])-remembered[i])>2)++changed;
                check(changed>100,"palette effect retains earlier frame "+ofToString(effect));
                render(visual,0.f);render(visual,.5f);ofPixels reset;canvas.readToPixels(reset);
                check(reset.size()==clean.size() && std::equal(reset.begin(),reset.end(),clean.begin()),"new transition discards earlier feedback "+ofToString(effect));
                paint(colorA,false);
            }
        }
        app.boxes.clear();app.boxes.setTransitionType(TransitionSR::TYPE_MIX);app.boxes.setTransitionDurationMs(1500);
        app.boxes.save(folder+"empty.xml");
        const string animated=folder+"moving.frag";
        const string source="#pragma include \"../../shaders/common.frag\"\nvoid main(){fragColor=vec4(.5+.5*sin(time*9.0),.2,.4,1.0);}\n";
        ofBufferToFile(animated,ofBuffer(source.data(),source.size()));
        auto *moving=dynamic_cast<JPbox_shader *>(app.boxes.addBox(animated,100,100));
        check(moving!=nullptr,"animated fixture");
        if(moving) {
            moving->setonoff(true);app.activerender=0;app.boxes.update();
            check(app.boxes.save(folder+"moving.xml"),"save animated fixture");
            auto *before=moving;
            check(app.boxes.load(folder+"empty.xml")==JPboxgroup::LoadResult::Success,"live outgoing into empty destination");
            app.boxes.update();const auto first=pixel(before->fbo);
            bool changed=false;
            for(int frame=0;frame<4;++frame) {ofSleepMillis(60);app.boxes.update();changed=changed||!same(first,pixel(before->fbo));}
            check(changed,"outgoing shader continues to animate");
        }
        app.boxes.clear();
        bool completed=false;JPboxgroup::LoadResult loadResult=JPboxgroup::LoadResult::ReadError;
        auto callback=[&](JPboxgroup::LoadResult value){completed=true;loadResult=value;};
        app.boxes.requestSessionLoad(folder+"moving.xml",callback);
        for(int i=0;i<2000&&!completed;++i){app.boxes.update();app.boxes.pollSessionLoad();ofSleepMillis(1);}
        check(completed&&loadResult==JPboxgroup::LoadResult::Success,"incremental preparation completes");
        const auto count=app.boxes.boxes.size();completed=false;
        app.boxes.requestSessionLoad(folder+"missing.xml",callback);
        for(int i=0;i<2000&&!completed;++i){app.boxes.pollSessionLoad();ofSleepMillis(1);}
        check(completed&&loadResult==JPboxgroup::LoadResult::ReadError&&app.boxes.boxes.size()==count,"failed candidate preserves scene");
        const string invalidShader=folder+"invalid.frag";
        const string invalidSource="#version 330\nthis is not valid GLSL;\n";
        ofBufferToFile(invalidShader,ofBuffer(invalidSource.data(),invalidSource.size()));
        ofXml invalidSession;invalidSession.load(folder+"moving.xml");
        invalidSession.getChild("box").getChild("directory").set(invalidShader);
        invalidSession.save(folder+"invalid.xml");completed=false;
        app.boxes.requestSessionLoad(folder+"invalid.xml",callback);
        for(int i=0;i<2000&&!completed;++i){app.boxes.update();app.boxes.pollSessionLoad();ofSleepMillis(1);}
        check(completed&&loadResult==JPboxgroup::LoadResult::AssetError&&app.boxes.boxes.size()==count,"failed shader compilation preserves scene");
        completed=false;app.boxes.requestSessionLoad(folder+"moving.xml",callback);app.boxes.clear();app.boxes.pollSessionLoad();
        check(!completed&&!app.boxes.sessionPreparing(),"Clear cancels candidate and completion");
        // Compatible morph emits temporary values, while XML retains defaults.
        const string morphFile=folder+"morph.frag", otherFile=folder+"other.frag";
        const string morphSource="#pragma include \"../../shaders/common.frag\"\nuniform float gain = .8;\nuniform bool enabled = true;\nvoid main(){fragColor=vec4(gain,enabled?1.0:0.0,0.0,1.0);}\n";
        ofBufferToFile(morphFile,ofBuffer(morphSource.data(),morphSource.size()));
        const string otherSource=morphSource+"\n// Different shader source\n";
        ofBufferToFile(otherFile,ofBuffer(otherSource.data(),otherSource.size()));
        auto *ma=app.boxes.addBox(morphFile,20,20),*mb=app.boxes.addBox(morphFile,120,20);
        if(ma && mb) {
            int gain=ma->parameters.indexOfName("gain"), enabled=ma->parameters.indexOfName("enabled");
            ma->parameters.setFloatValue(.2f,gain);ma->parameters.setFloatLerpValue(.2f,gain);
            mb->parameters.setFloatValue(.8f,gain);mb->parameters.setFloatLerpValue(.8f,gain);
            ma->parameters.setBoolValue(false,enabled);mb->parameters.setBoolValue(true,enabled);
            ma->setonoff(true);mb->setonoff(true);app.activerender=0;app.boxes.update();
            app.boxes.setTransitionType(TransitionSR::TYPE_MORPH);app.boxes.setTransitionDurationMs(100);
            app.boxes.requestSetActiveRender(1);app.boxes.update();
            check(mb->parameters.getJParameter(gain)->isMorphing(),"compatible shaders arm morph");
            check(std::abs(mb->parameters.getFloatValue(gain)-.2f)<.01f,"morph temporary emission");
            auto saved=app.boxes.snapshotXml();
            for(auto box:saved.getChildren("box")) if(box.getChild("nombre").getValue()==mb->name)
                for(auto param:box.getChild("parameters").getChildren("param")) {
                    if(param.getChild("name").getValue()=="gain")check(std::abs(param.getChild("value").getFloatValue()-.8f)<.001f,"save ignores morph overlay");
                    if(param.getChild("name").getValue()=="enabled")check(param.getChild("value").getBoolValue(),"save retains destination discrete value");
                }
            check(pixel(mb->fbo).g<3,"discrete value held during morph");
            ofSleepMillis(130);ofNoFill();app.boxes.update();ofFill();
            check(!mb->parameters.getJParameter(gain)->isMorphing()&&pixel(mb->fbo).g>250,"morph releases exact discrete destination");
            auto *different=app.boxes.addBox(otherFile,220,20);
            check(different && !app.boxes.transitionCompatible(ma,different),"same names in different shader rejected");
        } else check(false,"morph fixtures created");
        app.boxes.clear();
        const string feedbackFile=folder+"feedback.frag";
        const string feedbackSource="#pragma include \"../../shaders/common.frag\"\nvoid main(){fragColor=texture(feedback,gl_FragCoord.xy/resolution)*.5;}\n";
        ofBufferToFile(feedbackFile,ofBuffer(feedbackSource.data(),feedbackSource.size()));
        JPbox_shader feedback;feedback.setup(feedbackFile,"feedback");feedback.setonoff(true);feedback.fbo.allocate(80,48,GL_RGBA);
        check(feedback.seedTransitionFeedback(a),"explicit active feedback capability");
        feedback.update();check(std::abs(int(pixel(feedback.fbo).r)-110)<3,"feedback consumes outgoing seed");
        feedback.update();check(std::abs(int(pixel(feedback.fbo).r)-55)<3,"feedback subsequently consumes own output");
        feedback.setTransitionRenderScale(.5f);check(feedback.fbo.getWidth()==40&&feedback.fbo.getHeight()==24,"actual node render reduced");
        feedback.setTransitionRenderScale(1.f);check(feedback.fbo.getWidth()==80&&feedback.fbo.getHeight()==48,"native size restored");
        check(std::abs(int(pixel(feedback.fbo).r)-55)<3,"resizing preserves rendered feedback");feedback.clear();

        // Nested feedback capability and a return to A while A -> B is running.
        {
            TransitionSR::preferences().effect=jp_transition::Feedback;
            TransitionSR::preferences().duration=1.5;
            JPbox_preset group;
            group.JPbox::setup("", "transition-group");group.setonoff(true);group.activeRender=0;
            group.fbo.allocate(80,48,GL_RGBA);
            auto *sourceNode=new JPbox_shader;
            sourceNode->setup(morphFile,"source");sourceNode->setonoff(true);sourceNode->fbo.allocate(80,48,GL_RGBA);
            auto *nested=new JPbox_preset;
            nested->JPbox::setup("", "nested");nested->setonoff(true);nested->activeRender=0;nested->fbo.allocate(80,48,GL_RGBA);
            auto *feedbackNode=new JPbox_shader;
            feedbackNode->setup(feedbackFile,"nested-feedback");feedbackNode->setonoff(true);feedbackNode->fbo.allocate(80,48,GL_RGBA);
            nested->boxes.push_back(feedbackNode);group.boxes={sourceNode,nested};
            group.update();const int outgoingRed=pixel(sourceNode->fbo).r;
            group.activeRender=1;group.update();
            check(group.activeRenderTransition.state().effect()==jp_transition::Feedback,"nested group declares feedback capability");
            check(std::abs(int(pixel(feedbackNode->fbo).r)-outgoingRed/2)<3,"nested feedback receives outgoing frame once");
            group.activeRender=0;group.update();
            check(group.activeRenderTransitionTarget==0 && group.activeTransitionSnapshot.isAllocated(),"group interruption returning to A captures visible mixture");
            group.clear();
            TransitionSR::preferences().effect=jp_transition::Mix;
        }

        // Make visual captures of the real settings panel, without a live show.
        const int oldLanguage=app.language;const float oldScroll=app.settingsScroll;
        const bool oldExpanded=app.transitionSettingsExpanded;
        const int oldFamily=app.transitionFamily;
        app.transitionSettingsExpanded=true;app.transitionFamily=0;
        app.boxes.setTransitionType(TransitionSR::TYPE_PALETTE_ECHO);
        for(int lang:{0,1}) {
            app.language=lang;app.updateTransitionPreview();
            auto layout=app.getSettingsLayout();app.settingsScroll+=layout.transitionDurationSlider.y-70;
            ofFbo shot;shot.allocate(ofGetWidth(),ofGetHeight(),GL_RGBA);shot.begin();ofClear(12,16,20,255);
            app.drawTransitionSettings(app.getSettingsLayout());shot.end();ofPixels pixels;shot.readToPixels(pixels);
            ofSaveImage(pixels,folder+(lang?"settings-es.png":"settings-en.png"));
        }
        app.language=oldLanguage;app.settingsScroll=oldScroll;
        app.transitionSettingsExpanded=oldExpanded;app.transitionFamily=oldFamily;
        app.boxes.setTransitionType(oldType);app.boxes.setTransitionDurationMs(oldDuration);TransitionSR::preferences()=original;
        ofLogNotice("transition-catalog")<<"passed="<<passed;return passed;
    }

    bool checkSessionFade(ofApp& app) {
        bool passed = true;
        auto check = [&](bool ok, const char* label) {
            if (!ok) ofLogError("session-fade") << label;
            passed = ok && passed;
        };
        app.clearFieldFocus(); app.pantallaActiva = app.NODOS;
        app.boxes.clear();
        const int oldW = jp_constants::renderWidth, oldH = jp_constants::renderHeight;
        jp_constants::renderWidth = 64; jp_constants::renderHeight = 64;
        const auto oldConfig = TransitionSR::preferences();
        const int oldType = app.boxes.getTransitionType();
        const float oldDuration = app.boxes.getTransitionDurationMs();
        TransitionSR::preferences() = jp_transition::Config();
        app.boxes.setTransitionType(TransitionSR::TYPE_MIX);
        app.boxes.setTransitionDurationMs(240.f);
        const auto folder = ofToDataPath("uishots/session-fade/", true);
        ofDirectory::createDirectory(folder, true, true);
        auto colorNode = [&](ofColor color) {
            auto* node = app.boxes.addBox("shaders/generative/solidcolor.frag", 100, 100);
            if (!node) return node;
            node->setonoff(true);
            int channel = 0;
            for (const auto& name : {"r", "g", "b"}) {
                const int index = node->parameters.indexOfName(name);
                if (index >= 0) {
                    node->parameters.setFloatValue(color[channel] / 255.f, index);
                    node->parameters.setFloatLerpValue(color[channel] / 255.f, index);
                }
                ++channel;
            }
            return node;
        };
        auto pixel = [&]() {
            ofPixels pixels;
            auto* output = app.boxes.getActiverender();
            if (!output || !output->isAllocated()) return ofColor(0, 0, 0, 0);
            output->readToPixels(pixels);
            return pixels.getColor(pixels.getWidth()/2, pixels.getHeight()/2);
        };
        auto same = [](ofColor a, ofColor b) {
            return std::abs(int(a.r)-b.r)<5 && std::abs(int(a.g)-b.g)<5 &&
                std::abs(int(a.b)-b.b)<5 && std::abs(int(a.a)-b.a)<5;
        };
        TransitionSR::preferences().quality=jp_transition::Quality::Capture;
        // Exercise the node compositor itself, not just each node's framebuffer.
        colorNode(ofColor::red);colorNode(ofColor::blue);app.activerender=0;
        app.boxes.update();app.boxes.update();
        ofEnableNormalizedTexCoords();app.draw();
        app.boxes.requestSetActiveRender(1);app.boxes.update();
        check(same(pixel(),ofColor::red),"node transition starts with visible red source");
        app.draw();ofSleepMillis(100);app.boxes.update();
        const auto nodeMix=pixel();
        ofLogNotice("session-fade")<<"node midpoint="<<nodeMix;
        check(nodeMix.r>20&&nodeMix.b>20,"node transition has visible midpoint");
        ofSleepMillis(270);app.boxes.update();
        check(same(pixel(),ofColor::blue),"node transition ends at blue");
        app.boxes.clear();
        check(app.boxes.save(folder + "empty.xml"), "save empty fixture");
        check(colorNode(ofColor::blue) != nullptr, "green background fixture");
        auto* greenOverlay = colorNode(ofColor::green);
        check(greenOverlay != nullptr, "green FINAL fixture");
        if (greenOverlay) app.boxes.addFinalLayerForBox(greenOverlay);
        app.activerender = 0;
        check(app.boxes.save(folder + "green.xml"), "save green fixture");
        app.boxes.clear();
        check(colorNode(ofColor::blue) != nullptr, "blue fixture");
        app.activerender = 0;
        check(app.boxes.save(folder + "blue.xml"), "save blue fixture");
        // The outgoing red comes from FINAL, not the active blue node.
        auto* overlay = colorNode(ofColor::red);
        check(overlay != nullptr, "FINAL fixture");
        if (overlay) app.boxes.addFinalLayerForBox(overlay);
        app.boxes.update(); app.boxes.update();
        check(same(pixel(), ofColor::red), "outgoing FINAL is red");
        check(app.boxes.load(folder + "green.xml") == JPboxgroup::LoadResult::Success, "load green");
        check(same(pixel(), ofColor::red), "snapshot survives graph replacement including FINAL");
        // Loading time is excluded, even if the first update is delayed.
        ofSleepMillis(270); app.boxes.update();
        check(same(pixel(), ofColor::red), "first incoming frame starts at outgoing endpoint");
        ofSleepMillis(100); app.boxes.update();
        const auto mixed = pixel();
        check(mixed.r > 20 && mixed.g > 20 && mixed.b < 5, "midpoint mixes red and green");
        check(app.boxes.getActiveTexture() == &app.boxes.getActiverender()->getTexture(), "texture export shares fade output");
        check(app.boxes.load(folder + "missing.xml") == JPboxgroup::LoadResult::ReadError, "failed read rejected");
        check(same(pixel(), mixed), "failed read preserves visible fade");
        check(app.boxes.load(folder + "blue.xml") == JPboxgroup::LoadResult::Success, "interrupt with blue");
        check(same(pixel(), mixed), "interruption captures visible mixture");
        app.boxes.update();
        check(same(pixel(), mixed), "interrupted fade starts without a jump");
        ofSleepMillis(270); app.boxes.update();
        check(same(pixel(), ofColor::blue), "long frame completes at destination");
        check(app.boxes.load(folder + "empty.xml") == JPboxgroup::LoadResult::Success, "empty load");
        app.boxes.update();
        check(same(pixel(), ofColor::blue), "empty scene preserves outgoing frame initially");
        ofFbo output; output.allocate(32, 32, GL_RGBA); output.begin(); ofClear(0,0,0,0);
        check(app.boxes.drawLiveOutputSource(true, "", 32, 32, ofRectangle(0.25,0.25,0.5,0.5), 0),
            "cropped main output handles empty destination");
        output.end();
        ofPixels cropped; output.readToPixels(cropped);
        check(same(cropped.getColor(16, 16), ofColor::blue), "cropped output displays fade pixels");
        ofSleepMillis(270); app.boxes.update();
        check(app.boxes.getActiverender() == nullptr, "empty fade releases output");
        app.boxes.clear();
        app.boxes.setTransitionDurationMs(oldDuration);
        app.boxes.setTransitionType(oldType);
        TransitionSR::preferences() = oldConfig;
        jp_constants::renderWidth = oldW; jp_constants::renderHeight = oldH;
        ofLogNotice("session-fade") << "passed=" << passed;
        return passed;
    }

    // Native graphics tests run inside setup(), before the application's event
    // loop. Pump the same cooperative work queue rather than restoring the old
    // synchronous CUE path just for tests.
    bool startCueAndWait(JPboxgroup &boxes, int index) {
        if (!boxes.setCueBoxByIndex(index)) return false;
        for (int step = 0; step < 10000 && boxes.isCuePreparing(); ++step) {
            boxes.advanceCueWork();
            if (boxes.isCuePreparing()) ofSleepMillis(1);
        }
        return !boxes.isCuePreparing() && boxes.getCuePreviewBox() != nullptr;
    }

    bool finishCueWork(JPboxgroup &boxes) {
        for (int step=0;step<10000 && boxes.isCuePreparing();++step) {
            boxes.advanceCueWork();
            if (boxes.isCuePreparing()) ofSleepMillis(1);
        }
        return !boxes.isCuePreparing() && boxes.getCuePreviewBox()!=nullptr;
    }

    bool checkCueMedia(ofApp& app) {
        bool passed=true;
        const auto previousTransitions=TransitionSR::preferences();
        TransitionSR::preferences().quality=jp_transition::Quality::Full;
        auto check=[&](bool ok,const char* label){if(!ok)ofLogError("cue-media")<<label;passed=ok&&passed;};
        app.clearFieldFocus();app.pantallaActiva=app.NODOS;app.boxes.clear();
        const auto folder=ofToDataPath("uishots/cue-media/",true);
        ofDirectory::createDirectory(folder,true,true);
        const string imagePath=folder+"red.png",groupPath=folder+"image-group.xml";
        ofPixels source;source.allocate(8,8,OF_PIXELS_RGBA);source.setColor(ofColor::red);
        if(!ofSaveImage(source,imagePath))return false;
        auto settle=[&](JPbox_image* image){
            if(!image)return false;
            for(int i=0;i<1000&&!image->mediaReady();++i){image->update();ofSleepMillis(1);}
            image->update();return image->mediaReady();
        };
        auto redAt=[](JPbox* box,float x){
            if(!box||!box->fbo.isAllocated())return false;
            ofPixels pixels;box->fbo.readToPixels(pixels);
            const auto c=pixels.getColor(int(pixels.getWidth()*x),pixels.getHeight()/2);
            return c.r>200&&c.g<30&&c.b<30&&c.a>200;
        };
        auto setZoom=[&]{
            auto* box=app.boxes.getInspectorBox();if(!box)return false;
            const auto order=app.boxes.getBindableParameterOrder(box);
            for(int slot=0;slot<int(order.size());++slot){
                auto* p=box->parameters.getJParameter(order[slot]);
                if(p->name=="scale ratio")return app.boxes.setOpenBoxParameterAtIndex(slot,(0.5f-p->effectiveMin())/(p->effectiveMax()-p->effectiveMin()));
            }
            return false;
        };
        if(!app.boxes.addBox(imagePath,100,100))return false;
        auto* live=dynamic_cast<JPbox_image*>(app.boxes.boxes[0]);
        if(live)live->media.fitMode=JPMediaFitMode::Stretch;
        check(settle(live),"image fixture decodes");
        check(app.boxes.save(groupPath),"save image group fixture");
        app.boxes.selectOpenBoxByIndex(0);
        check(app.boxes.setCueBoxByIndex(0),"request asynchronous cue");
        check(app.boxes.isCuePreparing() && !app.boxes.getInspectorBox() &&
            !app.boxes.getCuePreviewBox(),"pending cue cannot expose live editing or a partial frame");
        check(!app.boxes.applyCue(),"pending cue cannot apply");
        app.boxes.clearCue(); app.boxes.advanceCueWork();
        check(!app.boxes.hasCue(),"cancelled preparation cannot publish later");
        check(app.boxes.setCueBoxByIndex(0),"request cue before source mutation");
        const auto sourceName = live->name;
        live->name += "-changed";
        app.boxes.advanceCueWork();
        check(!app.boxes.isCuePreparing() && !app.boxes.cuePreparationError().empty() &&
            !app.boxes.getInspectorBox(),"source mutation cancels pending snapshot safely");
        app.boxes.clearCue(); live->name = sourceName;
        check(startCueAndWait(app.boxes,0),"start image cue");
        auto* draft=dynamic_cast<JPbox_image*>(app.boxes.getInspectorBox());
        check(draft&&draft!=live,"image cue has an independent image renderer");
        if(draft){
            check(settle(draft),"draft image decodes");
            check(setZoom(),"edit image zoom through inspector");
            app.boxes.update();
            check(redAt(app.boxes.getCuePreviewBox(),0.5f)&&!redAt(app.boxes.getCuePreviewBox(),0.1f),"CUE pixels reflect staged image zoom");
            check(redAt(live,0.1f)&&near(live->parameters.getFloatValue(5),1.f),"staging leaves live image unchanged");
            app.boxes.clearCue();
            check(near(live->parameters.getFloatValue(5),1.f),"cancel leaves live parameters unchanged");
            startCueAndWait(app.boxes,0);check(setZoom(),"edit image zoom through inspector");
            check(app.boxes.applyCue(),"request image cue apply");
            check(app.boxes.isCuePreparing() && !app.boxes.getInspectorBox() &&
                !app.boxes.requestCueApply() && near(live->parameters.getFloatValue(5),1.f),
                "apply prepares without publishing edits or accepting a duplicate request");
            app.boxes.clearCue(); app.boxes.advanceCueWork();
            check(near(live->parameters.getFloatValue(5),1.f) && !app.boxes.hasCue(),
                "cancel pending apply leaves live values unchanged");
            check(startCueAndWait(app.boxes,0) && setZoom(),"stage image after cancelled apply");
            check(app.boxes.applyCue() && finishCueWork(app.boxes),"apply finishes and rebuilds CUE progressively");
            app.boxes.update();
            ofLogNotice("cue-media")<<"applied zoom="<<live->parameters.getFloatValue(5)<<" edgeRed="<<redAt(live,0.1f)<<" render="<<live->shouldRenderThisFrame();
            check(near(live->parameters.getFloatValue(5),0.5f)&&!redAt(live,0.1f),"apply transfers image zoom to live pixels");
        }
        for (int cycle = 0; cycle < 30; ++cycle) {
            check(startCueAndWait(app.boxes,0),"repeat cue preparation");
            app.boxes.clearCue();
        }
        for (int step = 0; step < 1000 && app.boxes.cueRetiredNodeCount(); ++step) app.boxes.advanceCueWork();
        check(app.boxes.cueRetiredNodeCount() == 0,"repeated cue close releases all retired nodes");
        app.boxes.clear();
        if(!app.boxes.addBox(groupPath,100,100))return false;
        auto* group=dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]);
        if(!group||group->boxes.empty())return false;
        check(settle(dynamic_cast<JPbox_image*>(group->boxes[0])),"group image decodes");group->update();
        // A group draft must represent the current graph even if its saved XML
        // is gone. The image child also receives a deliberately unsaved name.
        group->boxes[0]->name = "unsaved-image-child";
        std::filesystem::remove(groupPath);
        app.boxes.selectOpenBoxByIndex(0);startCueAndWait(app.boxes,0);
        auto* draftGroup=dynamic_cast<JPbox_preset*>(app.boxes.getInspectorBox());
        check(draftGroup&&!draftGroup->boxes.empty(),"group cue has a draft tree");
        check(draftGroup && !draftGroup->boxes.empty() &&
            draftGroup->boxes[0]->name == "unsaved-image-child", "group draft clones unsaved memory without reading XML");
        if(draftGroup&&!draftGroup->boxes.empty()){
            auto* child=dynamic_cast<JPbox_image*>(draftGroup->boxes[0]);check(settle(child),"group draft image decodes");
            check(app.boxes.navigateToChildPreset(0),"enter group during cue");app.boxes.groupInspectorIndex=0;app.boxes.setControllers();
            check(setZoom(),"edit group image through inspector");app.boxes.navigateToBreadcrumbLevel(0);app.boxes.update();
            check(redAt(app.boxes.getCuePreviewBox(),0.5f)&&!redAt(app.boxes.getCuePreviewBox(),0.1f),"group CUE renders staged image transform");
            check(redAt(group,0.1f),"group live output is unchanged");
        }
        app.boxes.clearCue();
        // A never-saved outer group contains the now-unsaved inner group.
        // Preparation must walk both levels from memory, one descendant at a time.
        auto *outer = new JPbox_preset();
        outer->setupCueClone(*group,"unsaved-outer");
        outer->dir = folder + "never-saved-outer.xml";
        outer->boxes.push_back(group);
        outer->activeRender = 0;
        outer->setonoff(true);
        app.boxes.boxes[0] = outer;
        outer->update();
        // Returning to MAIN intentionally clears the inspector selection.
        // Select the new root explicitly before asserting its draft inspector.
        check(app.boxes.selectOpenBoxByIndex(0),"select nested group fixture");
        check(startCueAndWait(app.boxes,0),"prepare nested unsaved group");
        auto *outerDraft = dynamic_cast<JPbox_preset *>(app.boxes.getInspectorBox());
        auto *innerDraft = outerDraft && !outerDraft->boxes.empty() ?
            dynamic_cast<JPbox_preset *>(outerDraft->boxes[0]) : nullptr;
        check(innerDraft && innerDraft != group && !innerDraft->boxes.empty() &&
            innerDraft->boxes[0]->name == "unsaved-image-child",
            "nested descendants clone current memory with independent ownership");
        if (innerDraft && !innerDraft->boxes.empty()) {
            check(app.boxes.navigateToChildPreset(0) && app.boxes.navigateToChildPreset(0),
                "enter nested image for apply");
            app.boxes.groupInspectorIndex=0; app.boxes.setControllers();
            check(setZoom(),"stage nested image zoom");
            app.boxes.navigateToBreadcrumbLevel(0);
            app.boxes.selectOpenBoxByIndex(0);
            check(app.boxes.applyCue() && finishCueWork(app.boxes),
                "apply clones unsaved nested outgoing scene without XML reload");
            check(near(group->boxes[0]->parameters.getFloatValue(5),.5f),
                "apply publishes nested staged parameters");
        }
        app.boxes.clearCue();
        check(app.boxes.cueRetiredNodeCount() >= 3,"nested retirement detaches every descendant");
        for (int step=0;step<1000 && app.boxes.cueRetiredNodeCount();++step) app.boxes.advanceCueWork();
        check(app.boxes.cueRetiredNodeCount()==0,"nested retirement drains incrementally");
        app.boxes.clear();
        if(!app.boxes.addBox("cam",100,100))return false;
        auto* camera=dynamic_cast<JPbox_cam*>(app.boxes.boxes[0]);
        if(!camera)return false;
        camera->update();const auto liveSources=JPbox_cam::openCameraSources();
        app.boxes.selectOpenBoxByIndex(0);startCueAndWait(app.boxes,0);
        auto* cameraDraft=dynamic_cast<JPbox_cam*>(app.boxes.getInspectorBox());
        check(cameraDraft&&cameraDraft!=camera,"camera cue uses its own camera renderer");
        if(cameraDraft){
            check(setZoom(),"edit camera zoom through inspector");app.boxes.update();
            check(near(cameraDraft->parameters.getFloatValue(cameraDraft->scaleRatioIndex),0.5f)&&near(camera->parameters.getFloatValue(camera->scaleRatioIndex),1.f),"camera zoom remains staged");
            const auto draftSources=JPbox_cam::openCameraSources();
            check(draftSources.size()==liveSources.size(),"camera draft does not open another capture source");
            for(const auto& source:liveSources){
                auto it=std::find_if(draftSources.begin(),draftSources.end(),[&](const auto& item){return item.first==source.first;});
                check(it!=draftSources.end()&&it->second>source.second,"camera draft shares the live device");
            }
        }
        app.boxes.clearCue();
        const auto closedSources = JPbox_cam::openCameraSources();
        for (const auto &source : liveSources) {
            auto it = std::find_if(closedSources.begin(), closedSources.end(), [&](const auto &item){return item.first == source.first;});
            check(it != closedSources.end() && it->second == source.second,
                "closing cue immediately releases its shared camera participation");
        }
        app.boxes.clear();
        for (int step = 0; step < 1000 && app.boxes.cueRetiredNodeCount(); ++step) app.boxes.advanceCueWork();
        check(app.boxes.cueRetiredNodeCount() == 0,"close during capture drains retired resources");
        // Linked programs can be shared, render targets and ping-pong history
        // cannot. Delete the on-disk sources after loading to prove CUE does not
        // compile/re-read the program or its multipass sidecar on entry.
        const string mainPath=folder+"cue-pass.frag", passPath=folder+"_cue-buffer.frag";
        const string sidecarPath=folder+"cue-pass.passes.json";
        const string mainSource="#version 150\nuniform float amount=0.2;\nuniform sampler2D iChannel0;\nout vec4 color;void main(){color=texture(iChannel0,vec2(0.5));}";
        const string passSource="#version 150\nuniform float amount=0.2;\nout vec4 color;void main(){color=vec4(amount,0.0,0.0,1.0);}";
        const string sidecar=R"({"version":1,"buffers":[{"file":"_cue-buffer.frag","iterations":1,"channels":{}}],"main":{"channels":{"iChannel0":0}}})";
        check(ofBufferToFile(mainPath,ofBuffer(mainSource.data(),mainSource.size())),"write multipass main");
        check(ofBufferToFile(passPath,ofBuffer(passSource.data(),passSource.size())),"write multipass buffer");
        check(ofBufferToFile(sidecarPath,ofBuffer(sidecar.data(),sidecar.size())),"write multipass sidecar");
        auto *shader=dynamic_cast<JPbox_shader *>(app.boxes.addBox(mainPath,100,100));
        if(shader){
            shader->setonoff(true);shader->update();app.boxes.selectOpenBoxByIndex(0);
            check(shader->shader.isLoaded() && shader->passPrograms.size()==1,"multipass fixture is linked");
            std::filesystem::remove(mainPath);std::filesystem::remove(passPath);std::filesystem::remove(sidecarPath);
            check(startCueAndWait(app.boxes,0),"prepare linked multipass without source files");
            auto *copy=dynamic_cast<JPbox_shader *>(app.boxes.getInspectorBox());
            check(copy && copy!=shader && copy->shader.getProgram()==shader->shader.getProgram(),"CUE shares linked main program");
            if(copy && copy->passPrograms.size()==1 && shader->passPrograms.size()==1){
                check(copy->passPrograms[0].getProgram()==shader->passPrograms[0].getProgram(),"CUE shares linked buffer program");
                check(copy->fbo.getId()!=shader->fbo.getId() && copy->passFbos[0][0].getId()!=shader->passFbos[0][0].getId() &&
                    copy->passFbos[0][1].getId()!=shader->passFbos[0][1].getId(),"CUE owns independent main and ping-pong FBOs");
                const int parameter=copy->parameters.indexOfName("amount");
                if(parameter>=0){copy->parameters.setFloatValue(.7f,parameter);copy->parameters.setFloatLerpValue(.7f,parameter);}
                app.boxes.update();
                auto redValue=[](JPbox *box){ofPixels pixels;box->fbo.readToPixels(pixels);return pixels.getColor(pixels.getWidth()/2,pixels.getHeight()/2).r;};
                check(std::abs(int(redValue(shader))-51)<=3 && std::abs(int(redValue(copy))-179)<=3,
                    "shared programs do not mix live and staged uniforms or buffer pixels");
                app.boxes.clearCue();
                for(int step=0;step<1000 && app.boxes.cueRetiredNodeCount();++step)app.boxes.advanceCueWork();
                shader->update();
                check(shader->shader.isLoaded() && std::abs(int(redValue(shader))-51)<=3,"retiring CUE preserves live linked programs");
                check(startCueAndWait(app.boxes,0),"reopen multipass for apply");
                auto *applied=app.boxes.getInspectorBox();
                if (applied && parameter>=0) {
                    const auto order=app.boxes.getBindableParameterOrder(applied);
                    const auto it=std::find(order.begin(),order.end(),parameter);
                    check(it!=order.end() && app.boxes.setOpenBoxParameterAtIndex(int(it-order.begin()),.6f),
                        "stage multipass amount for apply");
                    check(app.boxes.applyCue() && finishCueWork(app.boxes),"apply reuses linked multipass without shader files");
                    app.boxes.update();
                    check(std::abs(int(redValue(shader))-153)<=3,"applied multipass pixels reach live output");
                }
            }
        } else check(false,"create multipass fixture");
        app.boxes.clear();
        for(int step=0;step<1000 && app.boxes.cueRetiredNodeCount();++step)app.boxes.advanceCueWork();
        TransitionSR::preferences()=previousTransitions;
        ofLogNotice("cue-media")<<"passed="<<passed;return passed;
    }

}

bool jp_persistence_test::run(ofApp &app)
{
	const char *testMode = std::getenv("GUIPPER_PERSISTENCE_TEST");
#ifdef NDI
    if (testMode && string(testMode) == "ndi_loopback") {
        const char *source = std::getenv("GUIPPER_NDI_TEST_SOURCE");
        const char *reply = std::getenv("GUIPPER_NDI_TEST_REPLY");
        if (!source || !reply) return false;
        jp_constants::renderWidth = 640; jp_constants::renderHeight = 360;
        app.ndiSender.SetReadback(); app.ndiSender.SetAsync();
        if (!app.ndiSender.CreateSender(source, 640, 360)) return false;
        app.boxes.clear();
        auto *receiverBox = dynamic_cast<JPbox_ndi *>(app.boxes.addBox("ndiReceiver", 240, 250));
        if (!receiverBox) return false;
        auto &receiver = *receiverBox;
        receiver.setonoff(true);
        ofFbo pattern;
        int frames = 0, goodColors = 0, dark = 0, light = 0, resizedFrames = 0;
        int64_t previousTimestamp = 0;
        bool selected = false;
        const double start = ofGetElapsedTimef();
        double connectedAt = 0;
        while (ofGetElapsedTimef() - start < 15) {
            if (!selected) {
                receiver.refreshSources();
                const int count = receiver.availableSources().size();
                for (int i = 0; i < count; ++i) {
                    const string name = receiver.availableSources()[i];
                    if (name.find("(" + string(reply) + ")") == string::npos) continue;
                    receiver.layoutInspector(10, 10, 410);
                    receiver.clickInspector(20, 40, OF_MOUSE_BUTTON_LEFT);
                    for (int row = 0; row <= i; ++row) receiver.keyInspector(OF_KEY_DOWN);
                    receiver.keyInspector(OF_KEY_RETURN);
                    selected = receiver.selectedSource() == name;
                    break;
                }
            }
            const double elapsed = connectedAt > 0 ? ofGetElapsedTimef() - connectedAt : 0;
            const int width = elapsed >= 2 ? 320 : 640;
            const int height = width * 9 / 16;
            if (!pattern.isAllocated() || pattern.getWidth() != width) pattern.allocate(width, height, GL_RGBA);
            pattern.begin();
            ofPushStyle(); ofSetRectMode(OF_RECTMODE_CORNER); ofDisableAlphaBlending();
            ofClear(0, 0, 0, 255);
            ofSetColor(ofColor::red); ofDrawRectangle(0, 0, width / 2, height / 2);
            ofSetColor(ofColor::green); ofDrawRectangle(width / 2, 0, width / 2, height / 2);
            ofSetColor(ofColor::blue); ofDrawRectangle(0, height / 2, width / 2, height / 2);
            ofSetColor(int(ofGetElapsedTimef() * 4) % 2 ? 255 : 0);
            ofDrawRectangle(width / 2, height / 2, width / 2, height / 2);
            ofPopStyle(); pattern.end();
            app.sendNDIOutput(pattern);
            if (selected) {
                receiver.setRenderThisFrame(true);
                receiver.update();
                const auto timestamp = receiver.ndiReceiver.GetVideoTimestamp();
                if (timestamp > 0 && timestamp != previousTimestamp && receiver.myTexture.getWidth() == 640) {
                    previousTimestamp = timestamp;
                    if (connectedAt == 0) connectedAt = ofGetElapsedTimef();
                    ++frames;
                    ofPixels pixels; receiver.fbo.readToPixels(pixels);
                    const auto a = pixels.getColor(160, 90), b = pixels.getColor(480, 90);
                    const auto c = pixels.getColor(160, 270), d = pixels.getColor(480, 270);
                    if (a.r > 200 && a.g < 50 && a.b < 50 && b.g > 200 && b.r < 50 && b.b < 50 &&
                        c.b > 200 && c.r < 50 && c.g < 50) ++goodColors;
                    if (d.r < 50 && d.g < 50 && d.b < 50) ++dark;
                    if (d.r > 200 && d.g > 200 && d.b > 200) ++light;
                    if (width == 320) ++resizedFrames;
                }
            }
            if (elapsed >= 4) break;
            ofSleepMillis(16);
        }
        const string selectedName = receiver.selectedSource();
        ofXml state; receiver.saveCustomState(state);
        bool selectionPassed = selected && receiver.bInitialized && state.getChild("ndi_source").getValue() == selectedName;
        receiver.selectSource(""); receiver.loadCustomState(state);
        selectionPassed &= receiver.selectedSource() == selectedName;
        receiver.selectSource("");
        ofXml unselected; receiver.saveCustomState(unselected); receiver.loadCustomState(unselected); receiver.update();
        selectionPassed &= receiver.selectedSource().empty() && !receiver.bInitialized;
        ofXml legacy; receiver.parameters.setFloatValue(1.f, 5); receiver.loadCustomState(legacy); receiver.update();
        selectionPassed &= !receiver.availableSources().empty() && receiver.selectedSource() == receiver.availableSources().back();
        receiver.loadCustomState(state);
        // Keep the old parameter slot so legacy XML values still load in order.
        selectionPassed &= receiver.parameters.getName(5) == "reciever" && receiver.parameters.getSize() == 7;
        app.boxes.openguinumber = 0; app.boxes.setControllers();
        selectionPassed &= app.boxes.controllers[5]->width == 0;
        receiver.layoutInspector(10, 10, 410);
        receiver.clickInspector(20, 40, OF_MOUSE_BUTTON_RIGHT);
        const auto &sources = receiver.availableSources();
        const int selectedIndex = int(std::find(sources.begin(), sources.end(), selectedName) - sources.begin());
        selectionPassed &= !sources.empty() && receiver.selectedSource() == sources[(selectedIndex + sources.size() - 1) % sources.size()];
        receiver.selectSource(selectedName);
        receiver.clickInspector(20, 40, OF_MOUSE_BUTTON_LEFT);
        receiver.keyInspector(OF_KEY_ESC);
        selectionPassed &= !receiver.sourceSelectorOpen() && receiver.selectedSource() == selectedName;
        // A named but unavailable source must wait, never choose another one.
        receiver.selectSource("Guipper missing source for test"); receiver.update();
        selectionPassed &= !receiver.bInitialized && receiver.selectedSource() == "Guipper missing source for test";
        receiver.selectSource(selectedName);
        if (const char *shot = std::getenv("GUIPPER_NDI_TEST_SHOT")) {
            receiver.clickInspector(20, 40, OF_MOUSE_BUTTON_LEFT);
            app.boxes.setControllers();
            // The inspector's scissor is defined in window coordinates.
            // Draw to the window back buffer, as in the UI screenshot harness.
            jp_gl::resetWindowDrawState(ofGetWidth(), ofGetHeight());
            ofClear(18,22,26,255); app.boxes.draw(true);
            ofImage image; image.grabScreen(0,0,ofGetWidth(),ofGetHeight()); image.save(shot);
            receiver.closeSourceSelector();
        }
        app.ndiSender.ReleaseSender();
        const bool passed = selectionPassed && frames >= 30 && goodColors >= frames - 3 && dark > 3 && light > 3 && resizedFrames > 10;
        ofLogNotice("ndi-test") << "frames=" << frames << " colors=" << goodColors << " dark=" << dark
            << " light=" << light << " resized=" << resizedFrames << " selector=" << selectionPassed << " passed=" << passed;
        app.boxes.clear();
        return passed;
    }
#endif
    if (testMode && string(testMode) == "viewport") {
        bool passed = true;
        auto check = [&](bool ok, const char *label) {
            if (!ok) ofLogError("viewport-test") << label;
            passed = passed && ok;
        };
        auto &graph = app.boxes;
        graph.clear();
        jp_constants::renderWidth = 64; jp_constants::renderHeight = 64;
        auto *node = graph.addBox("paint", 10000, -5000);
        if (!node) return false;
        const ofRectangle area(24, 110, 900, 580);
        auto legacy = graph.snapshotXml();
        legacy.removeChild("viewportZoom");
        legacy.removeChild("viewportPanX");
        legacy.removeChild("viewportPanY");
        const string path = ofToDataPath("viewport-test.xml", true);
        check(legacy.save(path), "write legacy fixture");
        graph.viewportZoom = 2.f; graph.viewportPan.set(-90000, 80000);
        check(graph.load(path) == JPboxgroup::LoadResult::Success, "load legacy graph");
        check(near(graph.viewportZoom, 1.f) && graph.viewportPan == ofVec2f(0, 0), "load resets previous graph view");
        check(graph.ensureBoxesVisible(area), "offscreen legacy graph is framed");
        check(area.inside(graph.canvasToScreen(ofVec2f(10000, -5000))), "loaded box is visible");
        check(graph.boxes[0]->x == 10000 && graph.boxes[0]->y == -5000, "framing never moves boxes");
        const float zoom = graph.viewportZoom;
        const ofVec2f pan = graph.viewportPan;
        check(!graph.ensureBoxesVisible(area) && graph.viewportPan == pan && near(graph.viewportZoom, zoom), "usable view stays unchanged");
        check(graph.save(path), "save viewport");
        graph.viewportPan.set(0, 0);
        check(graph.load(path) == JPboxgroup::LoadResult::Success, "reload viewport");
        check(near(graph.viewportZoom, zoom) && graph.viewportPan.distance(pan) < .01f, "viewport roundtrip");

        auto *group = graph.addBox(path, 400, 300);
        check(group && graph.navigateToChildPreset(0), "enter group");
        graph.viewportZoom = .5f; graph.viewportPan.set(800, 700);
        auto inGroup = graph.snapshotXml();
        check(near(inGroup.getChild("viewportZoom").getFloatValue(), zoom) &&
            near(inGroup.getChild("viewportPanX").getFloatValue(), pan.x) &&
            near(inGroup.getChild("viewportPanY").getFloatValue(), pan.y), "group view never overwrites MAIN viewport");
        check(graph.navigateToBreadcrumbLevel(0) && graph.viewportPan.distance(pan) < .01f, "MAIN view restored after group");

        graph.boxes[0]->setPos(1000000, 1000000);
        graph.viewportPan.set(-800000, -800000);
        check(graph.ensureBoxesVisible(area), "scattered graph is reframed");
        check(area.inside(graph.canvasToScreen(ofVec2f(graph.boxes[0]->x, graph.boxes[0]->y))), "minimum zoom still shows output box");
        graph.clear();
        check(!graph.ensureBoxesVisible(area), "empty graph stays empty");
        check(graph.tabZooms.empty() && graph.tabPans.empty(), "new graph discards old tab views");
        ofLogNotice("viewport-test") << (passed ? "PASS" : "FAIL");
        return passed;
    }
    if(testMode && string(testMode)=="perf_graph_visual") return jp_perf_graph_visual_test::run(app);
    if(testMode&&string(testMode)=="disregula") {
        bool passed=true;
        auto check=[&](bool ok,const string &label){if(!ok)ofLogError("disregula-test")<<label;passed&=ok;};
        const int oldW=jp_constants::renderWidth,oldH=jp_constants::renderHeight;
        jp_constants::renderWidth=640;jp_constants::renderHeight=360;
        for(const auto &entry:std::vector<std::pair<string,int>>{{"disregula-gi2p",27},{"disregula-gip",45}}){
            app.boxes.clear();
            check(app.boxes.load(ofToDataPath("savefiles/disregula/"+entry.first+".xml",true))==JPboxgroup::LoadResult::Success,entry.first+" loads");
            const int expected=entry.second;
            check(app.boxes.boxes.size()==size_t(expected),entry.first+" preserves all supported boxes");
            JPbox_shader *letters=nullptr;
            for(auto *box:app.boxes.boxes)if(auto *shader=dynamic_cast<JPbox_shader*>(box)){
                check(shader->shader.isLoaded(),entry.first+" shader "+box->name);
                if(box->name=="letter_columns")letters=shader;
            }
            for(int frame=0;frame<60;++frame){app.boxes.update();ofSleepMillis(10);}
            check(letters!=nullptr,"letter_columns exists");
            if(letters){ofPixels pixels;letters->fbo.readToPixels(pixels);size_t lit=0;
                for(size_t i=0;i+3<pixels.size();i+=4)lit+=pixels[i]+pixels[i+1]+pixels[i+2]>30;
                check(lit>100,"letters produce visible output");
                ofSaveImage(pixels,ofToDataPath(entry.first+"-letters.png",true));
            }
        }
        app.boxes.clear();jp_constants::renderWidth=oldW;jp_constants::renderHeight=oldH;
        ofLogNotice("disregula-test")<<(passed?"PASS":"FAIL");return passed;
    }
    if(testMode&&string(testMode)=="hands") {
        bool passed=true;auto check=[&](bool ok,const char *label){if(!ok)ofLogError("hands-test")<<label;passed=passed&&ok;};
        jp::AppPaths::current()=jp::AppPaths::discover(ofToDataPath("",true));
        app.boxes.clear();app.boxes.addBox("analogColor");auto *box=app.boxes.boxes[0];
        auto *p=box->parameters.getJParameter(box->parameters.indexOfName("pixel size"));
        p->floatValue=p->floatLerpValue=7;p->setAutomationMode(JPParameter::KINECT);p->handBinding.inputMax=1.3f;p->handBinding.invert=true;p->handBinding.smoothingMs=0;
        check(p->movtype==7&&p->handBinding.base==7,"append-only mode and base");
        p->update();check(p->floatValue==7&&!jp_hand::running(),"startup stopped preserves base");
        auto waitFor=[&](auto predicate,int ms){double deadline=jp_hand::now()+ms*.001;while(jp_hand::now()<deadline){jp_hand::beginFrame();if(predicate())return true;std::this_thread::sleep_for(std::chrono::milliseconds(10));}return false;};
        jp_hand::start(true);check(waitFor([]{return !jp_hand::snapshot().hands.empty();},1000),"simulation starts");
        p->update();float held=p->floatValue;check(held!=7&&p->handFilter.valid,"continuous mapping");
        auto *p2=box->parameters.getJParameter(0);p2->setAutomationMode(JPParameter::KINECT);p2->handBinding.smoothingMs=0;const auto sharedFrame=jp_hand::snapshot().frame;p2->update();
        check(p2->handFilter.valid&&jp_hand::snapshot().frame==sharedFrame,"multiple bindings share one snapshot");
        box->parameters.setFloatValue(20,box->parameters.indexOfName("pixel size"));box->parameters.setFloatLerpValue(20,box->parameters.indexOfName("pixel size"));
        check(p->floatValue==held&&p->floatLerpValue==held,"manual setter exclusion");
        check(!app.boxes.setBoxParameterAtIndex(box->name,box->parameters.indexOfName("pixel size"),1)&&p->floatValue==held,"MIDI exclusion");
        p->restoreDefaultValue();check(p->floatValue==held,"manual default reset exclusion");
        app.boxes.listenToOsc("/"+box->name+"/pixel size",31);check(p->floatValue==held,"OSC exclusion");
        jp_hand::simulateLoss(true);check(waitFor([]{return jp_hand::snapshot().hands.empty();},500),"loss provider");p->update();check(p->floatValue==held&&p->movtype==JPParameter::KINECT&&!p->handFilter.valid,"loss holds binding and value");
        p->setMorph(1,.5);p->update();check(std::abs(p->floatValue-(held+1)*.5)<.001,"transition blends emitted output");p->clearMorph();
        ofXml xml;auto root=xml.appendChild("box");jp_parameter_xml::save(root,box->parameters);
        JPParameterGroup copy=box->parameters;auto *cp=copy.getJParameter(copy.indexOfName("pixel size"));check(cp->handBinding==p->handBinding&&!cp->handFilter.initialized&&cp->floatValue==7,"copy has configuration and base, no filtered state");
        jp_parameter_xml::load(root,copy,jp_parameter_xml::LoadContext::Preset);check(cp->handBinding==p->handBinding&&cp->movtype==JPParameter::KINECT&&cp->floatValue==7,"XML round trip");
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.copySelectedBoxes();app.boxes.pasteBoxes();check(app.boxes.boxes.size()==2,"graph duplicate");
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.deleteSelectedShader();check(!p->handFilter.initialized,"undo-retained box resets runtime");app.boxes.graphUndoShortcut(false);check(app.boxes.boxes.size()==2&&p->handBinding.inputMax==1.3f,"delete undo configuration");app.boxes.graphUndoShortcut(true);check(app.boxes.boxes.size()==1,"delete redo");
        auto *restored=app.boxes.boxes[0]->parameters.getJParameter(app.boxes.boxes[0]->parameters.indexOfName("pixel size"));
        app.boxes.openKinectBinding(restored);
        jp_hand::stop();jp_hand::beginFrame();restored->update();check(restored->floatValue==restored->handBinding.base&&!jp_hand::running(),"stop invalidates previous session");
        jp_hand::simulateLoss(false);jp_hand::start(true);jp_hand::stop();jp_hand::start(true);check(waitFor([]{return jp_hand::snapshot().simulated&&!jp_hand::snapshot().hands.empty();},1000),"late session cannot replace restarted simulation");jp_hand::stop();
        const string path=ofToDataPath("hands-test.xml",true);check(app.boxes.save(path),"save graph");app.boxes.clear();check(app.boxes.load(path)==JPboxgroup::LoadResult::Success,"load graph");check(!jp_hand::running(),"load never starts hardware");
        auto *historyParam=app.boxes.boxes[0]->parameters.getJParameter(app.boxes.boxes[0]->parameters.indexOfName("pixel size"));
        JPGraphEdit mapping;mapping.kind=JPGraphEdit::SetParameter;mapping.boxUid=app.boxes.boxes[0]->uid;mapping.paramIndex=app.boxes.boxes[0]->parameters.indexOfName("pixel size");
        mapping.paramBefore.movtype=JPParameter::KINECT;mapping.paramBefore.lastMovtype=JPParameter::KINECT;mapping.paramBefore.hand=historyParam->handBinding;
        mapping.paramAfter=mapping.paramBefore;mapping.paramAfter.hand.inputMax=2;
        check(app.boxes.applyGraphEdit(mapping)&&historyParam->handBinding.inputMax==2,"mapping edit redo");
        check(app.boxes.revertGraphEdit(mapping)&&historyParam->handBinding.inputMax==1.3f,"mapping edit undo");
#ifdef TARGET_LINUX
        const char *previous=getenv("GUIPPER_HAND_RUNTIME");const string old=previous?previous:"";
        setenv("GUIPPER_HAND_RUNTIME","/tmp/guipper-runtime-does-not-exist",1);jp_hand::start();
        check(waitFor([]{return jp_hand::snapshot().status.find("Runtime ausente")!=string::npos;},1000),"missing runtime is readable");jp_hand::stop();

        // Exercise the real subprocess transport with an injected immutable RGB frame.
        const string fake=ofToDataPath("hand-fake-runtime",true);
        ofDirectory::createDirectory(fake+"/venv/bin",true,true);
        std::error_code linkError;std::filesystem::create_symlink("/usr/bin/python3",fake+"/venv/bin/python",linkError);
        auto writeFixture=[&](const string &name,const string &text){std::ofstream file(fake+name);file<<text;};
        writeFixture("/hand_landmarker.task","fixture");
        setenv("GUIPPER_HAND_RUNTIME",fake.c_str(),1);jp_hand::setPanelVisible(true);
        auto provider=[](){return jp_hand::simulatedSnapshot(jp_hand::now()).frame;};
        writeFixture("/worker.py","import time\nprint('{\"protocol\":2}',flush=True)\ntime.sleep(60)\n");
        jp_hand::startWithFrameProvider(provider);
        jp_hand::Source isolated{jp_hand::SourceKind::KinectIR,{}};jp_hand::start(true,isolated);
        check(waitFor([&]{jp_hand::demand(isolated);return !jp_hand::snapshot(isolated).hands.empty();},1000),"blocked process cannot block another source");
        check(waitFor([&]{jp_hand::demand(isolated);return jp_hand::snapshot().status.find("bloqueado")!=string::npos;},4500),"blocked subprocess times out");jp_hand::stop();jp_hand::stop(isolated);
        writeFixture("/worker.py","print('{\"protocol\":2}',flush=True)\n");
        jp_hand::startWithFrameProvider(provider);check(waitFor([]{return jp_hand::snapshot().status.find("Error")!=string::npos;},1500),"exited subprocess / broken pipe");jp_hand::stop();
        writeFixture("/worker.py","import sys,struct,json\nprint('{\"protocol\":2}',flush=True)\nh=struct.unpack(\"<IIIIQQ\",sys.stdin.buffer.read(32))\nsys.stdin.buffer.read(h[0])\nprint(json.dumps({\"serial\":h[5]+1,\"hands\":[],\"ms\":0}),flush=True)\n");
        jp_hand::startWithFrameProvider(provider);check(waitFor([]{return jp_hand::snapshot().status.find("respuesta invalida")!=string::npos;},1500),"mismatched frame response is rejected");jp_hand::stop();
        writeFixture("/worker.py","import time\ntime.sleep(60)\n");
        jp_hand::startWithFrameProvider(provider);std::this_thread::sleep_for(std::chrono::milliseconds(80));
        double cancelledAt=jp_hand::now();jp_hand::stop();check(jp_hand::now()-cancelledAt<.05,"stop never joins on render thread");
        jp_hand::start(true);check(waitFor([]{return jp_hand::snapshot().simulated&&!jp_hand::snapshot().hands.empty();},1500),"restart cancels unresponsive startup and ignores late replies");jp_hand::stop();
        jp_hand::Source fixtureBody{jp_hand::SourceKind::KinectIR,{},jp_hand::Detector::Body};
        writeFixture("/pose_landmarker_lite.task","fixture");
        writeFixture("/worker.py","print('{\"protocol\":2,\"detector\":\"body\"}',flush=True)\n");
        jp_hand::setPanelVisible(true,fixtureBody);jp_hand::startWithFrameProvider(provider,fixtureBody);
        check(waitFor([&]{return jp_hand::snapshot(fixtureBody).status.find("Actualizar runtime")!=string::npos;},1500),"old single-body runtime requests explicit update");jp_hand::stop(fixtureBody);
        writeFixture("/worker.py",R"PY(import sys,struct,json
print('{"protocol":2,"detector":"body","max_bodies":4}',flush=True)
while True:
 h=sys.stdin.buffer.read(32)
 if len(h)!=32: break
 size,w,height,fmt,stamp,serial=struct.unpack('<IIIIQQ',h)
 data=sys.stdin.buffer.read(size)
 if len(data)!=size: break
 poses=[[[x,.5,1,1] for i in range(33)] for x in [.12,.37,.62,.87]]
 print(json.dumps({'serial':serial,'bodies':poses,'ms':1}),flush=True)
)PY");
        jp_hand::startWithFrameProvider(provider,fixtureBody);
        check(waitFor([&]{return jp_hand::snapshot(fixtureBody).bodies.size()==4;},1500),"binary frame transport parses four body landmark arrays");
        jp_hand::Binding fixtureBinding;fixtureBinding.source=fixtureBody;fixtureBinding.person=jp_hand::BodySelection::Player4;fixtureBinding.players=15;fixtureBinding.signal=jp_hand::TorsoX;
        check(std::abs(jp_hand::sample(jp_hand::snapshot(fixtureBody),fixtureBinding,jp_hand::now()).raw-.87f)<.001f,"fourth parsed body controls its own binding");
        jp_hand::setPanelVisible(false);
        check(waitFor([&]{return !jp_hand::running(fixtureBody);},1500),"unused body inference stops without silently reassigning identities");jp_hand::stop(fixtureBody);
        jp_hand::setPanelVisible(false);
        if(previous)setenv("GUIPPER_HAND_RUNTIME",old.c_str(),1);else unsetenv("GUIPPER_HAND_RUNTIME");
#endif
        // Independent source sessions, same-source fanout, source switching,
        // capability-aware signals and codec compatibility use the real service.
        jp_hand::Source irSource{jp_hand::SourceKind::KinectIR,{}},cameraSource{jp_hand::SourceKind::Camera,"fixture-camera"};
        jp_hand::setPanelVisible(false);jp_hand::start(true);jp_hand::start(true,irSource);jp_hand::start(true,cameraSource);
        check(waitFor([&]{jp_hand::demand();jp_hand::demand(irSource);jp_hand::demand(cameraSource);return !jp_hand::snapshot().hands.empty()&&!jp_hand::snapshot(irSource).hands.empty()&&!jp_hand::snapshot(cameraSource).hands.empty();},1500),"three sources run independently");
        auto *multi=app.boxes.boxes[0]->parameters.getJParameter(app.boxes.boxes[0]->parameters.indexOfName("pixel size"));
        multi->handBinding.source=irSource;multi->update();check(multi->handFilter.valid&&jp_hand::snapshot(irSource).frame->width==512,"IR parameter routing and native aspect");
        uint64_t irSession=jp_hand::session(irSource);jp_hand::stop(cameraSource);multi->update();check(multi->handFilter.valid&&jp_hand::session(irSource)==irSession,"stopping camera preserves IR session and mapping");
        multi->handBinding.source=cameraSource;multi->update();check(!multi->handFilter.valid&&multi->floatValue==multi->handBinding.base,"switch to stopped source resets only its binding");
        jp_hand::start(true,cameraSource);check(waitFor([&]{jp_hand::demand(irSource);return !jp_hand::snapshot(cameraSource).hands.empty();},1000),"webcam session restarts");
        multi->handBinding.signal=jp_hand::Distance;multi->update();check(!multi->handFilter.valid,"webcam never invents metric Z");multi->handBinding.signal=jp_hand::Pinch;multi->update();check(multi->handFilter.valid,"webcam pinch without Z");
        ofXml sourceXml;auto sourceRoot=sourceXml.appendChild("box");jp_parameter_xml::save(sourceRoot,app.boxes.boxes[0]->parameters);
        JPParameterGroup sourceCopy=app.boxes.boxes[0]->parameters;jp_parameter_xml::load(sourceRoot,sourceCopy,jp_parameter_xml::LoadContext::Preset);
        auto *sourceParam=sourceCopy.getJParameter(sourceCopy.indexOfName("pixel size"));check(sourceParam->handBinding.source==cameraSource&&!sourceParam->handFilter.initialized,"source/device round trip and duplicate resets filter");
        for(auto param:sourceRoot.getChild("parameters").getChildren("param"))if(param.getChild("name").getValue()=="pixel size"){param.getChild("kinect").removeChild("source");param.getChild("kinect").removeChild("device");}
        jp_parameter_xml::load(sourceRoot,sourceCopy,jp_parameter_xml::LoadContext::Preset);check(sourceParam->handBinding.source==jp_hand::Source{},"legacy links default to Kinect RGB");
        JPGraphEdit sourceEdit=mapping;sourceEdit.paramBefore.hand=multi->handBinding;sourceEdit.paramAfter=sourceEdit.paramBefore;sourceEdit.paramAfter.hand.source=irSource;
        check(app.boxes.applyGraphEdit(sourceEdit)&&multi->handBinding.source==irSource,"source edit redo");
        check(app.boxes.revertGraphEdit(sourceEdit)&&multi->handBinding.source==cameraSource,"source edit undo");
#ifdef TARGET_LINUX
        {auto first=JPbox_cam::acquireCameraByKey("fixture-absent-camera",640,480);auto second=JPbox_cam::acquireCameraByKey("fixture-absent-camera",1280,720);check(first==second,"camera boxes and tracking share one device regardless of requested size");}
#endif
        // Body and hands share a camera but have independent inference sessions.
        jp_hand::Source bodySource=cameraSource;bodySource.detector=jp_hand::Detector::Body;
        jp_hand::start(true,bodySource);
        check(waitFor([&]{jp_hand::demand(cameraSource);jp_hand::demand(bodySource);return !jp_hand::snapshot(bodySource).bodies.empty()&&!jp_hand::snapshot(cameraSource).hands.empty();},1000),"body and hands coexist on same physical camera");
        multi->handBinding.source=bodySource;multi->handBinding.person=jp_hand::BodySelection::Player1;jp_hand::setSignal(multi->handBinding,jp_hand::WristSpan);multi->handBinding.loss=jp_hand::Loss::ReturnBase;multi->update();
        check(multi->handFilter.valid&&std::abs(jp_hand::snapshot(bodySource).bodies.front().aspect-4.f/3)<.001,"body mapping uses camera aspect");
        const auto bodyFrame=jp_hand::snapshot(bodySource).frame;
        auto *bodySecond=app.boxes.boxes[0]->parameters.getJParameter(0);bodySecond->setAutomationMode(JPParameter::KINECT);bodySecond->handBinding.source=bodySource;bodySecond->handBinding.person=jp_hand::BodySelection::Player2;jp_hand::setSignal(bodySecond->handBinding,jp_hand::TorsoX);bodySecond->update();
        check(bodySecond->handFilter.valid&&jp_hand::snapshot(bodySource).frame==bodyFrame,"two body bindings share one inference snapshot");
        check(jp_hand::snapshot(bodySource).bodies.size()==4&&jp_hand::selectedBody(jp_hand::snapshot(bodySource),multi->handBinding)->player==1&&jp_hand::selectedBody(jp_hand::snapshot(bodySource),bodySecond->handBinding)->player==2,"two parameters select different people from one inference");
        auto personEdit=mapping;personEdit.paramBefore.hand=multi->handBinding;personEdit.paramAfter=personEdit.paramBefore;personEdit.paramAfter.hand.person=jp_hand::BodySelection::Player2;
        check(app.boxes.applyGraphEdit(personEdit)&&multi->handBinding.person==jp_hand::BodySelection::Player2,"person selection redo");
        check(app.boxes.revertGraphEdit(personEdit)&&multi->handBinding.person==jp_hand::BodySelection::Player1,"person selection undo");
        multi->setMorph(1,.5);multi->update();check(std::abs(multi->floatValue-(multi->handFilter.output+1)*.5)<.001,"body transition blends emitted output");multi->clearMorph();
        ofXml bodyXml;auto bodyRoot=bodyXml.appendChild("box");jp_parameter_xml::save(bodyRoot,app.boxes.boxes[0]->parameters);
        JPParameterGroup bodyCopy=app.boxes.boxes[0]->parameters;jp_parameter_xml::load(bodyRoot,bodyCopy,jp_parameter_xml::LoadContext::Preset);
        auto *bodyParam=bodyCopy.getJParameter(bodyCopy.indexOfName("pixel size"));check(bodyParam->handBinding==multi->handBinding&&!bodyParam->handFilter.initialized,"body detector, signal and loss policy survive XML and copy");
        for(auto param:bodyRoot.getChild("parameters").getChildren("param"))param.getChild("kinect").removeChild("person");
        jp_parameter_xml::load(bodyRoot,bodyCopy,jp_parameter_xml::LoadContext::Preset);
        check(bodyParam->handBinding.person==jp_hand::BodySelection::Centered,"legacy body links use automatic centered selection");
        sourceEdit.paramBefore.hand=multi->handBinding;sourceEdit.paramAfter=sourceEdit.paramBefore;sourceEdit.paramAfter.hand.source=cameraSource;jp_hand::setSignal(sourceEdit.paramAfter.hand,jp_hand::Pinch);
        check(app.boxes.applyGraphEdit(sourceEdit)&&multi->handBinding.source==cameraSource,"body to hand edit redo");
        check(app.boxes.revertGraphEdit(sourceEdit)&&multi->handBinding.source==bodySource&&multi->handBinding.signal==jp_hand::WristSpan,"body source undo");
        const auto bodyGeneration=jp_hand::session(bodySource);jp_hand::stop(cameraSource);check(jp_hand::session(bodySource)==bodyGeneration&&jp_hand::running(bodySource),"stopping hands preserves body detector");
        multi->handBinding.loss=jp_hand::Loss::Release;multi->update();jp_hand::simulateLoss(true,bodySource);
        check(waitFor([&]{jp_hand::demand(bodySource);multi->update();return multi->movtype==JPParameter::STANDART;},1500),"loss release returns manual control");
        check(multi->handBinding.source==bodySource,"release retains configured body source");
        multi->setAutomationMode(JPParameter::KINECT);multi->handBinding.loss=jp_hand::Loss::Hold;multi->handBinding.inputMax=3;
        jp_hand::Source irBody{jp_hand::SourceKind::KinectIR,{},jp_hand::Detector::Body};
        jp_hand::start(true,irBody);multi->handBinding.source=irBody;jp_hand::setSignal(multi->handBinding,jp_hand::TorsoX);
        check(waitFor([&]{multi->update();return multi->handFilter.valid;},1000),"IR body controls parameter");
        const auto irBodyFrame=jp_hand::snapshot(irBody).frame;
        check(irBodyFrame&&irBodyFrame->infrared&&irBodyFrame->width==512&&irBodyFrame->height==424,"IR body preserves native format and source");
        ofXml irXml;auto irRoot=irXml.appendChild("box");jp_parameter_xml::save(irRoot,app.boxes.boxes[0]->parameters);
        JPParameterGroup irCopy=app.boxes.boxes[0]->parameters;jp_parameter_xml::load(irRoot,irCopy,jp_parameter_xml::LoadContext::Preset);
        check(irCopy.getJParameter(irCopy.indexOfName("pixel size"))->handBinding.source==irBody,"IR body XML and copy retain source/detector");
        const auto originalBodyBinding=multi->handBinding;
        multi->handBinding.person=jp_hand::BodySelection::Group;multi->handBinding.players=1;multi->handBinding.bodyZone=1;jp_hand::setSignal(multi->handBinding,jp_hand::BodyEnergy);
        check(waitFor([&]{multi->update();return multi->handFilter.valid;},1000),"group energy reaches parameter after temporal warmup");
        ofXml motionXml;auto motionRoot=motionXml.appendChild("box");jp_parameter_xml::save(motionRoot,app.boxes.boxes[0]->parameters);
        JPParameterGroup motionCopy=app.boxes.boxes[0]->parameters;jp_parameter_xml::load(motionRoot,motionCopy,jp_parameter_xml::LoadContext::Preset);
        const auto *motionParam=motionCopy.getJParameter(motionCopy.indexOfName("pixel size"));
        check(motionParam->handBinding==multi->handBinding&&!motionParam->handFilter.initialized,"group, energy, zone and attack/release persist without temporal state");
        auto motionEdit=mapping;motionEdit.paramBefore.hand=multi->handBinding;motionEdit.paramAfter=motionEdit.paramBefore;motionEdit.paramAfter.hand.bodyZone=3;motionEdit.paramAfter.hand.players=12;motionEdit.paramAfter.hand.person=jp_hand::BodySelection::Player4;
        check(app.boxes.applyGraphEdit(motionEdit)&&multi->handBinding.bodyZone==3&&multi->handBinding.players==12&&multi->handBinding.person==jp_hand::BodySelection::Player4,"body motion zone and players redo");
        ofXml fourXml;auto fourRoot=fourXml.appendChild("box");jp_parameter_xml::save(fourRoot,app.boxes.boxes[0]->parameters);
        JPParameterGroup fourCopy=app.boxes.boxes[0]->parameters;jp_parameter_xml::load(fourRoot,fourCopy,jp_parameter_xml::LoadContext::Preset);
        auto *fourParam=fourCopy.getJParameter(fourCopy.indexOfName("pixel size"));
        check(fourParam->handBinding.person==jp_hand::BodySelection::Player4&&fourParam->handBinding.players==12,"P4 selection and P3/P4 mask roundtrip");
        check(app.boxes.revertGraphEdit(motionEdit)&&multi->handBinding.bodyZone==1&&multi->handBinding.players==1,"body motion zone and players undo");
        multi->handBinding=originalBodyBinding;
        jp_hand::stop(irBody);check(jp_hand::running(bodySource),"stopping IR body preserves other body session");
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.copySelectedBoxes();app.boxes.pasteBoxes();
        check(app.boxes.boxes.size()==2,"multi-person graph duplicate");
        if(app.boxes.boxes.size()==2){auto *duplicate=app.boxes.boxes[1]->parameters.getJParameter(app.boxes.boxes[1]->parameters.indexOfName("pixel size"));
            check(duplicate->handBinding.person==jp_hand::BodySelection::Player1&&duplicate->handBinding.source==irBody&&!duplicate->handFilter.initialized,"duplicate preserves person/source without identity runtime");
            app.boxes.clearSelection();app.boxes.toggleBoxSelection(1);app.boxes.deleteSelectedShader();app.boxes.graphUndoShortcut(false);
            check(app.boxes.boxes.size()==2&&duplicate->handBinding.person==jp_hand::BodySelection::Player1&&!duplicate->handFilter.initialized,"body delete undo retains selected person");app.boxes.graphUndoShortcut(true);
            check(app.boxes.boxes.size()==1,"body delete redo");}

        // Depth-only audience runs without RGB, Python or a body model.
        jp_hand::Source audience{jp_hand::SourceKind::KinectIR,{},jp_hand::Detector::Crowd};
        auto depthOnly=[]()->std::shared_ptr<const jp_hand::Frame>{auto f=std::make_shared<jp_hand::Frame>();f->depthWidth=128;f->depthHeight=96;f->captured=jp_hand::now();f->serial=uint64_t(f->captured*30);f->depth.assign(128*96,4000);for(int y=16;y<80;++y)for(int x=16;x<48;++x)f->depth[y*128+x]=2000;return f;};
        multi->handBinding.source=audience;jp_hand::setSignal(multi->handBinding,jp_hand::CrowdOccupancy);multi->handBinding.zone=1;multi->handBinding.crowd.nearM=.7f;multi->handBinding.crowd.farM=3.2f;
        jp_hand::startWithFrameProvider(depthOnly,audience);
        check(waitFor([&]{multi->update();return multi->handFilter.valid;},1500),"depth-only audience delivers valid zone without RGB/model");
        auto crowdFrame=jp_hand::snapshot(audience).frame;
        bodySecond->handBinding.source=audience;bodySecond->handBinding.crowd=multi->handBinding.crowd;jp_hand::setSignal(bodySecond->handBinding,jp_hand::CrowdX);bodySecond->update();
        check(bodySecond->handFilter.valid&&jp_hand::snapshot(audience).frame==crowdFrame,"audience signals share processed depth snapshot");
        bodySecond->handBinding.crowd.left=.6f;jp_hand::setSignal(bodySecond->handBinding,jp_hand::CrowdOccupancy);
        check(waitFor([&]{multi->update();bodySecond->update();return bodySecond->handFilter.valid&&multi->handFilter.valid;},1000),"two distinct audience regions processed independently");
        const auto &audienceSnapshot=jp_hand::snapshot(audience);check(jp_hand::sample(audienceSnapshot,bodySecond->handBinding,jp_hand::now()).raw==0&&jp_hand::sample(audienceSnapshot,multi->handBinding,jp_hand::now()).raw>.1,"ROI does not contaminate another binding");
        multi->handBinding.crowd.background=true;multi->handBinding.loss=jp_hand::Loss::Release;
        jp_hand::learnCrowdBackground(audience);
        check(waitFor([&]{multi->update();return jp_hand::snapshot(audience).crowd&&jp_hand::snapshot(audience).crowd->background==jp_crowd::Background::Ready;},3500),"audience background captured off render thread");
        check(multi->movtype==JPParameter::KINECT,"explicit background learning does not release a binding");multi->handBinding.loss=jp_hand::Loss::Hold;
        multi->handBinding.crowd.background=true;
        check(waitFor([&]{multi->update();return multi->handFilter.valid&&jp_hand::sample(jp_hand::snapshot(audience),multi->handBinding,jp_hand::now()).raw==0;},1000),"learned static surfaces excluded");
        jp_hand::stop(audience);multi->update();check(!multi->handFilter.valid&&multi->floatValue==multi->handBinding.base,"audience stop invalidates output");
        jp_hand::startWithFrameProvider(depthOnly,audience);
        check(waitFor([&]{multi->update();return jp_hand::snapshot(audience).crowd!=nullptr;},1000),"audience restart returns depth");
        check(jp_hand::snapshot(audience).crowd->background==jp_crowd::Background::None&&!multi->handFilter.valid,"background never crosses sessions");
        multi->handBinding.musical=true;multi->handBinding.attackMs=83.123456f;multi->handBinding.releaseMs=729.12345f;
        multi->handBinding.crowd.noiseM=.034567891f;multi->handBinding.crowd.speedMps=.54321987f;multi->handBinding.base=12.3456789f;
        ofXml audienceXml;auto audienceRoot=audienceXml.appendChild("box");jp_parameter_xml::save(audienceRoot,app.boxes.boxes[0]->parameters);
        JPParameterGroup audienceCopy=app.boxes.boxes[0]->parameters;jp_parameter_xml::load(audienceRoot,audienceCopy,jp_parameter_xml::LoadContext::Preset);
        auto *audienceParam=audienceCopy.getJParameter(audienceCopy.indexOfName("pixel size"));check(audienceParam->handBinding==multi->handBinding&&!audienceParam->handFilter.initialized,"audience ROI/depth/noise/background preference round trip");
        sourceEdit.paramBefore.hand=multi->handBinding;sourceEdit.paramAfter=sourceEdit.paramBefore;sourceEdit.paramAfter.hand.crowd.left=.2f;
        check(app.boxes.applyGraphEdit(sourceEdit)&&multi->handBinding.crowd.left==.2f,"audience area edit redo");check(app.boxes.revertGraphEdit(sourceEdit)&&multi->handBinding.crowd.left==0,"audience area edit undo");
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.copySelectedBoxes();app.boxes.pasteBoxes();
        check(app.boxes.boxes.size()==2,"audience graph duplicate");
        if(app.boxes.boxes.size()==2){auto *duplicate=app.boxes.boxes[1]->parameters.getJParameter(app.boxes.boxes[1]->parameters.indexOfName("pixel size"));check(duplicate->handBinding==multi->handBinding&&!duplicate->handFilter.initialized,"audience duplicate keeps area without runtime state");
            app.boxes.clearSelection();app.boxes.toggleBoxSelection(1);app.boxes.deleteSelectedShader();app.boxes.graphUndoShortcut(false);check(app.boxes.boxes.size()==2&&duplicate->handBinding==multi->handBinding&&!duplicate->handFilter.initialized,"audience delete undo preserves configuration only");app.boxes.graphUndoShortcut(true);check(app.boxes.boxes.size()==1,"audience delete redo");}
        multi->handBinding.inputMax=1;
        // Leave an audience binding for nested-group/exposed parameter persistence.

        jp_hand::setPanelVisible(false);check(waitFor([&]{return jp_hand::snapshot(irSource).captured>0;},500),"last IR result exists");
        jp_hand::stopAll();check(!jp_hand::running()&&!jp_hand::running(irSource)&&!jp_hand::running(cameraSource),"stop all cancels every source");
        app.boxes.addBox("textSource");app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.toggleBoxSelection(1);app.boxes.groupSelectedBoxes();
        auto *preset=app.boxes.boxes.size()==1?dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]):nullptr;
        check(preset&&preset->boxes.size()==2,"group retains bindings");
        if(preset){int childParam=preset->boxes[0]->parameters.indexOfName("pixel size");check(childParam>=0,"group child parameter");if(childParam>=0){preset->setExposedParam(0,childParam,true);check(preset->boxes[0]->parameters.getJParameter(childParam)->movtype==JPParameter::KINECT,"exposed parameter retains source");}
            const string groupPath=ofToDataPath("hands-group.xml",true);check(app.boxes.save(groupPath),"save group");app.boxes.clear();check(app.boxes.load(groupPath)==JPboxgroup::LoadResult::Success,"reload group");preset=dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]);check(preset&&preset->boxes[0]->parameters.getJParameter(childParam)->handBinding.inputMax==1&&preset->boxes[0]->parameters.getJParameter(childParam)->handBinding.source==audience&&preset->boxes[0]->parameters.getJParameter(childParam)->handBinding.crowd.background,"nested codec restores mapping and source");}
        app.boxes.clear();ofLogNotice("hands-test")<<(passed?"PASS":"FAIL");return passed;
    }

    if(testMode && string(testMode)=="missing_boxes") {
        bool passed=true;auto check=[&](bool ok,const char *why){if(!ok)ofLogError("missing-boxes")<<why;passed=passed&&ok;};
        ofXml xml;xml.appendChild("guipper_format").set(1);xml.appendChild("activerender").set(2);
        auto add=[&](const string &dir,const string &name){auto b=xml.appendChild("box");b.appendChild("directory").set(dir);b.appendChild("nombre").set(name);b.appendChild("onoff").set(true);return b;};
        add("parallaxView","retired");add("textSource","text");
        auto effect=add("analogColor","effect");effect.appendChild("fboslinks").appendChild("imagen").set("text");
        const string path=ofToDataPath("missing-boxes-test.xml",true);xml.save(path);
        check(app.boxes.load(path)==JPboxgroup::LoadResult::Success,"unknown type does not reject composition");
        check(app.boxes.boxes.size()==2 && app.activerender==1,"active index follows the original surviving box");
        if(app.boxes.boxes.size()==2)check(app.boxes.boxes[1]->fbohandlergroup.getisPointerSet(0),"surviving connections preserved");
        check(app.boxes.loadWarnings.size()==1,"omission is reported");
        xml.getChild("box").getChild("directory").set("missing-audience-kaleido.frag");xml.save(path);
        check(app.boxes.load(path)==JPboxgroup::LoadResult::Success,"missing shader does not reject composition");
        check(app.boxes.boxes.size()==2 && app.activerender==1 && app.boxes.loadWarnings.size()==1,"missing shader remaps indices and reports omission");
        if(app.boxes.boxes.size()==2)check(app.boxes.boxes[1]->fbohandlergroup.getisPointerSet(0),"connections survive missing shader");
        effect.getChild("fboslinks").getChild("imagen").set("retired");xml.getChild("activerender").set(0);xml.save(path);
        check(app.boxes.load(path)==JPboxgroup::LoadResult::Success,"missing active source falls back safely");
        if(app.boxes.boxes.size()==2)check(!app.boxes.boxes[1]->fbohandlergroup.getisPointerSet(0)&&app.activerender==0,"dangling connections remain disconnected");
        ofXml child;child.appendChild("guipper_format").set(1);child.appendChild("activerender").set(1);
        auto missing=child.appendChild("box");missing.appendChild("directory").set("kinectScene3D");missing.appendChild("nombre").set("retired child");
        auto text=child.appendChild("box");text.appendChild("directory").set("textSource");text.appendChild("nombre").set("child text");
        const string childPath=ofToDataPath("missing-boxes-child.xml",true);child.save(childPath);
        ofXml parent;parent.appendChild("activerender").set(0);auto group=parent.appendChild("box");group.appendChild("directory").set(childPath);group.appendChild("nombre").set("group");
        auto exposed=group.appendChild("exposedParams").appendChild("box");exposed.set(1);exposed.appendChild("param").set(0);parent.save(path);
        check(app.boxes.load(path)==JPboxgroup::LoadResult::Success,"nested groups tolerate unavailable children");
        if(app.boxes.boxes.size()==1){auto *preset=dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]);check(preset&&preset->boxes.size()==1&&preset->exposedParams[0][0],"exposed child indices remapped");}
        check(app.boxes.loadWarnings.size()==1,"nested omission reaches the warning");
        missing.getChild("directory").set("missing-nested-shader.frag");child.save(childPath);
        check(app.boxes.load(path)==JPboxgroup::LoadResult::Success,"nested missing shader does not reject group");
        if(app.boxes.boxes.size()==1){auto *preset=dynamic_cast<JPbox_preset*>(app.boxes.boxes[0]);check(preset&&preset->boxes.size()==1&&preset->exposedParams[0][0],"missing shader preserves exposed child remapping");}
        check(app.boxes.loadWarnings.size()==1,"nested missing shader is reported");
        const string brokenPath=ofToDataPath("empty-existing-shader.frag",true);
        ofBufferToFile(brokenPath,ofBuffer());
        missing.getChild("directory").set(brokenPath);child.save(childPath);
        JPbox* preserved=app.boxes.boxes.empty()?nullptr:app.boxes.boxes[0];
        check(app.boxes.load(path)==JPboxgroup::LoadResult::AssetError,"existing empty shader still rejects composition");
        check(preserved&&app.boxes.boxes.size()==1&&app.boxes.boxes[0]==preserved,"invalid existing shader preserves current composition");
        ofXml onlyMissing;onlyMissing.appendChild("activerender").set(0);auto box=onlyMissing.appendChild("box");box.appendChild("directory").set("futureUnknownBox");box.appendChild("nombre").set("future");onlyMissing.save(path);
        check(app.boxes.load(path)==JPboxgroup::LoadResult::Success&&app.boxes.boxes.empty(),"all-unavailable composition opens empty");
        box.getChild("directory").set("does-not-exist.frag");onlyMissing.save(path);
        check(app.boxes.load(path)==JPboxgroup::LoadResult::Success&&app.boxes.boxes.empty()&&app.boxes.loadWarnings.size()==1,"all-missing shaders open empty with warning");
        app.boxes.clear();ofLogNotice("missing-boxes")<<(passed?"PASS":"FAIL");return passed;
    }
    if(testMode && string(testMode)=="dvd") {
        bool passed=true;auto check=[&](bool ok,const char* why){if(!ok)ofLogError("dvd-test")<<why;passed&=ok;};
        const int oldW=jp_constants::renderWidth,oldH=jp_constants::renderHeight;
        jp_constants::renderWidth=320;jp_constants::renderHeight=180;
        ofFbo source;source.allocate(128,64,GL_RGBA);source.begin();ofClear(255,80,20,255);source.end();
        app.boxes.clear();check(app.boxes.addBox("dvdBounce"),"factory creates DVD");
        auto* box=dynamic_cast<JPbox_dvd*>(app.boxes.boxes.back());
        if(box){
            string sourceName="fixture";box->fbohandlergroup.setFboPointer(&source,&sourceName,0);box->setonoff(true);
            auto bounds=[&](){box->updateFBO();ofPixels pixels;box->fbo.readToPixels(pixels);int loX=pixels.getWidth(),loY=pixels.getHeight(),hiX=-1,hiY=-1;
                for(int y=0;y<int(pixels.getHeight());++y)for(int x=0;x<int(pixels.getWidth());++x){auto c=pixels.getColor(x,y);if(c.a>0){loX=std::min(loX,x);hiX=std::max(hiX,x);loY=std::min(loY,y);hiY=std::max(hiY,y);}}
                return ofRectangle(loX,loY,hiX-loX+1,hiY-loY+1);};
            auto start=bounds();ofPixels preview;box->fbo.readToPixels(preview);ofSaveImage(preview,ofToDataPath("dvd-preview.png",true));check(std::abs(start.width-80)<=1&&std::abs(start.height-40)<=1,"aspect and size preserved");
            box->parameters.setBoolValue(true,box->parameters.indexOfName("pause"));
            std::this_thread::sleep_for(std::chrono::milliseconds(30));auto paused=bounds();check(paused.x==start.x&&paused.y==start.y,"pause holds position");
            box->parameters.setBoolValue(false,box->parameters.indexOfName("pause"));
            box->parameters.setFloatValue(1,box->parameters.indexOfName("speed x"));box->parameters.setFloatValue(-1,box->parameters.indexOfName("speed y"));
            float previous=start.x;bool forward=false,backward=false;
            for(int i=0;i<90;++i){std::this_thread::sleep_for(std::chrono::milliseconds(20));auto r=bounds();forward|=r.x>previous;backward|=r.x<previous;previous=r.x;check(r.x>=0&&r.y>=0&&r.getRight()<=320&&r.getBottom()<=180,"sprite remains within canvas");}
            check(forward&&backward,"motion reverses at boundary");
            jp_constants::renderWidth=180;jp_constants::renderHeight=320;auto portrait=bounds();check(portrait.getRight()<=180&&portrait.getBottom()<=320&&std::abs(portrait.width-2*portrait.height)<=2,"portrait resize preserves aspect and bounds");
            box->fbohandlergroup.deleteFboPointer(0);
            const string path=ofToDataPath("dvd-test.xml",true);check(app.boxes.save(path),"save DVD");app.boxes.clear();check(app.boxes.load(path)==JPboxgroup::LoadResult::Success,"reload DVD");
            auto* restored=app.boxes.boxes.empty()?nullptr:dynamic_cast<JPbox_dvd*>(app.boxes.boxes.front());check(restored&&restored->parameters.getFloatValue(restored->parameters.indexOfName("speed y"))==-1,"speed persists");
        }else check(false,"DVD type");
        app.boxes.clear();jp_constants::renderWidth=oldW;jp_constants::renderHeight=oldH;ofLogNotice("dvd-test")<<(passed?"PASS":"FAIL");return passed;
    }
    if(testMode && string(testMode)=="soul-torus") {
        bool passed=true;auto check=[&](bool ok,const string& label){if(!ok)ofLogError("soul-torus")<<label;passed&=ok;};
        const int oldW=jp_constants::renderWidth,oldH=jp_constants::renderHeight;
        for(const auto size:std::vector<std::pair<int,int>>{{640,360},{240,320}}){
            jp_constants::renderWidth=size.first;jp_constants::renderHeight=size.second;
            JPbox_shader effect;effect.setup("shaders/generative/soul_torus.frag","SOUL TORUS");effect.setonoff(true);
            check(effect.shader.isLoaded(),"shader compiles");
            const int speed=effect.parameters.indexOfName("speed");check(speed>=0,"speed exposed");
            auto set=[&](int i,float value){effect.parameters.setFloatValue(value,i);effect.parameters.setFloatLerpValue(value,i);};
            set(speed,0);
            for(int pass=0;pass<3;++pass){
                if(pass>0)for(int i=0;i<effect.parameters.getSize();++i){auto *p=effect.parameters.getJParameter(i);if(p->variabletype==JPParameter::FLOAT)set(i,pass==1?0.f:1.f);else if(p->variabletype==JPParameter::BOOL)p->boolValue=true;}
                effect.updateFBO();ofPixels pixels;effect.fbo.readToPixels(pixels);
                int visible=0,clear=0;for(size_t i=0;i<pixels.size();i+=4){visible+=int(pixels[i])+pixels[i+1]+pixels[i+2]>15;clear+=pixels[i+3]==0;}
                check(visible>100,"visible geometry at defaults and extremes");check(pass==0?clear==0:clear>100,"background alpha mode");
                ofSaveImage(pixels,ofToDataPath("soul-torus-"+ofToString(size.first)+"-"+ofToString(pass)+".png",true));
            }
        }
        jp_constants::renderWidth=oldW;jp_constants::renderHeight=oldH;
        ofLogNotice("soul-torus")<<(passed?"PASS":"FAIL");return passed;
    }
    if(testMode && string(testMode)=="audience-shaders") {
        bool passed=true;auto check=[&](bool ok,const string &label){if(!ok)ofLogError("audience-shaders")<<label;passed&=ok;};
        const int oldW=jp_constants::renderWidth,oldH=jp_constants::renderHeight;
        for(const auto dimensions:std::vector<std::pair<int,int>>{{160,96},{96,160}}){
            jp_constants::renderWidth=dimensions.first;jp_constants::renderHeight=dimensions.second;
            ofFbo input;input.allocate(dimensions.first,dimensions.second,GL_RGBA);string sourceName="audience-fixture";
            input.begin();ofClear(0,0,0,128);ofPushStyle();ofDisableAlphaBlending();
            for(int y=0;y<dimensions.second;y+=8)for(int x=0;x<dimensions.first;x+=8){ofSetColor(x*255/dimensions.first,y*255/dimensions.second,((x/8+y/8)%2)*220,128);ofDrawRectangle(x,y,8,8);}
            ofPopStyle();input.end();ofPixels source;input.readToPixels(source);
            for(const string name:{"waves","vortex","rgb_split","neon","mosaic","celeste"}){
                JPbox_shader effect;effect.setup("shaders/imageprocessing/audience_"+name+".frag",name);effect.setonoff(true);
                check(effect.shader.isLoaded(),name+" compiles");
                effect.fbohandlergroup.setFboPointer(&input,&sourceName,0);
                const int amount=effect.parameters.indexOfName("amount");check(amount>=0,name+" exposes amount");if(amount<0)continue;
                if(name=="celeste"){
                    auto *param=effect.parameters.getJParameter(amount);param->setAutomationMode(JPParameter::KINECT);
                    param->handBinding.source={jp_hand::SourceKind::KinectIR,{},jp_hand::Detector::Body};
                    jp_hand::setSignal(param->handBinding,jp_hand::LeftEyeCover);param->handBinding.person=jp_hand::BodySelection::Player1;
                    ofXml stored;auto node=stored.appendChild("box");jp_parameter_xml::save(node,effect.parameters);
                    param->handBinding.signal=jp_hand::Pinch;jp_parameter_xml::load(node,effect.parameters,jp_parameter_xml::LoadContext::Composition);
                    check(param->handBinding.signal==jp_hand::LeftEyeCover&&param->handBinding.loss==jp_hand::Loss::ReturnBase,"eye gesture XML and loss policy");
                    param->setAutomationMode(JPParameter::STANDART);
                }
                auto set=[&](int index,float value){effect.parameters.setFloatValue(value,index);effect.parameters.setFloatLerpValue(value,index);};
                set(amount,0);effect.updateFBO();ofPixels neutral;effect.fbo.readToPixels(neutral);
                int error=0;for(size_t i=0;i<source.size();++i)error=std::max(error,std::abs(int(source[i])-int(neutral[i])));
                check(error<=2,name+" amount zero preserves RGBA");
                for(float extreme:{0.f,.5f,1.f}){
                    for(int i=0;i<effect.parameters.getSize();++i)if(effect.parameters.getJParameter(i)->variabletype==JPParameter::FLOAT)set(i,extreme);
                    set(amount,1);effect.updateFBO();ofPixels output;effect.fbo.readToPixels(output);
                    int changed=0;for(size_t i=0;i<output.size();i+=4){check(std::abs(int(output[i+3])-128)<=2,name+" preserves constant alpha");for(int c=0;c<3;++c)changed+=std::abs(int(output[i+c])-int(source[i+c]))>3;}
                    if(extreme==1)check(changed>100,name+" visibly modifies input");
                    if(extreme==.5f&&dimensions.first>dimensions.second)ofSaveImage(output,ofToDataPath("audience_"+name+".png",true));
                }
            }
        }
        jp_constants::renderWidth=oldW;jp_constants::renderHeight=oldH;
        ofLogNotice("audience-shaders")<<(passed?"PASS":"FAIL");return passed;
    }
    if(testMode && (string(testMode)=="particles" || string(testMode)=="particles-live")) {
        jp::AppPaths::current()=jp::AppPaths::discover(ofToDataPath("",true));
        bool passed=true;auto check=[&](bool ok,const char *label){if(!ok)ofLogError("particles-test")<<label;passed=ok&&passed;};
        // Normal startup separates bundled resources from user data. An old
        // profile can lack this newly introduced private shader entirely.
        const string previousDataRoot=ofToDataPath("",true);
        const auto emptyProfile=jp::AppPaths::current().state/"particles-empty-profile";
        std::filesystem::create_directories(emptyProfile);
        ofSetDataPathRoot(emptyProfile.string()+"/");
        {
            JPbox_kinectparticles probe;probe.setup("kinectParticles","missing profile shader");
            check(probe.shaderReady(),"internal shader loads with no shaders in user profile");
            probe.clear();
        }
        ofSetDataPathRoot(previousDataRoot);
        app.boxes.clear();check(app.boxes.addBox("kinectParticles"),"create particles");
        auto *p=dynamic_cast<JPbox_kinectparticles*>(app.boxes.boxes.at(0));
        check(p&&p->shaderReady(),"factory and shaders");if(!p)return false;
        p->setonoff(true);
        auto set=[&](const char* name,float value){const int i=p->parameters.indexOfName(name);p->parameters.setFloatValue(value,i);p->parameters.setFloatLerpValue(value,i);};
        set("near m",.7f);set("far m",4.5f);
        const bool live=string(testMode)=="particles-live";
        if(live) {
            const double start=ofGetElapsedTimef();size_t maximum=0;int frames=0;
            double totalMs=0,maxMs=0;
            while(ofGetElapsedTimef()-start<20) {
                const auto before=ofGetElapsedTimeMicros();p->update();
                const double ms=(ofGetElapsedTimeMicros()-before)*.001;
                totalMs+=ms;maxMs=std::max(maxMs,ms);++frames;
                maximum=std::max(maximum,p->particleCount());
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
            check(maximum>0,"real depth emits particles");
            ofLogNotice("particles-live")<<"maxParticles="<<maximum<<" frames="<<frames<<" meanUpdateMs="<<totalMs/frames<<" maxUpdateMs="<<maxMs<<" status="<<p->getCaptureStatus();
        } else {
            for(int frame=0;frame<90;++frame) {
                auto depth=std::make_shared<std::vector<float>>(512*424,0);
                // Asymmetric moving depth fixture: body + head + raised left arm.
                const float shift=35*std::sin(frame*.06f);
                for(int y=30;y<390;++y)for(int x=60;x<450;++x) {
                    const float dx=x-256-shift;
                    const bool body=std::abs(dx)<58 && y>150;
                    const bool head=dx*dx+(y-110)*(y-110)<36*36;
                    const bool arm=x>110+shift&&x<205+shift&&y>70&&y<205;
                    if(body||head||arm) {
                        float mm=3000+float(y)*.5f+120*dx*dx/(58*58);
                        if(head) {
                            mm=3000-150*std::sqrt(std::max(0.f,1-(dx*dx+(y-110)*(y-110))/(36*36)));
                            if(std::abs(dx)<6 && y>100 && y<120)mm-=30;
                        }
                        (*depth)[y*512+x]=mm;
                    }
                }
                p->submitDepth(depth,512,424,frame/60.,{365,365,255.5f,211.5f});
                p->advanceSimulation(frame/60.,1.f/60);
            }
            check(p->particleCount()>5000,"simulation emits from depth fixture");
        }
        ofPixels pixels;p->fbo.readToPixels(pixels);size_t lit=0;
        for(size_t i=0;i+3<pixels.size();i+=4)if(pixels[i]+pixels[i+1]+pixels[i+2]>20)++lit;
        check(lit>100,"particle render has visible RGB pixels");
        ofSaveImage(pixels,ofToDataPath(live?"particles-live.png":"particles.png",true));
        JPbox_shader downstream;downstream.setup("shaders/imageprocessing/transform.frag","particles output");
        const int input=downstream.fbohandlergroup.findIndexByName("textura1");check(input>=0,"downstream input");
        if(input>=0) {
            downstream.fbohandlergroup.setFboPointer(&p->fbo,&p->name,input);
            downstream.setonoff(true);downstream.setRenderThisFrame(true);downstream.update();
            ofPixels output;downstream.fbo.readToPixels(output);size_t outputLit=0;
            for(size_t i=0;i+3<output.size();i+=4)if(output[i]+output[i+1]+output[i+2]>20)++outputLit;
            check(outputLit>100,"particles feed shader");
        }downstream.clear();
        // Asymmetric fixture verifies the texture orientation, not only the CPU axes.
        JPbox_kinectparticles orientation;orientation.setup("kinectParticles","orientation");orientation.setonoff(true);
        orientation.parameters.setFloatValue(0,orientation.parameters.indexOfName("density"));
        orientation.parameters.setFloatValue(0,orientation.parameters.indexOfName("silhouette"));
        orientation.parameters.setFloatValue(1,orientation.parameters.indexOfName("surface detail"));
        auto sparse=std::make_shared<std::vector<float>>(512*424,0);
        for(int y=80;y<86;++y)for(int x=250;x<256;++x)(*sparse)[y*512+x]=3500;
        orientation.submitDepth(sparse,512,424,0,{365,365,255.5f,211.5f});
        auto footprint=[&](){orientation.advanceSimulation(0,0);ofPixels px;orientation.fbo.readToPixels(px);size_t count=0;for(size_t i=0;i+3<px.size();i+=4)count+=px[i]+px[i+1]+px[i+2]>20;return count;};
        orientation.parameters.setFloatValue(.1f,orientation.parameters.indexOfName("surface size"));const auto smallFootprint=footprint();
        orientation.parameters.setFloatValue(8,orientation.parameters.indexOfName("surface size"));const auto largeFootprint=footprint();
        check(largeFootprint>smallFootprint*2,"surface size expands IR point footprint");
        orientation.parameters.setFloatValue(8,orientation.parameters.indexOfName("plume size"));check(footprint()==largeFootprint,"plume size leaves surface unchanged");
        orientation.parameters.setFloatValue(1,orientation.parameters.indexOfName("surface size"));
        orientation.parameters.setFloatValue(1,orientation.parameters.indexOfName("plume size"));
        auto top=std::make_shared<std::vector<float>>(512*424,0);
        for(int y=60;y<120;++y)for(int x=200;x<310;++x)(*top)[y*512+x]=3500;
        orientation.submitDepth(top,512,424,0,{365,365,255.5f,211.5f});
        glEnable(GL_SCISSOR_TEST);glScissor(0,0,2,2);
        orientation.advanceSimulation(0,0);check(glIsEnabled(GL_SCISSOR_TEST),"restore caller scissor");glDisable(GL_SCISSOR_TEST);
        ofPixels oriented;orientation.fbo.readToPixels(oriented);size_t topLit=0,bottomLit=0;
        for(size_t y=0;y<oriented.getHeight();++y)for(size_t x=0;x<oriented.getWidth();++x) {
            const auto c=oriented.getColor(x,y);
            if(c.r+c.g+c.b>20){if(y<oriented.getHeight()/2)++topLit;else ++bottomLit;}
        }
        check(topLit>100&&bottomLit==0,"detail-only surface stays oriented without plume or delayed silhouette");
        // Screenshot conditions: brightness 2.5, detail .86, zoom 2.21, big grains.
        orientation.parameters.setFloatValue(2.5f,orientation.parameters.indexOfName("brightness"));
        orientation.parameters.setFloatValue(.86f,orientation.parameters.indexOfName("surface detail"));
        orientation.advanceSimulation(0,0);
        ofPixels flat;orientation.fbo.readToPixels(flat);int darkest=255,brightest=0,count=0;
        for(size_t i=0;i<flat.size();i+=4)if(flat[i]>15){darkest=std::min(darkest,int(flat[i]));brightest=std::max(brightest,int(flat[i]));++count;}
        check(count>100&&brightest-darkest<=2,"flat detail has no overlap grid");
        check(brightest<245,"surface exposure preserves highlight headroom");
        // Full-size square samples cover the plane without forcing smaller sizes up.
        orientation.parameters.setFloatValue(1.05f,orientation.parameters.indexOfName("surface size"));
        orientation.parameters.setFloatValue(16,orientation.parameters.indexOfName("point size"));
        orientation.advanceSimulation(0,0);ofPixels continuous;orientation.fbo.readToPixels(continuous);
        int x0=continuous.getWidth(),y0=continuous.getHeight(),x1=-1,y1=-1;
        for(int y=0;y<int(continuous.getHeight());++y)for(int x=0;x<int(continuous.getWidth());++x)if(continuous.getColor(x,y).r>15){x0=std::min(x0,x);x1=std::max(x1,x);y0=std::min(y0,y);y1=std::max(y1,y);}
        int holes=0;for(int y=y0+2;y<y1-2;++y)for(int x=x0+2;x<x1-2;++x)holes+=continuous.getColor(x,y).r<15;
        check(x1>x0&&holes==0,"continuous surface has no grid at full sample coverage");
        orientation.parameters.setFloatValue(1,orientation.parameters.indexOfName("point size"));
        orientation.parameters.setFloatValue(3,orientation.parameters.indexOfName("plume brightness"));
        orientation.parameters.setFloatValue(0,orientation.parameters.indexOfName("density"));
        orientation.advanceSimulation(0,0);ofPixels independent;orientation.fbo.readToPixels(independent);
        check(continuous.size()==independent.size()&&std::equal(continuous.begin(),continuous.end(),independent.begin()),"plume size brightness and emission do not alter surface");
        orientation.parameters.setBoolValue(true,orientation.parameters.indexOfName("surface grains"));orientation.advanceSimulation(0,0);
        ofPixels grain;orientation.fbo.readToPixels(grain);check(!std::equal(grain.begin(),grain.end(),continuous.begin()),"grain mode is an explicit alternative");
        auto grainEnergy=[&](float size){orientation.parameters.setFloatValue(size,orientation.parameters.indexOfName("surface size"));orientation.updateFBO();ofPixels result;orientation.fbo.readToPixels(result);uint64_t sum=0;for(size_t i=0;i<result.size();i+=4)sum+=result[i];return sum;};
        const auto smallGrainEnergy=grainEnergy(.02f),largerGrainEnergy=grainEnergy(.2f);
        check(largerGrainEnergy>0&&smallGrainEnergy<largerGrainEnergy,"subpixel surface grains keep shrinking below one pixel");
        check(orientation.parameters.getJParameter(orientation.parameters.indexOfName("surface size"))->nativeMin<=.01f,"extended surface size minimum");
        orientation.parameters.setFloatValue(.65f,orientation.parameters.indexOfName("surface size"));
        orientation.updateFBO();ofPixels originalGrains;orientation.fbo.readToPixels(originalGrains);
        orientation.parameters.setFloatValue(.2f,orientation.parameters.indexOfName("surface variation"));
        orientation.updateFBO();ofPixels sizedGrains;orientation.fbo.readToPixels(sizedGrains);
        check(!std::equal(originalGrains.begin(),originalGrains.end(),sizedGrains.begin()),"surface size variation changes grains");
        orientation.parameters.setFloatValue(.25f,orientation.parameters.indexOfName("surface jitter"));
        orientation.updateFBO();ofPixels movedGrains;orientation.fbo.readToPixels(movedGrains);
        check(!std::equal(sizedGrains.begin(),sizedGrains.end(),movedGrains.begin()),"surface position variation changes grains independently");
        orientation.advanceSimulation(0,0);ofPixels stableGrains;orientation.fbo.readToPixels(stableGrains);
        check(std::equal(movedGrains.begin(),movedGrains.end(),stableGrains.begin()),"surface variation stays stable between frames");
        orientation.parameters.setBoolValue(false,orientation.parameters.indexOfName("surface grains"));
        orientation.parameters.setFloatValue(1.05f,orientation.parameters.indexOfName("surface size"));
        orientation.updateFBO();ofPixels continuousVariation;orientation.fbo.readToPixels(continuousVariation);
        check(std::equal(continuous.begin(),continuous.end(),continuousVariation.begin()),"surface variation leaves continuous coverage unchanged");
        const auto tinySurfaceEnergy=grainEnergy(.02f),smallSurfaceEnergy=grainEnergy(.2f),mediumSurfaceEnergy=grainEnergy(.65f);
        check(tinySurfaceEnergy<smallSurfaceEnergy&&smallSurfaceEnergy<mediumSurfaceEnergy,"continuous surface respects small and subpixel sizes without a forced floor");
        orientation.clear();
        if(!live){set("brightness",2.5f);set("surface detail",.86f);set("point size",16);set("zoom",2.21f);set("silhouette",0);
            p->advanceSimulation(89/60.,0);ofPixels detailPreview;p->fbo.readToPixels(detailPreview);ofSaveImage(detailPreview,ofToDataPath("particles-detail-high-exposure.png",true));}

        if(!live){
            set("point size",1.2f);set("brightness",1);set("surface detail",1);set("zoom",1);
            for(int layer=0;layer<3;++layer){
                p->parameters.setBoolValue(layer!=2,p->parameters.indexOfName("surface on"));p->parameters.setBoolValue(layer!=1,p->parameters.indexOfName("plume on"));
                p->advanceSimulation(89/60.,0);ofPixels preview;p->fbo.readToPixels(preview);ofSaveImage(preview,ofToDataPath("particles-layer-"+ofToString(layer)+".png",true));
            }
            ofPixels cloudA;p->fbo.readToPixels(cloudA);set("brightness",0);p->updateFBO();ofPixels cloudB;p->fbo.readToPixels(cloudB);
            check(std::equal(cloudA.begin(),cloudA.end(),cloudB.begin()),"surface brightness does not change floating particles");set("brightness",1);
            p->parameters.setBoolValue(true,p->parameters.indexOfName("surface on"));p->advanceSimulation(89/60.,0);
        }
        app.boxes.selectOpenBoxByIndex(0);app.boxes.setControllers();
        ofSetWindowShape(1440,900);app.windowResized(1440,900);
        jp_gl::resetWindowDrawState(ofGetWidth(),ofGetHeight());ofClear(0);
        // Draw UI on the window: its scissor coordinates are window-space.
        p->setPos(400,350);app.boxes.draw();
        ofImage uiImage;uiImage.grabScreen(0,0,ofGetWidth(),ofGetHeight());uiImage.save(ofToDataPath("particles-inspector.png",true));
        for(int section=0;section<3;++section){
            p->setInspectorChoice(section);app.boxes.setControllers();
            const auto bindOrder=app.boxes.getBindableParameterOrder(p);
            for(size_t slot=0;slot<bindOrder.size();++slot)check(bindOrder[slot]==int(slot),"changing tabs preserves existing MIDI and OSC slots");
            jp_gl::resetWindowDrawState(ofGetWidth(),ofGetHeight());ofClear(0);app.boxes.draw();
            ofImage sectionShot;sectionShot.grabScreen(0,0,ofGetWidth(),ofGetHeight());sectionShot.save(ofToDataPath("particles-tab-"+ofToString(section)+".png",true));
        }
        const auto oldW=jp_constants::renderWidth,oldH=jp_constants::renderHeight;
        jp_constants::renderWidth=320;jp_constants::renderHeight=180;p->advanceSimulation(100,.016f);
        check(p->fbo.getWidth()==320&&p->fbo.getHeight()==180,"resize target");
        jp_constants::renderWidth=oldW;jp_constants::renderHeight=oldH;
        set("surface variation",.12f);set("surface jitter",.17f);set("life s",2.7f);set("surface detail",.72f);set("surface contrast",1.3f);set("plume opacity",.4f);set("plume brightness",1.7f);set("plume softness",.3f);p->parameters.setBoolValue(true,p->parameters.indexOfName("surface grains"));const string file=ofToDataPath("particles-test.xml",true);
        check(app.boxes.save(file),"save particles");
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.copySelectedBoxes();app.boxes.pasteBoxes();
        check(app.boxes.boxes.size()==2,"duplicate");
        if(app.boxes.boxes.size()==2) {
            auto *copy=dynamic_cast<JPbox_kinectparticles*>(app.boxes.boxes[1]);
            check(copy&&copy->particleCount()==0&&std::abs(copy->parameters.getFloatValue(copy->parameters.indexOfName("life s"))-2.7f)<.001f,"copy settings without live particles");
            check(copy&&std::abs(copy->parameters.getFloatValue(copy->parameters.indexOfName("surface detail"))-.72f)<.001f,"duplicate surface detail");
        }
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.deleteSelectedShader();
        check(p->particleCount()==0,"delete releases particle state while undo retains object");
        app.boxes.graphUndoShortcut(false);check(app.boxes.boxes.size()==2,"undo deletion");
        app.boxes.graphUndoShortcut(true);check(app.boxes.boxes.size()==1,"redo deletion");
        app.boxes.clear();check(app.boxes.load(file)==JPboxgroup::LoadResult::Success,"reload particles");
        if(app.boxes.boxes.size()==1) {
            p=dynamic_cast<JPbox_kinectparticles*>(app.boxes.boxes[0]);
            check(p&&p->particleCount()==0&&std::abs(p->parameters.getFloatValue(p->parameters.indexOfName("life s"))-2.7f)<.001f,"persist settings only");
            check(p&&std::abs(p->parameters.getFloatValue(p->parameters.indexOfName("surface detail"))-.72f)<.001f,"persist surface detail");
            check(p&&std::abs(p->parameters.getFloatValue(p->parameters.indexOfName("surface variation"))-.12f)<.001f&&std::abs(p->parameters.getFloatValue(p->parameters.indexOfName("surface jitter"))-.17f)<.001f,"persist subtle surface variations");
            check(p&&std::abs(p->parameters.getFloatValue(p->parameters.indexOfName("surface contrast"))-1.3f)<.001f&&std::abs(p->parameters.getFloatValue(p->parameters.indexOfName("plume opacity"))-.4f)<.001f,"persist independent surface/plume controls");
            check(p&&std::abs(p->parameters.getFloatValue(p->parameters.indexOfName("plume brightness"))-1.7f)<.001f&&p->parameters.getBoolValue(p->parameters.indexOfName("surface grains")),"layer controls persist");
            if(p){p->setonoff(false);p->update();check(p->getCaptureStatus()=="Detenida","pause stops capture");}
        }else check(false,"restored box count");
        app.boxes.clear();ofLogNotice("particles-test")<<(passed?"PASS":"FAIL");return passed;
    }
    // Needs a phone or tests/record3d_fake_device.py behind
    // USBMUXD_SOCKET_ADDRESS; tests/iphone_lidar_test.py starts the fake.
    if(testMode && string(testMode)=="iphone") {
        jp::AppPaths::current()=jp::AppPaths::discover(ofToDataPath("",true));
        bool passed=true;auto check=[&](bool ok,const string &label){if(!ok)ofLogError("iphone-test")<<label;passed=ok&&passed;};
        auto waitFor=[](std::function<bool()> done,double seconds){const double end=ofGetElapsedTimef()+seconds;while(ofGetElapsedTimef()<end){if(done())return true;std::this_thread::sleep_for(std::chrono::milliseconds(16));}return false;};
        auto lit=[](const ofFbo &fbo,std::function<bool(const ofColor&)> test){ofPixels pixels;fbo.readToPixels(pixels);size_t count=0;for(size_t y=0;y<pixels.getHeight();++y)for(size_t x=0;x<pixels.getWidth();++x)if(test(pixels.getColor(x,y)))++count;return count;};
        check(JPbox_iphonelidar::isDriverAvailable(),"built with IPHONE_LIDAR");
        app.boxes.clear();check(app.boxes.addBox("iphoneLidar"),"create iPhone box");
        auto *phone=dynamic_cast<JPbox_iphonelidar*>(app.boxes.boxes.at(0));
        check(phone&&phone->getTipo()==JPbox::IPHONELIDARBOX&&phone->getStream()==JPbox_iphonelidar::DEPTH,"factory, type and default stream");if(!phone)return false;
        phone->setonoff(true);
        check(waitFor([&]{phone->update();return phone->getCaptureStatus()=="STREAMING";},20),"streams: "+phone->getCaptureStatus());

        // Metric contract shared with PointerCloud and the audience tracker.
        auto tap=JPbox_iphonelidar::acquireSharedCapture();uint64_t version=0;JPbox_iphonelidar::DepthHandle depth;
        check(waitFor([&]{depth=JPbox_iphonelidar::acquireDepth(tap,version);return depth!=nullptr;},5),"depth tap");
        if(depth){
            check(depth->width==256&&depth->height==192&&depth->millimetres.size()==256u*192u,"depth size");
            size_t near=0,wall=0,masked=0;for(float mm:depth->millimetres){if(mm>1700&&mm<2400)++near;else if(mm>3450&&mm<4550)++wall;else if(mm==0)++masked;}
            check(near>3000&&wall>20000,"metres converted to millimetres");
            check(masked>200,"low-confidence rim removed");
            check(depth->intrinsics.valid&&std::abs(depth->intrinsics.fx-700*256/960.f)<.01f&&std::abs(depth->intrinsics.cy-360*192/720.f)<.01f,"intrinsics scaled to depth pixels");
            ofLogNotice("iphone-test")<<"near="<<near<<" wall="<<wall<<" masked="<<masked;
        }
        check(waitFor([&]{phone->update();return lit(phone->fbo,[](const ofColor &c){return c.r>150;})>1000;},5),"DEPTH draws near surfaces bright");
        ofSaveImage([&]{ofPixels p;phone->fbo.readToPixels(p);return p;}(),ofToDataPath("iphone-depth.png",true));
        phone->setInspectorChoice(JPbox_iphonelidar::COLOR);
        check(waitFor([&]{phone->update();return lit(phone->fbo,[](const ofColor &c){return c.r>180&&c.g>80&&c.g<160&&c.b<90;})>1000;},5),"COLOR decodes the JPEG");
        ofSaveImage([&]{ofPixels p;phone->fbo.readToPixels(p);return p;}(),ofToDataPath("iphone-color.png",true));
        phone->setInspectorChoice(JPbox_iphonelidar::CONFIDENCE);
        check(waitFor([&]{phone->update();return lit(phone->fbo,[](const ofColor &c){return c.r>240;})>1000;},5),"CONFIDENCE draws high confidence white");

        // PointerCloud switched to the phone, without ever holding the Kinect.
        check(app.boxes.addBox("pointercloud"),"create PointerCloud");
        auto *cloud=dynamic_cast<JPbox_pointercloud*>(app.boxes.boxes.back());
        if(cloud){
            cloud->setonoff(true);cloud->setInspectorChoice(JPbox_pointercloud::DEVICE_IPHONE_LIDAR);
            check(cloud->inspectorChoiceLabels().size()==2&&cloud->getDevice()==JPbox_pointercloud::DEVICE_IPHONE_LIDAR,"device choice");
            cloud->parameters.setFloatValue(1500,cloud->parameters.indexOfName("near mm"));cloud->parameters.setFloatValue(4500,cloud->parameters.indexOfName("far mm"));
            check(waitFor([&]{cloud->update();return lit(cloud->fbo,[](const ofColor &c){return c.r+c.g+c.b>60;})>500;},5),"point cloud renders phone depth: "+cloud->getCaptureStatus());
            ofSaveImage([&]{ofPixels p;cloud->fbo.readToPixels(p);return p;}(),ofToDataPath("iphone-pointcloud.png",true));
            // Upsampling: denser and still on the surfaces, not between them.
            cloud->parameters.setFloatValue(1,cloud->parameters.indexOfName("density"));cloud->parameters.setFloatValue(2,cloud->parameters.indexOfName("point size"));
            size_t sparse=0;check(waitFor([&]{cloud->update();sparse=lit(cloud->fbo,[](const ofColor &c){return c.r+c.g+c.b>60;});return sparse>0;},5),"detail 1 renders");
            cloud->parameters.setFloatValue(4,cloud->parameters.indexOfName("detail"));
            size_t dense=0;check(waitFor([&]{cloud->update();dense=lit(cloud->fbo,[](const ofColor &c){return c.r+c.g+c.b>60;});return dense>sparse*2;},5),"detail 4 adds points: "+ofToString(sparse)+" -> "+ofToString(dense));
            ofSaveImage([&]{ofPixels p;cloud->fbo.readToPixels(p);return p;}(),ofToDataPath("iphone-pointcloud-detail4.png",true));
        }else check(false,"PointerCloud type");

        // Quarter turn: the 4:3 sensor picture becomes portrait in the fbo.
        phone->setInspectorChoice(JPbox_iphonelidar::DEPTH);
        auto litColumns=[&](){ofPixels p;phone->fbo.readToPixels(p);int lo=p.getWidth(),hi=-1;for(size_t y=0;y<p.getHeight();y+=4)for(size_t x=0;x<p.getWidth();++x)if(p.getColor(x,y).r>0){lo=std::min<int>(lo,x);hi=std::max<int>(hi,x);}return hi-lo;};
        waitFor([&]{phone->update();return litColumns()>0;},5);const int landscape=litColumns();
        phone->parameters.setBoolValue(true,phone->parameters.indexOfName("rotate 90"));
        waitFor([&]{phone->update();return false;},.3);const int portrait=litColumns();
        check(landscape>0&&portrait>0&&portrait<landscape*0.7f,"rotate 90 turns the picture: "+ofToString(landscape)+" -> "+ofToString(portrait));
        ofSaveImage([&]{ofPixels p;phone->fbo.readToPixels(p);return p;}(),ofToDataPath("iphone-rotated.png",true));
        phone->parameters.setBoolValue(false,phone->parameters.indexOfName("rotate 90"));

        // Depth effects, fed by a DEPTH box and a stretched COLOR box.
        {
            JPbox_iphonelidar colorBox;colorBox.setup("iphoneLidar","color feed");colorBox.setonoff(true);colorBox.setInspectorChoice(JPbox_iphonelidar::COLOR);
            JPbox_iphonelidar depthBox;depthBox.setup("iphoneLidar","depth feed");depthBox.setonoff(true);
            for(auto *box:{&colorBox,&depthBox}){box->parameters.setBoolValue(true,box->parameters.indexOfName("stretch"));box->parameters.setFloatValue(1500,box->parameters.indexOfName("near mm"));box->parameters.setFloatValue(4500,box->parameters.indexOfName("far mm"));}
            waitFor([&]{colorBox.update();depthBox.update();return lit(colorBox.fbo,[](const ofColor &c){return c.r>180;})>1000&&lit(depthBox.fbo,[](const ofColor &c){return c.r>100;})>1000;},5);
            for(string effect:{"depth_topo","depth_parallax","depth_echo"}){
                JPbox_shader shader;shader.setup("shaders/imageprocessing/"+effect+".frag",effect);
                const int depthInput=shader.fbohandlergroup.findIndexByName("depth"),colorInput=shader.fbohandlergroup.findIndexByName("color");
                check(depthInput>=0,effect+" has a depth input");
                if(depthInput>=0)shader.fbohandlergroup.setFboPointer(&depthBox.fbo,&depthBox.name,depthInput);
                if(colorInput>=0)shader.fbohandlergroup.setFboPointer(&colorBox.fbo,&colorBox.name,colorInput);
                shader.setonoff(true);
                for(int frame=0;frame<45;++frame){colorBox.update();depthBox.update();shader.setRenderThisFrame(true);shader.update();std::this_thread::sleep_for(std::chrono::milliseconds(16));}
                const size_t shown=lit(shader.fbo,[](const ofColor &c){return c.r+c.g+c.b>90;});
                check(shown>2000,effect+" renders from phone depth: "+ofToString(shown));
                ofSaveImage([&]{ofPixels p;shader.fbo.readToPixels(p);return p;}(),ofToDataPath("iphone-"+effect+".png",true));
                shader.clear();
            }
            colorBox.clear();depthBox.clear();
        }

        // The phone as a controller: the fake nods +-20 degrees.
        {
            jp_hand::Source poseSource{jp_hand::SourceKind::IPhoneLidar,{},jp_hand::Detector::Pose};
            jp_hand::Binding poseBinding;poseBinding.source=poseSource;jp_hand::setSignal(poseBinding,jp_hand::PhoneTiltY);
            jp_hand::start(false,poseSource);float lo=100,hi=-100;
            waitFor([&]{jp_hand::beginFrame();jp_hand::demand(poseSource,nullptr);const auto v=jp_hand::sample(jp_hand::snapshot(poseSource),poseBinding,jp_hand::now());
                if(v.valid){lo=std::min(lo,v.raw);hi=std::max(hi,v.raw);}return hi-lo>15;},8);
            check(hi-lo>15&&lo>-21&&hi<21,"phone tilt follows the pose: "+ofToString(lo)+" .. "+ofToString(hi)+" "+jp_hand::snapshot(poseSource).status);
            jp_hand::setSignal(poseBinding,jp_hand::PhoneY);
            {const auto v=jp_hand::sample(jp_hand::snapshot(poseSource),poseBinding,jp_hand::now());check(v.valid&&std::abs(v.raw-1.2f)<.01f,"phone height");}
            jp_hand::stop(poseSource);
        }

        // 16 bit depth: red stays the usual grey, green carries the fraction.
        phone->setInspectorChoice(JPbox_iphonelidar::DEPTH);
        phone->parameters.setBoolValue(true,phone->parameters.indexOfName("16 bit depth"));
        check(waitFor([&]{phone->update();ofPixels p;phone->fbo.readToPixels(p);size_t mixed=0;
            for(size_t i=0;i+3<p.size();i+=4)if(p[i]>0&&p[i+1]!=p[i])++mixed;return mixed>1000;},5),"16 bit depth encodes a fraction in green");
        phone->parameters.setBoolValue(false,phone->parameters.indexOfName("16 bit depth"));

        // Publico from the phone.
        jp_hand::Source crowd{jp_hand::SourceKind::IPhoneLidar,{},jp_hand::Detector::Crowd};
        jp_crowd::Config config;config.nearM=1.f;config.farM=3.f;
        jp_hand::start(false,crowd);
        check(waitFor([&]{jp_hand::beginFrame();jp_hand::demand(crowd,nullptr);jp_hand::demandCrowd(crowd,config);const auto &s=jp_hand::snapshot(crowd);return s.crowd&&s.crowd->find(config)&&s.status=="Publico: LiDAR del iPhone activo";},8),"audience reads phone depth: "+jp_hand::snapshot(crowd).status);
        jp_hand::Binding binding;binding.source=crowd;binding.crowd=config;jp_hand::setSignal(binding,jp_hand::CrowdOccupancy);
        {const auto value=jp_hand::sample(jp_hand::snapshot(crowd),binding,jp_hand::now());check(value.valid&&value.raw>0,"occupancy from phone depth");}
        jp_hand::stop(crowd);

        // Inspector row and persistence.
        phone->setInspectorChoice(JPbox_iphonelidar::COLOR);
        app.boxes.selectOpenBoxByIndex(0);app.boxes.setControllers();
        ofSetWindowShape(1440,900);app.windowResized(1440,900);
        jp_gl::resetWindowDrawState(ofGetWidth(),ofGetHeight());ofClear(0);
        phone->setPos(400,350);if(cloud)cloud->setPos(700,350);app.boxes.draw();
        ofImage uiImage;uiImage.grabScreen(0,0,ofGetWidth(),ofGetHeight());uiImage.save(ofToDataPath("iphone-inspector.png",true));
        const string file=ofToDataPath("iphone-test.xml",true);check(app.boxes.save(file),"save");
        tap.reset();depth.reset();
        app.boxes.clear();check(app.boxes.load(file)==JPboxgroup::LoadResult::Success,"reload");
        JPbox_iphonelidar *restoredPhone=nullptr;JPbox_pointercloud *restoredCloud=nullptr;
        for(auto *box:app.boxes.boxes){if(auto *p=dynamic_cast<JPbox_iphonelidar*>(box))restoredPhone=p;if(auto *c=dynamic_cast<JPbox_pointercloud*>(box))restoredCloud=c;}
        check(restoredPhone&&restoredPhone->getStream()==JPbox_iphonelidar::COLOR,"stream persisted");
        check(restoredCloud&&restoredCloud->getDevice()==JPbox_pointercloud::DEVICE_IPHONE_LIDAR,"PointerCloud device persisted");
        if(restoredCloud)check(waitFor([&]{restoredCloud->update();return restoredCloud->getCaptureStatus()=="STREAMING";},20),"restored PointerCloud reconnects: "+restoredCloud->getCaptureStatus());
        if(restoredPhone){
            app.boxes.clearSelection();for(size_t i=0;i<app.boxes.boxes.size();++i)if(app.boxes.boxes[i]==restoredPhone)app.boxes.toggleBoxSelection(i);
            app.boxes.deleteSelectedShader();check(restoredPhone->getCaptureStatus()=="NOT AVAILABLE","delete releases the phone");
            app.boxes.graphUndoShortcut(false);check(waitFor([&]{restoredPhone->update();return restoredPhone->getCaptureStatus()=="STREAMING";},20),"undo reacquires the phone");
        }
        // The fake stops sending after a while, as Record3D does when recording
        // is paused: the box must say so rather than keep claiming STREAMING.
        if(const char *pause=std::getenv("GUIPPER_IPHONE_PAUSE_FILE"); pause&&restoredPhone){
            ofstream(pause)<<"pause";
            check(waitFor([&]{restoredPhone->update();return restoredPhone->getCaptureStatus().rfind("PAUSED",0)==0;},5),"pause reported: "+restoredPhone->getCaptureStatus());
            std::filesystem::remove(pause);
            check(waitFor([&]{restoredPhone->update();return restoredPhone->getCaptureStatus()=="STREAMING";},5),"resume after pause");
        }
        // The binding panel with the phone as controller, for a screenshot.
        {
            app.boxes.clear();JPbox *host=app.boxes.addBox("analogColor");
            auto *param=host?host->parameters.getJParameter(host->parameters.indexOfName("pixel size")):nullptr;
            check(param!=nullptr,"pose binding host");
            if(param){
                jp_hand::Source poseSource{jp_hand::SourceKind::IPhoneLidar,{},jp_hand::Detector::Pose};
                param->setAutomationMode(JPParameter::KINECT);param->handBinding.source=poseSource;jp_hand::setSignal(param->handBinding,jp_hand::PhoneTiltX);
                jp_hand::start(false,poseSource);jp_hand_ui::open();app.boxes.openKinectBinding(param);
                ofSetWindowShape(1280,800);
                waitFor([&]{jp_hand::beginFrame();jp_hand_ui::beginFrame();return jp_hand::snapshot(poseSource).phone.valid;},5);
                jp_gl::resetWindowDrawState(ofGetWidth(),ofGetHeight());ofClear(0);jp_hand_ui::draw();
                ofImage panel;panel.grabScreen(0,0,ofGetWidth(),ofGetHeight());panel.save(ofToDataPath("iphone-pose-panel.png",true));
                check(jp_hand::snapshot(poseSource).status=="Telefono: movimiento activo","panel shows live phone pose: "+jp_hand::snapshot(poseSource).status);
                jp_hand::stop(poseSource);
            }
        }
        app.boxes.clear();ofLogNotice("iphone-test")<<(passed?"PASS":"FAIL");return passed;
    }
    if(testMode && string(testMode)=="analogcolor") {
        jp::AppPaths::current()=jp::AppPaths::discover(ofToDataPath("",true));
        bool passed=true;auto check=[&](bool ok,const char *label){if(!ok)ofLogError("analogcolor-test")<<label;passed=ok&&passed;};
        app.boxes.clear();app.boxes.addBox("textSource");app.boxes.addBox("analogColor");
        auto *source=app.boxes.boxes[0];source->setonoff(false);
        ofPixels pattern;pattern.allocate(128,96,OF_PIXELS_RGBA);
        for(int y=0;y<96;++y)for(int x=0;x<128;++x)pattern.setColor(x,y,ofColor(x*2,y*2,(x+y)%256,180));
        ofTexture texture;texture.loadData(pattern);source->fbo.begin();ofPushStyle();ofSetRectMode(OF_RECTMODE_CORNER);ofDisableBlendMode();ofSetColor(255);texture.draw(0,0,source->fbo.getWidth(),source->fbo.getHeight());ofPopStyle();source->fbo.end();
        auto *p=dynamic_cast<JPbox_analogcolor*>(app.boxes.boxes[1]);check(p&&p->ready(),"factory and shader");if(!p)return false;
        p->fbohandlergroup.setFboPointer(&source->fbo,&source->name,0);p->setonoff(true);p->setRenderThisFrame(true);
        auto set=[&](const char *name,float v){p->parameters.setFloatValue(v,p->parameters.indexOfName(name));};
        set("mix",0);p->update();ofPixels original,bypass;source->fbo.readToPixels(original);p->fbo.readToPixels(bypass);
        uint64_t difference=0;for(size_t i=0;i<original.size();++i)difference+=std::abs(int(original[i])-int(bypass[i]));check(difference<original.size(),"mix zero preserves orientation/color/alpha");
        set("mix",1);set("colors",4);
        for(int palette=0;palette<3;++palette){set("palette",palette);p->update();ofPixels output;p->fbo.readToPixels(output);std::set<unsigned> colors;bool alpha=true;
            for(size_t i=0;i+3<output.size();i+=4){colors.insert(unsigned(output[i])<<16|unsigned(output[i+1])<<8|output[i+2]);alpha=alpha&&std::abs(int(output[i+3])-180)<=1;}
            check(colors.size()<=4&&colors.size()>1,"bounded palette count including grain and dithering");check(alpha,"alpha preserved");}
        set("grain",0);set("dither",0);p->update();ofPixels clean;p->fbo.readToPixels(clean);set("dither",1);p->update();ofPixels dithered;p->fbo.readToPixels(dithered);check(!std::equal(clean.begin(),clean.end(),dithered.begin()),"dither changes quantization");
        set("pixel size",7);set("grain",1);p->updateFBO();ofPixels pixelated;p->fbo.readToPixels(pixelated);
        bool uniformBlocks=true;
        for(int y=0;y<int(pixelated.getHeight());++y)for(int x=0;x<int(pixelated.getWidth());++x)
            uniformBlocks=uniformBlocks && pixelated.getColor(x,y)==pixelated.getColor((x/7)*7,(y/7)*7);
        check(uniformBlocks,"resolution reduction keeps entire cells uniform including grain and dithering");
        check(!std::equal(pixelated.begin(),pixelated.end(),dithered.begin()),"resolution reduction changes the image");
        set("mix",0);p->updateFBO();ofPixels pixelBypass;p->fbo.readToPixels(pixelBypass);
        uint64_t bypassDifference=0;for(size_t i=0;i<original.size();++i)bypassDifference+=std::abs(int(original[i])-int(pixelBypass[i]));
        check(bypassDifference<original.size(),"mix zero bypasses pixelation as well as palette");set("mix",1);
        JPbox_shader downstream;downstream.setup("shaders/imageprocessing/transform.frag","analog output");
        const int input=downstream.fbohandlergroup.findIndexByName("textura1");check(input>=0,"downstream input");
        if(input>=0){downstream.fbohandlergroup.setFboPointer(&p->fbo,&p->name,input);downstream.setonoff(true);downstream.setRenderThisFrame(true);downstream.update();ofPixels result;downstream.fbo.readToPixels(result);uint64_t sum=0;for(auto v:result)sum+=v;check(sum>0,"effect feeds downstream shader");}downstream.clear();
        const auto oldW=jp_constants::renderWidth,oldH=jp_constants::renderHeight;
        jp_constants::renderWidth=320;jp_constants::renderHeight=180;p->updateFBO();check(p->fbo.getWidth()==320&&p->fbo.getHeight()==180,"resize output");
        jp_constants::renderWidth=oldW;jp_constants::renderHeight=oldH;p->updateFBO();
        const string file=ofToDataPath("analogcolor-test.xml",true);check(app.boxes.save(file),"save effect and connection");
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(1);app.boxes.copySelectedBoxes();app.boxes.pasteBoxes();check(app.boxes.boxes.size()==3,"duplicate");
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(1);app.boxes.deleteSelectedShader();app.boxes.graphUndoShortcut(false);check(app.boxes.boxes.size()==3,"undo deletion");app.boxes.graphUndoShortcut(true);
        app.boxes.clear();check(app.boxes.load(file)==JPboxgroup::LoadResult::Success,"reload");
        check(app.boxes.boxes.size()==2,"restored graph");if(app.boxes.boxes.size()==2){p=dynamic_cast<JPbox_analogcolor*>(app.boxes.boxes[1]);check(p&&p->parameters.getFloatValue(1)==4&&p->parameters.getFloatValue(p->parameters.indexOfName("pixel size"))==7&&p->fbohandlergroup.getisPointerSet(0),"settings and connection persist");if(p){p->fbohandlergroup.deleteFboPointer(0);p->updateFBO();ofPixels blank;p->fbo.readToPixels(blank);uint64_t total=0;for(auto v:blank)total+=v;check(total==0,"disconnect clears output");}}
        app.boxes.clear();ofLogNotice("analogcolor-test")<<(passed?"PASS":"FAIL");return passed;
    }
    if (testMode && string(testMode) == "text") {
        jp::AppPaths::current()=jp::AppPaths::discover(ofToDataPath("",true));
        bool passed=true;auto check=[&](bool ok,const char *label){if(!ok)ofLogError("text-test")<<label;passed=passed&&ok;};
        app.boxes.clear();app.boxes.addBox("textSource");
        auto *text=dynamic_cast<JPbox_text*>(app.boxes.boxes.at(0));check(text!=nullptr,"factory");if(!text)return false;
        text->setDraft("Canción, niño & <texto>\nSegunda linea");text->live=false;text->setDraft("Siguiente frase");
        text->parameters.setFloatValue(120,0);const auto state=text->snapshot();
        check(text->published!=text->draft,"manual mode preserves output");
        const string file=ofToDataPath("text-test.xml",true);check(app.boxes.save(file),"save composition");
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.copySelectedBoxes();app.boxes.pasteBoxes();
        check(app.boxes.boxes.size()==2,"duplicate");
        if(app.boxes.boxes.size()==2){auto *copy=dynamic_cast<JPbox_text*>(app.boxes.boxes[1]);check(copy&&copy->snapshot()==state&&copy->uid!=text->uid,"copy includes draft and published text");}
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.deleteSelectedShader();
        app.boxes.graphUndoShortcut(false);check(text->snapshot()==state,"delete undo retains content");app.boxes.graphUndoShortcut(true);
        app.boxes.clear();check(app.boxes.load(file)==JPboxgroup::LoadResult::Success,"load");
        auto *loaded=dynamic_cast<JPbox_text*>(app.boxes.boxes.at(0));check(loaded&&loaded->snapshot()==state&&loaded->parameters.getFloatValue(0)==120,"round trip UTF-8, draft, style");
        if(loaded){loaded->setonoff(true);loaded->setRenderThisFrame(true);loaded->update();auto n=loaded->renderCount;loaded->update();check(loaded->renderCount==n,"unchanged output is cached");loaded->applyText();loaded->update();check(loaded->renderCount==n+1,"apply renders once");}
        if(loaded) {
            JPGraphEdit edit;edit.kind=JPGraphEdit::SetCustomState;edit.boxUid=loaded->uid;edit.customBefore=loaded->snapshot();
            loaded->setDraft("Cambio de texto");loaded->applyText();edit.customAfter=loaded->snapshot();
            check(app.boxes.revertGraphEdit(edit)&&loaded->snapshot()==edit.customBefore,"graph undo text state");
            check(app.boxes.applyGraphEdit(edit)&&loaded->snapshot()==edit.customAfter,"graph redo text state");
            check(loaded->importFont((jp::AppPaths::current().bundle/jp_font::bodyFace).string()),"font import");
            const auto imported=loaded->snapshot();loaded->restore(imported);
            check(loaded->snapshot()==imported,"imported font survives restore");
            check(std::filesystem::is_regular_file(jp::AppPaths::current().data/"text-fonts"/loaded->fontFile),"font copied into profile");
            loaded->layoutEditor(10,10,400);auto &ui=jp_text_input::controller();ui.reset();ui.beginFrame();
            std::string recordedBefore,recordedAfter;
            loaded->drawEditor([&](const auto &a,const auto &b){recordedBefore=a;recordedAfter=b;});
            ui.endFrame();check(ui.press(30,70,OF_MOUSE_BUTTON_LEFT),"text editor receives pointer");ui.release();
            const auto before=loaded->draft;ui.model.selectAll();ofGetWindowPtr()->setClipboardString("niño\ncanción");ui.key('v',OF_KEY_CONTROL);
            check(loaded->draft=="niño\ncanción","multiline UTF-8 paste");ui.key('z',OF_KEY_CONTROL);check(loaded->draft==before,"local undo");ui.key('y',OF_KEY_CONTROL);
            const auto count=app.boxes.boxes.size();app.keyPressed('T');ui.endFrame();check(app.boxes.boxes.size()==count,"Shift+T suppressed while typing");
            ui.key(OF_KEY_RETURN,OF_KEY_CONTROL);check(!recordedAfter.empty()&&recordedBefore!=recordedAfter,"completed editing records graph history");ui.reset();
        }
        app.boxes.clear();ofLogNotice("text-test")<<(passed?"PASS":"FAIL");return passed;
    }
    if (testMode && string(testMode) == "youtube") {
        jp::AppPaths::current() = jp::AppPaths::discover(ofToDataPath("", true));
        bool passed = true;
        auto check = [&](bool ok, const string &message) {if (!ok) ofLogError("youtube-test") << message; passed = passed && ok;};
        std::atomic<int> calls{0};
        auto *youtube = new JPbox_youtube([&](const auto &, const auto &, const auto &cancel) {
            ++calls;
            while (!cancel) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            return 0;
        });
        app.boxes.clear(); youtube->setup("youtubeVideo", "YOUTUBE");
        app.boxes.boxes.push_back(youtube); app.activerender = 0;
        youtube->urlText = "https://youtu.be/abcdefghijk"; youtube->prepare();
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!calls && std::chrono::steady_clock::now() < deadline) std::this_thread::sleep_for(std::chrono::milliseconds(2));
        check(calls == 1 && youtube->preparing(), "background preparation starts");
        youtube->parameters.setFloatValue(.7f, 2); youtube->media.rate = 1.5f;
        const string path = ofToDataPath("youtube-test.xml", true);
        check(app.boxes.save(path), "save composition");
        const auto xml = ofBufferFromFile(path).getText();
        check(xml.find("youtubeVideo") != string::npos && xml.find("abcdefghijk") != string::npos && xml.find("prepare-") == string::npos, "save URL without temporary resources");
        app.boxes.clearSelection(); app.boxes.toggleBoxSelection(0); app.boxes.copySelectedBoxes(); app.boxes.pasteBoxes();
        check(app.boxes.boxes.size() == 2, "duplicate YouTube box");
        if (app.boxes.boxes.size() == 2) {
            auto *copy = dynamic_cast<JPbox_youtube *>(app.boxes.boxes[1]);
            check(copy && !copy->preparing() && copy->urlText == youtube->urlText && std::abs(copy->media.rate - 1.5f) < .001f, "clone retains settings without download");
        }
        app.boxes.clearSelection(); app.boxes.toggleBoxSelection(0); app.boxes.deleteSelectedShader();
        check(!youtube->preparing() && !youtube->mediaReady(), "delete cancels retained operation");
        app.boxes.graphUndoShortcut(false);
        check(!youtube->preparing() && calls == 1, "undo does not restart download");
        app.boxes.graphUndoShortcut(true);
        check(!youtube->preparing(), "redo stays stopped");
        app.boxes.clear();
        check(app.boxes.load(path) == JPboxgroup::LoadResult::Success, "reload composition");
        if (app.boxes.boxes.size() == 1) {
            auto *loaded = dynamic_cast<JPbox_youtube *>(app.boxes.boxes[0]);
            check(loaded && !loaded->preparing() && !loaded->mediaReady() && std::abs(loaded->parameters.getFloatValue(2) - .7f) < .001f, "load keeps transform without network activity");
        } else check(false, "restored box exists");
        app.boxes.clear();
        {
            JPbox_youtube stream([&](const auto &, const auto &, const auto &cancel) {
                while (!cancel) std::this_thread::sleep_for(std::chrono::milliseconds(2)); return 0;
            });
            stream.setup("youtubeVideo", "stream test"); stream.urlText = "https://youtu.be/abcdefghijk";
            stream.playStreaming();
            ofXml saved; auto node = saved.appendChild("box"); stream.saveCustomState(node);
            check(!node.getChild("youtube").getChild("cache").getBoolValue(), "streaming mode persists");
            check(saved.toString().find(".m3u8") == string::npos, "temporary streaming URLs are not persisted");
            stream.suspend(); check(!stream.connecting() && !stream.mediaReady(), "suspend cancels network activity");
            stream.clear();
        }
        ofLogNotice("youtube-test") << (passed ? "PASS" : "FAIL"); return passed;
    }

    if (testMode && string(testMode) == "webrender") {
        bool passed = true;
        auto check = [&](bool ok, const string &message) {
            if (!ok) ofLogError("webrender-test") << message;
            passed = passed && ok;
        };
        app.boxes.clear();
        app.pantallaActiva = app.NODOS;
        app.keyPressed('W');
        check(app.boxes.boxes.size() == 1, "Shift+W adds WEBRENDER box");
        auto *web = app.boxes.boxes.empty() ? nullptr : dynamic_cast<JPbox_webrender *>(app.boxes.boxes[0]);
        check(web != nullptr && web->getTipo() == JPbox::WEBRENDERBOX && web->name == "WEBRENDER", "WEBRENDER type and default name");
        if (web) {
            web->setonoff(true);
            web->navigate("data:text/html,<html><body style='margin:0;background:rgb(20,220,60);'></body></html>");
            bool gotGreenFrame = false;
            for (int i = 0; i < 150 && !gotGreenFrame; ++i) {
                web->update();
                ofPixels pix;
                web->fbo.readToPixels(pix);
                if (pix.isAllocated() && pix.getWidth() > 10 && pix.getHeight() > 10) {
                    auto c = pix.getColor(pix.getWidth() / 2, pix.getHeight() / 2);
                    if (c.g > 180 && c.r < 60 && c.b < 90) {
                        gotGreenFrame = true;
                    }
                }
                if (!gotGreenFrame) std::this_thread::sleep_for(std::chrono::milliseconds(30));
            }
            check(gotGreenFrame, "live HTML page renders into FBO");

            const int zoomIdx = web->parameters.indexOfName("zoom");
            check(zoomIdx >= 0, "zoom parameter exists");
            if (zoomIdx >= 0) {
                web->parameters.setFloatValue(1.5f, zoomIdx);
                web->parameters.setFloatLerpValue(1.5f, zoomIdx);
            }
            web->setMuted(true);

            const string path = ofToDataPath("webrender-test.xml", true);
            check(app.boxes.save(path), "save webrender composition");
            app.boxes.clear();
            check(app.boxes.load(path) == JPboxgroup::LoadResult::Success, "reload webrender composition");
            auto *loaded = app.boxes.boxes.empty() ? nullptr : dynamic_cast<JPbox_webrender *>(app.boxes.boxes[0]);
            check(loaded != nullptr && loaded->isMuted() && loaded->hasActiveUrl(), "custom state roundtrip");
            if (loaded && zoomIdx >= 0) {
                check(std::abs(loaded->parameters.getFloatValue(zoomIdx) - 1.5f) < 0.01f, "zoom parameter roundtrip");
            }
        }
        app.boxes.clear();
        ofLogNotice("webrender-test") << (passed ? "PASS" : "FAIL");
        return passed;
    }

    if (testMode && string(testMode) == "screen_capture") {
        bool passed=true;
        auto check=[&](bool ok,const string &message){if(!ok)ofLogError("screen_capture")<<message;passed=passed&&ok;};
        struct Fake : jp_screen::Backend { void stop() override {} };
        std::vector<std::shared_ptr<jp_screen::Mailbox>> sessions;
        auto *screen=new JPbox_screen([&](const string &){auto backend=std::make_unique<Fake>();sessions.push_back(backend->mailbox);return backend;});
        app.boxes.clear();screen->setup("screenCapture","PANTALLA");screen->setonoff(true);
        app.boxes.boxes.push_back(screen);app.activerender=0;
        screen->selectScreen();
#ifdef _WIN32
        screen->monitorChoices={{"test","Test"}};screen->selectMonitor(0);
#endif
        jp_screen::Frame frame;frame.width=80;frame.height=48;frame.rgba.resize(80*48*4);
        for(int y=0;y<48;++y)for(int x=0;x<80;++x){auto p=frame.rgba.data()+(y*80+x)*4;p[0]=y<24?240:10;p[1]=10;p[2]=y<24?10:240;p[3]=255;}
        sessions.back()->publish(frame);screen->setRenderPinned(true);screen->setRenderThisFrame(true);screen->update();screen->updateFBO();
        check(screen->transitionReady(),"first frame readiness");
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.selectOpenBoxByIndex(0);app.boxes.setControllers();
        ofPixels pixels;screen->fbo.readToPixels(pixels);
        auto top=pixels.getColor(pixels.getWidth()/2,pixels.getHeight()/3);
        auto bottom=pixels.getColor(pixels.getWidth()/2,pixels.getHeight()*2/3);
        check(top.r>top.b+100 && bottom.b>bottom.r+100,"screen texture orientation and colors");
        JPbox_shader effect;effect.setup("shaders/imageprocessing/transform.frag","screen transform");
        const int inlet=effect.fbohandlergroup.findIndexByName("textura1");
        check(inlet>=0,"shader texture inlet");
        if(inlet>=0){
            effect.fbohandlergroup.setFboPointer(&screen->fbo,&screen->name,inlet);
            effect.setonoff(true);effect.setRenderPinned(true);effect.setRenderThisFrame(true);effect.update();
            ofPixels transformed;effect.fbo.readToPixels(transformed);
            auto a=transformed.getColor(transformed.getWidth()/2,transformed.getHeight()/3);
            auto b=transformed.getColor(transformed.getWidth()/2,transformed.getHeight()*2/3);
            check(a.r>a.b+100 && b.b>b.r+100,"screen to shader preserves orientation");
        }
        effect.clear();
        screen->setonoff(false);screen->update();
        check(!screen->transitionReady() && screen->captureStatus().state==jp_screen::State::Stopped,"disabled screen releases capture");
        screen->selectScreen();
#ifdef _WIN32
        screen->monitorChoices={{"test","Test"}};screen->selectMonitor(0);
#endif
        frame.width=48;frame.height=80;frame.rgba.assign(48*80*4,255);sessions.back()->publish(frame);screen->update();
        check(screen->captureStatus().frame && screen->captureStatus().frame->width==48,"portrait resize");
        auto oldSession=sessions.back();
        screen->setWindowMode(true);
        check(screen->windowMode() && !screen->transitionReady(),"mode change clears output");
        oldSession->publish(frame);check(!oldSession->read().frame,"mode change rejects old frames");
        screen->selectScreen();
#ifdef _WIN32
        screen->monitorChoices={{"test","Test"}};screen->selectMonitor(0);
#endif
        sessions.back()->publish(frame);screen->update();
        check(screen->transitionReady(),"window mode accepts frames");
        // Repeated fullscreen/windowed transitions, including shrinking a texture.
        for(const auto size: {std::pair<int,int>{1920,1080},{640,360},{1280,720},{480,800},{1920,1080}}) {
            frame.width=size.first;frame.height=size.second;frame.rgba.resize(size_t(frame.width)*frame.height*4);
            for(size_t i=0;i<frame.rgba.size();i+=4){frame.rgba[i]=20;frame.rgba[i+1]=220;frame.rgba[i+2]=40;frame.rgba[i+3]=255;}
            sessions.back()->publish(frame);screen->update();screen->updateFBO();
            ofPixels resizedOutput;screen->fbo.readToPixels(resizedOutput);
            auto center=resizedOutput.getColor(resizedOutput.getWidth()/2,resizedOutput.getHeight()/2);
            check(center.g>200 && center.r<30 && center.b<50,"fullscreen resize keeps fresh pixels");
        }
        screen->parameters.setFloatValue(.7f,2);screen->parameters.setFloatLerpValue(.7f,2);
        const string path=ofToDataPath("screen-capture-test.xml",true);
        check(app.boxes.save(path),"save screen composition");
        const string xml=ofBufferFromFile(path).getText();
        check(xml.find("screenCapture")!=string::npos && xml.find("session_handle")==string::npos,"persistent identity without session");
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.copySelectedBoxes();app.boxes.pasteBoxes();
        check(app.boxes.boxes.size()==2,"duplicate screen");
        if(app.boxes.boxes.size()==2){auto *copy=dynamic_cast<JPbox_screen *>(app.boxes.boxes[1]);check(copy && copy->windowMode() && !copy->transitionReady() && copy->captureStatus().state==jp_screen::State::Idle,"duplicate does not capture");}
        app.boxes.clearSelection();app.boxes.toggleBoxSelection(0);app.boxes.deleteSelectedShader();
        check(!screen->transitionReady() && !sessions.back()->read().frame,"delete releases retained capture");
        sessions.back()->publish(frame);check(!sessions.back()->read().frame,"deleted callback ignored");
        app.boxes.graphUndoShortcut(false);
        check(screen->captureStatus().state==jp_screen::State::Stopped,"undo waits for explicit selection");
        app.boxes.graphUndoShortcut(true);
        app.boxes.clear();
        check(app.boxes.load(path)==JPboxgroup::LoadResult::Success,"reload screen composition");
        if(!app.boxes.boxes.empty()){
            auto *loaded=dynamic_cast<JPbox_screen *>(app.boxes.boxes[0]);
            check(loaded && loaded->captureStatus().state==jp_screen::State::Idle,"load does not request capture");
            if(loaded){check(loaded->windowMode(),"window mode roundtrip");check(std::abs(loaded->parameters.getFloatValue(2)-.7f)<.001f,"transform roundtrip");}
        }else check(false,"loaded box exists");
        app.boxes.clear();ofLogNotice("screen_capture")<<(passed?"PASS":"FAIL");return passed;
    }
	if (testMode && string(testMode) == "capture_lifecycle")
	{
		class CaptureProbe : public JPbox_shader
		{
		public:
			bool active = true;
			int stops = 0, starts = 0;
			bool *destroyed = nullptr;
			~CaptureProbe() override { if (destroyed) *destroyed = true; }
			void setCaptureActive(bool value) override
			{
				active = value;
				if (value) ++starts; else ++stops;
			}
		};
		class CaptureGroup : public JPbox_preset
		{
		public:
			CaptureGroup() { tipo = PRESETBOX; }
		};
		bool passed = true;
		auto check = [&](bool condition, const string &message) {
			if (!condition) {
				passed = false;
				ofLogError("capture_lifecycle") << message;
			}
		};
		for (bool grouped : {false, true})
		{
			app.boxes.clear();
			auto *probe = new CaptureProbe();
			probe->setup("shaders/imageprocessing/transform.frag", "capture probe");
			JPbox *root = probe;
			if (grouped)
			{
				// Two levels exercise recursive suspension when a group is deleted.
				for (int depth = 0; depth < 2; ++depth)
				{
					auto *group = new CaptureGroup();
					group->JPbox::setup("capture-group", "capture group");
					group->boxes.push_back(root);
					group->activeRender = 0;
					root = group;
				}
			}
			app.boxes.boxes.push_back(root);
			app.activerender = 0;
			app.boxes.toggleBoxSelection(0);
			app.boxes.deleteSelectedShader();
			check(app.boxes.boxes.empty() && !probe->active && probe->stops == 1,
				"delete did not release the retained box's capture");
			app.boxes.graphUndoShortcut(false);
			check(app.boxes.boxes.size() == 1 && app.boxes.boxes[0] == root &&
				probe->active && probe->starts == 1,
				"undo did not restore the same box and resume its capture");
			app.boxes.graphUndoShortcut(true);
			check(app.boxes.boxes.empty() && !probe->active && probe->stops == 2,
				"redo did not suspend capture again");
			app.boxes.clear();
		}
		bool destroyed = false;
		auto *shutdownProbe = new CaptureProbe();
		shutdownProbe->setup("shaders/imageprocessing/transform.frag", "shutdown probe");
		shutdownProbe->destroyed = &destroyed;
		app.boxes.boxes.push_back(shutdownProbe);
		app.shutdownApp();
		app.shutdownApp();
		check(destroyed && app.boxes.boxes.empty(),
			"shutdown did not destroy the live boxes");
		ofLogNotice("capture_lifecycle") << (passed ? "PASS" : "FAIL");
		return passed;
	}

    if (testMode && string(testMode) == "legacy_composition") return checkLegacyComposition(app);
    if (testMode && string(testMode) == "xml_drop") return checkXmlDrop(app);
    if (testMode && string(testMode) == "presets_custom_folders") return checkPresetsAndCustomFolders(app);
    if (testMode && string(testMode) == "startup_orientation") return checkStartupCaptureOrientation(app);
    if (testMode && string(testMode) == "transition_orientation") return checkTransitionOrientation(app);
    if (testMode && string(testMode) == "transition_catalog") return checkTransitionCatalog(app);
    if (testMode && string(testMode) == "session_fade") return checkSessionFade(app);
    if (testMode && string(testMode) == "cue_media") return checkCueMedia(app);
    if (testMode && string(testMode) == "text_input") return jp_text_input_test::run(app);
    if (testMode && string(testMode) == "shader_alpha_chain") return checkShaderAlphaChain(app);
    if (testMode && string(testMode) == "shared_review") return checkSharedReview(app);
    if (testMode && string(testMode) == "curation") return checkCuration(app);
    if (testMode && string(testMode) == "shader_names") return checkShaderNames(app);
    if (testMode && string(testMode) == "toasts") return checkToasts(app);
	if (testMode && string(testMode) == "curated_preview") return checkCuratedPreviewInspector(app);
	if (testMode && string(testMode) == "import_scroll") return checkImportScroll(app);
	if (testMode && string(testMode) == "nested_parameters")
        return checkNestedParameterLoad(app) && checkPersistenceModules();
	if (testMode && string(testMode) == "uniform_inventory") return writeUniformInventory();
	if (!checkUniformReload()) return false;
	if (testMode && string(testMode) == "uniform_parser") return true;
	if (!checkLoadSafety(app) || !checkSaveShortcut(app) || !checkImportPointer(app) || !checkPersistenceModules()) return false;
	if (testMode && (string(testMode) == "load_safety" ||
		string(testMode) == "architecture")) return true;
	// Several checks below probe the RENDERED output, which is drawn through
	// the MAIN crossfader - so an in-flight transition blends the probe with
	// whatever was on screen before and the colours come out wrong.
	//
	// The duration is a user setting persisted in settings.xml, so the harness
	// cannot assume any particular value: a slider left at 1100ms made
	// mediaSingleComposite fail on this machine and pass on a default one.
	// Collapse it for the duration of the run so no test is ever at the mercy
	// of a fade still running.
	const float restoreTransitionMs = app.boxes.getTransitionDurationMs();
	app.boxes.setTransitionDurationMs(1.0f);
	struct TransitionDurationRestore
	{
		ofApp &app; float value;
		~TransitionDurationRestore() { app.boxes.setTransitionDurationMs(value); }
	} transitionDurationRestore{app, restoreTransitionMs};

	if (std::getenv("GUIPPER_PERSISTENCE_TEST") == nullptr) return true;
	const std::string directory = ofToDataPath("uishots/persistence/", true);
	ofDirectory::createDirectory(directory, true, true);
	const std::string currentPath = directory + "current.xml";
	const std::string legacyPath = directory + "legacy.xml";
	const std::string invalidPath = directory + "invalid.xml";

	app.boxes.clear();
	app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag", 120, 180);
	if (app.boxes.boxes.empty()) return false;
	JPbox *box = app.boxes.boxes.front();
	if (box->parameters.getSize() < 2) return false;
	std::vector<std::string> names;
	for (int i = 0; i < box->parameters.getSize(); ++i)
		names.push_back(box->parameters.getName(i));
	int boolIndex = -1;
	for (int i = 0; i < box->parameters.getSize(); ++i)
		if (box->parameters.getType(i) == JPParameter::BOOL)
		{
			boolIndex = i;
			break;
		}
	if (boolIndex < 0) return false;
	box->parameters.setFloatValue(0.37f, 0);
	box->parameters.setFloatLerpValue(0.37f, 0);
	box->parameters.setRangeMin(0.12f, 0);
	box->parameters.setRangeMax(0.88f, 0);
	box->parameters.setRangeEnabled(false, 0);
	box->parameters.setmovetype(JPParameter::AUDIO, 0);
	box->parameters.setmovetype(JPParameter::STANDART, 0);
	box->parameters.setAudioSource(jp_audio::SRC_SNARE_LOGIC, 0);
	box->parameters.setAudioDiv(jp_audio::DIV_16, 0);
	box->parameters.setAudioBase(0.41f, 0);
	box->parameters.setAudioAmount(0.62f, 0);
	box->parameters.setAudioInvert(true, 0);
	box->parameters.setAudioThreshold(0.23f, 0);
	box->parameters.setAudioCurve(2.0f, 0);
	box->parameters.setAudioAttackMs(31.0f, 0);
	box->parameters.setAudioReleaseMs(777.0f, 0);
	box->parameters.setAudioDrivesSpeed(true, 0);
	box->parameters.setAudioSpeedDirection(JPParameter::SPEED_CENTRE, 0);
	box->parameters.getJParameter(0)->randomLocked = true;
	box->parameters.getJParameter(0)->defaultFloatValue = 0.62f;
	box->parameters.setBoolValue(true, boolIndex);
	box->parameters.getJParameter(boolIndex)->randomLocked = true;
	box->parameters.getJParameter(boolIndex)->defaultBoolValue = true;
	app.boxes.save(currentPath);
	bool shaderReload = false;
	bool feedbackFrames = false;
	if (auto *shader = dynamic_cast<JPbox_shader *>(box))
	{
		shader->reload();
		shaderReload = shader->parameters.getJParameter(0)->randomLocked &&
			!shader->parameters.getJParameter(0)->rangeEnabled &&
			near(shader->parameters.getRangeMin(0), 0.12f) &&
			near(shader->parameters.getRangeMax(0), 0.88f) &&
			near(shader->parameters.getNativeMin(0), 0.0f) &&
			near(shader->parameters.getNativeMax(0), 1.0f) &&
			near(shader->parameters.getJParameter(0)->defaultFloatValue, 0.62f) &&
			shader->parameters.getJParameter(boolIndex)->randomLocked &&
			shader->parameters.getJParameter(boolIndex)->defaultBoolValue;
		feedbackFrames = feedbackFramesWork(shader->shader);
	}

	app.boxes.clear(); app.boxes.load(currentPath);
	box = app.boxes.boxes.empty() ? nullptr : app.boxes.boxes.front();
	bool current = sameParameterOrder(box, names) &&
		box->parameters.getMovType(0) == JPParameter::STANDART &&
		box->parameters.getLastMovType(0) == JPParameter::AUDIO &&
		!box->parameters.getJParameter(0)->rangeEnabled &&
		near(box->parameters.getRangeMin(0), 0.12f) &&
		near(box->parameters.getRangeMax(0), 0.88f) &&
		near(box->parameters.getMin(0), 0.0f) &&
		near(box->parameters.getMax(0), 1.0f) &&
		box->parameters.getJParameter(0)->randomLocked &&
		near(box->parameters.getJParameter(0)->defaultFloatValue, 0.62f) &&
		box->parameters.getBoolValue(boolIndex) &&
		box->parameters.getJParameter(boolIndex)->randomLocked &&
		box->parameters.getJParameter(boolIndex)->defaultBoolValue &&
		box->parameters.getAudioSource(0) == jp_audio::SRC_SNARE_LOGIC &&
		box->parameters.getAudioDiv(0) == jp_audio::DIV_16 &&
		near(box->parameters.getAudioBase(0), 0.41f) &&
		near(box->parameters.getAudioAmount(0), 0.62f) &&
		box->parameters.getAudioInvert(0) &&
		near(box->parameters.getAudioThreshold(0), 0.23f) &&
		near(box->parameters.getAudioCurve(0), 2.0f) &&
		near(box->parameters.getAudioAttackMs(0), 31.0f) &&
		near(box->parameters.getAudioReleaseMs(0), 777.0f) &&
		box->parameters.getAudioDrivesSpeed(0) &&
		box->parameters.getAudioSpeedDirection(0) == JPParameter::SPEED_CENTRE;
	if (current)
	{
		box->parameters.getJParameter(0)->toggleAutomation();
		current = box->parameters.getMovType(0) == JPParameter::AUDIO;
	}

	ofXml legacy; legacy.load(currentPath); removeAudioFields(legacy); legacy.save(legacyPath);
	app.boxes.clear(); app.boxes.load(legacyPath);
	box = app.boxes.boxes.empty() ? nullptr : app.boxes.boxes.front();
	const bool old = sameParameterOrder(box, names) &&
		!box->parameters.getJParameter(0)->rangeEnabled &&
		near(box->parameters.getRangeMin(0), 0.12f) &&
		near(box->parameters.getRangeMax(0), 0.88f) &&
		near(box->parameters.getMin(0), 0.0f) &&
		near(box->parameters.getMax(0), 1.0f) &&
		box->parameters.getLastMovType(0) == JPParameter::OSC &&
		!box->parameters.getJParameter(0)->randomLocked &&
		!box->parameters.getJParameter(boolIndex)->randomLocked &&
		!box->parameters.getJParameter(boolIndex)->defaultBoolValue &&
		box->parameters.getAudioSource(0) == jp_audio::SRC_LOW &&
		box->parameters.getAudioDiv(0) == jp_audio::DIV_1 &&
		near(box->parameters.getAudioAmount(0), 1.0f) &&
		!box->parameters.getAudioInvert(0) &&
		near(box->parameters.getAudioThreshold(0), 0.0f) &&
		near(box->parameters.getAudioCurve(0), 1.0f) &&
		near(box->parameters.getAudioAttackMs(0), 8.0f) &&
		near(box->parameters.getAudioReleaseMs(0), 250.0f) &&
		!box->parameters.getAudioDrivesSpeed(0) &&
		box->parameters.getAudioSpeedDirection(0) == JPParameter::SPEED_CENTRE;

	ofXml invalid; invalid.load(currentPath);
	auto param = invalid.getChild("box").getChild("parameters").getChild("param");
	param.getChild("audiosource").set(999);
	param.getChild("audiodiv").set(-99);
	param.getChild("audiobase").set(5.0f);
	param.getChild("audioamount").set(-2.0f);
	param.getChild("audiothreshold").set(4.0f);
	param.getChild("audiocurve").set(99.0f);
	param.getChild("audioattackms").set(-1.0f);
	param.getChild("audioreleasems").set(99999.0f);
	param.getChild("audiospeeddirection").set(99);
	param.getChild("lastmovtype").set(999);
	param.getChild("defaultvalue").set(99.0f);
	invalid.save(invalidPath);
	app.boxes.clear(); app.boxes.load(invalidPath);
	box = app.boxes.boxes.empty() ? nullptr : app.boxes.boxes.front();
	const bool clamped = sameParameterOrder(box, names) &&
		box->parameters.getLastMovType(0) == JPParameter::OSC &&
		near(box->parameters.getJParameter(0)->defaultFloatValue, 1.0f) &&
		box->parameters.getAudioSource(0) == jp_audio::SRC_COUNT - 1 &&
		box->parameters.getAudioDiv(0) == jp_audio::DIV_1 &&
		near(box->parameters.getAudioBase(0), 1.0f) &&
		near(box->parameters.getAudioAmount(0), 0.0f) &&
		near(box->parameters.getAudioThreshold(0), 0.99f) &&
		near(box->parameters.getAudioCurve(0), 5.0f) &&
		near(box->parameters.getAudioAttackMs(0), 0.0f) &&
		near(box->parameters.getAudioReleaseMs(0), 5000.0f) &&
		box->parameters.getAudioSpeedDirection(0) == JPParameter::SPEED_CENTRE;

	bool midiRange = false;
	bool midiAudioAmount = false;
	bool oscIndexed = false;
	if (box != nullptr)
	{
		JPParameter *parameter = box->parameters.getJParameter(0);
		parameter->setAutomationMode(JPParameter::STANDART);
		parameter->setRangeStart(0.2f);
		parameter->setRangeEnd(0.6f);
		parameter->setRangeEnabled(true);
		if (app.boxes.selectOpenBoxByIndex(0) &&
			app.boxes.setOpenBoxParameterAtIndex(0, 0.0f))
		{
			const bool low = near(parameter->floatValue, 0.2f);
			app.boxes.setOpenBoxParameterAtIndex(0, 1.0f);
			const bool high = near(parameter->floatValue, 0.6f);
			parameter->setRangeStart(0.4f);
			parameter->setRangeEnd(0.4f);
			app.boxes.setOpenBoxParameterAtIndex(0, 0.75f);
			const bool zeroWidth = near(parameter->floatValue, 0.4f) &&
				std::isfinite(parameter->floatValue);
			midiRange = low && high && zeroWidth;
		}
		parameter->setAutomationMode(JPParameter::AUDIO);
		parameter->audioAmount = 0.15f;
		parameter->speed = 0.42f;
		if (app.boxes.setOpenBoxParameterAtIndex(0, 0.73f))
		{
			midiAudioAmount = near(parameter->audioAmount, 0.73f) &&
				near(parameter->speed, 0.42f);
		}
		parameter->setAutomationMode(JPParameter::STANDART);
		parameter->setRangeEnabled(false);
		parameter->floatValue = parameter->floatLerpValue = 0.31f;
		app.boxes.listenToOsc("/openguinumber/0", 0.55f);
		const bool validOsc = near(parameter->floatValue, 0.55f);
		app.boxes.listenToOsc("/openguinumber/999", 0.91f);
		app.boxes.listenToOsc("/openguinumber/-1", 0.91f);
		app.boxes.listenToOsc("/openguinumber/0/extra", 0.91f);
		const bool invalidOscIgnored = near(parameter->floatValue, 0.55f);
		parameter->setAutomationMode(JPParameter::AUDIO);
		app.boxes.listenToOsc("/openguinumber/0", 0.91f);
		const bool automatedOscIgnored = near(parameter->floatValue, 0.55f);
		oscIndexed = validOsc && invalidOscIgnored && automatedOscIgnored;
		parameter->setAutomationMode(JPParameter::STANDART);
	}

	bool cueState = false;
	if (box != nullptr && app.boxes.selectOpenBoxByIndex(0))
	{
		JPParameter *real = box->parameters.getJParameter(0);
		real->randomLocked = false;
		real->defaultFloatValue = 0.15f;
		// Explicitly OFF on the live parameter: the round-trip case above left
		// it on, and an assertion that starts out already true tests nothing.
		real->audioDrivesSpeed = false;
		real->setRangeStart(0.1f);
		real->setRangeEnd(0.9f);
		real->setRangeEnabled(false);
		if (startCueAndWait(app.boxes,0))
		{
			JPbox *draftBox = app.boxes.getInspectorBox();
			JPParameter *draft = draftBox != nullptr ?
				draftBox->parameters.getJParameter(0) : nullptr;
			if (draft != nullptr && draft != real)
			{
				draft->randomLocked = true;
				draft->defaultFloatValue = 0.73f;
				draft->setRangeStart(0.25f);
				draft->setRangeEnd(0.75f);
				draft->setRangeEnabled(true);
				// Audio-driven speed rides along: it is copied field by field
				// on apply, which is exactly the path a new parameter field
				// gets forgotten in - it survives editing and vanishes the
				// moment the cue lands.
				draft->audioDrivesSpeed = true;
				app.boxes.setOpenBoxParameterAtIndex(0, 0.5f);
				if (app.boxes.applyCue() && finishCueWork(app.boxes))
				{
					const bool applied = real->randomLocked && real->rangeEnabled &&
						near(real->min, 0.25f) && near(real->max, 0.75f) &&
						near(real->defaultFloatValue, 0.73f) &&
						real->audioDrivesSpeed;
					app.boxes.clearCue();
					real->randomLocked = false;
					real->defaultFloatValue = 0.15f;
					real->audioDrivesSpeed = false;
					real->setRangeEnabled(false);
					if (startCueAndWait(app.boxes,0))
					{
						draftBox = app.boxes.getInspectorBox();
						draft = draftBox != nullptr ?
							draftBox->parameters.getJParameter(0) : nullptr;
						if (draft != nullptr && draft != real)
						{
							draft->randomLocked = true;
							draft->defaultFloatValue = 0.91f;
							app.boxes.setOpenBoxParameterAtIndex(0, 0.5f);
							app.boxes.clearCue();
							cueState = applied && !real->randomLocked && !real->rangeEnabled &&
								near(real->defaultFloatValue, 0.15f);
						}
					}
				}
			}
		}
		app.boxes.clearCue();
	}

	const bool modeMemory = automationModeMemoryWorks();
	const bool pressOrigin = pressOriginGatingWorks();
	const bool speedDirections = speedDirectionsWork();
	const bool cycleStepBack = cycleStepBackWorks();
	const bool rangeCapture = rangeCaptureWorks();
	const bool lockDefault = lockAndDefaultWork();
	bool mediaState = false, mediaAlpha = false, mediaMotionClear = false,
		mediaStraightMix = false, mediaSingleComposite = false,
		mediaPausePreserves = false,
		mediaBoundary = false, mediaTransforms = false;
	bool quickImages = false;
	bool imageAsyncLoad = false;
	bool mediaFitReload = true;
	{
		JPQuickImageStackState source;
		JPQuickImageLayerState a;
		a.id = 7; a.path = "missing/overlay.png"; a.name = "overlay";
		a.center.set(-0.2f, 1.3f); a.size.set(0.25f, 0.4f);
		a.rotationDegrees = 90.0f; a.opacity = 0.42f;
		a.media.playing = false; a.media.rate = 1.75f;
		// The link to the box that feeds this layer has to survive a save, or a
		// reloaded composition draws the still file and quietly drops whatever
		// effect chain was patched in front of it.
		a.sourceUid = "quickimage-source-uid";
		source.layers.push_back(a); source.nextId = 8;
		ofXml xml; jp_quick_image::saveStack(xml, source);
		JPQuickImageStackState loaded;
		jp_quick_image::loadStack(xml, loaded);
		ofXml legacy; legacy.appendChild("activerender").set(0);
		JPQuickImageStackState legacyLoaded;
		legacyLoaded.layers.push_back(a);
		jp_quick_image::loadStack(legacy, legacyLoaded);
		const bool hit = jp_quick_image::hitTest(loaded.layers.front(),
			loaded.layers.front().center);
		const bool miss = !jp_quick_image::hitTest(loaded.layers.front(),
			loaded.layers.front().center + ofVec2f(1.0f, 1.0f));
		quickImages = loaded == source && legacyLoaded.layers.empty() &&
			legacyLoaded.nextId == 1 && hit && miss;
	}
	{
		const ofRectangle custom = jp_media::transformedRect(400, 200,
			1000, 1000, JPMediaFitMode::Custom, .5f, .5f, .5f, .5f, 1.0f, .5f, .5f);
		const ofRectangle fit = jp_media::transformedRect(400, 200,
			1000, 1000, JPMediaFitMode::Fit, .5f, .5f, .5f, .5f, 1.0f, .5f, .5f);
		const ofRectangle zoomed = jp_media::transformedRect(400, 200,
			1000, 1000, JPMediaFitMode::Fit, .5f, .5f, .5f, .5f, 2.0f, .5f, .5f);
		const ofRectangle videoFit = jp_media::transformedRect(400, 200,
			1000, 1000, JPMediaFitMode::Fit, .5f, .5f, .5f, .5f, 1.0f, .5f, 1.0f);
		mediaTransforms = near(custom.x, 250.0f) && near(custom.y, 250.0f) &&
			near(custom.width, 500.0f) && near(custom.height, 500.0f) &&
			near(fit.x, 0.0f) && near(fit.y, 250.0f) &&
			near(fit.width, 1000.0f) && near(fit.height, 500.0f) &&
			near(zoomed.x, -500.0f) && near(zoomed.y, 0.0f) &&
			near(zoomed.width, 2000.0f) && near(zoomed.height, 1000.0f) &&
			near(videoFit.x, fit.x) && near(videoFit.y, fit.y) &&
			near(videoFit.width, fit.width) && near(videoFit.height, fit.height);

		JPMediaState state; state.fitMode=JPMediaFitMode::Fill;
		state.loopMode=JPMediaLoopMode::PingPong; state.position=0.42f;
		state.rangeIn=0.2f; state.rangeOut=0.8f; state.rate=1.75f;
		state.playing=false; state.reverse=true; state.muted=false; state.volume=0.35f;
		ofXml root; auto node=root.appendChild("box"); jp_media::save(node,state);
		JPMediaState loaded; mediaState=jp_media::load(node,loaded) &&
			jp_media::transformVersion(node)==2 &&
			loaded.fitMode==state.fitMode && loaded.loopMode==state.loopMode &&
			near(loaded.position,state.position) && near(loaded.rangeIn,state.rangeIn) &&
			near(loaded.rangeOut,state.rangeOut) && near(loaded.rate,state.rate) &&
			loaded.playing==state.playing && loaded.reverse==state.reverse &&
			loaded.muted==state.muted && near(loaded.volume,state.volume);
		JPMediaState boundary; boundary.rangeIn=.2f;boundary.rangeOut=.8f;
		boundary.loopMode=JPMediaLoopMode::PingPong;float p=.9f;
		mediaBoundary=jp_media::applyBoundary(boundary,p)&&near(p,.7f)&&boundary.reverse;

		ofPixels px;px.allocate(2,2,OF_PIXELS_RGBA);
		for(int y=0;y<2;++y)for(int x=0;x<2;++x)px.setColor(x,y,ofColor(255,0,0,255));
		px.setColor(0,0,ofColor(0,0,0,0)); const string alphaPath=directory+"alpha.png";
		ofSaveImage(px,alphaPath);
		imageAsyncLoad=asyncImageLoadMatches(alphaPath);
		app.boxes.clear();app.boxes.addBox(alphaPath,120,180);
		auto *image=app.boxes.boxes.empty()?nullptr:dynamic_cast<JPbox_image*>(app.boxes.boxes.front());
		if(image)
		{
			image->setonoff(true); image->media=state; image->media.fitMode=JPMediaFitMode::Stretch;
			image->parameters.setFloatValue(1.75f, 5);
			image->parameters.setFloatLerpValue(1.75f, 5);
			const bool alphaReady=waitForMedia(image,image);
			ofPixels out; image->fbo.readToPixels(out);
			mediaAlpha=alphaReady&&out.isAllocated()&&out.getColor(0,0).a<8;
			const string mediaPath=directory+"media.xml"; app.boxes.save(mediaPath);
			app.boxes.clear();app.boxes.load(mediaPath);
			auto *restored=app.boxes.boxes.empty()?nullptr:dynamic_cast<JPbox_image*>(app.boxes.boxes.front());
			mediaState=mediaState&&restored&&restored->media.fitMode==JPMediaFitMode::Stretch&&
				restored->media.loopMode==state.loopMode&&near(restored->media.position,state.position)&&
				near(restored->media.rangeIn,state.rangeIn)&&near(restored->media.rangeOut,state.rangeOut)&&
				near(restored->media.rate,state.rate)&&restored->media.playing==state.playing&&
				restored->parameters.getSize()>5&&
				restored->parameters.getName(5)=="scale ratio"&&
				near(restored->parameters.getFloatValue(5),1.75f)&&
				near(restored->parameters.getNativeMin(5),.1f)&&
				near(restored->parameters.getNativeMax(5),4.0f);
		}

		// A loaded fit must survive the FIRST FRAME after the load, not just the
		// load itself. The legacy `strech` bool shadows media.fitMode at
		// runtime, and the existing check above uses Stretch - the one value
		// whose shadow happens to agree with a freshly constructed box, which
		// is why this went unnoticed.
		{
			const string fitPath = directory + "mediafit.xml";
			for (JPMediaFitMode mode : {JPMediaFitMode::Original,
				JPMediaFitMode::Fit, JPMediaFitMode::Fill})
			{
				app.boxes.clear();
				app.boxes.addBox(alphaPath, 120, 180);
				auto *fitBox = app.boxes.boxes.empty() ? nullptr :
					dynamic_cast<JPbox_image *>(app.boxes.boxes.front());
				if (fitBox == nullptr) { mediaFitReload = false; break; }
				fitBox->setonoff(true);
				if (!waitForMedia(fitBox, fitBox))
				{
					mediaFitReload = false;
					break;
				}
				fitBox->media.fitMode = mode;
				// A frame BEFORE saving, because that is the state a real
				// composition is saved from: the box has been on screen, so
				// the legacy `strech` parameter has already been synced down
				// from fitMode. Saving without it stores the constructor's
				// default and the reload accidentally agrees with itself.
				fitBox->update();
				app.boxes.save(fitPath);
				app.boxes.clear();
				app.boxes.load(fitPath);
				auto *back = app.boxes.boxes.empty() ? nullptr :
					dynamic_cast<JPbox_image *>(app.boxes.boxes.front());
				if (back == nullptr) { mediaFitReload = false; break; }
				if (back->media.fitMode != mode)
				{
					mediaFitReload = false;
					ofLogNotice("mediafit") << "fit " << (int)mode
						<< " came back as " << (int)back->media.fitMode
						<< " straight from load";
					break;
				}
				// The clobber happens in updateFBO, so it takes a frame.
				back->update();
				if (back->media.fitMode != mode)
				{
					mediaFitReload = false;
					ofLogNotice("mediafit") << "fit " << (int)mode
						<< " survived the load but became "
						<< (int)back->media.fitMode << " on the first frame";
					break;
				}
			}
		}

		// The master transition canvas must erase transparent pixels when media
		// moves. Otherwise the old position remains visible as a trail.
		ofFbo moving, probe;
		moving.allocate(32,32);probe.allocate(32,32);
		auto drawHalf=[&](bool right)
		{
			moving.begin();ofClear(0,0,0,0);ofEnableBlendMode(OF_BLENDMODE_DISABLED);
			ofSetColor(255,0,255,255);ofDrawRectangle(right?16:0,0,16,32);
			moving.end();ofEnableAlphaBlending();
		};
		TransitionSR movingTransition;movingTransition.setup();
		movingTransition.setFboPointer1(&moving);movingTransition.setFboPointer2(&moving);
		movingTransition.setLerpValue(1.0f);
		drawHalf(false);movingTransition.update();
		drawHalf(true);movingTransition.update();
		probe.begin();ofClear(0,0,0,0);ofEnableBlendMode(OF_BLENDMODE_DISABLED);
		movingTransition.draw(0,0,32,32);probe.end();ofEnableAlphaBlending();
		ofPixels moved;probe.readToPixels(moved);
		mediaMotionClear=moved.isAllocated()&&moved.getColor(4,16).a<8&&
			moved.getColor(28,16).a>247;

		// Preset crossfades interpolate straight RGBA. Rendering into an empty
		// FBO with blending disabled must retain the average color and alpha,
		// rather than alpha-compositing either child over the other.
		ofFbo mixFirst,mixSecond,mixProbe;
		mixFirst.allocate(16,16);mixSecond.allocate(16,16);mixProbe.allocate(16,16);
		auto clearStraight=[](ofFbo &target,const ofColor &color)
		{
			target.begin();ofEnableBlendMode(OF_BLENDMODE_DISABLED);ofClear(color);
			target.end();ofEnableAlphaBlending();
		};
		clearStraight(mixFirst,ofColor(240,40,180,64));
		clearStraight(mixSecond,ofColor(40,200,20,192));
		TransitionSR straightTransition;straightTransition.setup();
		const bool mixed=straightTransition.renderStraightMix(&mixFirst,&mixSecond,
			0.5f,mixProbe);
		ofPixels mixedPixels;mixProbe.readToPixels(mixedPixels);
		if(mixed&&mixedPixels.isAllocated())
		{
			const ofColor sample=mixedPixels.getColor(8,8);
			mediaStraightMix=std::abs(int(sample.r)-140)<=3&&
				std::abs(int(sample.g)-120)<=3&&std::abs(int(sample.b)-100)<=3&&
				std::abs(int(sample.a)-128)<=3;
		}

		// The presentation stage performs exactly one source-over operation.
		// Use two boxes because the old path drew an extra pass only when the
		// graph contained more than one box.
		app.boxes.addBox(alphaPath,220,180);
		app.boxes.requestSetActiveRender(0,false);
		for(int i=0;i<55;++i) app.boxes.update();
		if(!app.boxes.boxes.empty()&&app.boxes.boxes.front()->fbo.isAllocated())
		{
			ofFbo &activeFbo=app.boxes.boxes.front()->fbo;
			clearStraight(activeFbo,ofColor(255,59,183,64));
			app.boxes.boxes.front()->setonoff(false);
			app.boxes.boxes.front()->update();
			ofPixels heldPixels;activeFbo.readToPixels(heldPixels);
			if(heldPixels.isAllocated())
			{
				const ofColor held=heldPixels.getColor(activeFbo.getWidth()/2,
					activeFbo.getHeight()/2);
				mediaPausePreserves=std::abs(int(held.r)-255)<=2&&
					std::abs(int(held.g)-59)<=2&&std::abs(int(held.b)-183)<=2&&
					std::abs(int(held.a)-64)<=2;
			}
			ofFbo finalProbe;finalProbe.allocate(32,32);
			auto presentSolid=[&](const ofColor &background)
			{
				finalProbe.begin();ofEnableBlendMode(OF_BLENDMODE_DISABLED);
				ofClear(background);ofEnableAlphaBlending();
				app.boxes.draw_activerender(32,32);
				finalProbe.end();ofEnableAlphaBlending();
				ofPixels pixels;finalProbe.readToPixels(pixels);
				return pixels.isAllocated()?pixels.getColor(16,16):ofColor();
			};
			auto closeColor=[](const ofColor &actual,const ofColor &expected)
			{
				return std::abs(int(actual.r)-int(expected.r))<=4&&
					std::abs(int(actual.g)-int(expected.g))<=4&&
					std::abs(int(actual.b)-int(expected.b))<=4;
			};
			const ofColor overBlack=presentSolid(ofColor(0,0,0,255));
			const ofColor overWhite=presentSolid(ofColor(255,255,255,255));
			finalProbe.begin();ofEnableBlendMode(OF_BLENDMODE_DISABLED);
			ofClear(0,0,0,255);ofSetRectMode(OF_RECTMODE_CORNER);
			ofSetColor(255);ofDrawRectangle(16,0,16,32);
			ofEnableAlphaBlending();app.boxes.draw_activerender(32,32);
			finalProbe.end();ofEnableAlphaBlending();
			ofPixels checkerPixels;finalProbe.readToPixels(checkerPixels);
			mediaSingleComposite=checkerPixels.isAllocated()&&
				closeColor(overBlack,ofColor(64,15,46))&&
				closeColor(overWhite,ofColor(255,206,237))&&
				closeColor(checkerPixels.getColor(8,16),ofColor(64,15,46))&&
				closeColor(checkerPixels.getColor(24,16),ofColor(255,206,237));
		}
	}
	// A still image must composite once and then stop. The skip is invisible on
	// screen by design, so without this a change that invalidates the render
	// signature every frame would silently restore a full render-resolution
	// pass per image box per frame and nothing would look wrong.
	bool mediaSkipsStatic = true;
	{
		const string stillPath = ofToDataPath("guipper.png", true);
		if (ofFile::doesFileExist(stillPath))
		{
			app.boxes.clear();
			app.boxes.addBox(stillPath, 120, 180);
			if (!app.boxes.boxes.empty())
			{
				JPbox *box = app.boxes.boxes.front();
				box->setonoff(true);
				// Let the load settle; each of these may legitimately render.
				for (int i = 0; i < 30; ++i) box->update();
				jp_box_media_stats::beginFrame();
				const int before = jp_box_media_stats::getRendered();
				(void)before;
				// Nothing touches the transform here, so every one of these
				// updates should take the skip path.
				for (int i = 0; i < 20; ++i) box->update();
				jp_box_media_stats::beginFrame();
				mediaSkipsStatic = jp_box_media_stats::getRendered() == 0 &&
					jp_box_media_stats::getSkipped() == 20;

				// ...and a transform change must break the skip immediately,
				// or edits would not show up until something else invalidated.
				box->parameters.setFloatValue(0.75f, 0);
				box->update();
				jp_box_media_stats::beginFrame();
				mediaSkipsStatic = mediaSkipsStatic &&
					jp_box_media_stats::getRendered() == 1;
			}
			app.boxes.clear();
		}
	}
	// Video transport turnaround. GStreamer parks on the last frame's
	// timestamp and raises EOS rather than reporting the nominal end - measured
	// at 0.999977 on a 431 frame clip - so a bare `position >= rangeOut` test
	// never fires. That left ping-pong stuck on the final frame forever and
	// loop unable to wrap. Only the forward end was affected: seeking to zero
	// is exact, so reverse toward the start always worked, which is what made
	// the bug look like "reverse is broken" rather than "the end is broken".
	bool mediaTurnaround = true;
	{
		const string clipPath = ofToDataPath("vid/kinect.mov", true);
		if (ofFile::doesFileExist(clipPath))
		{
			app.boxes.clear();
			app.boxes.addBox(clipPath, 120, 180);
			auto *target = app.boxes.boxes.empty() ? nullptr :
				dynamic_cast<JPMediaInspectable *>(app.boxes.boxes.front());
			if (target != nullptr)
			{
				JPbox *vbox = app.boxes.boxes.front();
				vbox->setonoff(true);
				for (int i = 0; i < 400 && !(target->mediaReady() &&
					target->mediaFrameCount() > 1); ++i)
				{
					vbox->update();
					ofSleepMillis(10);
				}
				if (target->mediaReady())
				{
					JPMediaState &s = target->mediaState();
					s.loopMode = JPMediaLoopMode::PingPong;
					s.reverse = false;
					s.playing = true;
					target->mediaSeek(0.95f);
					// Long enough to reach the end and come back off it.
					for (int i = 0; i < 140 && !s.reverse; ++i)
					{
						vbox->update();
						ofSleepMillis(16);
					}
					const float turnPosition = s.position;
					for (int i = 0; i < 30; ++i)
					{
						vbox->update();
						ofSleepMillis(16);
					}
					// It must both flip direction AND actually move away from
					// the end - flipping a flag while parked would still be a
					// frozen picture.
					mediaTurnaround = s.reverse && s.position < turnPosition;

					// Now the same turnaround at the OTHER end, with IN at the
					// very start of the file. Reverse reaching frame zero is an
					// end-of-segment for the backend, so it raises EOS there
					// too - and that flag stays raised until a new buffer
					// arrives, well after the direction has flipped. Anything
					// that treats a latched EOS as "at the end of the range"
					// bounces the clip straight back and it freezes near the
					// start. With IN mid-file the backend never reaches frame
					// zero, no EOS is raised, and the bug hides.
					s.rangeIn = 0.0f;
					s.rangeOut = 1.0f;
					s.loopMode = JPMediaLoopMode::PingPong;
					s.reverse = true;
					s.playing = true;
					target->mediaSeek(0.02f);
					for (int i = 0; i < 120 && s.reverse; ++i)
					{
						vbox->update();
						ofSleepMillis(16);
					}
					// It should now be running forward, away from the start.
					const float startTurn = s.position;
					for (int i = 0; i < 40; ++i)
					{
						vbox->update();
						ofSleepMillis(16);
					}
					mediaTurnaround = mediaTurnaround && !s.reverse &&
						s.position > startTurn;

					// NOTE: a second phase that drove a full ping-pong cycle
					// with IN at frame zero used to live here. It was removed
					// because it set `reverse` and then seeked from outside the
					// update loop, which issues two conflicting seeks before
					// the new direction has reached the backend - something the
					// inspector cannot do, since every control it offers is
					// applied inside updateFBO. It was failing on its own
					// artificial setup rather than on a real defect.
				}
			}
			app.boxes.clear();
		}
	}
	// Speed-drag stress. Every rate change becomes a FLUSH|ACCURATE
	// gst_element_seek, and dragging the slider produces one per frame.
	if (std::getenv("GUIPPER_SPEED_STRESS"))
	{
		const string clip = ofToDataPath("vid/kinect.mov", true);
		if (ofFile::doesFileExist(clip))
		{
			app.boxes.clear();
			app.boxes.addBox(clip, 120, 180);
			auto *t = app.boxes.boxes.empty() ? nullptr :
				dynamic_cast<JPMediaInspectable *>(app.boxes.boxes.front());
			if (t != nullptr)
			{
				JPbox *vb = app.boxes.boxes.front();
				vb->setonoff(true);
				for (int i = 0; i < 400 && !t->mediaReady(); ++i)
				{ vb->update(); ofSleepMillis(10); }
				JPMediaState &s = t->mediaState();
				s.playing = true; s.reverse = false;
				s.loopMode = JPMediaLoopMode::Loop;
				ofLogNotice("speedstress") << "begin sweep";
				// Sweep like a dragged slider: a new rate every single frame.
				for (int i = 0; i < 240; ++i)
				{
					const float phase = (float)i / 240.0f;
					s.rate = 0.25f + 3.75f * std::abs(std::sin(phase * 6.283f));
					vb->update();
					ofSleepMillis(16);
					if (i % 30 == 0)
						ofLogNotice("speedstress") << i << " rate=" << s.rate
							<< " pos=" << s.position;
				}
				ofLogNotice("speedstress") << "sweep survived";
				// Now alternate direction AND rate together, the worst case.
				for (int i = 0; i < 120; ++i)
				{
					s.rate = (i % 2 == 0) ? 0.25f : 4.0f;
					if (i % 7 == 0) s.reverse = !s.reverse;
					vb->update();
					ofSleepMillis(16);
				}
				ofLogNotice("speedstress") << "direction thrash survived pos="
					<< s.position;
			}
			app.boxes.clear();
		}
	}
	// A MIDI knob bound to slot 0 must move the first slider the inspector
	// shows, and the media boxes must not offer bind slots for the four
	// parameters their transport card owns (strech/speed/position/play) - those
	// are not drawn as sliders, so a slot on them is an invisible target.
	bool mediaMidiIndex = true;
	{
		const string clip = ofToDataPath("vid/kinect.mov", true);
		if (ofFile::doesFileExist(clip))
		{
			app.boxes.clear();
			app.boxes.addBox(clip, 120, 180);
			if (!app.boxes.boxes.empty())
			{
				JPbox *vb = app.boxes.boxes.front();
				vb->setonoff(true);
				for (int i = 0; i < 200 && vb->parameters.getSize() < 9; ++i)
				{ vb->update(); ofSleepMillis(10); }
				// Open it in the inspector so the controller array is built.
				app.boxes.selectOpenBoxByIndex(0);
				vb->update();
				const int count = vb->parameters.getSize();
				ofLogNotice("midiindex") << "params=" << count
					<< " controllers=" << app.boxes.controllers.size();
				if (count > 0)
				{
					JPParameter *first = app.boxes.getOpenParameterAtIndex(0);
					const string firstName = first ? first->name : "<null>";
					const int ratioIndex =
						app.boxes.resolveBindableParameterIndex(vb, 0);
					const float before =
						vb->parameters.getFloatValue(ratioIndex);
					const bool applied =
						app.boxes.setOpenBoxParameterAtIndex(0, 0.85f);
					const float after =
						vb->parameters.getFloatValue(ratioIndex);
					ofLogNotice("midiindex") << "index0 name=" << firstName
						<< " applied=" << applied
						<< " before=" << before << " after=" << after;
					// Slot order must match the inspector: scale ratio, then
					// scalex, scaley, offsetx, offsety, then the four the
					// transport card owns.
					const char *expected[] = {"scale ratio", "scalex", "scaley",
						"offsetx", "offsety"};
					bool orderOk = true;
					for (int sl = 0; sl < 5; ++sl)
					{
						JPParameter *p = app.boxes.getOpenParameterAtIndex(sl);
						if (p == nullptr || p->name != expected[sl])
						{
							orderOk = false;
							ofLogNotice("midiindex") << "slot " << sl
								<< " expected " << expected[sl] << " got "
								<< (p ? p->name : std::string("<null>"));
						}
					}
					// Exactly five slots: the nine parameters minus the four
					// the transport card owns.
					const int slots = app.boxes.getOpenParameterCount();
					mediaMidiIndex = applied && orderOk && slots == 5 &&
						firstName == "scale ratio" &&
						app.boxes.getOpenParameterAtIndex(5) == nullptr &&
						std::abs(after-before) > 0.0001f;
					ofLogNotice("midiindex") << "slots=" << slots;
				}
			}
			app.boxes.clear();
		}
	}
	// The camera box now carries "scale ratio" too, and it must obey the same
	// rule as the media boxes: the row drawn first is the slot bound first.
	// Unlike them nothing is excluded - a camera's `strech` is an ordinary
	// slider, not a transport control - so slots must equal parameter count.
	bool camScaleRatio = true;
	{
		app.boxes.clear();
		app.boxes.addBox("cam", 120, 180);
		if (!app.boxes.boxes.empty())
		{
			JPbox *cb = app.boxes.boxes.front();
			app.boxes.selectOpenBoxByIndex(0);
			cb->update();
			JPParameter *first = app.boxes.getOpenParameterAtIndex(0);
			const int slots = app.boxes.getOpenParameterCount();
			bool hasRatio = false;
			for (int k = 0; k < cb->parameters.getSize(); ++k)
				if (cb->parameters.getName(k) == "scale ratio") hasRatio = true;
			// Slot order is only half of it. The ROW has to be drawn first too
			// - when these disagreed, the panel showed one order and the knobs
			// followed another. Compare the actual laid-out y positions.
			float ratioY = 1e9f, scalexY = -1.0f;
			for (int k = 0; k < (int)app.boxes.controllers.size() &&
				k < cb->parameters.getSize(); ++k)
			{
				if (app.boxes.controllers[k] == nullptr) continue;
				const string n = cb->parameters.getName(k);
				if (n == "scale ratio") ratioY = app.boxes.controllers[k]->y;
				else if (n == "scalex") scalexY = app.boxes.controllers[k]->y;
			}
			const bool drawnFirst = ratioY < scalexY;
			camScaleRatio = hasRatio && first != nullptr &&
				first->name == "scale ratio" &&
				slots == cb->parameters.getSize() && drawnFirst;
			// The panel must measure its rows, not twice its rows. The row
			// positions were computed by the canonical pass while the main
			// loop advanced the cursor again on top of them, so the inspector
			// reported roughly double the height and left dead space under the
			// last slider.
			float rowSpan = 0.0f;
			for (int k = 0; k < (int)app.boxes.controllers.size() &&
				k < cb->parameters.getSize(); ++k)
			{
				JPcontroller *c = app.boxes.controllers[k];
				if (c == nullptr || c->height <= 0.0f) continue;
				rowSpan = std::max(rowSpan, c->y + c->height);
			}
			const float contentH = app.boxes.getInspectorContentHeight();
			// Generous: catching a 2x overshoot, not policing padding.
			const bool heightSane = rowSpan > 0.0f &&
				contentH < rowSpan * 1.5f;
			camScaleRatio = camScaleRatio && heightSane;
			ofLogNotice("camratio") << "ratioY=" << ratioY
				<< " scalexY=" << scalexY << " drawnFirst=" << drawnFirst
				<< " rowSpan=" << rowSpan << " contentH=" << contentH
				<< " heightSane=" << heightSane;
			ofLogNotice("camratio") << "params=" << cb->parameters.getSize()
				<< " slots=" << slots << " slot0="
				<< (first ? first->name : std::string("<null>"))
				<< " hasRatio=" << hasRatio;
		}
		app.boxes.clear();
	}

	// Loading a composition written BEFORE "scale ratio" existed must not shift
	// anything. Parameters load positionally, so appending the new one at the
	// end is the whole reason this still works - if it were ever inserted
	// earlier, every one of these values would land on the wrong parameter.
	bool camLegacyLoad = true;
	{
		const string legacyCompo = ofToDataPath("savefiles/cameffect2.xml", true);
		if (ofFile::doesFileExist(legacyCompo))
		{
			app.boxes.clear();
			app.boxes.load(legacyCompo);
			JPbox *cam = nullptr;
			for (JPbox *b : app.boxes.boxes)
				if (b != nullptr && b->getTipo() == JPbox::CAMBOX) { cam = b; break; }
			if (cam != nullptr)
			{
				auto value = [&](const char *name, float &out) {
					for (int k = 0; k < cam->parameters.getSize(); ++k)
						if (cam->parameters.getName(k) == name)
						{ out = cam->parameters.getFloatValue(k); return true; }
					return false;
				};
				float sx=-1, sy=-1, ox=-1, oy=-1, ratio=-1;
				const bool found = value("scalex", sx) && value("scaley", sy) &&
					value("offsetx", ox) && value("offsety", oy) &&
					value("scale ratio", ratio);
				camLegacyLoad = found && near(sx, 1.0f) && near(sy, 1.0f) &&
					near(ox, 0.5f) && near(oy, 0.5f) &&
					// Absent from the file, so it must hold its neutral default
					// and leave the framing exactly as it was authored.
					near(ratio, 1.0f);
				ofLogNotice("camlegacy") << "scalex=" << sx << " scaley=" << sy
					<< " offsetx=" << ox << " offsety=" << oy
					<< " ratio=" << ratio;
			}
			app.boxes.clear();
		}
	}
	// A shader declaring `scaleratio` must behave like the hardcoded boxes: the
	// row drawn first, slot 0, and the 0.1x-4x range with a 1.0 neutral rather
	// than a uniform's default 0..1 (which could not zoom in at all).
	bool shaderScaleRatio = true;
	{
		app.boxes.clear();
		app.boxes.addBox("shaders/imageprocessing/transform.frag", 120, 180);
		if (!app.boxes.boxes.empty())
		{
			JPbox *sb = app.boxes.boxes.front();
			app.boxes.selectOpenBoxByIndex(0);
			sb->update();
			JPParameter *first = app.boxes.getOpenParameterAtIndex(0);
			int ratioIndex = -1;
			for (int k = 0; k < sb->parameters.getSize(); ++k)
				if (jp_media::isScaleRatioParameter(sb->parameters.getName(k)))
					ratioIndex = k;
			bool rangeOk = false;
			if (ratioIndex >= 0)
			{
				JPParameter *rp = sb->parameters.getJParameter(ratioIndex);
				rangeOk = rp != nullptr && near(rp->min, 0.1f) &&
					near(rp->max, 4.0f) && near(rp->floatValue, 1.0f);
			}
			// Appended last in the .frag, so the pre-existing uniforms keep
			// their positions and old compositions stay aligned.
			const bool appendedLast = ratioIndex == sb->parameters.getSize()-1;
			// transform.frag declares scaley BEFORE scalex; the panel must
			// still read scalex first. Proves the canonical order overrides
			// declaration order without touching the array.
			const char *wanted[] = {"scaleratio", "scalex", "scaley",
				"offsetx", "offsety", "rotacion"};
			bool slotsOk = app.boxes.getOpenParameterCount() == 6;
			for (int sl = 0; slotsOk && sl < 6; ++sl)
			{
				JPParameter *sp = app.boxes.getOpenParameterAtIndex(sl);
				if (sp == nullptr || sp->name != wanted[sl])
				{
					slotsOk = false;
					ofLogNotice("shaderratio") << "slot " << sl << " expected "
						<< wanted[sl] << " got "
						<< (sp ? sp->name : std::string("<null>"));
				}
			}
			shaderScaleRatio = ratioIndex >= 0 && rangeOk && appendedLast &&
				slotsOk && first != nullptr &&
				jp_media::isScaleRatioParameter(first->name);
			ofLogNotice("shaderratio") << "index=" << ratioIndex
				<< " of " << sb->parameters.getSize()
				<< " slot0=" << (first ? first->name : std::string("<null>"))
				<< " rangeOk=" << rangeOk << " appendedLast=" << appendedLast;
		}
		app.boxes.clear();
	}
	// Load a spread of REAL pre-change compositions and confirm every value
	// still lands on the parameter it names. Loading by name replaced purely
	// positional loading, so this is the check that the swap was transparent -
	// the unit tests cannot see a whole savefile.
	bool realCompoLoad = true;
	{
		const char *compos[] = {"savefiles/cameffect2.xml",
			"savefiles/pruebaam2.xml", "savefiles/camefect1.xml"};
		for (const char *rel : compos)
		{
			const string path = ofToDataPath(rel, true);
			if (!ofFile::doesFileExist(path)) continue;
			ofXml xml;
			if (!xml.load(path)) continue;
			app.boxes.clear();
			app.boxes.load(path);
			int checked = 0;
			auto savedBoxes = xml.getChildren("box");
			int boxIndex = 0;
			for (auto &savedBox : savedBoxes)
			{
				if (boxIndex >= (int)app.boxes.boxes.size()) break;
				JPbox *live = app.boxes.boxes[boxIndex++];
				if (live == nullptr) continue;
				for (auto &param : savedBox.getChild("parameters").getChildren("param"))
				{
					const string pname = param.getChild("name").getValue();
					const int idx = live->parameters.indexOfName(pname);
					if (idx < 0) continue;   // renamed/absent: positional path
					if (live->parameters.getType(idx) != JPParameter::FLOAT) continue;
					const float want = param.getChild("value").getFloatValue();
					const float got = live->parameters.getFloatValue(idx);
					++checked;
					if (std::abs(want-got) > 0.002f)
					{
						realCompoLoad = false;
						ofLogNotice("compoload") << rel << " " << pname
							<< " want=" << want << " got=" << got;
					}
				}
			}
			ofLogNotice("compoload") << rel << " boxes="
				<< app.boxes.boxes.size() << " params checked=" << checked;
			app.boxes.clear();
		}
	}
	// Saving a composition must never repoint what the app opens at startup.
	//
	// Ctrl+S writes wherever you choose and then follows that file with
	// savedirectory, so a later overwrite hits the right thing. defaultCompoPath
	// is a different decision entirely - it belongs to the SETTINGS screen and
	// is persisted by saveSettings(). Nothing on the save path may touch it.
	// This test exists so that adding `defaultCompoPath = path` to saveSession
	// or saveSessionAs fails here rather than silently changing which set
	// loads on the next launch.
	bool saveKeepsDefaultCompo = true;
	{
		const string originalDefault = app.defaultCompoPath;
		const string originalDir = app.savedirectory;
		const string sentinel = "savefiles/__default_sentinel.xml";
		app.defaultCompoPath = sentinel;
		app.savedirectory = sentinel;

		const string scratch = ofToDataPath("savefiles/__savetest.xml", true);
		app.boxes.clear();
		app.boxes.addBox("cam", 40, 40);
		app.saveSession(scratch);
		// What saveSessionAs does after a successful dialog.
		app.savedirectory = scratch;

		if (app.defaultCompoPath != sentinel)
		{
			saveKeepsDefaultCompo = false;
			ofLogNotice("savedefault") << "defaultCompoPath changed to "
				<< app.defaultCompoPath;
		}
		if (!ofFile::doesFileExist(scratch))
		{
			saveKeepsDefaultCompo = false;
			ofLogNotice("savedefault") << "save produced no file at " << scratch;
		}
		ofFile::removeFile(scratch);
		app.defaultCompoPath = originalDefault;
		app.savedirectory = originalDir;
		app.boxes.clear();
	}
	// Box identity: it must survive a save/load round trip, reach inside
	// groups, and never be shared by two boxes.
	//
	// Identity is what live-output source selection binds to, so every failure
	// here is silent at the point it happens and only shows up later as an
	// output following the wrong box or going dark.
	bool boxIdentity = true;
	{
		auto fail = [&](const string &why)
		{
			boxIdentity = false;
			ofLogNotice("boxuid") << why;
		};
		const string uidPath = directory + "uids.xml";

		app.boxes.clear();
		app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag", 40, 40);
		app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag", 90, 40);
		if (app.boxes.boxes.size() < 2) fail("could not build two boxes");
		else
		{
			JPbox *a = app.boxes.boxes[0];
			JPbox *b = app.boxes.boxes[1];
			// Constructor-minted, so never empty and never shared.
			if (a->uid.empty() || b->uid.empty()) fail("ctor left a uid empty");
			if (a->uid == b->uid) fail("two fresh boxes share a uid");

			a->setOutputCandidate(true);
			const string keptUid = a->uid;
			const string otherUid = b->uid;

			// Renaming must not disturb identity - that is the whole point.
			a->name = "renamed_after_marking";
			if (a->uid != keptUid) fail("rename changed the uid");

			app.boxes.save(uidPath);
			app.boxes.clear();
			app.boxes.load(uidPath);

			if (app.boxes.boxes.size() < 2) fail("round trip lost a box");
			else
			{
				if (app.boxes.boxes[0]->uid != keptUid)
					fail("uid did not survive save/load");
				if (app.boxes.boxes[1]->uid != otherUid)
					fail("second uid did not survive save/load");
				if (!app.boxes.boxes[0]->getOutputCandidate())
					fail("tooutput flag did not survive save/load");
				if (app.boxes.boxes[1]->getOutputCandidate())
					fail("tooutput flag leaked onto an unmarked box");
				// Resolution is by uid, and finds the box even though its name
				// changed before it was ever saved.
				if (app.boxes.findBoxByUid(keptUid) != app.boxes.boxes[0])
					fail("findBoxByUid did not resolve a top-level box");
				if (app.boxes.findBoxByUid("no-such-uid") != nullptr)
					fail("findBoxByUid invented a match");
				// Only the marked box is offered as a source.
				const auto candidates = app.boxes.getOutputCandidates();
				if (candidates.size() != 1)
					fail("expected exactly one marked candidate, got " +
						ofToString((int)candidates.size()));
				else if (candidates[0].uid != keptUid)
					fail("candidate list returned the wrong box");
			}
		}

		// Duplicates are repaired shallowest-first. A depth-first rule would
		// let a nested child keep the uid and renumber the top-level box -
		// exactly the box most likely to be driving an output.
		app.boxes.clear();
		app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag", 40, 40);
		if (!app.boxes.boxes.empty())
		{
			JPbox *top = app.boxes.boxes.front();
			const string before = top->uid;
			app.boxes.repairBoxUids();
			if (top->uid != before)
				fail("repair renumbered a box that was already unique");
			// Force a clash and confirm it is broken up.
			app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag", 90, 40);
			if (app.boxes.boxes.size() >= 2)
			{
				app.boxes.boxes[1]->uid = app.boxes.boxes[0]->uid;
				app.boxes.repairBoxUids();
				if (app.boxes.boxes[0]->uid != before)
					fail("repair moved the shallower/earlier box's uid");
				if (app.boxes.boxes[1]->uid == before)
					fail("repair left a duplicate uid in place");
				if (app.boxes.boxes[1]->uid.empty())
					fail("repair produced an empty uid");
			}
		}
		app.boxes.clear();
	}
	// Live-output binding: reaches into groups, survives a rename, heals a
	// legacy name-only binding, and retires when the box is gone.
	bool outputBinding = true;
	{
		auto fail = [&](const string &why)
		{
			outputBinding = false;
			ofLogNotice("outputbind") << why;
		};
		const string groupPath = "data/groups/group_2026-07-27-18-30-48-181.xml";
		app.boxes.clear();
		app.boxes.addBox(groupPath, 40, 40);
		JPbox_preset *group = app.boxes.boxes.empty() ? nullptr :
			dynamic_cast<JPbox_preset *>(app.boxes.boxes.front());
		if (group == nullptr || group->boxes.empty())
		{
			ofLogNotice("outputbind") << "group fixture unavailable - skipped";
		}
		else
		{
			JPbox *child = group->boxes.front();
			// A box inside a group is a legitimate source; a name lookup could
			// never reach one, which is why the binding moved to uids at all.
			child->setOutputCandidate(true);
			bool foundChild = false;
			for (const auto &candidate : app.boxes.getOutputCandidates())
			{
				if (candidate.uid != child->uid) continue;
				foundChild = true;
				// Path-qualified, so two groups each holding a "mask" stay
				// tellable apart in the picker.
				if (candidate.label.find(" / ") == string::npos)
					fail("group child label is not path-qualified: " +
						candidate.label);
				if (candidate.label.find(child->name) == string::npos)
					fail("group child label lost the box name: " +
						candidate.label);
			}
			if (!foundChild) fail("marked group child is not offered as a source");
			if (app.boxes.findBoxByUid(child->uid) != child)
				fail("findBoxByUid cannot reach a group child");

			ofApp::LiveOutputConfig config;
			config.sourceMode = ofApp::LIVE_OUTPUT_FIXED_BOX;
			config.sourceUid = child->uid;
			if (app.resolveLiveOutputSource(config) != child)
				fail("uid binding did not resolve");
			// The entire point: renaming must not move the binding.
			child->name = "renamed_child";
			if (app.resolveLiveOutputSource(config) != child)
				fail("binding broke when the box was renamed");

			// Legacy settings name a TOP-LEVEL box and carry no uid. That must
			// still resolve, and adopt the uid so it is rename-proof afterwards.
			ofApp::LiveOutputConfig legacy;
			legacy.sourceMode = ofApp::LIVE_OUTPUT_FIXED_BOX;
			legacy.sourceBox = group->name;
			if (app.resolveLiveOutputSource(legacy) != group)
				fail("legacy name-only binding did not resolve");
			if (legacy.sourceUid != group->uid)
				fail("legacy binding did not adopt the uid");

			// Box gone -> nothing resolves, which is what drives the caller to
			// revert the output to MAIN Active.
			const string goneUid = child->uid;
			app.boxes.clear();
			ofApp::LiveOutputConfig dangling;
			dangling.sourceMode = ofApp::LIVE_OUTPUT_FIXED_BOX;
			dangling.sourceUid = goneUid;
			if (app.resolveLiveOutputSource(dangling) != nullptr)
				fail("a deleted box still resolved");
			if (app.boxes.hasBoxUid(goneUid))
				fail("hasBoxUid still reports a deleted box");
		}
		app.boxes.clear();
	}
	// Box button hit areas: bigger than the squares they belong to, and never
	// overlapping each other.
	//
	// The overlap invariant is the one worth a test. If the two hit rects ever
	// touch, which button a click lands on depends on the order they happen to
	// be tested in - a bug that looks like "sometimes it toggles the wrong one"
	// and is miserable to track down from a bug report.
	bool boxHitboxes = true;
	{
		auto fail = [&](const string &why)
		{
			boxHitboxes = false;
			ofLogNotice("hitbox") << why;
		};
		app.boxes.clear();
		app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag", 300, 300);
		if (app.boxes.boxes.empty()) fail("no box to measure");
		else
		{
			JPbox *box = app.boxes.boxes.front();
			box->update();
			const ofRectangle onHit = box->onoff.hitBounds();
			const ofRectangle byHit = box->bypass.hitBounds();

			if (onHit.width <= box->onoff.width ||
				onHit.height <= box->onoff.height)
				fail("onoff hit area is not larger than the drawn square");
			if (byHit.width <= box->bypass.width ||
				byHit.height <= box->bypass.height)
				fail("bypass hit area is not larger than the drawn square");
			// Vertical slop is what a 12.6px target needs most on a zoomable
			// canvas, and nothing sits above or below to constrain it.
			if (onHit.height <= onHit.width)
				fail("expected more vertical than horizontal slop");
			if (onHit.intersects(byHit))
				fail("onoff and bypass hit areas overlap");
			// The padded rect must still be centred on the square it belongs
			// to, or the outline drawn from it would sit off target.
			if (std::abs(onHit.getCenter().x - box->onoff.x) > 0.01f ||
				std::abs(onHit.getCenter().y - box->onoff.y) > 0.01f)
				fail("hit area is not centred on its control");
			// And it must actually accept a click the bare square would miss.
			const float justOutside = box->onoff.y - box->onoff.height * 0.5f - 1.0f;
			if (!onHit.inside(box->onoff.x, justOutside))
				fail("a point just above the square is not clickable");

			// The texture OUT hit area must be centred on the DOT. draw_outlet
			// translates to outlet_x + outlet_size/2 before drawing, while the
			// original hit test used outlet_x - half an outlet to the left of
			// the dot. That offset is the bug this asserts against.
			const ofRectangle outlet = box->outletBounds();
			const float drawnCentreX =
				box->outlet_x + box->outlet_size * 0.5f;
			if (std::abs(outlet.getCenter().x - drawnCentreX) > 0.01f)
				fail("outlet hit area is not centred on the drawn dot: centre " +
					ofToString(outlet.getCenter().x) + " vs dot " +
					ofToString(drawnCentreX));
			if (std::abs(outlet.getCenter().y - box->outlet_y) > 0.01f)
				fail("outlet hit area is off vertically");
			if (outlet.width <= box->outlet_size ||
				outlet.height <= box->outlet_size)
				fail("outlet hit area is not larger than the dot");
			// Symmetric about the dot: the outer side is the one you actually
			// aim at, and it used to have no margin whatsoever.
			const float outerMargin = outlet.getRight() - drawnCentreX;
			const float innerMargin = drawnCentreX - outlet.getLeft();
			if (std::abs(outerMargin - innerMargin) > 0.01f)
				fail("outlet hit area is lopsided: outer " +
					ofToString(outerMargin) + " inner " +
					ofToString(innerMargin));
			if (!box->outletBounds().inside(drawnCentreX, box->outlet_y))
				fail("the dot centre is not inside its own hit area");
		}
		app.boxes.clear();
	}
	// A group composites its active child 1:1 into its own FBO, so the two must
	// come out pixel-identical.
	//
	// Rect mode is global and renderActiveRender runs during update(), so it
	// inherits whatever drew last. This forces the hostile value -
	// OF_RECTMODE_CENTER - which is exactly the state that left the group
	// holding a full-scale crop in its top-left quadrant. When that group is
	// the ACTIVE RENDER, the quarter-filled FBO paints a quarter-filled canvas,
	// and it read as intermittent because it depended on what drew last.
	bool groupComposite = true;
	{
		const string groupPath = "data/groups/group_2026-07-27-18-30-48-181.xml";
		app.boxes.clear();
		app.boxes.addBox(groupPath, 120, 120);
		JPbox_preset *group = app.boxes.boxes.empty() ? nullptr :
			dynamic_cast<JPbox_preset *>(app.boxes.boxes.front());
		if (group == nullptr || group->boxes.empty())
		{
			ofLogNotice("groupcomposite") << "group fixture unavailable - skipped";
		}
		else
		{
			group->setonoff(true);
			ofSetRectMode(OF_RECTMODE_CENTER);   // the hostile inherited state
			for (int i = 0; i < 8; ++i) group->update();

			JPbox *child = (group->activeRender >= 0 &&
				group->activeRender < (int)group->boxes.size()) ?
				group->boxes[group->activeRender] : nullptr;
			if (child == nullptr || !group->fbo.isAllocated() ||
				!child->fbo.isAllocated())
			{
				groupComposite = false;
				ofLogNotice("groupcomposite") << "no allocated child to compare";
			}
			else
			{
				ofPixels groupPixels, childPixels;
				group->fbo.readToPixels(groupPixels);
				child->fbo.readToPixels(childPixels);
				const int w = (int)groupPixels.getWidth();
				const int h = (int)groupPixels.getHeight();
				int mismatches = 0, sampled = 0;
				for (int gy = 1; gy < 8; ++gy)
				{
					for (int gx = 1; gx < 8; ++gx)
					{
						const int px = w * gx / 8;
						const int py = h * gy / 8;
						if (px >= w || py >= h) continue;
						++sampled;
						const ofColor a = groupPixels.getColor(px, py);
						const ofColor b = childPixels.getColor(px, py);
						if (std::abs((int)a.r - (int)b.r) > 8 ||
							std::abs((int)a.g - (int)b.g) > 8 ||
							std::abs((int)a.b - (int)b.b) > 8)
						{
							++mismatches;
						}
					}
				}
				if (sampled == 0 || mismatches > 0)
				{
					groupComposite = false;
					ofLogNotice("groupcomposite")
						<< "group FBO does not match its active child: "
						<< mismatches << "/" << sampled << " samples differ";
				}
			}
			ofSetRectMode(OF_RECTMODE_CORNER);
		}
		app.boxes.clear();
	}
	// A transition must take the same WALL-CLOCK time regardless of framerate.
	//
	// It used to advance by a fixed 0.02 per frame, so a fade ran 833ms at
	// 60fps and 2s at 25fps - it stretched exactly when the machine was already
	// struggling, and no duration setting could mean anything while the unit
	// was "frames" rather than milliseconds.
	bool transitionClock = true;
	{
		auto fail = [&](const string &why)
		{
			transitionClock = false;
			ofLogNotice("transclock") << why;
		};
		// Elapsed seconds to reach 1.0, fed a fixed timestep.
		auto elapsedFor = [](float durationMs, float frameSeconds)
		{
			TransitionSR t;
			t.setDurationMs(durationMs);
			t.setLerpValue(0.0f);
			float elapsed = 0.0f;
			// Generous bound: a stuck clock must fail the assert, not spin.
			for (int i = 0; i < 100000 && t.getLerpValue() < 1.0f; ++i)
			{
				t.advance(frameSeconds);
				elapsed += frameSeconds;
			}
			return elapsed;
		};

		const float atSixty = elapsedFor(800.0f, 1.0f / 60.0f);
		const float atThirty = elapsedFor(800.0f, 1.0f / 30.0f);
		const float atFifteen = elapsedFor(800.0f, 1.0f / 15.0f);
		// Within one frame of the slowest rate.
		if (std::abs(atSixty - 0.8f) > 0.07f)
			fail("800ms at 60fps took " + ofToString(atSixty, 3) + "s");
		if (std::abs(atThirty - 0.8f) > 0.07f)
			fail("800ms at 30fps took " + ofToString(atThirty, 3) + "s");
		if (std::abs(atFifteen - 0.8f) > 0.07f)
			fail("800ms at 15fps took " + ofToString(atFifteen, 3) + "s");
		// The point of the whole change: the rates agree with each other.
		if (std::abs(atSixty - atThirty) > 0.07f ||
			std::abs(atSixty - atFifteen) > 0.10f)
			fail("framerate changes the duration: 60fps=" +
				ofToString(atSixty, 3) + " 30fps=" + ofToString(atThirty, 3) +
				" 15fps=" + ofToString(atFifteen, 3));
		// And the duration is actually honoured, not just consistent.
		const float longer = elapsedFor(2000.0f, 1.0f / 60.0f);
		if (std::abs(longer - 2.0f) > 0.07f)
			fail("2000ms took " + ofToString(longer, 3) + "s");
		// A long frame must not stretch the configured wall-clock duration.
		{
			TransitionSR t;
			t.setDurationMs(800.0f);
			t.setLerpValue(0.0f);
			t.advance(5.0f);
			if (t.getLerpValue() != 1.0f)
				fail("a long frame stretched the wall-clock transition");
		}
	}
	// Parameter morph: the MilkDrop half of the transition.
	bool paramMorph = true;
	{
		auto fail = [&](const string &why)
		{
			paramMorph = false;
			ofLogNotice("parammorph") << why;
		};
		JPParameter p;
		p.setup(0.20f, "scalex");          // STANDART, movtype 0
		p.min = p.nativeMin = 0.0f;
		p.max = p.nativeMax = 1.0f;

		// Half way to a target of 0.80 should emit 0.50 - and crucially must
		// NOT disturb floatLerpValue, which is the automation accumulator.
		p.floatLerpValue = 0.20f;
		p.setMorph(0.80f, 0.5f);
		p.update();
		if (std::abs(p.floatValue - 0.50f) > 0.001f)
			fail("half morph emitted " + ofToString(p.floatValue, 4) +
				" instead of 0.50");
		if (std::abs(p.floatLerpValue - 0.20f) > 0.0001f)
			fail("morph wrote floatLerpValue (" +
				ofToString(p.floatLerpValue, 4) +
				") - automation state must stay untouched");

		// Ends: 0 emits its own value, 1 emits the counterpart's.
		p.setMorph(0.80f, 0.0f);
		p.update();
		if (std::abs(p.floatValue - 0.20f) > 0.001f)
			fail("amount 0 emitted " + ofToString(p.floatValue, 4));
		p.setMorph(0.80f, 1.0f);
		p.update();
		if (std::abs(p.floatValue - 0.80f) > 0.001f)
			fail("amount 1 emitted " + ofToString(p.floatValue, 4));

		// Clearing restores the box's own value with no save/restore step.
		// This is what stops the OUTGOING box being left wearing the incoming
		// values once the fade completes.
		p.clearMorph();
		p.update();
		if (std::abs(p.floatValue - 0.20f) > 0.001f)
			fail("after clearMorph the parameter kept " +
				ofToString(p.floatValue, 4) + " instead of its own 0.20");
		if (p.isMorphing()) fail("isMorphing() still true after clearMorph");

		// The gate: a STANDART parameter has movtype 0 and needsUpdate false,
		// so JPParameterGroup::update() would skip it entirely and the morph
		// would silently do nothing on hand-set sliders.
		JPParameterGroup group;
		group.addFloatValue(0.20f, "scalex");
		JPParameter *gp = group.getJParameter(0);
		if (gp == nullptr) fail("could not build a group parameter");
		else
		{
			gp->movtype = JPParameter::STANDART;
			gp->needsUpdate = false;
			gp->floatLerpValue = 0.20f;
			gp->setMorph(0.80f, 1.0f);
			group.update();
			if (std::abs(gp->floatValue - 0.80f) > 0.001f)
				fail("a STANDART parameter did not morph: emitted " +
					ofToString(gp->floatValue, 4) +
					" - the update() gate is skipping it");
		}
	}

	// Arming across two real boxes: both directions morph, name-only matching,
	// and a clean release.
	bool morphArming = true;
	{
        app.boxes.setTransitionType(TransitionSR::TYPE_MORPH);
		auto fail = [&](const string &why)
		{
			morphArming = false;
			ofLogNotice("morpharm") << why;
		};
		const string shaderA = "shaders/imageprocessing/transform.frag";
		const string shaderB = "shaders/imageprocessing/feedback_advance.frag";

		// CASE 1 - same shader twice, so every name matches.
		app.boxes.clear();
		app.boxes.addBox(shaderA, 40, 40);
		app.boxes.addBox(shaderA, 120, 40);
		if (app.boxes.boxes.size() < 2) fail("could not build two boxes");
		else
		{
			JPbox *a = app.boxes.boxes[0];
			JPbox *b = app.boxes.boxes[1];
			const int idx = b->parameters.indexOfName("scalex");
			if (idx < 0) fail("fixture shader lost its scalex");
			else
			{
				// Distinct values so a blend is visible.
				// Both, because update() ends with floatValue = floatLerpValue -
				// setting only floatValue would be erased on the next tick.
				const int aIdx = a->parameters.indexOfName("scalex");
				a->parameters.setFloatValue(0.20f, aIdx);
				a->parameters.setFloatLerpValue(0.20f, aIdx);
				b->parameters.setFloatValue(0.80f, idx);
				b->parameters.setFloatLerpValue(0.80f, idx);
				JPParameter *ap = a->parameters.getJParameter(
					aIdx);
				JPParameter *bp = b->parameters.getJParameter(idx);

				app.boxes.requestSetActiveRender(0);
				app.boxes.requestSetActiveRender(1);   // arms the morph

				if (ap == nullptr || bp == nullptr) fail("lost the parameter");
				else
				{
					if (!bp->isMorphing()) fail("incoming box is not morphing");
					if (!ap->isMorphing()) fail("outgoing box is not morphing");
					// Incoming starts wearing the outgoing look.
					if (std::abs(bp->morphTarget - 0.20f) > 0.001f)
						fail("incoming aims at " +
							ofToString(bp->morphTarget, 3) + ", expected 0.20");
					// Outgoing leaves wearing the incoming one.
					if (std::abs(ap->morphTarget - 0.80f) > 0.001f)
						fail("outgoing aims at " +
							ofToString(ap->morphTarget, 3) + ", expected 0.80");

					for (int i = 0; i < 600 && (ap->isMorphing() ||
						bp->isMorphing()); ++i)
					{
						app.boxes.update();
					}
					if (ap->isMorphing() || bp->isMorphing())
						fail("morph never released after the transition ended");
					// And each box is back to its own value, with no restore
					// step - the outgoing box must NOT keep 0.80.
					if (std::abs(ap->floatValue - 0.20f) > 0.02f)
						fail("outgoing box kept " +
							ofToString(ap->floatValue, 3) +
							" instead of its own 0.20");
					if (std::abs(bp->floatValue - 0.80f) > 0.02f)
						fail("incoming box settled at " +
							ofToString(bp->floatValue, 3) +
							" instead of its own 0.80");
				}
			}
		}

		// CASE 2 - two shaders sharing NO parameter name. Nothing may morph.
		// copyParametersByNameOrIndex would have paired these by array
		// position; that fallback is right for cue drafts and wrong here.
		app.boxes.clear();
		app.boxes.addBox(shaderA, 40, 40);
		app.boxes.addBox(shaderB, 120, 40);
		if (app.boxes.boxes.size() >= 2)
		{
			JPbox *a = app.boxes.boxes[0];
			JPbox *b = app.boxes.boxes[1];
			int overlap = 0;
			for (int i = 0; i < b->parameters.getSize(); ++i)
				if (a->parameters.indexOfName(b->parameters.getName(i)) >= 0)
					++overlap;
			if (overlap > 0)
				ofLogNotice("morpharm")
					<< "fixtures share " << overlap
					<< " name(s) - positional check skipped";
			else
			{
				app.boxes.requestSetActiveRender(0);
				app.boxes.requestSetActiveRender(1);
				int morphing = 0;
				for (int i = 0; i < b->parameters.getSize(); ++i)
				{
					JPParameter *q = b->parameters.getJParameter(i);
					if (q != nullptr && q->isMorphing()) ++morphing;
				}
				for (int i = 0; i < a->parameters.getSize(); ++i)
				{
					JPParameter *q = a->parameters.getJParameter(i);
					if (q != nullptr && q->isMorphing()) ++morphing;
				}
				if (morphing > 0)
					fail(ofToString(morphing) + " parameters morphed between "
						"shaders that share no name - matching fell back to "
						"array position");
			}
		}
		app.boxes.clear();
	}
	// Every transition shader must compile.
	//
	// TransitionSR falls back to mix.frag when a load fails, so a GLSL error in
	// warp or dither would show up as "the transition type does nothing" rather
	// than as an error - the sort of thing that survives a whole gig unnoticed.
	bool transitionShaders = true;
	{
		const char *frags[] = {
			"shaders/private/mix.frag",
			"shaders/private/transition_warp.frag",
			"shaders/private/transition_dither.frag",
            "shaders/private/transition_catalog.frag"
		};
		for (const char *frag : frags)
		{
			if (!ofFile::doesFileExist(ofToDataPath(frag, true)))
			{
				transitionShaders = false;
				ofLogNotice("transhader") << "missing: " << frag;
				continue;
			}
			ofShader probe;
			if (!probe.load("shaders/default.vert", frag))
			{
				transitionShaders = false;
				ofLogNotice("transhader") << "failed to compile: " << frag;
			}
		}
		// The enum is written into settings.xml, so the labels must cover every
		// value - a gap would surface as a blank button.
		for (int i = 0; i < TransitionSR::TYPE_COUNT; ++i)
		{
			const char *label = TransitionSR::typeLabel(i);
			if (label == nullptr || label[0] == '\0')
			{
				transitionShaders = false;
				ofLogNotice("transhader") << "no label for type " << i;
			}
		}
	}
	// The camera-depth box.
	//
	// The dispatch risk is specific and easy to get wrong: "camdepth" CONTAINS
	// "cam", and the box dispatch, the preset loader and the auto-namer all test
	// for "cam" with a substring search. If the camdepth branch is ever ordered
	// after the cam one, this quietly builds a CAMARITA instead - same picture,
	// no depth, no error anywhere.
	// The parallax cue must actually MEASURE motion - report energy where the
	// image changed and nothing where it did not.
	//
	// This is the one cue in the depth box that is geometry rather than a guess
	// about appearance, so it is the one worth pinning down. Driven with
	// synthetic frames rather than a camera: a real camera cannot be made to
	// move a known amount, and sensor noise would put a floor under the "did
	// not move" half of the check.
	// The heat ramp must actually be a depth ramp: white near, yellow, red at
	// middle distance, violet far - and darkening monotonically the whole way.
	//
	// Checking that "some colour came out" would pass for a greyscale copy or
	// for turbo, which runs blue-to-red and reads this box's near = bright
	// convention backwards. The checks below are the ones that separate THIS
	// ramp from those: blue must overtake green at the far end, and green must
	// overtake blue at three quarters.
	// A box may not feed its own inlet.
	//
	// It is not just a useless patch: the box would bind its output texture as
	// an input while rendering INTO that texture, which OpenGL leaves
	// undefined - driver-dependent garbage, not the feedback the gesture looks
	// like it should produce. Shader boxes already have a correct feedback path
	// through the `feedback` uniform, which works because it reads a copy.
	// The shared scheduler. Both the top level and every group now route
	// through jp_renderschedule::apply, so its rules are worth pinning down
	// directly rather than only through the two callers.
	// Tooltip placement.
	//
	// The box is drawn with OF_RECTMODE_CENTER, and the anchor the callers pass
	// is the centre of the thing being labelled - so the tooltip centre belongs
	// ON the anchor. It used to be anchorX + width / 2, which slid the box half
	// its own width to the right: a couple of pixels on "Pause", and clean off
	// the screen on a long box name, which is why it read as "tooltips are
	// broken" rather than "tooltips are offset".
	// Tooltip placement, transform resolution and truncation.
	//
	// Two implementations of jp_tooltip existed - one used by ~90 call sites and
	// one added for the box titles - and they disagreed on the delay, the anchor
	// convention and the rect mode. They are now one, so these checks guard the
	// behaviour the whole program shares.
	// Space + drag pans the canvas.
	//
	// Two halves are worth pinning down. The suppression rule first: space is a
	// pan gesture on the canvas but a printable character in a field, so panning
	// while someone types a filename is the failure mode. Then the guard
	// interaction: an armed pan must not move boxes or open a marquee, which is
	// the property that lets the gesture reuse viewportPanning instead of adding
	// state of its own.
	// The advanced debug panel's data.
	//
	// The estimate and the formatting are checked directly: a wrong multiplier
	// turns the VRAM figure into a confidently-wrong number, which is worse than
	// showing none. The gathering is checked against the real graph, because the
	// whole point of the panel is telling you what is actually open.
	bool debugReport = true;
	{
		auto fail = [&](const string &why)
		{
			debugReport = false;
			ofLogNotice("debugreport") << why;
		};

		// RGBA8: four bytes a pixel, times the count.
		if (jp_debug::fboBytes(1920, 1080, 1) != 1920ull * 1080ull * 4ull)
			fail("one 1920x1080 RGBA8 target is not w*h*4");
		if (jp_debug::fboBytes(1920, 1080, 10) !=
			jp_debug::fboBytes(1920, 1080, 1) * 10ull)
			fail("the estimate does not scale with the count");
		// Degenerate inputs must give zero, not a huge or negative number.
		for (auto wh : {std::make_pair(0, 1080), std::make_pair(1920, 0)})
			if (jp_debug::fboBytes(wh.first, wh.second, 4) != 0ull)
				fail("a zero dimension did not give zero bytes");
		if (jp_debug::fboBytes(1920, 1080, 0) != 0ull)
			fail("a zero count did not give zero bytes");

		if (jp_debug::formatBytes(512ull) != "512 B")
			fail("small sizes are not printed in bytes: " +
				jp_debug::formatBytes(512ull));
		if (jp_debug::formatBytes(1024ull) != "1.0 KB")
			fail("1024 did not become 1.0 KB: " + jp_debug::formatBytes(1024ull));
		// Binary units, matching what GPU tools report.
		if (jp_debug::formatBytes(1024ull * 1024ull) != "1.0 MB")
			fail("a mebibyte did not become 1.0 MB: " +
				jp_debug::formatBytes(1024ull * 1024ull));
		if (jp_debug::formatBytes(1024ull * 1024ull * 1024ull) != "1.0 GB")
			fail("a gibibyte did not become 1.0 GB");

		// The lines both views share. Checking the CONTENT here covers the plain
		// readout and the advanced panel at once, which is the point of having
		// one builder: the advanced panel is a superset, and two copies of this
		// text would drift the moment either gained a field.
		{
			const vector<string> lines = app.buildDebugLines();
			if (lines.size() < 12)
				fail("only " + ofToString((int)lines.size()) + " debug lines - "
					"the shared builder lost fields");

			// Sections are what make the panel readable, so at least the four
			// headings must be there. The plain view ignores them; the panel
			// cannot group without them.
			const vector<ofApp::DebugRow> rows = app.buildDebugRows();
			int headings = 0;
			for (const ofApp::DebugRow &r : rows)
				if (!r.section.empty()) ++headings;
			if (headings < 4)
				fail("only " + ofToString(headings) + " sections - the panel "
					"falls back to one flat list, which is what it was fixed for");
			// Every row must be readable on its own: a label, or a label with a
			// value. A value with no label is an orphan number on screen.
			for (const ofApp::DebugRow &r : rows)
				if (r.label.empty())
					fail("a debug row has a value with no label: '" + r.value + "'");
			// The labels the panel groups under headings. Renaming one is fine;
			// LOSING one is what this catches, and it catches it for both views
			// at once because they share the builder.
			const char *required[] = {"GPU", "render size", "compo", "boxes",
				"active render", "active sequence", "transition", "update",
				"draw", "fps", "parameters", "main graph", "media passes"};
			for (const char *needle : required)
			{
				bool found = false;
				for (const string &line : lines)
				{
					if (line.find(needle) != string::npos) { found = true; break; }
				}
				if (!found)
					fail(string("the debug readout no longer reports '") +
						needle + "' - both views lost it at once");
			}
		}

		// Two-column balancing. The bug it prevents: the panel was one column,
		// grew taller than the window, and clipped its last rows off the bottom
		// edge - invisible until you looked for the row that was missing.
		{
			// Even sections split down the middle.
			if (jp_debug::balanceSplit({100.0f, 100.0f, 100.0f, 100.0f}) != 2)
				fail("four equal sections did not split in half, got " +
					ofToString((int)jp_debug::balanceSplit(
						{100.0f, 100.0f, 100.0f, 100.0f})));

			// The real shape that overflowed: 108,108,108,144,126,72. Breaking at
			// the first section past halfway gave 468 vs 198; balanced is 324/342.
			const vector<float> real = {108.0f, 108.0f, 108.0f, 144.0f, 126.0f, 72.0f};
			const size_t split = jp_debug::balanceSplit(real);
			float left = 0.0f, right = 0.0f;
			for (size_t i = 0; i < real.size(); ++i)
				(i < split ? left : right) += real[i];
			if (std::abs(left - right) > 60.0f)
				fail("the columns came out " + ofToString(left) + " vs " +
					ofToString(right) + " - unbalanced enough that the panel is "
					"as tall as one column would have been");
			// And the point of the whole exercise: the tallest column must be
			// meaningfully shorter than the single-column total.
			float total = 0.0f;
			for (float h : real) total += h;
			if (std::max(left, right) > total * 0.62f)
				fail("the tallest column is " + ofToString(std::max(left, right)) +
					" of " + ofToString(total) + " - two columns bought almost "
					"nothing, so the panel will still overflow");

			// Never zero: an empty left column would draw the whole readout in
			// the right half.
			if (jp_debug::balanceSplit({50.0f}) != 1)
				fail("a single section did not report split 1");
			if (jp_debug::balanceSplit({}) != 1)
				fail("an empty list did not report split 1");
			if (jp_debug::balanceSplit({10.0f, 500.0f}) < 1)
				fail("a lopsided pair produced an empty left column");
		}

		// --- gathered against the real graph ---
		const string shader = "shaders/imageprocessing/transform.frag";
		app.boxes.clear();
		{
			const jp_debug::Report empty = app.buildDebugReport();
			if (empty.boxCount != 0)
				fail("an empty graph reported " + ofToString(empty.boxCount) +
					" boxes");
			if (empty.fboBytes != 0ull)
				fail("an empty graph reported VRAM in use");
		}
		app.boxes.addBox(shader, 100.0f, 100.0f);
		app.boxes.addBox(shader, 200.0f, 100.0f);
		{
			const jp_debug::Report two = app.buildDebugReport();
			if (two.boxCount != 2)
				fail("two boxes reported as " + ofToString(two.boxCount));
			if (two.fboCount != 2)
				fail("two allocated FBOs reported as " +
					ofToString(two.fboCount) + " - the count walks allocated "
					"targets, not boxes, so a mismatch means one never allocated");
			// The figure must follow the render size, not a hardcoded one.
			if (two.renderWidth != jp_constants::renderWidth ||
				two.renderHeight != jp_constants::renderHeight)
			{
				fail("the report's render size does not match jp_constants");
			}
			if (two.fboBytes != jp_debug::fboBytes(two.renderWidth,
				two.renderHeight, two.fboCount))
			{
				fail("the reported VRAM is not the estimate of its own counts");
			}
		}
		app.boxes.clear();
	}
	// Colour swatch for RGB parameter triples.
	//
	// The channel is DECLARED in the shader (`// @color r`), never inferred from
	// declaration order. That is the point: mixonmix.frag declares mix_r, mix_b,
	// mix_g in that order, so position lies about the channel, and
	// faser/faseg/faseb in six other shaders are per-channel PHASE offsets, not
	// a colour at all. A name-or-position heuristic gets both wrong.
	bool colorSwatch = true;
	{
		auto fail = [&](const string &why)
		{
			colorSwatch = false;
			ofLogNotice("colorswatch") << why;
		};

		// --- the annotation parser ---
		int channel = -1;
		string group = "unset";
		if (!JPParameter::parseColorAnnotation(
			"uniform float chromared; // @color r", channel, group))
			fail("a well-formed annotation was not recognised");
		if (channel != JPParameter::COLOR_R) fail("channel r did not parse");
		if (!group.empty()) fail("a group appeared where none was written");

		if (!JPParameter::parseColorAnnotation(
			"uniform float blue1; // @color b sun", channel, group))
			fail("an annotation with a group was not recognised");
		if (channel != JPParameter::COLOR_B) fail("channel b did not parse");
		if (group != "sun") fail("the group name came out as '" + group + "'");

		// A plain uniform must stay untouched, or every slider becomes a colour.
		channel = -99; group = "untouched";
		if (JPParameter::parseColorAnnotation("uniform float umbral;", channel, group))
			fail("a line with no annotation was treated as a colour");
		if (channel != -99 || group != "untouched")
			fail("a non-annotated line wrote to its outputs anyway");

		// An unknown channel letter is a typo, not a colour.
		if (JPParameter::parseColorAnnotation("uniform float x; // @color q",
			channel, group))
			fail("an unknown channel letter was accepted");

		// --- the colour itself ---
		auto close = [](float a, float b) { return std::abs(a - b) <= 0.002f; };
		const ofFloatColor black = JPParameter::swatchColor(0.0f, 0.0f, 0.0f);
		if (!close(black.r, 0.0f) || !close(black.g, 0.0f) || !close(black.b, 0.0f))
			fail("0,0,0 did not come out black");
		const ofFloatColor red = JPParameter::swatchColor(1.0f, 0.0f, 0.0f);
		if (!close(red.r, 1.0f) || !close(red.g, 0.0f) || !close(red.b, 0.0f))
			fail("1,0,0 did not come out red");
		// A user-enabled custom range reaches past 1.0; unclamped it wraps.
		const ofFloatColor over = JPParameter::swatchColor(4.0f, -2.0f, 0.5f);
		if (!close(over.r, 1.0f) || !close(over.g, 0.0f) || !close(over.b, 0.5f))
			fail("an out-of-range value was not clamped, got " +
				ofToString(over.r) + "," + ofToString(over.g) + "," +
				ofToString(over.b));

		// --- end to end, one row per annotated shader ---
		//
		// A table because the shaders are being annotated a couple at a time:
		// adding a box to the feature is adding a row here, and every one added
		// so far stays checked. `plain` is a slider in the same shader that must
		// NOT be claimed as a colour.
		struct ShaderColorCase
		{
			const char *path;
			const char *r;
			const char *g;
			const char *b;
			const char *plain;
		};
		const ShaderColorCase cases[] = {
			{"shaders/blending/chromadist.frag",
				"chromared", "chromagreen", "chromablue", "umbral"},
			{"shaders/generative/solidcolor.frag",
				"r", "g", "b", "mivariable"},
			{"shaders/imageprocessing/chromakey.frag",
				"chroma_red", "chroma_green", "chroma_blue", "threshold"},
			// Declared r, B, G in the file. If the channel were taken from
			// position, green and blue would come out swapped - this row is the
			// whole reason the annotation names the channel.
			// mixonmix has no plain float at all - only the three channels.
			{"shaders/blending/mixonmix.frag",
				"mix_r", "mix_g", "mix_b", nullptr},
		};

		for (const ShaderColorCase &c : cases)
		{
			app.boxes.clear();
			app.boxes.addBox(c.path, 100.0f, 100.0f);
			if (app.boxes.boxes.empty())
			{
				ofLogNotice("colorswatch") << c.path << " unavailable - skipped";
				continue;
			}
			const string where = string(c.path) + ": ";
			JPParameterGroup &params = app.boxes.boxes.front()->parameters;

			auto channelOf = [&](const char *name) {
				const int idx = params.indexOfName(name);
				if (idx < 0) return -1;
				JPParameter *p = params.getJParameter(idx);
				return p == nullptr ? -1 : p->colorChannel;
			};
			auto checkChannel = [&](const char *name, int expected, const char *label) {
				const int actual = channelOf(name);
				if (actual < 0)
					fail(where + name + " is not a parameter of this shader");
				else if (actual != expected)
					fail(where + name + " is not channel " + label + " (" +
						ofToString(actual) + ")");
			};
			checkChannel(c.r, JPParameter::COLOR_R, "R");
			checkChannel(c.g, JPParameter::COLOR_G, "G");
			checkChannel(c.b, JPParameter::COLOR_B, "B");
			// nullptr means the shader has no non-colour float to check.
			if (c.plain != nullptr)
			{
				const int plainChannel = channelOf(c.plain);
				if (plainChannel < 0)
					fail(where + c.plain + " is not a parameter of this shader "
						"- the row names a slider that does not exist");
				else if (plainChannel != JPParameter::COLOR_NONE)
					fail(where + c.plain + " was claimed as a colour channel");
			}

			app.boxes.openguinumber = 0;
			app.boxes.setControllers();
			if (app.boxes.inspectorColorSwatches.size() != 1)
			{
				fail(where + "expected exactly one swatch, got " +
					ofToString((int)app.boxes.inspectorColorSwatches.size()) +
					" - one per channel would mean the group is not being "
					"closed on its last member");
				continue;
			}
			const JPboxgroup::InspectorColorSwatch &sw =
				app.boxes.inspectorColorSwatches.front();
			if (sw.r == nullptr || sw.g == nullptr || sw.b == nullptr)
			{
				fail(where + "the swatch did not resolve all three channels");
				continue;
			}
			// Bound by ANNOTATION, not by the order the uniforms appear in.
			if (sw.r->name != c.r || sw.g->name != c.g || sw.b->name != c.b)
			{
				fail(where + "the swatch bound " + sw.r->name + "/" +
					sw.g->name + "/" + sw.b->name + ", expected " + c.r + "/" +
					c.g + "/" + c.b);
			}
			if (sw.bounds.width <= 0.0f || sw.bounds.height <= 0.0f)
				fail(where + "the swatch has no area");
			// Thinner than a parameter row, and still wide enough to read the
			// colour across. A swatch that grew back to row height would crowd
			// the sliders it describes.
			if (sw.bounds.height >= 24.0f)
				fail(where + "the swatch is " + ofToString(sw.bounds.height) +
					"px tall, which is row height again rather than a strip");
			if (sw.bounds.width < 100.0f)
				fail(where + "the swatch is only " + ofToString(sw.bounds.width) +
					"px wide");
		}
		app.boxes.clear();

		// An annotation must not eat a uniform's DEFAULT VALUE.
		//
		// The scraper reads `uniform float x = 1.0;` by counting whitespace
		// tokens on the line, so appending a comment changes the count. invert
		// is the only annotated shader that declares defaults, which makes it
		// the canary for the whole convention.
		{
			app.boxes.clear();
			app.boxes.addBox("shaders/imageprocessing/invert.frag", 100.0f, 100.0f);
			if (app.boxes.boxes.empty())
			{
				ofLogNotice("colorswatch") << "invert unavailable - skipped";
			}
			else
			{
				JPParameterGroup &params = app.boxes.boxes.front()->parameters;
				for (const char *name : {"mixr", "mixg", "mixb"})
				{
					const int idx = params.indexOfName(name);
					if (idx < 0) { fail(string("invert: missing ") + name); continue; }
					JPParameter *p = params.getJParameter(idx);
					if (p == nullptr) continue;
					if (std::abs(p->floatValue - 1.0f) > 0.001f)
						fail(string("invert: ") + name + " starts at " +
							ofToString(p->floatValue) + ", not the 1.0 its "
							"declaration gives it - the @color comment broke the "
							"default-value parsing");
				}
			}
			app.boxes.clear();
		}

		// --- consistency sweep over every annotated shader ---
		//
		// The table above proves the pipeline on a handful of boxes. This walks
		// the whole shader tree instead, so a typo in any of the ~40 annotated
		// files is caught: an unknown channel letter, a duplicated channel, or a
		// group left with only two of its three channels. Reading the text is
		// enough - building 40 boxes would mean 40 shader compiles.
		{
			ofDirectory shaderRoot(ofToDataPath("shaders", true));
			shaderRoot.listDir();
			vector<string> pending;
			pending.push_back(shaderRoot.getAbsolutePath());
			int annotatedFiles = 0;
			int groupsChecked = 0;
			while (!pending.empty())
			{
				ofDirectory dir(pending.back());
				pending.pop_back();
				dir.listDir();
				for (int i = 0; i < (int)dir.size(); ++i)
				{
					const string path = dir.getPath(i);
					if (ofDirectory::doesDirectoryExist(path))
					{
						pending.push_back(path);
						continue;
					}
					if (ofFilePath::getFileExt(path) != "frag") continue;

					ofBuffer buffer = ofBufferFromFile(path);
					const string shown = ofFilePath::getFileName(path);
					// group -> which channels were seen, and how many times
					std::map<string, std::map<int, int>> seen;
					bool any = false;
					for (const auto &line : buffer.getLines())
					{
						const string text = line;
						if (text.find("@color") == string::npos) continue;
						int channel = JPParameter::COLOR_NONE;
						string group;
						if (!JPParameter::parseColorAnnotation(text, channel, group))
						{
							fail(shown + ": an @color line did not parse, so its "
								"channel is silently dropped: " + text);
							continue;
						}
						any = true;
						seen[group][channel]++;
					}
					if (!any) continue;
					++annotatedFiles;
					for (const auto &entry : seen)
					{
						++groupsChecked;
						const string where = shown + " group '" + entry.first + "'";
						if (entry.second.size() != 3)
							fail(where + " has " +
								ofToString((int)entry.second.size()) +
								" channels, expected 3 - an incomplete group "
								"never draws a swatch and looks like the feature "
								"is broken");
						for (int channel : {JPParameter::COLOR_R,
							JPParameter::COLOR_G, JPParameter::COLOR_B})
						{
							auto it = entry.second.find(channel);
							if (it == entry.second.end())
								fail(where + " is missing a channel");
							else if (it->second != 1)
								fail(where + " declares a channel " +
									ofToString(it->second) + " times");
						}
					}
				}
			}
			if (annotatedFiles < 30)
				fail("only " + ofToString(annotatedFiles) + " annotated shaders "
					"were found - the sweep is not reaching the tree");
			ofLogNotice("colorswatch") << "sweep: " << annotatedFiles
				<< " shaders, " << groupsChecked << " colour groups";
		}
	}
	// Multi-select: shift-drag adds to the selection, ctrl-click toggles one box.
	//
	// The merge rule is checked directly because its invariant is not obvious:
	// the result must be duplicate-free. The multi-drag walks the selection and
	// moves every entry, so a box that appears twice is moved twice and slides
	// away from the group it was supposed to travel with.
	bool multiSelect = true;
	{
		auto fail = [&](const string &why)
		{
			multiSelect = false;
			ofLogNotice("multiselect") << why;
		};
		auto show = [](const vector<int> &v)
		{
			string out;
			for (int i : v) out += (out.empty() ? "" : ",") + ofToString(i);
			return "[" + out + "]";
		};

		vector<int> merged;

		// No base: the marquee replaces, which is the plain drag and must not
		// have changed.
		JPboxgroup::mergeSelection(merged, {}, {2, 5});
		if (merged != vector<int>({2, 5}))
			fail("a marquee with no base did not simply take its own hits: " +
				show(merged));

		// With a base: both, base first.
		JPboxgroup::mergeSelection(merged, {1, 3}, {7});
		if (merged != vector<int>({1, 3, 7}))
			fail("shift-drag did not add to the existing selection: " +
				show(merged));

		// Overlap: kept once.
		JPboxgroup::mergeSelection(merged, {1, 3}, {3, 4});
		if (merged != vector<int>({1, 3, 4}))
			fail("a box in both the base and the marquee was listed twice, so "
				"the multi-drag would move it at double speed: " + show(merged));

		// An empty marquee leaves a shift-drag's base intact rather than
		// clearing it, which is what makes shift-dragging over nothing harmless.
		JPboxgroup::mergeSelection(merged, {4, 8}, {});
		if (merged != vector<int>({4, 8}))
			fail("an empty marquee dropped the base selection: " + show(merged));

		// --- ctrl+click toggling, against the real graph ---
		const string shader = "shaders/imageprocessing/transform.frag";
		app.boxes.clear();
		for (int i = 0; i < 3; ++i)
			app.boxes.addBox(shader, 100.0f + i * 60.0f, 100.0f);
		if (app.boxes.boxes.size() != 3)
		{
			ofLogNotice("multiselect") << "fixture unavailable - skipped";
		}
		else
		{
			app.boxes.clearSelection();
			app.boxes.toggleBoxSelection(0);
			app.boxes.toggleBoxSelection(2);
			if (!app.boxes.isBoxSelected(0) || !app.boxes.isBoxSelected(2))
				fail("ctrl+click did not add boxes to the selection");
			if (app.boxes.isBoxSelected(1))
				fail("ctrl+click selected a box that was never clicked");

			// Toggling again removes just that one and leaves the rest.
			app.boxes.toggleBoxSelection(0);
			if (app.boxes.isBoxSelected(0))
				fail("ctrl+clicking a selected box did not deselect it");
			if (!app.boxes.isBoxSelected(2))
				fail("deselecting one box dropped the rest of the selection");
			if (app.boxes.getSelectedBoxIndices().size() != 1)
				fail("the selection has " +
					ofToString((int)app.boxes.getSelectedBoxIndices().size()) +
					" entries, expected 1");

			// A negative index is ignored rather than poisoning the list - the
			// click paths pass -1 for "nothing under the pointer".
			app.boxes.toggleBoxSelection(-1);
			if (app.boxes.getSelectedBoxIndices().size() != 1)
				fail("a negative index was added to the selection");
		}
		app.boxes.clearSelection();
		app.boxes.clear();
	}
	bool spacePan = true;
	{
		auto fail = [&](const string &why)
		{
			spacePan = false;
			ofLogNotice("spacepan") << why;
		};

		app.boxes.setExternalTextCaptureTest(nullptr);
		const bool restoreRenaming = app.boxes.tabRenaming;
		app.boxes.tabRenaming = false;
		if (!app.boxes.spacePanAllowed())
			fail("the gesture is off with nothing capturing text");

		app.boxes.tabRenaming = true;
		if (app.boxes.spacePanAllowed())
			fail("the gesture stays on while a box name is being typed");
		app.boxes.tabRenaming = restoreRenaming;

		app.boxes.setExternalTextCaptureTest([]() { return true; });
		if (app.boxes.spacePanAllowed())
			fail("the gesture ignores ofApp's text fields - it would pan the "
				"canvas while a filename is being typed");
		app.boxes.setExternalTextCaptureTest([]() { return false; });
		if (!app.boxes.spacePanAllowed())
			fail("the gesture stays off when no field is focused");

		const string shader = "shaders/imageprocessing/transform.frag";
		app.boxes.clear();
		app.boxes.addBox(shader, 200.0f, 200.0f);
		if (app.boxes.boxes.empty())
		{
			ofLogNotice("spacepan") << "fixture unavailable - skipped";
		}
		else
		{
			JPbox *box = app.boxes.boxes.front();
			const float startX = box->x, startY = box->y;
			// What the arm site does when space is held.
			app.boxes.viewportPanning = true;
			for (int i = 0; i < 4; ++i)
				app.boxes.update_mouseDragged(OF_MOUSE_BUTTON_LEFT);
			if (std::abs(box->x - startX) > 0.01f ||
				std::abs(box->y - startY) > 0.01f)
			{
				fail("a space-armed left drag moved a box, from (" +
					ofToString(startX) + "," + ofToString(startY) + ") to (" +
					ofToString(box->x) + "," + ofToString(box->y) + ")");
			}
			if (app.boxes.draw_SelectionRect)
				fail("a space-armed left drag opened a selection rectangle");
			app.boxes.viewportPanning = false;
		}
		app.boxes.clear();
		// Leave the hook as ofApp wired it, or every later check runs with the
		// canvas believing a field is focused.
		app.boxes.setExternalTextCaptureTest([&app]() {
			return app.anyFieldFocused() || app.saveModalActive;
		});
	}
	// Loading a session while inside a group view used to read past the end of
	// the box vector: clear() emptied the vector but left activeGroupPath, which
	// is an index path INTO it, and getActivePreset trusted its first element.
	// Reachable today through the OSC load command, so not hypothetical.
	bool groupPathAfterClear = true;
	{
		auto fail = [&](const string &why)
		{
			groupPathAfterClear = false;
			ofLogNotice("grouppath") << why;
		};
		const string groupPath = "data/groups/group_2026-07-27-18-30-48-181.xml";
		app.boxes.clear();
		app.boxes.addBox(groupPath, 120, 120);
		if (app.boxes.boxes.empty())
		{
			ofLogNotice("grouppath") << "group fixture unavailable - skipped";
		}
		else
		{
			// Stand inside the group, then pull the graph out from under it.
			app.boxes.activeGroupPath.clear();
			app.boxes.activeGroupPath.push_back(0);
			app.boxes.clear();
			if (!app.boxes.activeGroupPath.empty())
				fail("clear() left the group path pointing into an empty vector");
			if (app.boxes.getActivePreset() != nullptr)
				fail("getActivePreset returned something after a clear");

			// The bounds check itself. This one is a CONTRACT assertion, not a
			// regression test: removing the check is undefined behaviour, which
			// can silently appear to work, so it cannot be proven by reverting.
			app.boxes.activeGroupPath.clear();
			app.boxes.activeGroupPath.push_back(99);
			if (app.boxes.getActivePreset() != nullptr)
				fail("getActivePreset accepted an out-of-range first level");
			app.boxes.activeGroupPath.clear();
		}
		app.boxes.clear();
	}
	bool tooltipLayout = true;
	{
		auto fail = [&](const string &why)
		{
			tooltipLayout = false;
			ofLogNotice("tooltip") << why;
		};
		const float screenW = 1000.0f, screenH = 800.0f;
		const float lineHeight = 14.0f;

		// Centred over the anchor, and INDEPENDENT of the text width. That
		// independence is the regression guard: the box version used to offset by
		// half its own width, so a long name slid clean off the screen.
		const ofRectangle widget(480.0f, 400.0f, 40.0f, 20.0f);
		float previousCentre = -1.0f;
		for (float textW : {20.0f, 120.0f, 300.0f})
		{
			const ofRectangle box = jp_tooltip::layout(widget, textW, lineHeight,
				screenW, screenH);
			const float centre = box.x + box.width / 2.0f;
			if (std::abs(centre - 500.0f) > 0.51f)
				fail("text width " + ofToString(textW) + " put the centre at " +
					ofToString(centre) + ", expected 500 - the tooltip is being "
					"offset by its own width");
			if (previousCentre >= 0.0f && std::abs(centre - previousCentre) > 0.51f)
				fail("the centre shifts with the text width");
			previousCentre = centre;
			if (box.y + box.height > widget.y)
				fail("the tooltip is not above its widget");
		}

		// Clamped at both edges rather than clipped away.
		const ofRectangle atRight = jp_tooltip::layout(
			ofRectangle(screenW - 10.0f, 400.0f, 8.0f, 20.0f), 200.0f,
			lineHeight, screenW, screenH);
		if (atRight.x + atRight.width > screenW)
			fail("a tooltip at the right edge runs off screen, right edge at " +
				ofToString(atRight.x + atRight.width));
		const ofRectangle atLeft = jp_tooltip::layout(
			ofRectangle(2.0f, 400.0f, 8.0f, 20.0f), 200.0f, lineHeight,
			screenW, screenH);
		if (atLeft.x < 0.0f)
			fail("a tooltip at the left edge runs off screen, left edge at " +
				ofToString(atLeft.x));

		// Near the top there is no room above, so it flips BELOW. Widgets parked
		// at the top of the window are ordinary, not an edge case.
		const ofRectangle widgetTop(500.0f, 2.0f, 40.0f, 20.0f);
		const ofRectangle atTop = jp_tooltip::layout(widgetTop, 120.0f,
			lineHeight, screenW, screenH);
		if (atTop.y < 0.0f)
			fail("a tooltip near the top runs off screen, top edge at " +
				ofToString(atTop.y));
		if (atTop.y < widgetTop.y + widgetTop.height)
			fail("a tooltip near the top did not flip below its widget");

		// Truncation. Without it an over-long string overflows however the box is
		// placed, because the position clamp cannot shrink it.
		auto measure = [](const string &t) { return (float)t.size() * 10.0f; };
		const string fitted = jp_tooltip::fit(
			"a very long tooltip that will never fit", 150.0f, measure);
		if (measure(fitted) > 150.0f)
			fail("fit() returned something wider than the limit: '" + fitted + "'");
		if (fitted.size() >= 38)
			fail("fit() did not shorten the text");
		if (fitted.find("...") == string::npos)
			fail("fit() dropped text without marking it with an ellipsis");
		const string shortEnough = jp_tooltip::fit("ok", 150.0f, measure);
		if (shortEnough != "ok")
			fail("fit() altered a string that already fitted: '" + shortEnough + "'");
	}
	// The reported bug: with the canvas panned or zoomed, the tooltip landed far
	// from the box. The request happens inside the canvas' ofTranslate/ofScale
	// but the paint happens at the end of ofApp::draw, outside it.
	//
	// resolvePending takes the flush-time base as a parameter precisely so this
	// can be checked here: the harness runs in ofApp::setup, where the base matrix
	// is not the same as during draw, and the maths is RELATIVE so it must not
	// depend on which base it is.
	bool tooltipTransform = true;
	{
		auto fail = [&](const string &why)
		{
			tooltipTransform = false;
			ofLogNotice("tooltiptransform") << why;
		};
		const glm::mat4 base = ofGetCurrentMatrix(OF_MATRIX_MODELVIEW);
		const ofRectangle widget(10.0f, 10.0f, 40.0f, 20.0f);

		auto resolved = [&](std::function<void()> pushTransform)
		{
			ofPushMatrix();
			pushTransform();
			jp_tooltip::request("t", widget);
			ofPopMatrix();
			string text;
			ofRectangle out;
			if (!jp_tooltip::resolvePending(base, text, out))
			{
				fail("nothing pending after request()");
				return ofRectangle();
			}
			return out;
		};
		auto near = [](float a, float b) { return std::abs(a - b) <= 0.51f; };

		// No transform: a screen-space caller must pass straight through, which is
		// what keeps the ~90 existing call sites working untouched.
		const ofRectangle plain = resolved([]{});
		if (!near(plain.x, 10.0f) || !near(plain.y, 10.0f) ||
			!near(plain.width, 40.0f) || !near(plain.height, 20.0f))
		{
			fail("with no transform the anchor changed: " + ofToString(plain));
		}

		// Pan only.
		const ofRectangle panned = resolved([]{ ofTranslate(100.0f, 50.0f); });
		if (!near(panned.x, 110.0f) || !near(panned.y, 60.0f))
			fail("pan not applied, got " + ofToString(panned));
		if (!near(panned.width, 40.0f) || !near(panned.height, 20.0f))
			fail("pan should not resize the anchor, got " + ofToString(panned));

		// Pan and zoom together - the case in the report. The anchor must scale
		// too, or the tooltip sits against where the box would be at zoom 1.
		const ofRectangle zoomed = resolved([]{
			ofTranslate(100.0f, 50.0f);
			ofScale(2.0f, 2.0f);
		});
		if (!near(zoomed.x, 120.0f) || !near(zoomed.y, 70.0f))
			fail("pan+zoom position wrong, got " + ofToString(zoomed));
		if (!near(zoomed.width, 80.0f) || !near(zoomed.height, 40.0f))
			fail("pan+zoom did not scale the anchor, got " + ofToString(zoomed));

		// Zoomed out, the anchor shrinks - the tooltip should hug the small box.
		const ofRectangle small = resolved([]{ ofScale(0.5f, 0.5f); });
		if (!near(small.width, 20.0f) || !near(small.x, 5.0f))
			fail("zoom out not applied, got " + ofToString(small));
	}
	bool renderSchedule = true;
	{
		auto fail = [&](const string &why)
		{
			renderSchedule = false;
			ofLogNotice("renderschedule") << why;
		};
		const string shader = "shaders/imageprocessing/transform.frag";
		app.boxes.clear();
		for (int i = 0; i < 8; ++i)
			app.boxes.addBox(shader, 40.0f + i * 30.0f, 40.0f);
		if (app.boxes.boxes.size() < 8 ||
			app.boxes.boxes[1]->fbohandlergroup.getSize() < 1)
		{
			ofLogNotice("renderschedule") << "fixture unavailable - skipped";
		}
		else
		{
			vector<JPbox *> &bx = app.boxes.boxes;
			// Chain: 0 feeds 1, 1 feeds 2. Root at 2 must pull in 1 and 0.
			bx[1]->fbohandlergroup.setFboPointer(&bx[0]->fbo, &bx[0]->name, 0);
			bx[2]->fbohandlergroup.setFboPointer(&bx[1]->fbo, &bx[1]->name, 0);

			jp_renderschedule::apply(bx, {2}, 1, false);
			for (int i : {0, 1, 2})
				if (!bx[i]->shouldRenderThisFrame())
					fail("box " + ofToString(i) + " is on the dependency path "
						"of the root but was not scheduled");

			// Off the path, only the staggered share may refresh. With eight
			// boxes and an interval of four, three of the five off-path boxes
			// must be idle on any given frame whatever the frame number.
			// Probed on every phase, not just one: on a synchronised schedule
			// there is always some frame where nothing is idle, and probing a
			// single frame can miss it.
			for (uint64_t f = 0; f < (uint64_t)jp_renderschedule::kPreviewInterval; ++f)
			{
				jp_renderschedule::apply(bx, {2}, f, false);
				int offPathIdle = 0;
				for (int i = 3; i < 8; ++i)
					if (!bx[i]->shouldRenderThisFrame()) ++offPathIdle;
				if (offPathIdle < 3)
					fail("frame " + ofToString((int)f) + ": only " +
						ofToString(offPathIdle) + " of 5 off-path boxes idle - "
						"the preview rate is not being applied");
			}

			// Staggered, not synchronised.
			//
			// Counting refreshes per box is NOT enough: a shared phase also
			// gives every box exactly one refresh per interval, it just puts
			// them all on the SAME frame. What matters is which frame each one
			// lands on, so this records the phase and requires the boxes to be
			// spread across all of them - that is the whole point, since a
			// shared phase spikes the entire preview cost onto one frame in
			// four instead of levelling it.
			const int interval = jp_renderschedule::kPreviewInterval;
			vector<int> refreshes(8, 0);
			vector<bool> phaseUsed(interval, false);
			for (uint64_t f = 0; f < (uint64_t)interval; ++f)
			{
				jp_renderschedule::apply(bx, {}, f, false);
				int refreshedThisFrame = 0;
				for (int i = 0; i < 8; ++i)
				{
					if (!bx[i]->shouldRenderThisFrame()) continue;
					++refreshes[i];
					++refreshedThisFrame;
				}
				if (refreshedThisFrame > 0) phaseUsed[(int)f] = true;
				// Eight boxes over four phases: two per frame, never a pile-up.
				if (refreshedThisFrame > 8 / interval)
					fail("frame " + ofToString((int)f) + " refreshed " +
						ofToString(refreshedThisFrame) + " of 8 boxes - the "
						"preview cost is spiking instead of spreading");
			}
			for (int i = 0; i < 8; ++i)
				if (refreshes[i] != 1)
					fail("box " + ofToString(i) + " refreshed " +
						ofToString(refreshes[i]) + " times in " +
						ofToString(interval) + " frames, expected exactly 1");
			for (int f = 0; f < interval; ++f)
				if (!phaseUsed[f])
					fail("no box refreshes on phase " + ofToString(f) +
						" - the stagger is not covering every frame");

			// forceFullRate is what activeSequence uses; it must override.
			jp_renderschedule::apply(bx, {}, 1, true);
			for (int i = 0; i < 8; ++i)
				if (!bx[i]->shouldRenderThisFrame())
					fail("forceFullRate left box " + ofToString(i) + " idle");

			// A root index that does not exist must be ignored, not crash or
			// poison the pass - callers pass "nothing selected" sentinels.
			jp_renderschedule::apply(bx, {-1, 99}, 1, false);

			// A CYCLE must terminate. A box cannot feed itself any more, but
			// two boxes feeding each other is still reachable, and the walk
			// would recurse for ever without the visited check.
			bx[4]->fbohandlergroup.setFboPointer(&bx[5]->fbo, &bx[5]->name, 0);
			bx[5]->fbohandlergroup.setFboPointer(&bx[4]->fbo, &bx[4]->name, 0);
			jp_renderschedule::apply(bx, {4}, 1, false);
			if (!bx[4]->shouldRenderThisFrame() || !bx[5]->shouldRenderThisFrame())
				fail("a two-box cycle was not scheduled");
		}
		app.boxes.clear();
	}
	// Every box type must actually OBEY the schedule. The flag was computed for
	// all of them but honoured by only four types, so the boxes with live
	// sources - camera, depth camera - rendered a full frame regardless.
	//
	// Deliberately excluded: kinect2 and pointercloud. Both already skip
	// redundant work through their own frame/settings version checks, and
	// gating them would delay a near/far slider repaint by up to four frames
	// for about ten microseconds of saving.
	bool scheduleObeyed = true;
	{
		auto fail = [&](const string &why)
		{
			scheduleObeyed = false;
			ofLogNotice("scheduleobeyed") << why;
		};
		auto fill = [](ofFbo &target, const ofColor &colour)
		{
			target.begin();
			ofEnableBlendMode(OF_BLENDMODE_DISABLED);
			ofClear(colour);
			target.end();
			ofEnableAlphaBlending();
		};
		const char *types[] = {"cam", "camdepth",
			"shaders/imageprocessing/transform.frag"};
		for (const char *type : types)
		{
			app.boxes.clear();
			app.boxes.addBox(type, 40, 40);
			if (app.boxes.boxes.empty())
			{
				ofLogNotice("scheduleobeyed")
					<< "could not build " << type << " - skipped";
				continue;
			}
			JPbox *box = app.boxes.boxes.front();
			box->setonoff(true);
			// Let it settle first, so what follows is not just a slow start.
			box->setRenderThisFrame(true);
			for (int i = 0; i < 6; ++i) box->update();
			if (!box->fbo.isAllocated())
			{
				ofLogNotice("scheduleobeyed")
					<< type << " has no FBO - skipped";
				continue;
			}
			const ofColor sentinel(17, 211, 89, 255);
			fill(box->fbo, sentinel);
			box->setRenderThisFrame(false);
			for (int i = 0; i < 6; ++i) box->update();
			ofPixels after;
			box->fbo.readToPixels(after);
			if (!after.isAllocated())
			{
				ofLogNotice("scheduleobeyed") << type << " unreadable - skipped";
				continue;
			}
			const ofColor held = after.getColor((int)box->fbo.getWidth() / 2,
				(int)box->fbo.getHeight() / 2);
			if (std::abs((int)held.r - (int)sentinel.r) > 4 ||
				std::abs((int)held.g - (int)sentinel.g) > 4 ||
				std::abs((int)held.b - (int)sentinel.b) > 4)
			{
				fail(string(type) + " rendered while the schedule said not to: "
					"expected " + ofToString(sentinel) + ", got " +
					ofToString(held));
			}
		}
		app.boxes.clear();
	}
	// GO TO FINAL: the flag says WHICH chain is composited over the final
	// image, and the chain says WHICH BOX of it is actually drawn. Both halves
	// are pointer arithmetic over the patch, so both are testable without GL.
	bool overlayChain = true;
	bool overlayOrder = true;
	bool overlaySchedule = true;
	{
		auto fail = [&](bool &flag, const string &tag, const string &why)
		{
			flag = false;
			ofLogNotice(tag) << why;
		};
		const string shader = "shaders/imageprocessing/transform.frag";
		app.boxes.clear();
		for (int i = 0; i < 5; ++i)
			app.boxes.addBox(shader, 40.0f + i * 30.0f, 40.0f);
		if (app.boxes.boxes.size() < 5 ||
			app.boxes.boxes[1]->fbohandlergroup.getSize() < 1)
		{
			ofLogNotice("overlay") << "fixture unavailable - skipped";
		}
		else
		{
			vector<JPbox *> &bx = app.boxes.boxes;
			auto link = [&](int consumer, int producer)
			{
				bx[consumer]->fbohandlergroup.setFboPointer(
					&bx[producer]->fbo, &bx[producer]->name, 0);
			};
			auto unlink = [&](int consumer)
			{
				bx[consumer]->fbohandlergroup.deleteFboPointer(0);
			};

			// 0 -> 1 -> 2, with 3 and 4 loose. 4 is the final output, so
			// nothing in the chain is excluded for being the final image.
			link(1, 0);
			link(2, 1);
			app.activerender = 4;

			if (jp_graphwalk::resolveChainTerminal(bx, bx[0]) != bx[2])
				fail(overlayChain, "overlaychain",
					"a chain of three did not resolve to its last box");
			if (jp_graphwalk::resolveChainTerminal(bx, bx[1]) != bx[2])
				fail(overlayChain, "overlaychain",
					"resolving from the middle of a chain missed the end");
			if (jp_graphwalk::resolveChainTerminal(bx, bx[3]) != bx[3])
				fail(overlayChain, "overlaychain",
					"an unconnected box did not resolve to itself");

			// Fan-out: 0 now also feeds 3. The documented tie-break is list
			// order, so the terminal must stay on the branch through 1.
			link(3, 0);
			if (jp_graphwalk::resolveChainTerminal(bx, bx[0]) != bx[2])
				fail(overlayChain, "overlaychain",
					"fan-out did not follow the lowest-index consumer");
			unlink(3);

			// Deleting the middle of the chain truncates it instead of
			// dereferencing anything: 1 is gone, so 0 ends at itself.
			vector<JPbox *> shortened = bx;
			shortened.erase(shortened.begin() + 1);
			if (jp_graphwalk::resolveChainTerminal(shortened, bx[0]) != bx[0])
				fail(overlayChain, "overlaychain",
					"a chain whose middle box vanished did not truncate");

			// A cycle. Nothing rejects one at connect time, so the walk has to
			// survive it: this hangs the whole suite if the guard is missing.
			link(0, 2);
			JPbox *cycled = jp_graphwalk::resolveChainTerminal(bx, bx[0]);
			if (cycled != bx[0] && cycled != bx[1] && cycled != bx[2])
				fail(overlayChain, "overlaychain",
					"a cycle resolved to a box outside the cycle");
			unlink(0);

			// ------------------------------------------------ the FINAL stack
			// Membership is the stack, not a flag on the box: the layer is what
			// carries placement and opacity, which is what lets a shader - with
			// no placement parameters of its own - be an overlay at all.
			app.boxes.addFinalLayerForBox(bx[0]);
			app.boxes.addFinalLayerForBox(bx[3]);
			app.boxes.collectFinalOverlays();
			if (app.boxes.frameOverlays.size() != 2)
				fail(overlayOrder, "overlayorder",
					"expected two layers, got " +
					ofToString((int)app.boxes.frameOverlays.size()));
			else
			{
				// Stack order IS draw order: last added is drawn last, on top.
				if (app.boxes.frameOverlays[0].source != bx[0] ||
					app.boxes.frameOverlays[1].source != bx[3])
					fail(overlayOrder, "overlayorder",
						"the stack was not resolved in list order");
				if (app.boxes.frameOverlays[0].terminal != bx[2])
					fail(overlayOrder, "overlayorder",
						"the layer drew its source box instead of the end of "
						"its chain");
				if (app.boxes.frameOverlays[0].texture == nullptr)
					fail(overlayOrder, "overlayorder",
						"a drawable layer resolved to no texture");
			}

			// Pinned: the layer stays on the box it names even though the
			// chain continues past it.
			if (JPQuickImageLayerState *pinned =
				app.boxes.finalLayerForBox(bx[0]))
			{
				pinned->followChain = false;
				app.boxes.collectFinalOverlays();
				if (app.boxes.frameOverlays.empty() ||
					app.boxes.frameOverlays[0].terminal != bx[0])
					fail(overlayChain, "overlaychain",
						"a pinned layer still followed the chain");
				pinned->followChain = true;
			}
			else fail(overlayChain, "overlaychain", "the layer went missing");

			// A paused box holds a stale frame: the entry stays, so the
			// renderer knows not to fall back to the file, but it must not draw.
			bx[3]->setonoff(false);
			app.boxes.collectFinalOverlays();
			for (const auto &overlay : app.boxes.frameOverlays)
				if (overlay.source == bx[3] && overlay.texture != nullptr)
					fail(overlayOrder, "overlayorder",
						"a paused box was still drawn");
			bx[3]->setonoff(true);

			// The chain ends ON the final output: drawing it would be the
			// final image over itself.
			app.activerender = 2;
			app.boxes.collectFinalOverlays();
			for (const auto &overlay : app.boxes.frameOverlays)
				if (overlay.source == bx[0] && overlay.texture != nullptr)
					fail(overlayOrder, "overlayorder",
						"a chain terminating on the active render was drawn "
						"over the active render");
			app.activerender = 4;

			// ------------------------------------------------ scheduling
			// A layer's chain is on screen every frame while being nobody's
			// active render. Without the pin it drops to one frame in four and
			// visibly stutters against a full-rate background.
			app.boxes.removeFinalLayersForBox(bx[3]);
			app.boxes.collectFinalOverlays();
			app.boxes.applyRenderPins();
			// Frame 1 with five boxes: 0, 1 and 2 are all off-phase, so any
			// full-rate verdict here comes from the pin and not the stagger.
			jp_renderschedule::apply(bx, {4}, 1, false);
			for (int i : {0, 1, 2})
				if (!bx[i]->shouldRenderThisFrame())
					fail(overlaySchedule, "overlayschedule",
						"box " + ofToString(i) + " feeds a FINAL layer but was "
						"left at preview rate");

			// ------------------------------------------------ the outputs.
			// Spout, NDI and the PNG export all read getActiverender(), and the
			// windows read the same composite through drawLiveOutput - so if
			// this accessor keeps handing back the raw active render, the
			// overlay exists only in the preview.
			ofFbo *plain = app.boxes.getActiverender();
			app.boxes.update();
			ofFbo *composed = app.boxes.getActiverender();
			if (composed == nullptr)
				fail(overlaySchedule, "overlayschedule",
					"the final image went missing while a layer was on");
			else if (composed == plain || composed == &bx[4]->fbo)
				fail(overlaySchedule, "overlayschedule",
					"a layer was in the stack but the outputs still read the "
					"active render directly");
			else if (app.boxes.getActiveTexture() != &composed->getTexture())
				fail(overlaySchedule, "overlayschedule",
					"the texture accessor and the fbo accessor disagree");

			// And with an empty stack, everything falls back exactly as it did
			// before this feature existed.
			app.boxes.removeFinalLayersForBox(bx[0]);
			app.boxes.update();
			if (app.boxes.getActiverender() != &bx[4]->fbo)
				fail(overlaySchedule, "overlayschedule",
					"the composite outlived the last layer");

			// ------------------------------------------------ box-only layer
			// A layer fed by a shader has no file to fall back to. It must
			// still resolve a texture, and nothing may try to load "".
			app.boxes.addFinalLayerForBox(bx[0]);
			if (JPQuickImageLayerState *shaderLayer =
				app.boxes.finalLayerForBox(bx[0]))
			{
				if (!shaderLayer->path.empty())
					fail(overlayChain, "overlaychain",
						"a box-backed layer invented a file path");
				app.boxes.collectFinalOverlays();
				if (jp_quick_image::resolveSource(*shaderLayer) == nullptr)
					fail(overlayChain, "overlaychain",
						"a box-backed layer resolved to no texture");
			}
			app.boxes.removeFinalLayersForBox(bx[0]);

			// ------------------------------------------------ migration
			// A composition written by the first cut carried the flag on the
			// box. Those overlays have to come back as layers, in the order
			// they were stacked, or a saved set loses them silently.
			{
				const string legacyPath = directory + "legacyoverlay.xml";
				app.boxes.save(legacyPath);
				ofXml legacyXml;
				legacyXml.load(legacyPath);
				auto legacyBoxes = legacyXml.find("/box");
				int tagged = 0;
				for (auto &node : legacyBoxes)
				{
					if (tagged >= 2) break;
					node.appendChild("finaloverlay").set(true);
					// Descending, so a loader that ignores the order would
					// produce the opposite stack to the right one.
					node.appendChild("finaloverlayorder").set(5 - tagged);
					++tagged;
				}
				legacyXml.save(legacyPath);
				app.boxes.clear();
				app.boxes.load(legacyPath);
				if ((int)app.boxes.finalStackSize() != tagged)
					fail(overlayOrder, "overlayorder",
						"migration produced " +
						ofToString((int)app.boxes.finalStackSize()) +
						" layer(s) instead of " + ofToString(tagged));
				else if (app.boxes.boxes.size() >= 2)
				{
					// Order 4 was tagged second, so it must land FIRST.
					if (app.boxes.finalLayerForBox(app.boxes.boxes[1]) == nullptr ||
						app.boxes.finalLayerForBox(app.boxes.boxes[0]) == nullptr)
						fail(overlayOrder, "overlayorder",
							"migration lost a box' layer");
				}
			}
		}
		app.boxes.clear();
	}
	// A FINAL layer names its box by uid, so a deleted box leaves a row that
	// draws nothing and cannot be told apart from a healthy one. The layer has
	// to leave WITH the box and come back with it, exactly like a severed cable.
	bool overlayLifecycle = true;
	{
		auto fail = [&](const string &why)
		{
			overlayLifecycle = false;
			ofLogNotice("overlaylifecycle") << why;
		};
		const string shader = "shaders/imageprocessing/transform.frag";
		app.boxes.clear();
		for (int i = 0; i < 3; ++i)
			app.boxes.addBox(shader, 40.0f + i * 30.0f, 40.0f);
		if (app.boxes.boxes.size() < 3)
		{
			ofLogNotice("overlaylifecycle") << "fixture unavailable - skipped";
		}
		else
		{
			vector<JPbox *> &bx = app.boxes.boxes;
			// Uids, not pointers: the box list is rebuilt by every delete and
			// every undo, so an index or a JPbox* captured here goes stale.
			const string uid0 = bx[0]->uid;
			const string uid1 = bx[1]->uid;
			const string uid2 = bx[2]->uid;
			for (int i = 0; i < 3; ++i) app.boxes.addFinalLayerForBox(bx[i]);
			// A value that only the middle layer carries, so the undo case
			// cannot pass by restoring some other layer in its place.
			if (JPQuickImageLayerState *middle = app.boxes.finalLayerForBox(bx[1]))
				middle->opacity = 0.42f;
			auto uidAt = [&](int index) -> string
			{
				const JPQuickImageStackState &stack = app.boxes.finalStack();
				if (index < 0 || index >= (int)stack.layers.size()) return "";
				return stack.layers[(size_t)index].sourceUid;
			};

			// --------------------------------------------- delete takes it
			app.boxes.toggleBoxSelection(1);
			app.boxes.deleteSelectedShader();
			if (app.boxes.finalStackSize() != 2)
				fail("deleting a box left " +
					ofToString((int)app.boxes.finalStackSize()) +
					" layer(s) in the FINAL stack instead of 2");
			else if (uidAt(0) != uid0 || uidAt(1) != uid2)
				fail("deleting the middle layer disturbed the order of the "
					"other two");

			// --------------------------------------------- undo brings it back
			app.boxes.graphUndoShortcut(false);
			if (app.boxes.finalStackSize() != 3)
				fail("undoing the delete restored " +
					ofToString((int)app.boxes.finalStackSize()) +
					" layer(s) instead of 3");
			else if (uidAt(0) != uid0 || uidAt(1) != uid1 || uidAt(2) != uid2)
				fail("undo put the layer back in the wrong place in the stack");
			else
			{
				const JPQuickImageStackState &stack = app.boxes.finalStack();
				if (std::abs(stack.layers[1].opacity - 0.42f) > 0.001f)
					fail("undo restored the layer but not its opacity");
			}

			// --------------------------------------------- the file exception
			// A layer with a file of its own degrades to that still image
			// rather than leaving with the box - the documented rule.
			if (JPQuickImageLayerState *middle =
				app.boxes.finalLayerForBox(app.boxes.boxes[1]))
			{
				middle->path = "images/nothing-here.png";
			}
			app.boxes.toggleBoxSelection(1);
			app.boxes.deleteSelectedShader();
			if (app.boxes.finalStackSize() != 3)
				fail("a file-backed layer did not survive its box being "
					"deleted");
			app.boxes.graphUndoShortcut(false);
			if (JPQuickImageLayerState *middle =
				app.boxes.finalLayerForBox(app.boxes.boxes[1]))
			{
				middle->path.clear();
			}

			// --------------------------------------------- a stale save file
			// Written before this rule existed, or hand-edited: the uid names
			// nothing. loadStack() runs before a single box is built and cannot
			// tell, so the prune has to happen once load() is finished.
			{
				const string stalePath = directory + "stalefinal.xml";
				app.boxes.save(stalePath);
				ofXml staleXml;
				staleXml.load(stalePath);
				int rewritten = 0;
				for (auto &node : staleXml.find("//quickImages/image/sourceUid"))
				{
					node.set("no-such-box-" + ofToString(rewritten));
					++rewritten;
				}
				staleXml.save(stalePath);
				if (rewritten == 0)
					fail("the fixture wrote no <sourceUid> to break");
				app.boxes.clear();
				app.boxes.load(stalePath);
				if (app.boxes.finalStackSize() != 0)
					fail("loading kept " +
						ofToString((int)app.boxes.finalStackSize()) +
						" layer(s) whose box does not exist");
			}
		}
		app.boxes.clear();
	}
	// MAPPING ALPHA: what a mapping box does NOT cover has to come out
	// transparent, or every mapping box drops an opaque black rectangle over
	// whatever it is composited onto - which is why mapping more than four
	// surfaces used to need a chroma key to glue several boxes back together.
	//
	// The box FBO is written with blending disabled, so the shader's alpha IS
	// the FBO's alpha and reading it back is a real end to end check of the
	// .frag, not of a C++ mirror of it.
	bool mappingAlpha = true;
	{
		auto fail = [&](const string &why)
		{
			mappingAlpha = false;
			ofLogNotice("mappingalpha") << why;
		};
		app.boxes.clear();
		app.boxes.addBox("shaders/imageprocessing/transform.frag", 40, 40);
		app.boxes.addBox("shaders/imageprocessing/mapping_advanced.frag",
			200, 40);
		JPbox_shader *mapping = app.boxes.boxes.size() >= 2 ?
			dynamic_cast<JPbox_shader *>(app.boxes.boxes[1]) : nullptr;
		JPbox_shader::AdvancedMappingState *state =
			mapping != nullptr ? mapping->getAdvancedMappingState() : nullptr;
		if (state == nullptr)
		{
			ofLogNotice("mappingalpha") << "fixture unavailable - skipped";
		}
		else
		{
			JPbox *source = app.boxes.boxes[0];
			// Hold a flat colour in the source: the mapped half must come out
			// as exactly this, which is what proves the alpha did not eat the
			// colour on its way through.
			const ofColor flat(40, 180, 220, 255);
			source->setRenderThisFrame(true);
			for (int i = 0; i < 4; ++i) source->update();
			if (source->fbo.isAllocated())
			{
				source->fbo.begin();
				ofEnableBlendMode(OF_BLENDMODE_DISABLED);
				ofClear(flat);
				source->fbo.end();
				ofEnableAlphaBlending();
			}
			source->setRenderThisFrame(false);

			const int inlet =
				mapping->fbohandlergroup.findIndexByName("textura1");
			if (inlet < 0)
				fail("the mapping box has no textura1 inlet");
			else
				mapping->fbohandlergroup.setFboPointer(&source->fbo,
					&source->name, inlet);

			// Layer 0 covers the LEFT HALF only. The handles are derived from
			// the corners rather than written out, so the Coons patch stays
			// flat and the edge lands exactly at x = 0.5.
			JPbox_shader::AdvancedMappingLayer &layer = state->layers[0];
			const ofVec2f tl(0.0f, 0.0f), tr(0.5f, 0.0f);
			const ofVec2f br(0.5f, 1.0f), bl(0.0f, 1.0f);
			auto third = [](const ofVec2f &a, const ofVec2f &b, float t)
			{
				return a + (b - a) * t;
			};
			layer.corners = {tl, tr, br, bl};
			layer.edgeHandles = {
				third(tl, tr, 1.0f / 3.0f), third(tl, tr, 2.0f / 3.0f),
				third(tr, br, 1.0f / 3.0f), third(tr, br, 2.0f / 3.0f),
				third(bl, br, 1.0f / 3.0f), third(bl, br, 2.0f / 3.0f),
				third(tl, bl, 1.0f / 3.0f), third(tl, bl, 2.0f / 3.0f)};
			mapping->markAdvancedMappingMaskDirty();

			mapping->setonoff(true);
			mapping->setRenderThisFrame(true);
			for (int i = 0; i < 3; ++i) mapping->update();

			ofPixels out;
			if (!mapping->fbo.isAllocated())
				fail("the mapping box has no FBO");
			else
			{
				mapping->fbo.readToPixels(out);
				if (!out.isAllocated())
					fail("the mapping FBO could not be read back");
				else if (out.getNumChannels() < 4)
					fail("the mapping FBO came back with " +
						ofToString(out.getNumChannels()) +
						" channels - no alpha to check");
				else
				{
					const int w = (int)mapping->fbo.getWidth();
					const int h = (int)mapping->fbo.getHeight();
					const ofColor inside = out.getColor(w / 4, h / 2);
					const ofColor outside = out.getColor(w * 3 / 4, h / 2);
					if (outside.a != 0)
						fail("the unmapped half came back with alpha " +
							ofToString((int)outside.a) +
							" instead of 0 - it would paint black over "
							"whatever is under it");
					if (inside.a < 250)
						fail("the mapped half came back with alpha " +
							ofToString((int)inside.a) + " instead of 255");
					if (std::abs((int)inside.r - (int)flat.r) > 4 ||
						std::abs((int)inside.g - (int)flat.g) > 4 ||
						std::abs((int)inside.b - (int)flat.b) > 4)
						fail("the mapped half lost its colour: expected " +
							ofToString(flat) + ", got " + ofToString(inside));
				}
			}
		}
		app.boxes.clear();
	}
	// Every shader in the browsable library has to COMPILE. A .frag that fails
	// only says so in the console, and the box then holds whatever was in its
	// FBO - so a broken shader looks like a frozen box in the middle of a set,
	// which is the worst possible moment to find out. Two people add shaders to
	// this folder from two different machines; this is the check that neither
	// of them ships a red one.
	//
	// Doubles as the compile check for the analogue boxes below.
	bool shaderLibrary = true;
	{
		ofDirectory dir(ofToDataPath("shaders/imageprocessing", true));
		dir.allowExt("frag");
		dir.listDir();
		dir.sort();
		for (int i = 0; i < (int)dir.size(); ++i)
		{
			const string rel = "shaders/imageprocessing/" +
				ofFilePath::getFileName(dir.getPath(i));
			app.boxes.clear();
			app.boxes.addBox(rel, 40, 40);
			JPbox_shader *built = app.boxes.boxes.empty() ? nullptr :
				dynamic_cast<JPbox_shader *>(app.boxes.boxes.front());
			if (built == nullptr || !built->shader.isLoaded())
			{
				shaderLibrary = false;
				ofLogNotice("shaderlibrary") << rel << " does not compile";
			}
		}
		app.boxes.clear();
	}
	// The analogue chain - signalwarp, crttube, composite, signalfault - is
	// built to be NEUTRAL with every knob at its default, so dropping one into
	// a patch changes nothing until a knob is moved. That contract is easy to
	// break by getting one mapr() range backwards, and impossible to notice by
	// eye on a moving image, so it is asserted on a flat colour.
	bool analogNeutral = true;
	{
		const char *shaders[] = {
			"shaders/imageprocessing/signalwarp.frag",
			"shaders/imageprocessing/crttube.frag",
			"shaders/imageprocessing/composite.frag",
			"shaders/imageprocessing/signalfault.frag"};
		const ofColor flat(64, 150, 210, 255);
		for (const char *shaderPath : shaders)
		{
			app.boxes.clear();
			app.boxes.addBox("shaders/imageprocessing/transform.frag", 40, 40);
			app.boxes.addBox(shaderPath, 200, 40);
			if (app.boxes.boxes.size() < 2)
			{
				ofLogNotice("analogneutral")
					<< shaderPath << " could not be built - skipped";
				continue;
			}
			JPbox *source = app.boxes.boxes[0];
			JPbox *effect = app.boxes.boxes[1];
			source->setRenderThisFrame(true);
			for (int i = 0; i < 4; ++i) source->update();
			if (source->fbo.isAllocated())
			{
				source->fbo.begin();
				ofEnableBlendMode(OF_BLENDMODE_DISABLED);
				ofClear(flat);
				source->fbo.end();
				ofEnableAlphaBlending();
			}
			source->setRenderThisFrame(false);
			const int inlet =
				effect->fbohandlergroup.findIndexByName("textura1");
			if (inlet < 0)
			{
				analogNeutral = false;
				ofLogNotice("analogneutral")
					<< shaderPath << " has no textura1 inlet";
				continue;
			}
			effect->fbohandlergroup.setFboPointer(&source->fbo,
				&source->name, inlet);
			effect->setonoff(true);
			effect->setRenderThisFrame(true);
			for (int i = 0; i < 3; ++i) effect->update();

			ofPixels out;
			if (!effect->fbo.isAllocated()) { effect->fbo.allocate(1, 1); }
			effect->fbo.readToPixels(out);
			if (!out.isAllocated())
			{
				analogNeutral = false;
				ofLogNotice("analogneutral")
					<< shaderPath << " produced an unreadable FBO";
				continue;
			}
			const ofColor got = out.getColor((int)effect->fbo.getWidth() / 2,
				(int)effect->fbo.getHeight() / 2);
			// Loose on colour because composite.frag makes a real round trip
			// through YIQ, and exact on alpha because passing the source's
			// alpha through is the rule these were written to.
			if (std::abs((int)got.r - (int)flat.r) > 3 ||
				std::abs((int)got.g - (int)flat.g) > 3 ||
				std::abs((int)got.b - (int)flat.b) > 3)
			{
				analogNeutral = false;
				ofLogNotice("analogneutral") << shaderPath
					<< " is not neutral at its defaults: expected "
					<< ofToString(flat) << ", got " << ofToString(got);
			}
			if (got.a < 250)
			{
				analogNeutral = false;
				ofLogNotice("analogneutral") << shaderPath
					<< " dropped the source alpha: got "
					<< ofToString((int)got.a);
			}
		}
		app.boxes.clear();
	}
	bool selfLink = true;
	{
		auto fail = [&](const string &why)
		{
			selfLink = false;
			ofLogNotice("selflink") << why;
		};
		const string shader = "shaders/imageprocessing/transform.frag";
		app.boxes.clear();
		app.boxes.addBox(shader, 40, 40);
		app.boxes.addBox(shader, 140, 40);
		if (app.boxes.boxes.size() < 2 ||
			app.boxes.boxes[0]->fbohandlergroup.getSize() < 1)
		{
			ofLogNotice("selflink") << "fixture unavailable - skipped";
		}
		else
		{
			JPbox *self = app.boxes.boxes[0];
			JPbox *other = app.boxes.boxes[1];

			if (self->fbohandlergroup.setFboPointer(&self->fbo, &self->name, 0))
				fail("setFboPointer accepted the box's own FBO");
			if (self->fbohandlergroup.getisPointerSet(0))
				fail("a self link was stored anyway");

			// The half that stops a guard from passing by refusing everything.
			if (!self->fbohandlergroup.setFboPointer(&other->fbo, &other->name, 0))
				fail("the guard refused a legitimate link between two boxes");
			if (self->fbohandlergroup.getFboPointerReference(0) != &other->fbo)
				fail("a legitimate link did not land on the source FBO");

			// A refused attempt must leave the existing patch alone - a guard
			// written as clear-then-check would drop the good connection.
			self->fbohandlergroup.setFboPointer(&self->fbo, &self->name, 0);
			if (self->fbohandlergroup.getFboPointerReference(0) != &other->fbo)
				fail("a refused self link clobbered the existing connection");

			if (self->fbohandlergroup.setFboPointer(&other->fbo, &other->name,
				self->fbohandlergroup.getSize() + 5))
			{
				fail("an out-of-range inlet index was accepted");
			}
		}
		app.boxes.clear();
	}
	bool camDepthRamp = true;
	{
		auto fail = [&](const string &why)
		{
			camDepthRamp = false;
			ofLogNotice("camdepthramp") << why;
		};
		const string frag = "shaders/private/camdepth_show.frag";
		ofShader show;
		if (!ofFile::doesFileExist(ofToDataPath(frag, true)))
			fail("missing shader: " + frag);
		else if (!show.load("shaders/default.vert", frag))
			fail("shader does not compile: " + frag);
		else
		{
			const int width = 256, height = 4;
			// A grey ramp standing in for a depth map, 0 (far) to 255 (near).
			ofFbo depth, coloured;
			depth.allocate(width, height);
			depth.begin();
			ofEnableBlendMode(OF_BLENDMODE_DISABLED);
			ofClear(0, 0, 0, 255);
			ofSetRectMode(OF_RECTMODE_CORNER);
			for (int i = 0; i < width; ++i)
			{
				ofSetColor(i, i, i, 255);
				ofDrawRectangle(i, 0, 1, height);
			}
			depth.end();
			ofEnableAlphaBlending();

			coloured.allocate(width, height);
			ofSetRectMode(OF_RECTMODE_CORNER);
			ofSetColor(255, 255, 255, 255);
			coloured.begin();
			ofEnableBlendMode(OF_BLENDMODE_DISABLED);
			show.begin();
			show.setUniformTexture("profundidad", depth.getTexture(), 1);
			show.setUniform2f("resolution", (float)width, (float)height);
			ofDrawRectangle(0, 0, (float)width, (float)height);
			show.end();
			coloured.end();
			ofEnableAlphaBlending();

			ofPixels out;
			coloured.readToPixels(out);
			if (!out.isAllocated()) fail("could not read the ramp");
			else
			{
				auto at = [&](int x) { return out.getColor(x, height / 2); };
				const ofColor nearest = at(252);   // depth ~1.0
				const ofColor yellow  = at(191);   // ~0.75
				const ofColor red     = at(127);   // ~0.5
				const ofColor violet  = at(63);    // ~0.25
				const ofColor farthest = at(2);    // ~0.0

				if (!(nearest.r > 230 && nearest.g > 230 && nearest.b > 220))
					fail("near end is not white: " + ofToString(nearest));
				if (!(yellow.r > 200 && yellow.g > 150 && yellow.b < 110))
					fail("three-quarter mark is not yellow: " + ofToString(yellow));
				if (!(red.r > 150 && red.g < 110 && red.b < 110))
					fail("middle is not red: " + ofToString(red));
				// The check a greyscale or turbo ramp cannot pass: at the far
				// end blue has to lead green.
				if (!(violet.b > violet.g + 30))
					fail("quarter mark is not violet - blue does not lead "
						"green: " + ofToString(violet));
				if (!(yellow.g > yellow.b + 40))
					fail("three-quarter mark has blue at or above green, so the "
						"ramp is running the wrong way: " + ofToString(yellow));
				if (!(farthest.r < 60 && farthest.g < 60))
					fail("far end is not dark: " + ofToString(farthest));

				// Luminance must fall from near to far, or a displacement
				// shader downstream would read the ramp as folded terrain.
				float previousLuma = 1e9f;
				for (int x = width - 4; x >= 2; x -= 8)
				{
					const ofColor c = at(x);
					const float l = 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
					if (l > previousLuma + 6.0f)
					{
						fail("luminance rises toward the far end at x=" +
							ofToString(x) + " - the ramp is not monotonic");
						break;
					}
					previousLuma = l;
				}
			}
		}
	}
	bool camDepthParallax = true;
	{
		auto fail = [&](const string &why)
		{
			camDepthParallax = false;
			ofLogNotice("camdepthparallax") << why;
		};
		const string frag = "shaders/private/camdepth_motion.frag";
		ofShader motion;
		if (!ofFile::doesFileExist(ofToDataPath(frag, true)))
			fail("missing shader: " + frag);
		else if (!motion.load("shaders/default.vert", frag))
			fail("shader does not compile: " + frag);
		else
		{
			const int size = 64;
			// Two synthetic camera frames. The LEFT square jumps between them;
			// the RIGHT square is identical in both, which is what makes the
			// check discriminating rather than just "some output appeared".
			ofFbo frames[2];
			for (int f = 0; f < 2; ++f)
			{
				frames[f].allocate(size, size);
				frames[f].begin();
				ofEnableBlendMode(OF_BLENDMODE_DISABLED);
				ofClear(0, 0, 0, 255);
				ofSetRectMode(OF_RECTMODE_CORNER);
				ofSetColor(255);
				ofDrawRectangle(f == 0 ? 4 : 24, 8, 16, 48);   // moves
				ofDrawRectangle(40, 8, 16, 48);                // does not
				frames[f].end();
				ofEnableAlphaBlending();
			}

			ofFbo buffers[2];
			for (int i = 0; i < 2; ++i)
			{
				buffers[i].allocate(size, size, GL_RGBA16F);
				buffers[i].begin();
				ofEnableBlendMode(OF_BLENDMODE_DISABLED);
				ofClear(0, 0, 0, 255);
				buffers[i].end();
				ofEnableAlphaBlending();
			}

			auto pass = [&](int frame, int read, int write)
			{
				ofSetRectMode(OF_RECTMODE_CORNER);
				ofSetColor(255, 255, 255, 255);
				buffers[write].begin();
				ofEnableBlendMode(OF_BLENDMODE_DISABLED);
				motion.begin();
				motion.setUniformTexture("camara", frames[frame].getTexture(), 1);
				motion.setUniformTexture("anterior", buffers[read].getTexture(), 2);
				motion.setUniform2f("resolution", (float)size, (float)size);
				motion.setUniform1f("espejo", 0.0f);
				// Retention OFF for the test. With the hold engaged, the first
				// pass (which differences against an all-black buffer) would
				// light up BOTH squares and leak into the second, so the
				// static half could never read zero and the check would pass
				// no matter what the shader did.
				motion.setUniform1f("retencion", 0.0f);
				motion.setUniform1f("ganancia", 4.0f);
				ofDrawRectangle(0, 0, (float)size, (float)size);
				motion.end();
				buffers[write].end();
				ofEnableAlphaBlending();
			};
			pass(0, 0, 1);   // prime: remembers frame A
			pass(1, 1, 0);   // measure: frame B against frame A

			ofFloatPixels result;
			buffers[0].readToPixels(result);
			if (!result.isAllocated()) fail("could not read the motion buffer");
			else
			{
				// Centre of the square that jumped: white in A, black in B.
				const float moved = result.getColor(12, 32).g;
				// Centre of the square that never moved.
				const float still = result.getColor(48, 32).g;
				if (moved < 0.5f)
					fail("no energy where the image changed (" +
						ofToString(moved, 3) + ") - the cue is not measuring "
						"motion at all");
				if (still > 0.05f)
					fail("energy where NOTHING moved (" + ofToString(still, 3) +
						") - the cue is reporting brightness, not motion");
				if (moved <= still)
					fail("moved (" + ofToString(moved, 3) + ") is not above "
						"static (" + ofToString(still, 3) + ")");
			}
		}
	}
	bool camDepthBox = true;
	{
		auto fail = [&](const string &why)
		{
			camDepthBox = false;
			ofLogNotice("camdepth") << why;
		};
		const string frag = "shaders/private/camdepth.frag";
		if (!ofFile::doesFileExist(ofToDataPath(frag, true)))
			fail("missing shader: " + frag);
		else
		{
			ofShader probe;
			if (!probe.load("shaders/default.vert", frag))
				fail("shader does not compile: " + frag);
		}

		app.boxes.clear();
		app.boxes.addBox("camdepth", 40, 40);
		if (app.boxes.boxes.empty()) fail("addBox(\"camdepth\") built nothing");
		else
		{
			JPbox *box = app.boxes.boxes.front();
			if (dynamic_cast<JPbox_camdepth *>(box) == nullptr)
				fail("addBox(\"camdepth\") built the wrong type - the \"cam\" "
					"substring test is winning");
			if (box->getTipo() != JPbox::CAMDEPTHBOX)
				fail("tipo is " + ofToString(box->getTipo()) + ", expected " +
					ofToString((int)JPbox::CAMDEPTHBOX));
			// The auto-namer has the same substring hazard.
			if (box->name.find("CAMARITA") != string::npos)
				fail("named CAMARITA - makeNameFromDirectory matched \"cam\" first");

			// Every control the shader reads must exist, or updateFBO silently
			// falls back to a default and the slider does nothing.
			const char *needed[] = {"camaraindex", "peso foco", "peso brillo",
				"peso vertical", "radio", "contraste", "cerca", "lejos",
				"suavizado", "bordes", "curva", "invertir", "piso abajo",
				"espejo", "peso paralaje", "peso aire", "retencion",
				"ganancia mov", "colores"};
			for (const char *n : needed)
				if (box->parameters.indexOfName(n) < 0)
					fail(string("missing parameter: ") + n);

			// Values must round-trip like any other box.
			const int focus = box->parameters.indexOfName("peso foco");
			if (focus >= 0)
			{
				box->parameters.setFloatValue(0.23f, focus);
				box->parameters.setFloatLerpValue(0.23f, focus);
				const string path = directory + "camdepth.xml";
				app.boxes.save(path);
				app.boxes.clear();
				app.boxes.load(path);
				if (app.boxes.boxes.empty()) fail("round trip lost the box");
				else
				{
					JPbox *back = app.boxes.boxes.front();
					if (dynamic_cast<JPbox_camdepth *>(back) == nullptr)
						fail("round trip rebuilt the wrong type");
					const int idx = back->parameters.indexOfName("peso foco");
					if (idx < 0 || std::abs(
						back->parameters.getFloatValue(idx) - 0.23f) > 0.002f)
						fail("parameter did not survive save/load");
				}
			}
		}
		// A plain camera box must still be a plain camera box.
		app.boxes.clear();
		app.boxes.addBox("cam", 40, 40);
		if (!app.boxes.boxes.empty() &&
			dynamic_cast<JPbox_camdepth *>(app.boxes.boxes.front()) != nullptr)
			fail("addBox(\"cam\") built a camdepth box");
		app.boxes.clear();
	}
	// The paint box is the only box whose CONTENTS live in the savefile rather
	// than in a file it points at, so a persistence bug here loses the user's
	// drawing outright. Every other box would come back merely misconfigured.
	bool paintBox = true;
	{
		auto fail = [&](const string &why)
		{
			paintBox = false;
			ofLogNotice("paint") << why;
		};

		app.boxes.clear();
		app.boxes.addBox("paint", 40, 40);
		if (app.boxes.boxes.empty()) fail("addBox(\"paint\") built nothing");
		else
		{
			JPbox_paint *box = dynamic_cast<JPbox_paint *>(app.boxes.boxes.front());
			if (box == nullptr) fail("addBox(\"paint\") built the wrong type");
			else
			{
				if (box->getTipo() != JPbox::PAINTBOX)
					fail("tipo is " + ofToString(box->getTipo()) + ", expected " +
						ofToString((int)JPbox::PAINTBOX));
				if (box->name.find("PAINT") == string::npos)
					fail("makeNameFromDirectory did not name it PAINT");

				const char *needed[] = {"opacity", "playhead", "scrub"};
				for (const char *n : needed)
					if (box->parameters.indexOfName(n) < 0)
						fail(string("missing parameter: ") + n);

				// A canvas is the render size, so the inspector must not offer
				// it a fit mode - the row is laid out unconditionally otherwise.
				auto *media = dynamic_cast<JPMediaInspectable *>(box);
				if (media == nullptr) fail("not JPMediaInspectable - no transport UI");
				else if (media->mediaHasFit()) fail("reports a fit mode");

				// One inlet, and it is the tracing reference.
				if (box->fbohandlergroup.getSize() != 1)
					fail("expected exactly one inlet, got " +
						ofToString(box->fbohandlergroup.getSize()));
				else if (box->fbohandlergroup.getName(0) != "reference")
					fail("inlet is named " + box->fbohandlergroup.getName(0));

				// Build a two cel drawing: a stroke on each, a hold, a colour,
				// an eraser and an off-canvas point.
				JPPaintStroke first;
				first.r = 1.0f; first.g = 0.25f; first.b = 0.0f; first.a = 0.75f;
				first.size = 0.031f;
				for (int i = 0; i < 40; ++i)
					first.points.push_back({0.1f + i * 0.02f, 0.5f, 1.0f});
				box->commitStroke(first);

				box->addCel(false);
				JPPaintStroke second;
				second.erase = true;
				// Deliberately outside 0..1: the encoded range overshoots the
				// canvas so an overhanging stroke is not flattened onto the edge.
				second.points.push_back({-0.2f, 0.5f, 0.5f});
				second.points.push_back({1.2f, 0.5f, 1.5f});
				box->commitStroke(second);
				box->setCelHold(1, 4);
				box->document().fps = 24.0f;
				box->document().onionBefore = 2;
				box->mediaState().loopMode = JPMediaLoopMode::PingPong;

				if (box->document().frames.size() != 2)
					fail("addCel did not produce a second cel");
				if (jp_paint::tickCount(box->document()) != 5)
					fail("tickCount is " +
						ofToString(jp_paint::tickCount(box->document())) +
						", expected 5 with a hold of 4");

				const string path = directory + "paint.xml";
				app.boxes.save(path);
				app.boxes.clear();
				app.boxes.load(path);
				JPbox_paint *back = app.boxes.boxes.empty() ? nullptr :
					dynamic_cast<JPbox_paint *>(app.boxes.boxes.front());
				if (back == nullptr) fail("round trip lost the box or its type");
				else
				{
					const JPPaintDocument &d = back->document();
					if (d.frames.size() != 2) fail("round trip lost a cel");
					else
					{
						if (d.frames[1].hold != 4) fail("round trip lost the hold");
						if (d.frames[0].layers[0].strokes.size() != 1 ||
							d.frames[1].layers[0].strokes.size() != 1)
							fail("round trip lost a stroke");
						else
						{
							const JPPaintStroke &a = d.frames[0].layers[0].strokes[0];
							if (a.points.size() != first.points.size())
								fail("round trip changed the point count");
							if (std::abs(a.r - 1.0f) > 0.01f ||
								std::abs(a.g - 0.25f) > 0.01f ||
								std::abs(a.a - 0.75f) > 0.01f)
								fail("round trip lost the stroke colour");
							if (std::abs(a.size - 0.031f) > 0.0005f)
								fail("round trip lost the stroke size");
							if (!a.points.empty() &&
								std::abs(a.points[0].x - 0.1f) > 0.001f)
								fail("round trip moved a point");

							const JPPaintStroke &b = d.frames[1].layers[0].strokes[0];
							if (!b.erase) fail("round trip lost the eraser flag");
							if (b.points.size() == 2 &&
								(b.points[0].x > -0.19f || b.points[1].x < 1.19f))
								fail("round trip clamped an off-canvas point");
							if (b.points.size() == 2 &&
								std::abs(b.points[1].width - 1.5f) > 0.02f)
								fail("round trip lost a width multiplier above 1");
						}
						// Ids have to clear everything the file contained or two
						// cels could share a raster cache slot.
						int highest = 0;
						for (const JPPaintFrame &f : d.frames)
							highest = std::max(highest, f.id);
						if (d.nextFrameId <= highest)
							fail("nextFrameId did not clear the loaded ids");
					}
					if (std::abs(d.fps - 24.0f) > 0.01f) fail("round trip lost fps");
					if (d.onionBefore != 2) fail("round trip lost the onion range");
					if (back->mediaState().loopMode != JPMediaLoopMode::PingPong)
						fail("round trip lost the loop mode");
					// Undo describes a document that no longer exists.
					if (back->canUndo()) fail("load left a stale undo history");

					// Duplication, grouping and cue staging all go through this.
					app.boxes.addBox("paint", 200, 40);
					JPbox_paint *copy = app.boxes.boxes.size() < 2 ? nullptr :
						dynamic_cast<JPbox_paint *>(app.boxes.boxes[1]);
					if (copy == nullptr) fail("could not build a second paint box");
					else
					{
						copy->copyCustomStateFrom(back);
						if (copy->document().frames.size() != 2 ||
							copy->document().frames[0].layers[0].strokes.size() != 1)
							fail("copyCustomStateFrom did not carry the drawing");
						if (copy->canUndo())
							fail("copyCustomStateFrom inherited an undo history");
					}
				}

				// Undo has to reach across cel structure, not just strokes.
				app.boxes.clear();
				app.boxes.addBox("paint", 40, 40);
				JPbox_paint *fresh = app.boxes.boxes.empty() ? nullptr :
					dynamic_cast<JPbox_paint *>(app.boxes.boxes.front());
				if (fresh != nullptr)
				{
					JPPaintStroke mark;
					mark.points.push_back({0.5f, 0.5f, 1.0f});
					fresh->commitStroke(mark);
					fresh->addCel(true);
					if (fresh->document().frames.size() != 2)
						fail("addCel(duplicate) did not add a cel");
					else if (fresh->document().frames[1].layers[0].strokes.size() != 1)
						fail("addCel(duplicate) did not copy the strokes");
					if (!fresh->undo()) fail("undo refused the cel add");
					else if (fresh->document().frames.size() != 1)
						fail("undo did not remove the added cel");
					if (!fresh->undo()) fail("undo refused the stroke");
					else if (!fresh->document().frames[0].layers[0].strokes.empty())
						fail("undo did not remove the stroke");
					if (fresh->undo()) fail("undo ran past the start of history");
					if (!fresh->redo() || !fresh->redo())
						fail("redo did not replay both edits");
					else if (fresh->document().frames.size() != 2)
						fail("redo did not restore the cel");
					// The last cel is load bearing: the editor assumes one exists.
					app.boxes.clear();
					app.boxes.addBox("paint", 40, 40);
					JPbox_paint *single = dynamic_cast<JPbox_paint *>(
						app.boxes.boxes.front());
					single->deleteCel(0);
					if (single->document().frames.size() != 1)
						fail("deleted the only cel");
				}
			}
		}
		// Wiring the reference inlet used to take the program down: the panel
		// asked JPFbohandlerGroup::getFboPointer for the producer's framebuffer,
		// which returns an ofFbo BY VALUE, and kept a pointer into that
		// temporary copy. The copy died at the end of the statement - and its
		// destructor released GL handles the producing box was still using.
		{
			app.boxes.clear();
			app.boxes.addBox("paint", 40, 40);
			app.boxes.addBox("paint", 240, 40);
			if (app.boxes.boxes.size() < 2) fail("could not build two paint boxes");
			else
			{
				JPbox *producer = app.boxes.boxes[0];
				JPbox_paint *consumer =
					dynamic_cast<JPbox_paint *>(app.boxes.boxes[1]);
				if (consumer == nullptr) fail("second box is not a paint box");
				else
				{
					if (consumer->referenceFbo() != nullptr)
						fail("an unwired reference inlet resolved to something");
					consumer->fbohandlergroup.setFboPointer(
						&producer->fbo, &producer->name, 0);
					ofFbo *resolved = consumer->referenceFbo();
					if (resolved == nullptr)
						fail("a wired reference inlet resolved to nothing");
					// THE regression: it has to be the producer's own
					// framebuffer, not the address of a temporary copy of it.
					else if (resolved != &producer->fbo)
						fail("reference inlet handed back a copy, not the producer");
					// The path that crashed, end to end.
					consumer->setonoff(true);
					consumer->update();
					if (!producer->fbo.isAllocated())
						fail("the producer's framebuffer was released by the lookup");
					consumer->fbohandlergroup.deleteFboPointer(0);
					if (consumer->referenceFbo() != nullptr)
						fail("unlinking left the reference inlet resolving");
				}
			}
			app.boxes.clear();
		}

		// The eyedropper. Worth its own case because it depends on two things
		// this box has already got wrong once: the readback's row order, and the
		// fact that cels are stored PREMULTIPLIED. Miss the divide and every
		// sampled translucent colour comes back darkened.
		{
			app.boxes.clear();
			app.boxes.addBox("paint", 40, 40);
			JPbox_paint *box = dynamic_cast<JPbox_paint *>(app.boxes.boxes.front());
			if (box == nullptr) fail("could not build a paint box to sample");
			else
			{
				box->document().bgR = 0.25f; box->document().bgG = 0.5f;
				box->document().bgB = 0.75f; box->document().bgA = 1.0f;
				auto block = [&](float r, float g, float b, float a,
					float x0, float x1)
				{
					JPPaintStroke st;
					st.r = r; st.g = g; st.b = b; st.a = a;
					st.tool = (int)JPPaintTool::Lasso;
					// A rectangle in the TOP half, so a flipped row order would
					// sample the background instead and be caught.
					st.points.push_back(JPPaintPoint{x0, 0.05f, 1.0f});
					st.points.push_back(JPPaintPoint{x1, 0.05f, 1.0f});
					st.points.push_back(JPPaintPoint{x1, 0.40f, 1.0f});
					st.points.push_back(JPPaintPoint{x0, 0.40f, 1.0f});
					st.points.push_back(st.points.front());
					box->commitStroke(st);
				};
				block(1.0f, 0.4f, 0.0f, 1.0f, 0.05f, 0.45f);   // opaque
				block(0.0f, 0.8f, 1.0f, 0.5f, 0.55f, 0.95f);   // half alpha

				ofFloatColor sampled;
				if (!box->sampleColor(0.25f, 0.22f, sampled))
					fail("sampling an opaque mark failed");
				else if (std::abs(sampled.r - 1.0f) > 0.02f ||
					std::abs(sampled.g - 0.4f) > 0.02f ||
					std::abs(sampled.b - 0.0f) > 0.02f ||
					std::abs(sampled.a - 1.0f) > 0.02f)
					fail("an opaque mark sampled as " + ofToString(sampled.r, 2) +
						"," + ofToString(sampled.g, 2) + "," +
						ofToString(sampled.b, 2) + "," + ofToString(sampled.a, 2));

				// THE regression: rgb must come back at full strength, not scaled
				// by alpha.
				if (!box->sampleColor(0.75f, 0.22f, sampled))
					fail("sampling a translucent mark failed");
				else
				{
					if (std::abs(sampled.a - 0.5f) > 0.03f)
						fail("a half alpha mark sampled alpha " +
							ofToString(sampled.a, 3));
					if (std::abs(sampled.g - 0.8f) > 0.03f ||
						std::abs(sampled.b - 1.0f) > 0.03f)
						fail("a translucent sample was not un-premultiplied: got " +
							ofToString(sampled.g, 3) + "," +
							ofToString(sampled.b, 3));
				}

				// Bare canvas returns the background, which is what is on screen
				// there.
				if (!box->sampleColor(0.5f, 0.85f, sampled))
					fail("sampling bare canvas failed");
				else if (std::abs(sampled.r - 0.25f) > 0.02f ||
					std::abs(sampled.b - 0.75f) > 0.02f)
					fail("bare canvas did not sample the background colour");

				// Off canvas is a refusal, not a guess.
				if (box->sampleColor(-0.1f, 0.5f, sampled))
					fail("sampling off the left edge returned a colour");
				if (box->sampleColor(0.5f, 1.4f, sampled))
					fail("sampling below the canvas returned a colour");
			}
			app.boxes.clear();
		}

		// Layers, and the path that matters most: a savefile written BEFORE
		// layers existed has its strokes hanging straight off <frame>. If that
		// does not land on layer 0, every drawing made in round one is lost.
		{
			const string legacyPath = directory + "paint_legacy.xml";
			ofFile legacy(legacyPath, ofFile::WriteOnly);
			legacy << "<activerender>0</activerender>\n";
			legacy << "<box>\n";
			legacy << "  <nombre>OLDPAINT</nombre>\n";
			legacy << "  <x>40</x>\n  <y>40</y>\n";
			legacy << "  <directory>paint</directory>\n";
			legacy << "  <onoff>1</onoff>\n  <bypass>0</bypass>\n";
			legacy << "  <paint>\n";
			legacy << "    <fps>18</fps>\n";
			legacy << "    <frame>\n      <hold>2</hold>\n      <id>0</id>\n";
			// x 0.0 -> 16384, x 1.0 -> 49151 under the -0.5..1.5 encoding.
			legacy << "      <stroke><color>1 0 0 1</color><size>0.02</size>"
				"<erase>0</erase><tool>0</tool>"
				"<pts>16384,16384,128 49151,49151,128</pts></stroke>\n";
			legacy << "    </frame>\n";
			legacy << "    <frame>\n      <hold>1</hold>\n      <id>1</id>\n";
			legacy << "      <stroke><color>0 1 0 1</color><size>0.03</size>"
				"<erase>1</erase><tool>1</tool>"
				"<pts>20000,20000,128</pts></stroke>\n";
			legacy << "    </frame>\n";
			legacy << "  </paint>\n</box>\n";
			legacy.close();

			app.boxes.clear();
			app.boxes.load(legacyPath);
			JPbox_paint *old = app.boxes.boxes.empty() ? nullptr :
				dynamic_cast<JPbox_paint *>(app.boxes.boxes.front());
			if (old == nullptr) fail("a pre-layers savefile did not load");
			else
			{
				const JPPaintDocument &d = old->document();
				if (d.layers.size() != 1)
					fail("a pre-layers file should produce exactly one layer");
				if (d.frames.size() != 2) fail("legacy load lost a cel");
				else
				{
					if (d.frames[0].layers.size() != 1 ||
						d.frames[1].layers.size() != 1)
						fail("legacy cels did not get a layer slot");
					else if (d.frames[0].layers[0].strokes.size() != 1 ||
						d.frames[1].layers[0].strokes.size() != 1)
						fail("legacy strokes did not land on layer 0");
					else
					{
						if (std::abs(d.frames[0].layers[0].strokes[0].r - 1.0f) > 0.01f)
							fail("legacy stroke lost its colour");
						if (!d.frames[1].layers[0].strokes[0].erase)
							fail("legacy stroke lost its eraser flag");
					}
					if (d.frames[0].hold != 2) fail("legacy hold was lost");
				}
				if (std::abs(d.fps - 18.0f) > 0.01f) fail("legacy fps was lost");
			}

			// Now the round two schema, end to end: two layers, one of them a
			// hidden background at 40%, strokes on both, saved and reloaded.
			app.boxes.clear();
			app.boxes.addBox("paint", 60, 60);
			JPbox_paint *box = dynamic_cast<JPbox_paint *>(app.boxes.boxes.front());
			if (box == nullptr) fail("could not build a paint box for layers");
			else
			{
				JPPaintStroke mark;
				mark.points.push_back(JPPaintPoint{0.4f, 0.4f, 1.0f});
				mark.points.push_back(JPPaintPoint{0.6f, 0.6f, 1.0f});
				box->commitStroke(mark);                      // layer 0
				box->addLayer();                              // -> layer 1
				if (box->currentLayer() != 1) fail("addLayer did not select it");
				JPPaintStroke second;
				second.r = 0.0f; second.b = 1.0f;
				second.points.push_back(JPPaintPoint{0.2f, 0.8f, 1.0f});
				box->commitStroke(second);                    // layer 1

				// toggleLayerBackground, not a hand-built props change: the
				// adoption of the cel's strokes is part of what is under test.
				box->toggleLayerBackground(0);
				JPPaintLayerInfo props = box->document().layers[0];
				props.name = "backdrop";
				props.visible = false;
				props.opacity = 0.4f;
				box->setLayerProps(0, props);
				// A background layer's strokes are shared, so this write must be
				// visible from every cel.
				box->addCel(false);
				box->setCurrentLayer(0);
				JPPaintStroke shared;
				shared.g = 1.0f;
				shared.points.push_back(JPPaintPoint{0.5f, 0.1f, 1.0f});
				box->commitStroke(shared);
				if (box->document().layers[0].sharedStrokes.size() != 2)
					fail("a background layer did not take the shared stroke");

				const string path = directory + "paint_layers.xml";
				app.boxes.save(path);
				app.boxes.clear();
				app.boxes.load(path);
				JPbox_paint *back = app.boxes.boxes.empty() ? nullptr :
					dynamic_cast<JPbox_paint *>(app.boxes.boxes.front());
				if (back == nullptr) fail("layer round trip lost the box");
				else
				{
					const JPPaintDocument &d = back->document();
					if (d.layers.size() != 2) fail("layer round trip lost a layer");
					else
					{
						if (d.layers[0].name != "backdrop")
							fail("layer round trip lost the name");
						if (d.layers[0].visible) fail("round trip lost visibility");
						if (!d.layers[0].background)
							fail("round trip lost the background flag");
						if (std::abs(d.layers[0].opacity - 0.4f) > 0.01f)
							fail("round trip lost the layer opacity");
						if (d.layers[0].sharedStrokes.size() != 2)
							fail("round trip lost the shared strokes");
						if (d.layers[0].id == d.layers[1].id)
							fail("two layers came back with the same id");
					}
					// The arity invariant everything else relies on.
					for (const JPPaintFrame &frame : d.frames)
					{
						if (frame.layers.size() != d.layers.size())
						{
							fail("round trip broke the layer arity invariant");
							break;
						}
					}
					if (d.frames.size() == 2 &&
						d.frames[0].layers[1].strokes.size() != 1)
						fail("round trip lost a per-cel stroke on layer 1");
				}
			}
			app.boxes.clear();
		}

		// The palette is the one piece of paint state that lives OUTSIDE the
		// session, in its own file, so a broken round trip loses colours the
		// user saved deliberately and nothing else would notice.
		{
			const string palettePath = ofToDataPath("paint_palette.xml");
			// Preserve whatever the real user has, then restore it at the end -
			// a test must not eat their palette.
			vector<ofFloatColor> userPalette = app.boxes.paintPalette;

			app.boxes.paintPalette.clear();
			app.boxes.paintPalette.push_back(ofFloatColor(1.0f, 0.25f, 0.1f, 1.0f));
			app.boxes.paintPalette.push_back(ofFloatColor(0.0f, 0.5f, 1.0f, 0.5f));
			app.boxes.savePaintPalette();
			if (!ofFile(palettePath).exists()) fail("saving the palette wrote no file");

			app.boxes.paintPalette.clear();
			app.boxes.loadPaintPalette();
			if (app.boxes.paintPalette.size() != 2)
				fail("palette round trip lost a colour");
			else
			{
				const ofFloatColor &a = app.boxes.paintPalette[0];
				const ofFloatColor &b = app.boxes.paintPalette[1];
				if (std::abs(a.r - 1.0f) > 0.001f || std::abs(a.g - 0.25f) > 0.001f ||
					std::abs(a.b - 0.1f) > 0.001f)
					fail("palette round trip changed a colour");
				// Alpha matters: a 50% swatch is a different swatch.
				if (std::abs(b.a - 0.5f) > 0.001f)
					fail("palette round trip lost alpha");
			}

			// Removal is also write-through.
			app.boxes.removePaintPaletteColor(0);
			app.boxes.paintPalette.clear();
			app.boxes.loadPaintPalette();
			if (app.boxes.paintPalette.size() != 1)
				fail("removing a swatch did not persist");
			app.boxes.removePaintPaletteColor(7);
			if (app.boxes.paintPalette.size() != 1)
				fail("an out of range removal changed the palette");

			// A malformed file drops rows rather than loading garbage.
			ofFile bad(palettePath, ofFile::WriteOnly);
			bad << "<color>1 0</color>\n<color>0.2 0.3 0.4 1</color>\n";
			bad.close();
			app.boxes.loadPaintPalette();
			if (app.boxes.paintPalette.size() != 1)
				fail("a short <color> row was not skipped");

			app.boxes.paintPalette = userPalette;
            app.boxes.savePaintPalette();
		}

		// "paint" must not be swallowed by, or swallow, another dispatch branch.
		app.boxes.clear();
		app.boxes.addBox("framedifference", 40, 40);
		if (!app.boxes.boxes.empty() &&
			dynamic_cast<JPbox_paint *>(app.boxes.boxes.front()) != nullptr)
			fail("addBox(\"framedifference\") built a paint box");
		app.boxes.clear();
	}
	bool mediaSmoke = true;
	if(const char *smokePath=std::getenv("GUIPPER_MEDIA_SMOKE"))
	{
		app.boxes.clear();app.boxes.addBox(smokePath,120,180);
		auto *target=app.boxes.boxes.empty()?nullptr:dynamic_cast<JPMediaInspectable*>(app.boxes.boxes.front());
		for(int i=0;target&&i<300;++i)
		{
			app.boxes.boxes.front()->setonoff(true);app.boxes.boxes.front()->update();
			if(target->mediaReady() && (!jp_media::isVideo(smokePath) ||
				(target->mediaDurationSeconds()>0.0 && target->mediaFrameCount()>1)))break;
			ofSleepMillis(10);
		}
		mediaSmoke=target&&target->mediaReady()&&
			(!jp_media::isGif(smokePath)||target->mediaPlayable())&&
			(!jp_media::isVideo(smokePath)||(target->mediaState().muted&&
				target->mediaDurationSeconds()>0.0&&target->mediaFrameCount()>1));
	}
	// Ctrl+G is a MOVE, and Ctrl+Z puts it back.
	//
	// The pointer comparisons are the point. Grouping used to serialise the
	// selection to a file and rebuild the group from it, so a grouped box was a
	// DIFFERENT object with a freshly recompiled shader and a restarted video.
	// Comparing contents would pass either way; comparing identity is what pins
	// down that the boxes were transplanted alive.
	bool graphUndo = true;
	{
		auto fail = [&](const string &why)
		{
			graphUndo = false;
			ofLogNotice("graphundo") << why;
		};
		app.boxes.clear();
		app.boxes.addBox("shaders/imageprocessing/transform.frag", 100, 100);
		app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag", 200, 140);
		app.boxes.addBox("shaders/imageprocessing/transform.frag", 300, 180);

		vector<JPbox *> &top = app.boxes.boxes;
		if (top.size() != 3)
		{
			fail("fixture did not build three boxes");
		}
		else
		{
			JPbox *a = top[0];
			JPbox *b = top[1];
			JPbox *c = top[2];
			const float ax = a->x, ay = a->y, bx = b->x, by = b->y;
			// c reads a. That cable crosses the group boundary, so grouping has
			// to re-point it at the group and undo has to aim it back.
			const bool hasInlet = c->fbohandlergroup.getSize() > 0;
			if (hasInlet)
			{
				c->fbohandlergroup.setFboPointer(&a->fbo, &a->name, 0);
			}

			app.boxes.clearSelection();
			app.boxes.toggleBoxSelection(0);
			app.boxes.toggleBoxSelection(1);
			app.boxes.groupSelectedBoxes();

			JPbox_preset *group = top.size() == 2 ?
				dynamic_cast<JPbox_preset *>(top.back()) : nullptr;
			if (group == nullptr)
			{
				fail("grouping did not leave one preset beside the survivor");
			}
			else
			{
				if (group->boxes.size() != 2 ||
					group->boxes[0] != a || group->boxes[1] != b)
				{
					fail("the grouped boxes are not the same objects - they "
						"were rebuilt rather than moved, which recompiles "
						"every child shader and restarts every video");
				}
				if (!group->dir.empty() && ofFile::doesFileExist(group->dir))
				{
					fail("grouping wrote " + group->dir + " to disk; the file "
						"belongs to session save, not to the gesture");
				}
				if (hasInlet &&
					c->fbohandlergroup.getFboPointerReference(0) != &group->fbo)
				{
					fail("the cable from outside was not re-pointed at the group");
				}
			}

			app.boxes.graphUndoShortcut(false);
			if (top.size() != 3)
			{
				fail("undo did not restore the three boxes");
			}
			else if (top[0] != a || top[1] != b || top[2] != c)
			{
				fail("undo restored the boxes out of order, or as new objects");
			}
			else
			{
				if (a->x != ax || a->y != ay || b->x != bx || b->y != by)
				{
					fail("undo did not restore the grouped boxes' positions");
				}
				if (hasInlet &&
					c->fbohandlergroup.getFboPointerReference(0) != &a->fbo)
				{
					fail("undo left the cable pointing at the group instead of "
						"aiming it back at the box it came from");
				}
			}

			app.boxes.graphUndoShortcut(true);
			if (top.size() != 2)
			{
				fail("redo did not put the group back");
			}
		}

		// A cable from OUTSIDE into a box that gets grouped.
		//
		// The mirror of the case above, and the one that regressed. A group can
		// only show an incoming cable by publishing the child's inlet as one of
		// its own, and exposeTextureInput refuses an inlet that still holds a
		// pointer. Transplanting keeps that pointer, so the exposure was being
		// refused and the group ended up with no inlet at all: nothing to draw,
		// and nothing to serialise either.
		{
			app.boxes.clear();
			app.boxes.addBox("shaders/imageprocessing/transform.frag", 100, 100);
			app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag", 200, 140);
			app.boxes.addBox("shaders/imageprocessing/transform.frag", 300, 180);

			vector<JPbox *> &top = app.boxes.boxes;
			if (top.size() != 3)
			{
				fail("incoming-cable fixture did not build three boxes");
			}
			else if (top[0]->fbohandlergroup.getSize() == 0)
			{
				fail("incoming-cable fixture has no inlet to feed");
			}
			else
			{
				JPbox *a = top[0];
				JPbox *b = top[1];
				JPbox *outside = top[2];
				// outside -> a, and a is about to be grouped with b.
				a->fbohandlergroup.setFboPointer(&outside->fbo, &outside->name, 0);

				app.boxes.clearSelection();
				app.boxes.toggleBoxSelection(0);
				app.boxes.toggleBoxSelection(1);
				app.boxes.groupSelectedBoxes();

				JPbox_preset *group = top.size() == 2 ?
					dynamic_cast<JPbox_preset *>(top.back()) : nullptr;
				if (group == nullptr)
				{
					fail("incoming-cable fixture did not produce a group");
				}
				else
				{
					// Exactly what draw_conections tests: an inlet on a box in
					// this view naming another box in this view. Asserting it is
					// asserting the cable is visible.
					bool drawn = false;
					for (int i = 0; i < group->fbohandlergroup.getSize(); i++)
					{
						if (!group->fbohandlergroup.getisPointerSet(i)) continue;
						if (group->fbohandlergroup.getFboName(i) == outside->name)
						{
							drawn = true;
						}
					}
					if (!drawn)
					{
						fail("grouping did not publish the incoming cable as an "
							"inlet of the group, so it is neither drawn nor saved");
					}
					// And the child still receives the texture, through the
					// group's inlet rather than its own stale pointer.
					group->syncExposedTextureInputs();
					if (a->fbohandlergroup.getFboPointerReference(0) !=
						&outside->fbo)
					{
						fail("the grouped child stopped receiving the texture "
							"from outside");
					}
					(void)b;
				}
			}
		}

		// Ctrl+Shift+G, and Ctrl+Z after it.
		{
			app.boxes.clear();
			app.boxes.addBox("shaders/imageprocessing/transform.frag", 100, 100);
			app.boxes.addBox("shaders/imageprocessing/feedback_advance.frag", 200, 140);
			app.boxes.addBox("shaders/imageprocessing/transform.frag", 300, 180);

			vector<JPbox *> &top = app.boxes.boxes;
			if (top.size() != 3)
			{
				fail("ungroup fixture did not build three boxes");
			}
			else
			{
				JPbox *a = top[0];
				JPbox *b = top[1];
				JPbox *c = top[2];
				const bool hasInlet = c->fbohandlergroup.getSize() > 0;
				if (hasInlet)
				{
					// c reads a; grouping a+b makes it read the group instead.
					c->fbohandlergroup.setFboPointer(&a->fbo, &a->name, 0);
				}

				app.boxes.clearSelection();
				app.boxes.toggleBoxSelection(0);
				app.boxes.toggleBoxSelection(1);
				app.boxes.groupSelectedBoxes();

				JPbox_preset *group = top.size() == 2 ?
					dynamic_cast<JPbox_preset *>(top.back()) : nullptr;
				if (group == nullptr)
				{
					fail("ungroup fixture did not produce a group");
				}
				else
				{
					// Grouping leaves the group as the inspector selection, so
					// this also exercises the fallback for "one group clicked",
					// where selectedBoxIndices is empty.
					JPbox *outputChild = group->boxes[
						(std::size_t)group->activeRender];
					if (!app.boxes.ungroupSelectedBoxes())
					{
						fail("ungroup refused a selected group");
					}
					if (top.size() != 3)
					{
						fail("ungroup did not return both children to the parent");
					}
					// Where the GROUP was, in child order - not where they came
					// from originally. A group carries no memory of that, and a
					// group loaded from a file never had it; "dissolve this
					// here" is the only meaning available.
					else if (top[0] != c || top[1] != a || top[2] != b)
					{
						fail("ungroup did not drop the children where the group "
							"stood, or returned different objects - they must be "
							"transplanted, not rebuilt");
					}
					if (hasInlet &&
						c->fbohandlergroup.getFboPointerReference(0) !=
							&outputChild->fbo)
					{
						fail("after ungroup the cable that read the group was "
							"not aimed at the child that produced its output");
					}

					app.boxes.graphUndoShortcut(false);
					if (top.size() != 2 || top.back() != group)
					{
						fail("undoing an ungroup did not put the very same group "
							"box back");
					}
					else if (group->boxes.size() != 2 ||
						group->boxes[0] != a || group->boxes[1] != b)
					{
						fail("undoing an ungroup did not put the same children "
							"back inside");
					}
					if (hasInlet &&
						c->fbohandlergroup.getFboPointerReference(0) !=
							&group->fbo)
					{
						fail("undoing an ungroup left the cable on the child "
							"instead of the group");
					}

					app.boxes.graphUndoShortcut(true);
					if (top.size() != 3)
					{
						fail("redo did not dissolve the group again");
					}
				}
			}
		}

		// Two groups dissolved by one Ctrl+Shift+G, and rebuilt by one Ctrl+Z.
		//
		// What this pins down is that a multi-group entry round-trips as ONE
		// step and lands on the same box order it started from. It does NOT
		// prove the payload iteration order: reversing it leaves the same end
		// state here, because each insertion is corrected by the removals that
		// follow. The order is kept descending anyway so every intermediate
		// state is coherent too, but do not read this test as covering that.
		{
			app.boxes.clear();
			for (int i = 0; i < 5; i++)
			{
				app.boxes.addBox("shaders/imageprocessing/transform.frag",
					100.0f + 60.0f * i, 100.0f);
			}
			vector<JPbox *> &top = app.boxes.boxes;
			if (top.size() != 5)
			{
				fail("two-group fixture did not build five boxes");
			}
			else
			{
				vector<string> before;
				for (JPbox *box : top) before.push_back(box->uid);

				app.boxes.clearSelection();
				app.boxes.toggleBoxSelection(0);
				app.boxes.toggleBoxSelection(1);
				app.boxes.groupSelectedBoxes();
				app.boxes.clearSelection();
				app.boxes.toggleBoxSelection(0);
				app.boxes.toggleBoxSelection(1);
				app.boxes.groupSelectedBoxes();

				// [e, G1, G2] - one plain box and two groups.
				int groups = 0;
				for (JPbox *box : top)
					if (box->getTipo() == JPbox::PRESETBOX) groups++;
				if (top.size() != 3 || groups != 2)
				{
					fail("two-group fixture did not end up with two groups");
				}
				else
				{
					vector<string> grouped;
					for (JPbox *box : top) grouped.push_back(box->uid);

					app.boxes.clearSelection();
					app.boxes.toggleBoxSelection(1);
					app.boxes.toggleBoxSelection(2);
					if (!app.boxes.ungroupSelectedBoxes())
					{
						fail("ungroup refused a two-group selection");
					}
					if (top.size() != 5)
					{
						fail("dissolving two groups did not return all four "
							"children");
					}
					for (JPbox *box : top)
					{
						if (box->getTipo() == JPbox::PRESETBOX)
						{
							fail("a group survived a two-group ungroup");
						}
					}

					// One press, both groups back, and in the same order they
					// were in.
					app.boxes.graphUndoShortcut(false);
					vector<string> after;
					for (JPbox *box : top) after.push_back(box->uid);
					if (after != grouped)
					{
						fail("one undo did not rebuild both groups in the same "
							"order they stood in");
					}
					app.boxes.graphUndoShortcut(true);
					if (top.size() != 5)
					{
						fail("one redo did not dissolve both groups again");
					}
				}
			}
		}

		// The active render, by uid rather than by index: after an undo that
		// reorders the list, an index would point at whatever box now sits in
		// that slot.
		{
			app.boxes.clear();
			app.boxes.addBox("shaders/imageprocessing/transform.frag", 100, 100);
			app.boxes.addBox("shaders/imageprocessing/transform.frag", 200, 100);
			if (app.boxes.boxes.size() != 2)
			{
				fail("active-render fixture did not build two boxes");
			}
			else
			{
				const int before = app.activerender;
				const int other = before == 0 ? 1 : 0;
				const string uidBefore = app.boxes.boxes[before]->uid;
				const string uidOther = app.boxes.boxes[other]->uid;

				app.boxes.editActiveRenderForCurrentView(other);
				if (app.activerender != other)
				{
					fail("the fixture did not change the active render");
				}

				app.boxes.graphUndoShortcut(false);
				if (app.activerender != before ||
					app.boxes.boxes[app.activerender]->uid != uidBefore)
				{
					fail("undo did not restore the previous active render");
				}
				app.boxes.graphUndoShortcut(true);
				if (app.activerender != other ||
					app.boxes.boxes[app.activerender]->uid != uidOther)
				{
					fail("redo did not re-activate the box");
				}
				// The sequencer and OSC drive the same call. Neither is an edit,
				// so neither may leave a step behind.
				const std::size_t depth = app.boxes.currentViewHistory().size();
				app.boxes.requestSetActiveRenderForCurrentView(before);
				if (app.boxes.currentViewHistory().size() != depth)
				{
					fail("an unrecorded active-render change still grew the "
						"history, so OSC and the sequencer would fill it");
				}
			}
		}

		// One timeline for the whole composition: a step taken INSIDE a group is
		// undone from outside it, and the canvas goes there to show it.
		//
		// This is the case per-view histories could not express at all. There,
		// the group kept its own stack, so undoing from the main view reached
		// the grouping first and the work done inside was simply gone.
		{
			app.boxes.clear();
			app.boxes.addBox("shaders/imageprocessing/transform.frag", 100, 100);
			app.boxes.addBox("shaders/imageprocessing/transform.frag", 200, 100);
			app.boxes.addBox("shaders/imageprocessing/transform.frag", 300, 100);

			vector<JPbox *> &top = app.boxes.boxes;
			if (top.size() != 3)
			{
				fail("global-history fixture did not build three boxes");
			}
			else
			{
				app.boxes.clearSelection();
				app.boxes.toggleBoxSelection(0);
				app.boxes.toggleBoxSelection(1);
				app.boxes.groupSelectedBoxes();

				JPbox_preset *group = top.size() == 2 ?
					dynamic_cast<JPbox_preset *>(top.back()) : nullptr;
				if (group == nullptr || group->boxes.size() != 2)
				{
					fail("global-history fixture did not produce a group of two");
				}
				else if (!app.boxes.navigateToChildPreset(0))
				{
					fail("could not enter the group");
				}
				else
				{
					// A recorded edit that lives INSIDE the group.
					const int activeBefore = group->activeRender;
					const int activeAfter = activeBefore == 0 ? 1 : 0;
					const string uidAfter = group->boxes[
						(std::size_t)activeAfter]->uid;
					app.boxes.editActiveRenderForCurrentView(activeAfter);
					if (group->activeRender != activeAfter)
					{
						fail("the in-group fixture edit did not take");
					}

					// Back out to the main graph and undo from there.
					app.boxes.navigateToBreadcrumbLevel(0);
					if (app.boxes.isGroupViewActive())
					{
						fail("could not return to the main view");
					}

					app.boxes.graphUndoShortcut(false);
					if (!app.boxes.isGroupViewActive())
					{
						fail("undoing a step taken inside a group did not take "
							"the canvas into that group, so the change happened "
							"where the user could not see it");
					}
					if (group->activeRender != activeBefore)
					{
						fail("the in-group step was not reverted");
					}
					// And the inspector points at the box that ended up active.
					const int selected = app.boxes.getCurrentViewSelectedIndex();
					if (selected < 0 ||
						selected >= (int)group->boxes.size() ||
						group->boxes[(std::size_t)selected]->uid ==
							uidAfter)
					{
						fail("the inspector was not pointed at the box the undo "
							"left active");
					}

					// The next step back is the grouping itself, which lives in
					// the same timeline and returns us to the main view.
					app.boxes.graphUndoShortcut(false);
					if (app.boxes.isGroupViewActive() || top.size() != 3)
					{
						fail("undoing the grouping from inside it did not return "
							"to the main view with the boxes back");
					}

					// Forward again: regroup, then re-enter to re-apply.
					app.boxes.graphUndoShortcut(true);
					if (top.size() != 2)
					{
						fail("redo did not rebuild the group");
					}
					app.boxes.graphUndoShortcut(true);
					if (!app.boxes.isGroupViewActive())
					{
						fail("redoing an in-group step did not go back into the "
							"group");
					}
					if (group->activeRender != activeAfter)
					{
						fail("redo did not re-apply the in-group step");
					}
					app.boxes.navigateToBreadcrumbLevel(0);
				}
			}
		}

		// A load must not leave the previous composition's history reachable:
		// undoing across it would reattach a box that no longer belongs to
		// anything. Same invariant the paint ring is checked for above.
		app.boxes.clear();
		if (app.boxes.currentViewHistory().canUndo() ||
			app.boxes.currentViewHistory().canRedo())
		{
			fail("clear left a stale graph history");
		}
	}

	// The crossfade must fill its canvas whatever rect mode it inherits.
	//
	// Same trap groupComposite covers, one layer up. TransitionSR::update runs
	// during UPDATE, so the global rect mode is whatever the previous frame's
	// draw left behind, and JPbox::draw leaves OF_RECTMODE_CENTER. A rectangle
	// placed at (0,0) with the FBO's full size then lands three quarters outside
	// it, and the crossfade is painted into the top-left quadrant alone.
	//
	// It only ever showed on screen while a fade was actually running - about a
	// second, right after an undo, a group or an ungroup - because a finished
	// transition is not what gets drawn.
	bool transitionRectMode = true;
	{
		const int size = 256;
		ofFbo first, second, probe;
		first.allocate(jp_constants::renderWidth, jp_constants::renderHeight);
		second.allocate(jp_constants::renderWidth, jp_constants::renderHeight);
		probe.allocate(size, size);
		for (ofFbo *source : {&first, &second})
		{
			source->begin();
			ofClear(255, 255, 255, 255);
			source->end();
		}

		TransitionSR fade;
		fade.setup(&first, &second);
		fade.setLerpValue(0.5f); // mid-fade, so `este` is what gets drawn

		ofSetRectMode(OF_RECTMODE_CENTER); // the hostile inherited state
		fade.update();
		ofSetRectMode(OF_RECTMODE_CORNER);

		probe.begin();
		ofClear(0, 0, 0, 255);
		fade.draw(0, 0, size, size);
		probe.end();

		ofPixels pixels;
		probe.readToPixels(pixels);
		// One sample per quadrant. Under the bug only the top-left survives,
		// which is precisely the quarter-filled screen being reported.
		const int lo = size / 4;
		const int hi = size * 3 / 4;
		const ofColor topLeft = pixels.getColor(lo, lo);
		const ofColor bottomRight = pixels.getColor(hi, hi);
		if (topLeft.r < 128)
		{
			transitionRectMode = false;
			ofLogNotice("transitionrect")
				<< "the crossfade painted nothing at all";
		}
		else if (bottomRight.r < 128)
		{
			transitionRectMode = false;
			ofLogNotice("transitionrect")
				<< "the crossfade filled only its top-left quadrant, so the "
				   "live output shows a quarter-filled screen for as long as "
				   "the fade lasts";
		}
	}

	// Exposing a parameter: it must work for BOOLS, and it must apply at once
	// rather than waiting for a cue to close.
	//
	// Both halves were broken independently. Every factory that turns an
	// exposed-parameter flag into a control was gated on FLOAT with no BOOL
	// branch, so exposing a toggle set the flag, saved it and rebuilt it from
	// disk while never building anything. And the flag was written to the live
	// preset while the panel renders from the cue's draft clone, so with a cue
	// open the two sides could not see each other.
	bool exposeParams = true;
	{
		auto fail = [&](const string &why)
		{
			exposeParams = false;
			ofLogNotice("exposeparams") << why;
		};

		app.boxes.clear();
		// flip.frag carries a bool uniform, so the child has a real toggle.
		app.boxes.addBox("shaders/imageprocessing/flip.frag", 100, 100);
		app.boxes.addBox("shaders/imageprocessing/transform.frag", 200, 100);

		if (app.boxes.boxes.size() != 2)
		{
			fail("expose fixture did not build two boxes");
		}
		else
		{
			app.boxes.clearSelection();
			app.boxes.toggleBoxSelection(0);
			app.boxes.toggleBoxSelection(1);
			app.boxes.groupSelectedBoxes();

			JPbox_preset *group = app.boxes.boxes.size() == 1 ?
				dynamic_cast<JPbox_preset *>(app.boxes.boxes.back()) : nullptr;
			if (group == nullptr || group->boxes.size() != 2)
			{
				fail("expose fixture did not produce a group of two");
			}
			else
			{
				// Find a bool and a float parameter on the first child.
				JPbox *child = group->boxes[0];
				int boolIndex = -1, floatIndex = -1;
				for (int i = 0; i < child->parameters.getSize(); i++)
				{
					if (boolIndex < 0 &&
						child->parameters.getType(i) == child->parameters.BOOL)
						boolIndex = i;
					if (floatIndex < 0 &&
						child->parameters.getType(i) == child->parameters.FLOAT)
						floatIndex = i;
				}
				if (boolIndex < 0)
				{
					ofLogNotice("exposeparams")
						<< "fixture shader has no bool uniform - skipped";
				}
				else
				{
					group->setExposedParam(0, boolIndex, true);

					// Inspect the GROUP from the main view, which is where an
					// exposed parameter is meant to surface.
					app.boxes.navigateToBreadcrumbLevel(0);
					app.boxes.selectOpenBoxByIndex(0);
					app.boxes.setControllers();

					JPParameter *target =
						child->parameters.getJParameter(boolIndex);
					JPToogle *exposed = nullptr;
					for (JPcontroller *controller : app.boxes.controllers)
					{
						JPToogle *toogle = dynamic_cast<JPToogle *>(controller);
						if (toogle != nullptr && toogle->parameters == target)
							exposed = toogle;
					}
					if (exposed == nullptr)
					{
						fail("an exposed BOOL produced no control at all - the "
							"eye lights up, the flag is stored and saved, and "
							"nothing is ever built for it");
					}
					else
					{
						// Wired well enough to actually commit: JPToogle writes
						// through this pointer from its own draw().
						const bool before = target->boolValue;
						exposed->boolValue = !before;
						target->boolValue = exposed->boolValue;
						if (target->boolValue == before)
						{
							fail("the exposed toggle is not bound to the child's "
								"parameter");
						}
						target->boolValue = before;
					}

					// The float path must not have regressed.
					if (floatIndex >= 0)
					{
						group->setExposedParam(0, floatIndex, true);
						app.boxes.setControllers();
						JPParameter *ftarget =
							child->parameters.getJParameter(floatIndex);
						bool foundFloat = false;
						for (JPcontroller *controller : app.boxes.controllers)
						{
							JPComplexSlider *slider =
								dynamic_cast<JPComplexSlider *>(controller);
							if (slider != nullptr && slider->parameters == ftarget)
								foundFloat = true;
						}
						if (!foundFloat)
						{
							fail("exposing a FLOAT stopped producing a slider");
						}
						group->setExposedParam(0, floatIndex, false);
					}
				}
			}
		}
	}

	// MIDI-driven changes are undoable, and a knob sweep is ONE step.
	//
	// The second half is what makes the first half usable: a CC knob reports
	// every step of its travel, so recording each message would push a hundred
	// entries per sweep and evict everything else within a couple of seconds.
	bool midiUndo = true;
	{
		auto fail = [&](const string &why)
		{
			midiUndo = false;
			ofLogNotice("midiundo") << why;
		};

		app.boxes.clear();
		app.boxes.addBox("shaders/imageprocessing/transform.frag", 100, 100);
		if (app.boxes.boxes.empty())
		{
			fail("midi fixture did not build a box");
		}
		else
		{
			JPbox *box = app.boxes.boxes.front();
			app.boxes.selectOpenBoxByIndex(0);
			app.boxes.setControllers();

			// Through the same accessor the MIDI path uses: index 0 is a BIND
			// SLOT, and resolveBindableParameterIndex maps it to an array
			// position that is not 0 on every box type.
			JPParameter *parameter = app.boxes.getOpenParameterAtIndex(0);
			if (parameter == nullptr)
			{
				fail("midi fixture box has no parameter");
			}
			else
			{
				const float original = parameter->floatValue;
				const std::size_t depth =
					app.boxes.currentViewHistory().size();

				// A sweep: what a knob actually sends.
				for (int step = 0; step <= 32; step++)
				{
					app.boxes.setOpenBoxParameterAtIndex(0,
						(float)step / 32.0f);
				}
				const std::size_t grown =
					app.boxes.currentViewHistory().size() - depth;
				if (grown == 0)
				{
					fail("a MIDI sweep left no undo step at all");
				}
				else if (grown > 1)
				{
					fail("a MIDI sweep pushed " + ofToString((int)grown) +
						" steps instead of one, which would evict the rest of "
						"the history within seconds of use");
				}

				if (parameter->floatValue == original)
				{
					fail("the midi fixture did not move the parameter");
				}

				// And one press takes the whole sweep back to where it started.
				app.boxes.graphUndoShortcut(false);
				if (std::abs(parameter->floatValue - original) > 0.0001f)
				{
					fail("undo did not return the parameter to where the sweep "
						"began");
				}

				// Bypass over MIDI is a step too. Asserted by undoing it rather
				// than by watching the entry count: the undo above left a redo
				// tail, and pushing drops that tail first, so the count can stay
				// where it was even though a step really was recorded.
				const bool bypassBefore = box->getBypass();
				app.boxes.setBypassForBox(box->name, !bypassBefore);
				if (box->getBypass() == bypassBefore)
				{
					fail("the midi fixture did not move the bypass");
				}
				if (!app.boxes.currentViewHistory().canUndo())
				{
					fail("a MIDI bypass left nothing to undo");
				}
				app.boxes.graphUndoShortcut(false);
				if (box->getBypass() != bypassBefore)
				{
					fail("undo did not restore the bypass MIDI changed");
				}
			}
		}
	}

	// Grouping, ungrouping and deleting from INSIDE a group.
	//
	// Every other structural test in this file works in the main view, which is
	// the easy path: the parent is the JPboxgroup itself and there are no
	// exposedParams arrays to keep in step. One level down, a JPbox_preset owns
	// the list, and exposedParams / exposedParamOriginalIndices run parallel to
	// it - a structural edit that forgets either one leaves every later child
	// reading another child's flags.
	bool groupNesting = true;
	{
		auto fail = [&](const string &why)
		{
			groupNesting = false;
			ofLogNotice("groupnesting") << why;
		};
		// The invariant that silently rots: the parallel arrays must never
		// disagree with the box list they index.
		auto checkParallel = [&](JPbox_preset *preset, const string &when)
		{
			if (preset == nullptr) return;
			if ((int)preset->exposedParams.size() < (int)preset->boxes.size())
			{
				fail("exposedParams fell behind the box list " + when);
			}
			if ((int)preset->exposedParamOriginalIndices.size() <
				(int)preset->boxes.size())
			{
				fail("exposedParamOriginalIndices fell behind the box list " +
					when);
			}
		};

		app.boxes.clear();
		for (int i = 0; i < 4; i++)
		{
			app.boxes.addBox("shaders/imageprocessing/transform.frag",
				100.0f + 60.0f * i, 100.0f);
		}
		vector<JPbox *> &top = app.boxes.boxes;
		if (top.size() != 4)
		{
			fail("nesting fixture did not build four boxes");
		}
		else
		{
			// Group three of them, then work entirely inside that group.
			app.boxes.clearSelection();
			app.boxes.toggleBoxSelection(0);
			app.boxes.toggleBoxSelection(1);
			app.boxes.toggleBoxSelection(2);
			app.boxes.groupSelectedBoxes();

			JPbox_preset *group = top.size() == 2 ?
				dynamic_cast<JPbox_preset *>(top.back()) : nullptr;
			if (group == nullptr || group->boxes.size() != 3)
			{
				fail("nesting fixture did not produce a group of three");
			}
			else if (!app.boxes.navigateToChildPreset(0))
			{
				fail("could not enter the group");
			}
			else
			{
				JPbox *a = group->boxes[0];
				JPbox *b = group->boxes[1];
				JPbox *c = group->boxes[2];
				checkParallel(group, "after grouping");

				// --- a SUBGROUP, made from inside the group -----------------
				app.boxes.clearSelection();
				app.boxes.toggleBoxSelection(0);
				app.boxes.toggleBoxSelection(1);
				app.boxes.groupSelectedBoxes();

				if (group->boxes.size() != 2)
				{
					fail("subgrouping did not leave the survivor beside the "
						"new subgroup");
				}
				JPbox_preset *sub = group->boxes.size() == 2 ?
					dynamic_cast<JPbox_preset *>(group->boxes.back()) : nullptr;
				if (sub == nullptr)
				{
					fail("subgrouping produced no nested preset");
				}
				else
				{
					if (sub->boxes.size() != 2 ||
						sub->boxes[0] != a || sub->boxes[1] != b)
					{
						fail("the subgroup does not hold the same objects - "
							"they were rebuilt rather than transplanted");
					}
					checkParallel(group, "after subgrouping");
					checkParallel(sub, "inside the new subgroup");

					// --- undo / redo of the subgrouping ---------------------
					app.boxes.graphUndoShortcut(false);
					if (group->boxes.size() != 3 ||
						group->boxes[0] != a || group->boxes[1] != b ||
						group->boxes[2] != c)
					{
						fail("undoing a subgrouping did not restore the group's "
							"three children in order");
					}
					checkParallel(group, "after undoing the subgrouping");

					app.boxes.graphUndoShortcut(true);
					if (group->boxes.size() != 2)
					{
						fail("redo did not rebuild the subgroup");
					}

					// --- ungroup, from inside the parent group --------------
					// This is the path nothing covered: ungroupSelectedBoxes
					// resolving its owner preset instead of the main graph.
					app.boxes.clearSelection();
					app.boxes.toggleBoxSelection(1);
					if (!app.boxes.ungroupSelectedBoxes())
					{
						fail("ungroup refused a subgroup selected inside a group");
					}
					if (group->boxes.size() != 3)
					{
						fail("ungrouping inside a group did not return both "
							"children to the parent group");
					}
					else
					{
						bool sawA = false, sawB = false, sawSub = false;
						for (JPbox *child : group->boxes)
						{
							if (child == a) sawA = true;
							if (child == b) sawB = true;
							if (child == sub) sawSub = true;
						}
						if (!sawA || !sawB)
							fail("ungrouping lost the transplanted children");
						if (sawSub)
							fail("the dissolved subgroup is still in the list");
					}
					checkParallel(group, "after ungrouping inside a group");

					app.boxes.graphUndoShortcut(false);
					if (group->boxes.size() != 2)
					{
						fail("undoing an ungroup inside a group did not rebuild "
							"the subgroup");
					}
					app.boxes.graphUndoShortcut(true);
				}

				// --- delete a child of the group, and undo it ---------------
				const std::size_t before = group->boxes.size();
				app.boxes.clearSelection();
				app.boxes.groupInspectorIndex = 0;
				JPbox *doomed = group->boxes[0];
				app.boxes.deleteSelectedShader();
				if (group->boxes.size() != before - 1)
				{
					fail("deleting inside a group did not remove the child");
				}
				checkParallel(group, "after deleting inside a group");

				app.boxes.graphUndoShortcut(false);
				if (group->boxes.size() != before)
				{
					fail("undo did not bring the deleted child back");
				}
				else if (group->boxes[0] != doomed)
				{
					fail("the child came back as a different object, or in the "
						"wrong slot - a delete inside a group must hand the box "
						"over alive, like the main graph does");
				}
				checkParallel(group, "after undoing a delete inside a group");

				app.boxes.navigateToBreadcrumbLevel(0);
				if (app.boxes.isGroupViewActive())
				{
					fail("could not leave the group view");
				}
			}
		}
	}

	ofLogNotice("jp_persistence_test") << "current=" << current
		<< " legacy=" << old << " invalid=" << clamped
		<< " shaderReload=" << shaderReload
		<< " feedbackFrames=" << feedbackFrames
		<< " modeMemory=" << modeMemory
		<< " pressOrigin=" << pressOrigin
		<< " speedDirections=" << speedDirections
		<< " cycleStepBack=" << cycleStepBack
		<< " rangeCapture=" << rangeCapture
		<< " midiRange=" << midiRange
		<< " midiAudioAmount=" << midiAudioAmount
		<< " oscIndexed=" << oscIndexed
		<< " cueState=" << cueState
		<< " lockDefault=" << lockDefault
		<< " mediaState=" << mediaState << " mediaBoundary=" << mediaBoundary
		<< " mediaAlpha=" << mediaAlpha << " mediaMotionClear=" << mediaMotionClear
		<< " mediaStraightMix=" << mediaStraightMix
		<< " mediaSingleComposite=" << mediaSingleComposite
		<< " mediaPausePreserves=" << mediaPausePreserves
		<< " mediaTransforms=" << mediaTransforms
		<< " mediaSkipsStatic=" << mediaSkipsStatic
		<< " mediaTurnaround=" << mediaTurnaround
		<< " mediaMidiIndex=" << mediaMidiIndex
		<< " camScaleRatio=" << camScaleRatio
		<< " camLegacyLoad=" << camLegacyLoad
		<< " shaderScaleRatio=" << shaderScaleRatio
		<< " realCompoLoad=" << realCompoLoad
		<< " boxIdentity=" << boxIdentity
		<< " outputBinding=" << outputBinding
		<< " boxHitboxes=" << boxHitboxes
		<< " groupComposite=" << groupComposite
		<< " graphUndo=" << graphUndo
		<< " exposeParams=" << exposeParams
		<< " midiUndo=" << midiUndo
		<< " groupNesting=" << groupNesting
		<< " transitionRectMode=" << transitionRectMode
		<< " transitionClock=" << transitionClock
		<< " paramMorph=" << paramMorph
		<< " morphArming=" << morphArming
		<< " transitionShaders=" << transitionShaders
		<< " debugReport=" << debugReport
		<< " colorSwatch=" << colorSwatch
		<< " multiSelect=" << multiSelect
		<< " spacePan=" << spacePan
		<< " groupPathAfterClear=" << groupPathAfterClear
		<< " tooltipLayout=" << tooltipLayout
		<< " tooltipTransform=" << tooltipTransform
		<< " renderSchedule=" << renderSchedule
		<< " scheduleObeyed=" << scheduleObeyed
		<< " selfLink=" << selfLink
		<< " camDepthRamp=" << camDepthRamp
		<< " camDepthParallax=" << camDepthParallax
		<< " camDepthBox=" << camDepthBox
		<< " saveKeepsDefault=" << saveKeepsDefaultCompo
		<< " paintBox=" << paintBox
		<< " mediaSmoke=" << mediaSmoke
		<< " quickImages=" << quickImages
		<< " mediaFitReload=" << mediaFitReload
		<< " imageAsyncLoad=" << imageAsyncLoad
		<< " overlayChain=" << overlayChain
		<< " overlayOrder=" << overlayOrder
		<< " overlaySchedule=" << overlaySchedule
		<< " overlayLifecycle=" << overlayLifecycle
		<< " mappingAlpha=" << mappingAlpha
		<< " shaderLibrary=" << shaderLibrary
		<< " analogNeutral=" << analogNeutral;
	return current && old && clamped && shaderReload && feedbackFrames &&
		modeMemory && pressOrigin && speedDirections && cycleStepBack &&
		rangeCapture && midiRange && midiAudioAmount && oscIndexed && cueState && lockDefault && mediaState &&
		mediaBoundary && mediaAlpha && mediaMotionClear && mediaStraightMix &&
		mediaSingleComposite && mediaPausePreserves && mediaTransforms &&
		mediaSkipsStatic && mediaTurnaround && mediaMidiIndex && camScaleRatio && camLegacyLoad && shaderScaleRatio && realCompoLoad &&
		saveKeepsDefaultCompo && boxIdentity && outputBinding && boxHitboxes && groupComposite && transitionClock &&
		paramMorph && morphArming &&
		transitionShaders && camDepthBox && camDepthParallax && camDepthRamp && selfLink &&
		renderSchedule && scheduleObeyed && tooltipLayout &&
		tooltipTransform &&
		spacePan && groupPathAfterClear && multiSelect && colorSwatch && debugReport && paintBox && mediaSmoke && quickImages && mediaFitReload && imageAsyncLoad &&
		overlayChain && overlayOrder && overlaySchedule && overlayLifecycle && mappingAlpha && shaderLibrary && analogNeutral &&
		graphUndo && transitionRectMode && exposeParams && midiUndo && groupNesting;
}
