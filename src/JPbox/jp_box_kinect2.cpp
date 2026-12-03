#include "jp_box_kinect2.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <thread>

using std::atomic;
using std::condition_variable;
using std::lock_guard;
using std::mutex;
using std::thread;
using std::unique_lock;

#if defined(GUIPPER_KINECT_SDK)
#include "../JPutils/jp_kinect_sdk.h"
#elif defined(KINECT2)
#include <libfreenect2/frame_listener_impl.h>
#include <libfreenect2/libfreenect2.hpp>
#include <libfreenect2/packet_pipeline.h>
#include <libfreenect2/registration.h>
#endif

// Segunda fuente: Azure Kinect DK. Se incluye siempre porque el archivo se
// compila en todas las plataformas; la implementacion fuera de Windows es un
// stub que solo informa el motivo.
#include "../JPutils/jp_kinect_azure.h"
#include "../JPutils/jp_app_paths.h"

namespace
{
	constexpr int kColorWidth = 1920;
	constexpr int kColorHeight = 1080;
	constexpr int kDepthWidth = 512;
	constexpr int kDepthHeight = 424;
	constexpr uint64_t kRetryMillis = 2000;
	constexpr int kFrameWaitMillis = 500;
	constexpr int kFrameTimeoutCount = 20;

	mutex sharedCaptureMutex;
	weak_ptr<KinectV2CaptureSource> sharedCapture;

	// Fuente elegida para la captura compartida. Se lee una vez del perfil y
	// despues vive en memoria; -1 significa "todavia no se leyo".
	atomic<int> sharedSourceIndex{-1};

	std::filesystem::path sourceFile()
	{
		return jp::AppPaths::current().preference("kinect_source.txt");
	}

	int readSourceFromProfile()
	{
		try
		{
			const auto path = sourceFile();
			std::error_code error;
			if (std::filesystem::is_regular_file(path, error))
			{
				const string text = ofTrim(ofBufferFromFile(path).getText());
				if (text == "azure") return (int)JPbox_kinect2::Source::Azure;
			}
		}
		catch (const std::exception &)
		{
			// Un perfil ilegible no debe impedir arrancar: se usa Kinect v2.
		}
		return (int)JPbox_kinect2::Source::KinectV2;
	}
}

class KinectV2CaptureSource
{
public:
    std::atomic<unsigned> handUsers{0},irHandUsers{0},audienceUsers{0};
    std::shared_ptr<const jp_hand::Frame> audienceSnapshot()const {lock_guard<mutex> lock(dataMutex);return audienceTrackingFrame;}
    std::shared_ptr<const jp_hand::Frame> handSnapshot(bool infrared)const {lock_guard<mutex> lock(dataMutex);return infrared?irTrackingFrame:trackingFrame;}
	KinectV2CaptureSource()
	{
#if defined(GUIPPER_KINECT_SDK) || defined(KINECT2) || defined(_WIN32)
		worker = thread(&KinectV2CaptureSource::run, this);
#else
		setStatus("INSTALL LIBFREENECT2");
#endif
	}

	~KinectV2CaptureSource()
	{
		stop();
	}

	void stop()
	{
		stopRequested = true;
		reconnectRequested = true;
		wake.notify_all();
		if (worker.joinable()) worker.join();
	}

	static shared_ptr<KinectV2CaptureSource> acquire()
	{
		lock_guard<mutex> lock(sharedCaptureMutex);
		shared_ptr<KinectV2CaptureSource> source = sharedCapture.lock();
		if (!source)
		{
			source = make_shared<KinectV2CaptureSource>();
			sharedCapture = source;
		}
		return source;
	}

	void reconnect()
	{
		reconnectRequested = true;
		wake.notify_all();
	}

	string status() const
	{
		lock_guard<mutex> lock(dataMutex);
		return statusText;
	}

	// The frame buffers are never mutated once published, so consumers get a
	// refcounted handle instead of their own copy. Null means "nothing new".
	JPbox_kinect2::ColorFrame acquireColorFrame(int &format,
		uint64_t &version) const
	{
		lock_guard<mutex> lock(dataMutex);
		if (colorVersion == 0 || colorVersion == version) return nullptr;
		format = colorFrameFormat;
		version = colorVersion;
		return colorFrame;
	}

	JPbox_kinect2::MonoFrame acquireMonoFrame(bool infrared,
		uint64_t &version) const
	{
		lock_guard<mutex> lock(dataMutex);
		if (frameVersion == 0 || frameVersion == version) return nullptr;
		version = frameVersion;
		return infrared ? infraredFrame : depthFrame;
	}

	// Same contract, but always the depth buffer and never the infrared one -
	// consumers of this want metric millimetres.
	JPbox_kinect2::MonoFrame acquireDepthFrame(uint64_t &version) const
	{
		lock_guard<mutex> lock(dataMutex);
		if (frameVersion == 0 || frameVersion == version) return nullptr;
		version = frameVersion;
		return depthFrame;
	}

	JPbox_kinect2::DepthIntrinsics intrinsics() const
	{
		lock_guard<mutex> lock(dataMutex);
		return irParams;
	}

private:
	void setStatus(const string &value)
	{
		lock_guard<mutex> lock(dataMutex);
		statusText = value;
	}

#if defined(GUIPPER_KINECT_SDK) || defined(_WIN32)
	// Publica frames de cualquier backend. Kinect v2 y Azure exponen los mismos
	// campos (status, depth, infrared, color, newColor, colorDepth, intrinsics),
	// asi que el flujo de captura se escribe una sola vez.
	template <typename Device>
	void streamDevice(Device &device)
	{
		if (!device.open())
		{
			setStatus(device.status);
			return;
		}
					double lastCaptured = 0, lastColorCaptured = 0;
					double lastFrame = jp_hand::now();
					jp_hand::IRNormalizer normalizer;
					while (!stopRequested && !reconnectRequested)
					{
						if (!device.read())
						{
							if (jp_hand::now() - lastFrame > 1.0) setStatus(device.status);
							if (jp_hand::now() - lastFrame > 10.0) break;
							unique_lock<mutex> lock(waitMutex);
							wake.wait_for(lock, std::chrono::milliseconds(5), [this] { return stopRequested.load() || reconnectRequested.load(); });
							continue;
						}
						const double captured = jp_hand::now();
						lastFrame = captured;
						auto nextDepth = std::make_shared<vector<float>>(device.depth.begin(), device.depth.end());
						auto nextIR = std::make_shared<vector<float>>(device.infrared.begin(), device.infrared.end());
						std::shared_ptr<jp_hand::Frame> irHands, audience, hands;
						auto monoFrame = [&]() {
							auto f = std::make_shared<jp_hand::Frame>();
							f->captured = captured; f->serial = frameVersion + 1;
							f->width = f->nativeWidth = f->depthWidth = kDepthWidth;
							f->height = f->nativeHeight = f->depthHeight = kDepthHeight;
							f->captureFps = lastCaptured > 0 ? float(1 / (captured - lastCaptured)) : 0;
							f->depth = *nextDepth;
							return f;
						};
						if (irHandUsers.load() > 0) {
							irHands = monoFrame(); irHands->infrared = true;
							irHands->rgb = normalizer.convert(nextIR->data(), nextIR->size(), captured);
						}
						if (audienceUsers.load() > 0) audience = monoFrame();
						std::shared_ptr<vector<unsigned char>> nextColor;
						if (device.newColor) {
							nextColor = std::make_shared<vector<unsigned char>>(device.color);
							if (handUsers.load() > 0) {
								hands = std::make_shared<jp_hand::Frame>();
								hands->captured = captured; hands->serial = ++trackingColorSerial;
								hands->captureFps = lastColorCaptured > 0 ? float(1 / (captured - lastColorCaptured)) : 0;
								hands->width = hands->nativeWidth = 960; hands->height = hands->nativeHeight = 540;
								// colorDepth() is the full registered map: say so instead of letting
								// measureDepth() depend on jp_hand::Frame defaults.
								hands->depthWidth = kColorWidth; hands->depthHeight = kColorHeight;
								hands->rgb.resize(960 * 540 * 3);
								for (int y = 0; y < 540; ++y) for (int x = 0; x < 960; ++x) {
									size_t src = (y * 2 * 1920 + x * 2) * 4, dst = (y * 960 + x) * 3;
									std::copy_n(device.color.data() + src, 3, hands->rgb.data() + dst);
								}
								hands->depth = device.colorDepth();
							}
							lastColorCaptured = captured;
						}
						{
							lock_guard<mutex> lock(dataMutex);
							irParams.fx = device.intrinsics.FocalLengthX; irParams.fy = device.intrinsics.FocalLengthY;
							irParams.cx = device.intrinsics.PrincipalPointX; irParams.cy = device.intrinsics.PrincipalPointY;
							irParams.valid = irParams.fx > 0 && irParams.fy > 0;
							depthFrame = std::move(nextDepth); infraredFrame = std::move(nextIR);
							irTrackingFrame = std::move(irHands); audienceTrackingFrame = std::move(audience);
							++frameVersion; statusText = "STREAMING";
							if (nextColor) {
								colorFrame = std::move(nextColor); colorFrameFormat = 0;
								colorVersion = frameVersion; trackingFrame = std::move(hands);
							}
						}
						lastCaptured = captured;
					}
	}

	void run()
	{
		while (!stopRequested)
		{
			reconnectRequested = false;
			{
				lock_guard<mutex> lock(dataMutex);
				irParams = JPbox_kinect2::DepthIntrinsics();
				trackingFrame.reset(); irTrackingFrame.reset(); audienceTrackingFrame.reset();
			}
			{
				if (JPbox_kinect2::captureSource() == JPbox_kinect2::Source::Azure)
				{
					jp_kinect_azure::Capture device;
					streamDevice(device);
				}
#if defined(GUIPPER_KINECT_SDK)
				else
				{
					jp_kinect_sdk::Capture device;
					streamDevice(device);
				}
#else
				else
				{
					// Sin la SDK 2.0 instalada al compilar, Kinect v2 no existe
					// en este binario: Azure es la unica fuente disponible.
					setStatus("KINECT V2 SDK NO INSTALADA");
				}
#endif
			} // Release all SDK interfaces before retrying.
			if (!stopRequested) waitBeforeRetry();
		}
	}
#elif defined(KINECT2)
	void run()
	{
		while (!stopRequested)
		{
			setStatus("CONNECTING");
			{
				// A different device may come back on reconnect, so the old
				// intrinsics must not be handed out in the meantime.
				lock_guard<mutex> lock(dataMutex);
				irParams = JPbox_kinect2::DepthIntrinsics();
                trackingFrame.reset();irTrackingFrame.reset();audienceTrackingFrame.reset();
			}
			libfreenect2::Freenect2 context;
			if (context.enumerateDevices() == 0)
			{
				setStatus("KINECT NOT FOUND");
				waitBeforeRetry();
				continue;
			}

			if(selectedSerial.empty())selectedSerial=context.getDefaultDeviceSerialNumber();
            const string serial=selectedSerial;
			// libfreenect2 owns and deletes the pipeline on every open path.
			auto *pipeline = new libfreenect2::CpuPacketPipeline();
			libfreenect2::Freenect2Device *device =
				context.openDevice(serial, pipeline);
			if (device == nullptr)
			{
				setStatus("OPEN FAILED / CHECK USB PERMISSION");
				waitBeforeRetry();
				continue;
			}

			libfreenect2::SyncMultiFrameListener listener(
				libfreenect2::Frame::Depth |
				libfreenect2::Frame::Ir);
			libfreenect2::SyncMultiFrameListener colors(libfreenect2::Frame::Color);
            device->setColorFrameListener(&colors);
			device->setIrAndDepthFrameListener(&listener);
			if (!device->start())
			{
				setStatus("STREAM START FAILED");
				device->close();
				waitBeforeRetry();
				continue;
			}

			{
				// Pinhole parameters of the IR camera, needed by anything that
				// wants to unproject the depth buffer into camera-space XYZ.
				const libfreenect2::Freenect2Device::IrCameraParams ir =
					device->getIrCameraParams();
				lock_guard<mutex> lock(dataMutex);
				irParams.fx = ir.fx;
				irParams.fy = ir.fy;
				irParams.cx = ir.cx;
				irParams.cy = ir.cy;
				irParams.valid = ir.fx > 0.0f && ir.fy > 0.0f;
			}

            libfreenect2::Registration registration(device->getIrCameraParams(),device->getColorCameraParams());
            libfreenect2::Frame undistorted(512,424,4),registered(512,424,4),bigdepth(1920,1082,4);
            double lastCaptured=0,lastColorCaptured=0;
            jp_hand::IRNormalizer irNormalizer;
			setStatus("STREAMING");
			reconnectRequested = false;
			int consecutiveTimeouts = 0;
			while (!stopRequested && !reconnectRequested)
			{
				libfreenect2::FrameMap frames;
				if (!listener.waitForNewFrame(frames, kFrameWaitMillis))
				{
					if (++consecutiveTimeouts >= kFrameTimeoutCount)
					{
						setStatus("FRAME TIMEOUT");
						break;
					}
					continue;
				}
				consecutiveTimeouts = 0;
                const double captured=jp_hand::now();
                libfreenect2::FrameMap colorFrames;
                colors.waitForNewFrame(colorFrames,0); // IR never waits for color.
                auto *color=colorFrames.count(libfreenect2::Frame::Color)?colorFrames[libfreenect2::Frame::Color]:nullptr;
                auto *depth=frames[libfreenect2::Frame::Depth];
                auto *infrared=frames[libfreenect2::Frame::Ir];
                if(depth&&infrared){
                    const float *depthData=reinterpret_cast<const float*>(depth->data);
                    const float *irData=reinterpret_cast<const float*>(infrared->data);
                    auto nextDepth=std::make_shared<vector<float>>(depthData,depthData+depth->width*depth->height);
                    auto nextInfrared=std::make_shared<vector<float>>(irData,irData+infrared->width*infrared->height);
                    std::shared_ptr<jp_hand::Frame> irHands;
                    if(irHandUsers.load()>0){
                        irHands=std::make_shared<jp_hand::Frame>();irHands->captured=captured;irHands->serial=frameVersion+1;
                        irHands->width=irHands->nativeWidth=512;irHands->height=irHands->nativeHeight=424;
                        irHands->depthWidth=512;irHands->depthHeight=424;irHands->infrared=true;
                        irHands->captureFps=lastCaptured>0?float(1/(captured-lastCaptured)):0;
                        irHands->rgb=irNormalizer.convert(irData,512*424,captured);
                        // Native distorted IR and native distorted depth share pixels.
                        if(depth->timestamp==infrared->timestamp)irHands->depth=*nextDepth;
                    }
                    std::shared_ptr<jp_hand::Frame> audience;
                    if(audienceUsers.load()>0){
                        audience=std::make_shared<jp_hand::Frame>();audience->captured=captured;audience->serial=frameVersion+1;
                        audience->width=audience->nativeWidth=audience->depthWidth=depth->width;
                        audience->height=audience->nativeHeight=audience->depthHeight=depth->height;
                        audience->captureFps=lastCaptured>0?float(1/(captured-lastCaptured)):0;
                        audience->depth=*nextDepth; // Depth alone: no IR tone mapping or RGB dependency.
                    }
                    {lock_guard<mutex> lock(dataMutex);
                        audienceTrackingFrame=std::move(audience);
                        irTrackingFrame=std::move(irHands);depthFrame=std::move(nextDepth);infraredFrame=std::move(nextInfrared);
                        ++frameVersion;statusText="STREAMING";
                    }
                    lastCaptured=captured;
                    if(color){
                        auto nextColor=std::make_shared<vector<unsigned char>>(color->data,color->data+color->width*color->height*4);
                        std::shared_ptr<jp_hand::Frame> hands;
                        if(handUsers.load()>0){
                            hands=std::make_shared<jp_hand::Frame>();hands->captured=captured;hands->serial=++trackingColorSerial;
                            hands->captureFps=lastColorCaptured>0?float(1/(captured-lastColorCaptured)):0;
                            hands->rgb.resize(960*540*3);
                            const bool rgb=color->format==libfreenect2::Frame::RGBX;
                            for(int y=0;y<540;++y)for(int x=0;x<960;++x){size_t src=(y*2*1920+x*2)*4,dst=(y*960+x)*3;hands->rgb[dst]=color->data[src+(rgb?0:2)];hands->rgb[dst+1]=color->data[src+1];hands->rgb[dst+2]=color->data[src+(rgb?2:0)];}
                            // Device timestamps use 1/8 ms ticks. An unmatched RGB
                            // frame still supports XY/pinch, but cannot provide Z.
                            if(std::abs(int64_t(int32_t(color->timestamp-depth->timestamp)))<=400){
                                registration.apply(color,depth,&undistorted,&registered,true,&bigdepth);
                                const float *metric=reinterpret_cast<const float*>(bigdepth.data)+1920;
                                hands->depth.assign(metric,metric+1920*1080);
                            }
                        }
                        lastColorCaptured=captured;
                        {lock_guard<mutex> lock(dataMutex);trackingFrame=std::move(hands);colorFrame=std::move(nextColor);colorFrameFormat=int(color->format);colorVersion=frameVersion;}
                    }
                }
                colors.release(colorFrames);
				listener.release(frames);
			}

			device->stop();
			device->close();
			if (!stopRequested) waitBeforeRetry();
		}
	}

#endif
	void waitBeforeRetry()
	{
		unique_lock<mutex> lock(waitMutex);
		wake.wait_for(lock, std::chrono::milliseconds(kRetryMillis), [this]() {
			return stopRequested.load() || reconnectRequested.load();
		});
		reconnectRequested = false;
	}

	mutable mutex dataMutex;
	mutex waitMutex;
	condition_variable wake;
	thread worker;
	atomic<bool> stopRequested{false};
	atomic<bool> reconnectRequested{false};
	string statusText = "STARTING";
	// shared_ptr, not vector: published once, then read by refcount.
	std::shared_ptr<const vector<unsigned char>> colorFrame;
	std::shared_ptr<const vector<float>> depthFrame;
	std::shared_ptr<const vector<float>> infraredFrame;
	JPbox_kinect2::DepthIntrinsics irParams;
	int colorFrameFormat = 0;
	uint64_t frameVersion = 0;
    std::shared_ptr<const jp_hand::Frame> trackingFrame,irTrackingFrame,audienceTrackingFrame;
    uint64_t colorVersion=0,trackingColorSerial=0;
    string selectedSerial;
};

JPbox_kinect2::JPbox_kinect2() = default;

JPbox_kinect2::~JPbox_kinect2()
{
	clear();
}

void JPbox_kinect2::setup(string directory, string boxName)
{
	JPbox::setup(directory, boxName);
	dir = "kinect2";
	name = boxName;
	tipo = KINECT2BOX;
	parameters.addBoolValue(false, "mirror");
	parameters.addBoolValue(false, "invert");
	parameters.addBoolValue(false, "stretch");
	parameters.addFloatValue(500.0f, "near mm");
	parameters.setMin(500.0f, 3);
	parameters.setMax(4499.0f, 3);
	parameters.addFloatValue(4500.0f, "far mm");
	parameters.setMin(501.0f, 4);
	// Azure Kinect NFOV entrega hasta ~5,46 m. Con el tope viejo de 4,5 m el
	// fondo y el techo del salon se cortaban en negro y el visor de profundidad
	// parecia un rombo: lo que quedaba era solo la banda 0,5-4,5 m.
	parameters.setMax(5500.0f, 4);
	parameters.addFloatValue(1.0f, "IR gain");
	parameters.setMin(0.1f, 5);
	parameters.setMax(8.0f, 5);
	parameters.addBoolValue(true, "clip depth");
	parameters.addBoolValue(false, "flip vertical");
	parameters.addFloatValue(1.0f, "depth/IR gamma");
	parameters.setMin(0.1f, 8);
	parameters.setMax(4.0f, 8);
	capture = KinectV2CaptureSource::acquire();
	cleared = false;
}

void JPbox_kinect2::update()
{
	JPbox::update();
	const float nearMm = std::round(ofClamp(
		parameters.getFloatValue(3), 500.0f, 4499.0f));
	const float farMm = std::round(ofClamp(
		parameters.getFloatValue(4), nearMm + 1.0f, 5500.0f));
	const float irGain = ofClamp(parameters.getFloatValue(5), 0.1f, 8.0f);
	const float gamma = ofClamp(parameters.getFloatValue(8), 0.1f, 4.0f);
	parameters.setFloatValue(nearMm, 3);
	parameters.setFloatLerpValue(nearMm, 3);
	parameters.setFloatValue(farMm, 4);
	parameters.setFloatLerpValue(farMm, 4);
	parameters.setFloatValue(irGain, 5);
	parameters.setFloatLerpValue(irGain, 5);
	parameters.setFloatValue(gamma, 8);
	parameters.setFloatLerpValue(gamma, 8);

	// Anything the grey mapping reads. A change here has to repaint even if
	// the device never sends another frame.
	const uint64_t settingsHash =
		(uint64_t)(nearMm) * 1000003u +
		(uint64_t)(farMm) * 10007u +
		(uint64_t)(irGain * 1000.0f) * 101u +
		(uint64_t)(gamma * 1000.0f) * 13u +
		(parameters.getBoolValue(1) ? 2u : 0u) +
		(parameters.getBoolValue(6) ? 4u : 0u);
	if (settingsHash != settingsVersion) settingsVersion = settingsHash;

	updateSourceTexture();
	updateFBO();
}

void JPbox_kinect2::refreshToneCurve()
{
	const float gamma = ofClamp(parameters.getFloatValue(8), 0.1f, 4.0f);
	const bool invert = parameters.getBoolValue(1);
	if (gamma == toneCurveGamma && invert == toneCurveInvert) return;
	toneCurveGamma = gamma;
	toneCurveInvert = invert;

	const float exponent = 1.0f / gamma;
	for (int i = 0; i < kToneCurveSize; ++i)
	{
		float value = (float)i / (float)(kToneCurveSize - 1);
		if (invert) value = 1.0f - value;
		toneCurve[i] = (unsigned char)std::lround(
			std::pow(value, exponent) * 255.0f);
	}
}

void JPbox_kinect2::updateSourceTexture()
{
	if (!capture) return;
	refreshToneCurve();

	if (stream == COLOR)
	{
		if (auto frame = capture->acquireColorFrame(colorFormat,
			lastFrameVersion))
		{
			rawColor = std::move(frame);
		}
		if (!rawColor ||
			rawColor->size() != (size_t)kColorWidth * kColorHeight * 4)
		{
			return;
		}
		if (lastFrameVersion == builtFrameVersion) return;
		builtFrameVersion = lastFrameVersion;

		// The device hands over BGRX or RGBX. Swizzling that on the CPU was
		// two million iterations a frame; GL does it for free on upload, and
		// an RGB internal format drops the undefined X byte.
		if (textureStream != (int)COLOR)
		{
			sourceTexture.clear();
			textureStream = (int)COLOR;
		}
		if (!sourceTexture.isAllocated())
		{
			sourceTexture.allocate(kColorWidth, kColorHeight, GL_RGB);
		}
		int glFormat = GL_RGBA;
#if defined(KINECT2) && !defined(GUIPPER_KINECT_SDK)
		if (colorFormat == (int)libfreenect2::Frame::BGRX) glFormat = GL_BGRA;
#endif
		sourceTexture.loadData(rawColor->data(), kColorWidth, kColorHeight,
			glFormat);
		return;
	}

	if (auto frame = capture->acquireMonoFrame(stream == INFRARED,
		lastFrameVersion))
	{
		rawMono = std::move(frame);
	}
	if (!rawMono || rawMono->size() != (size_t)kDepthWidth * kDepthHeight)
	{
		return;
	}
	// Rebuild on a new frame OR on a settings change, so dragging near/far or
	// gamma repaints immediately instead of waiting on the next device frame -
	// which never arrives at all once the sensor drops out.
	if (lastFrameVersion == builtFrameVersion &&
		settingsVersion == builtSettingsVersion)
	{
		return;
	}
	builtFrameVersion = lastFrameVersion;
	builtSettingsVersion = settingsVersion;

	const vector<float> &source = *rawMono;
	monoPixels.allocate(kDepthWidth, kDepthHeight, OF_PIXELS_GRAY);
	// loadData only reallocates when the incoming image is LARGER, so coming
	// back from the 1920x1080 colour texture it would happily blit 512x424 of
	// grey into a corner of the old RGB one. Drop it and let loadData rebuild.
	if (textureStream == (int)COLOR)
	{
		sourceTexture.clear();
	}
	textureStream = (int)stream;
	constexpr float lastEntry = (float)(kToneCurveSize - 1);
	if (stream == DEPTH)
	{
		const float nearMm = parameters.getFloatValue(3);
		const float farMm = std::max(nearMm + 1.0f,
			parameters.getFloatValue(4));
		const bool clipDepth = parameters.getBoolValue(6);
		const float scale = 1.0f / (farMm - nearMm);
		for (size_t i = 0; i < source.size(); ++i)
		{
			const float mm = source[i];
			if (!std::isfinite(mm) || mm <= 0.0f ||
				(clipDepth && (mm < nearMm || mm > farMm)))
			{
				monoPixels[i] = 0;
				continue;
			}
			const float value =
				1.0f - ofClamp((mm - nearMm) * scale, 0.0f, 1.0f);
			monoPixels[i] = toneCurve[(int)(value * lastEntry + 0.5f)];
		}
	}
	else
	{
		const float gain = parameters.getFloatValue(5) / 65535.0f;
		for (size_t i = 0; i < source.size(); ++i)
		{
			const float ir = source[i];
			const float value = std::isfinite(ir) ?
				ofClamp(ir * gain, 0.0f, 1.0f) : 0.0f;
			monoPixels[i] = toneCurve[(int)(value * lastEntry + 0.5f)];
		}
	}
	sourceTexture.loadData(monoPixels);
}

void JPbox_kinect2::drawSourceTexture()
{
	if (!sourceTexture.isAllocated()) return;
	float width = fbo.getWidth();
	float height = fbo.getHeight();
	float drawX = 0.0f;
	float drawY = 0.0f;
	if (!parameters.getBoolValue(2))
	{
		const float scale = std::min(width / sourceTexture.getWidth(),
			height / sourceTexture.getHeight());
		width = sourceTexture.getWidth() * scale;
		height = sourceTexture.getHeight() * scale;
		drawX = (fbo.getWidth() - width) * 0.5f;
		drawY = (fbo.getHeight() - height) * 0.5f;
	}
	ofPushMatrix();
	if (parameters.getBoolValue(0))
	{
		ofTranslate(fbo.getWidth(), 0.0f);
		ofScale(-1.0f, 1.0f);
		drawX = fbo.getWidth() - drawX - width;
	}
	if (parameters.getBoolValue(7))
	{
		ofTranslate(0.0f, fbo.getHeight());
		ofScale(1.0f, -1.0f);
		drawY = fbo.getHeight() - drawY - height;
	}
	sourceTexture.draw(drawX, drawY, width, height);
	ofPopMatrix();
}

void JPbox_kinect2::updateFBO()
{
	if (!onoff.boolValue)
	{
		JPbox::updateFBO();
		return;
	}
	// Rect mode is global and this runs during update(), so it inherits
	// whatever the last draw left behind. drawSourceTexture computes drawX/drawY
	// as a TOP-LEFT corner, and ofTexture::draw honours the rect mode - under
	// OF_RECTMODE_CENTER the frame is centred on that corner instead, leaving
	// only its bottom-right quarter inside the FBO.
	//
	// Invisible in this box's own thumbnail, but when the kinect IS the active
	// render the node background is drawn from this FBO, so a quarter-filled
	// FBO paints a quarter-filled canvas. It reads as intermittent because it
	// depends on what drew last: clicking any box changes the order and the
	// next composite comes out right.
	//
	// Same defect 7f59ec0 fixed in JPbox_preset::renderActiveRender. An audit
	// of every fbo.begin() in the box types found this as the only remaining
	// one - the rest already set it (jp_box_cam.cpp:335 is the closest twin).
	ofSetRectMode(OF_RECTMODE_CORNER);
	fbo.begin();
	ofClear(0, 0, 0, 255);
	ofSetColor(255);
	drawSourceTexture();
	fbo.end();
}

void JPbox_kinect2::draw()
{
	JPbox::draw();
	ofSetColor(255);
	fbo.draw(x, y + padding_top / 2.0f - 3.0f, fbowidth, fboheight);
	JPbox::draw_outlet();

	const string badge = getStreamLabel() + "  " + getCaptureStatus();
	string visible = badge;
	while (visible.size() > 4 &&
		jp_constants::p_font.stringWidth(visible) > fbowidth - 6.0f)
	{
		visible.pop_back();
	}
	if (visible != badge) visible += "..";
	// Push/pop: the rect mode is global GL-ish state that every later drawer
	// inherits, and leaving it on CORNER moved anything that draws centred.
	ofPushStyle();
	ofSetRectMode(OF_RECTMODE_CORNER);
	ofSetColor(COL_BG_INPUT, 220);
	ofDrawRectangle(x - fbowidth / 2.0f,
		y + padding_top / 2.0f - 3.0f + fboheight - 17.0f,
		fbowidth, 17.0f);
	ofSetColor(getCaptureStatus() == "STREAMING" ?
		COL_ACCENT_GREEN : COL_ACCENT_GOLD);
	jp_constants::p_font.drawString(visible,
		x - fbowidth / 2.0f + 3.0f,
		y + padding_top / 2.0f - 3.0f + fboheight - 4.0f);
	ofPopStyle();
}

void JPbox_kinect2::shutdownSharedCapture()
{
	shared_ptr<KinectV2CaptureSource> source;
	{
		lock_guard<mutex> lock(sharedCaptureMutex);
		source = sharedCapture.lock();
	}
	if (source) source->stop();
}

void JPbox_kinect2::setCaptureActive(bool active)
{
	if (active)
	{
		if (capture || cleared) return;
		lastFrameVersion = builtFrameVersion = 0;
		builtSettingsVersion = 0;
		capture = acquireSharedCapture();
	}
	else
	{
		capture.reset();
		rawColor.reset();
		rawMono.reset();
	}
}

void JPbox_kinect2::clear()
{
	if (cleared) return;
	cleared = true;
	capture.reset();
	sourceTexture.clear();
	monoPixels.clear();
	rawColor.reset();
	rawMono.reset();
	JPbox::clear();
}

void JPbox_kinect2::saveCustomState(ofXml &boxNode) const
{
	auto state = boxNode.appendChild("kinect2");
	state.appendChild("stream").set((int)stream);
}

void JPbox_kinect2::loadCustomState(const ofXml &boxNode)
{
	auto state = boxNode.getChild("kinect2");
	if (state)
	{
		setStream((Stream)ofClamp(state.getChild("stream").getIntValue(), 0, 2));
	}
}

void JPbox_kinect2::copyCustomStateFrom(const JPbox *source)
{
	const auto *kinect = dynamic_cast<const JPbox_kinect2 *>(source);
	if (kinect != nullptr) setStream(kinect->getStream());
}

vector<string> JPbox_kinect2::inspectorChoiceLabels() const
{
	return {"COLOR", "DEPTH", "IR"};
}

int JPbox_kinect2::inspectorChoice() const
{
	return (int)stream;
}

void JPbox_kinect2::setInspectorChoice(int choice)
{
	setStream((Stream)choice);
}

string JPbox_kinect2::inspectorChoiceStatus() const
{
	return getCaptureStatus();
}

JPbox_kinect2::Stream JPbox_kinect2::getStream() const
{
	return stream;
}

void JPbox_kinect2::setStream(Stream value)
{
	stream = (Stream)ofClamp((int)value, 0, 2);
	// Force a refetch and a rebuild: the cached picture belongs to the stream
	// we are leaving.
	lastFrameVersion = 0;
	builtFrameVersion = 0;
	rawColor.reset();
	rawMono.reset();
}

string JPbox_kinect2::getStreamLabel() const
{
	if (stream == DEPTH) return "DEPTH";
	if (stream == INFRARED) return "IR";
	return "COLOR";
}

string JPbox_kinect2::getCaptureStatus() const
{
	return capture ? capture->status() : "NOT AVAILABLE";
}

void JPbox_kinect2::requestReconnect()
{
	if (capture) capture->reconnect();
}

bool JPbox_kinect2::isDriverAvailable()
{
#if defined(GUIPPER_KINECT_SDK) || defined(KINECT2)
	return true;
#else
	// Sin la SDK 2.0 compilada, Azure es la fuente posible: se informa
	// disponible cuando hay SDK y dispositivo para que Manos/Publico puedan
	// elegir la fuente Kinect en vez de aparecer deshabilitados.
	return jp_kinect_azure::available() && jp_kinect_azure::deviceCount() > 0;
#endif
}

// --- Fuente de captura -----------------------------------------------------

JPbox_kinect2::Source JPbox_kinect2::captureSource()
{
	int value = sharedSourceIndex.load();
	if (value < 0)
	{
		value = readSourceFromProfile();
		sharedSourceIndex.store(value);
	}
	return value == 1 ? Source::Azure : Source::KinectV2;
}

void JPbox_kinect2::setCaptureSource(Source value)
{
	const int index = value == Source::Azure ? 1 : 0;
	const int current = captureSource() == Source::Azure ? 1 : 0;
	if (current == index) return;
	sharedSourceIndex.store(index);
	try
	{
		jp::atomicWrite(sourceFile(), index == 1 ? "azure" : "v2");
	}
	catch (const std::exception &error)
	{
		ofLogWarning("kinect") << "no se pudo guardar la fuente de captura: " << error.what();
	}
	// El worker vuelve a leer la fuente en cada intento de apertura, asi que
	// alcanza con despertarlo para que cambie de dispositivo.
	if (auto source = sharedCapture.lock()) source->reconnect();
	ofLogNotice("kinect") << "fuente de captura: " << (index == 1 ? "AZURE" : "KINECT V2");
}

vector<string> JPbox_kinect2::sourceLabels()
{
	return {"KINECT 2", "AZURE"};
}

bool JPbox_kinect2::sourceAvailable(Source value)
{
	if (value == Source::Azure)
		return jp_kinect_azure::available() && jp_kinect_azure::deviceCount() > 0;
#if defined(GUIPPER_KINECT_SDK) || defined(KINECT2)
	return true;
#else
	return false;
#endif
}

string JPbox_kinect2::sourceStatus(Source value)
{
	if (value != Source::Azure) return isDriverAvailable() ? "KINECT V2" : "SIN RUNTIME";
	if (!jp_kinect_azure::available()) return "AZURE: FALTA LA SDK";
	const int count = jp_kinect_azure::deviceCount();
	if (count <= 0) return "AZURE: SIN DISPOSITIVO";
	return "AZURE: " + ofToString(count) + " CONECTADA";
}

// --- Raw depth tap ---------------------------------------------------------
// KinectV2CaptureSource is file local, so boxes that are not a JPbox_kinect2
// reach the device through these instead of constructing their own.

shared_ptr<KinectV2CaptureSource> JPbox_kinect2::acquireSharedCapture()
{
	return KinectV2CaptureSource::acquire();
}

JPbox_kinect2::MonoFrame JPbox_kinect2::acquireRawDepth(
	const shared_ptr<KinectV2CaptureSource> &source, uint64_t &version)
{
	if (!source) return nullptr;
	return source->acquireDepthFrame(version);
}

JPbox_kinect2::DepthIntrinsics JPbox_kinect2::depthIntrinsics(
	const shared_ptr<KinectV2CaptureSource> &source)
{
	if (!source) return DepthIntrinsics();
	return source->intrinsics();
}

string JPbox_kinect2::captureStatus(
	const shared_ptr<KinectV2CaptureSource> &source)
{
	return source ? source->status() : "NOT AVAILABLE";
}

int JPbox_kinect2::depthWidth()
{
	return kDepthWidth;
}

int JPbox_kinect2::depthHeight()
{
	return kDepthHeight;
}

std::shared_ptr<void> JPbox_kinect2::handLease(const shared_ptr<KinectV2CaptureSource> &s,bool infrared){if(!s)return {};auto &users=infrared?s->irHandUsers:s->handUsers;++users;return std::shared_ptr<void>(s.get(),[s,infrared](void*){--(infrared?s->irHandUsers:s->handUsers);});}
std::shared_ptr<const jp_hand::Frame> JPbox_kinect2::handFrame(const shared_ptr<KinectV2CaptureSource> &s,bool infrared){return s?s->handSnapshot(infrared):nullptr;}
void JPbox_kinect2::reconnectShared(const shared_ptr<KinectV2CaptureSource> &s){if(s)s->reconnect();}

std::shared_ptr<void> JPbox_kinect2::audienceLease(const shared_ptr<KinectV2CaptureSource> &s){if(!s)return {}; ++s->audienceUsers;return std::shared_ptr<void>(s.get(),[s](void*){--s->audienceUsers;});}
std::shared_ptr<const jp_hand::Frame> JPbox_kinect2::audienceFrame(const shared_ptr<KinectV2CaptureSource> &s){return s?s->audienceSnapshot():nullptr;}
