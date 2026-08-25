#pragma once

// The IDS peak SDK is only available on Linux. On any other platform (e.g.
// macOS) the <peak/...> headers do not exist, so this addon compiles to
// nothing and callers are expected to guard usage behind OMNIVISU_NO_CAMERA.
#if !defined(__APPLE__)

#include "ofMain.h"
#include "ofxGui.h"

#include <peak/peak.hpp>
#include <peak_ipl/peak_ipl.hpp>
#include <peak/converters/peak_buffer_converter_ipl.hpp>

#include <atomic>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

namespace ofxIdsPeak {

/// How frames are handed off from the capture thread to the main thread.
enum class ProcessingMode {
	ProcessAll = 0, ///< Every captured frame is converted and queued (default).
	LatestOnly = 1  ///< Under backlog, only the newest camera buffer is converted.
};

/// Converted pixel layout exposed via getPixels() / texture upload.
enum class OutputFormat {
	RGBA = 0, ///< RGBA8 / OF_IMAGE_COLOR_ALPHA / GL_RGBA (default, render-friendly).
	RGB = 1,  ///< RGB8 / OF_IMAGE_COLOR / GL_RGB (OpenCV-friendly).
	Mono = 2  ///< Mono8 / OF_IMAGE_GRAYSCALE / GL_LUMINANCE (fastest CV path).
};

/// Which physical device a Grabber should open. Lets two grabbers map
/// deterministically to specific cameras instead of "first openable".
enum class DeviceSelect {
	Any = 0,   ///< First openable device (legacy behavior).
	Serial,    ///< Match DeviceDescriptor::SerialNumber() == value.
	Model,     ///< Match DeviceDescriptor::ModelName() containing value.
	Index      ///< Pick the Nth openable device (0-based).
};

class Grabber : public ofThread {
public:
	struct Parameters {
		ofParameterGroup group{"ofxIdsPeak"};
		ofParameter<bool> exposureAuto{"exposure auto", true};
		ofParameter<float> exposureUs{"exposure (us)", 10000, 50, 100000};
		ofParameter<bool> gainAuto{"gain auto", true};
		ofParameter<float> gain{"gain", 1.0f, 1.0f, 16.0f};
		ofParameter<float> gamma{"gamma", 1.0f, 0.3f, 3.0f};
		ofParameter<float> wbR{"wb red", 1.0f, 0.0f, 8.0f};
		ofParameter<float> wbG{"wb green", 1.0f, 0.0f, 8.0f};
		ofParameter<float> wbB{"wb blue", 1.0f, 0.0f, 8.0f};
		ofParameter<bool> wbAuto{"wb auto", true};
		ofParameter<float> fps{"fps cap", 50.0f, 1.0f, 120.0f};
		ofParameter<float> blackLevel{"black level", 0.0f, -32.0f, 255.0f};
		ofParameter<bool> reverseX{"reverse x", false};
		ofParameter<bool> reverseY{"reverse y", false};
		ofParameter<float> saturation{"saturation", 1.0f, 0.0f, 2.0f};
		ofParameter<float> sharpness{"sharpness", 0.0f, 0.0f, 4.0f};
		ofParameter<float> exposureAutoUpperUs{"exposure auto upper (us)", 100000.0f, 50.0f, 1000000.0f};
		ofParameter<float> exposureAutoLowerUs{"exposure auto lower (us)", 50.0f, 10.0f, 100000.0f};
		ofParameter<float> gainAutoUpper{"gain auto upper", 16.0f, 1.0f, 64.0f};
		ofParameter<float> gainAutoLower{"gain auto lower", 1.0f, 1.0f, 32.0f};
		/// 0 = ProcessAll, 1 = LatestOnly
		ofParameter<int> processingMode{"processing mode", 0, 0, 1};
		/// 0 = RGBA, 1 = RGB, 2 = Mono
		ofParameter<int> outputFormat{"output format", 0, 0, 2};
	};

	Grabber();
	~Grabber() override;

	/// Opens the selected device and starts acquisition. Retryable: a failed
	/// attempt (e.g. camera not plugged in yet) releases the device but keeps
	/// the grabber usable, so calling setup() again later can succeed once the
	/// hardware appears. Returns true when already initialized. BLOCKS for the
	/// duration of device enumeration/open; prefer setupAsync() for retries.
	bool setup();
	/// Runs the same open sequence as setup() on a background thread, so
	/// device enumeration and open (which take up to several seconds) never
	/// stall the main/GL thread. No-op while already initialized or while an
	/// attempt is still running. Success is observable via isInitialized().
	void setupAsync();
	/// True while a setupAsync() attempt is running on the init thread.
	bool isSetupRunning() const { return setupRunning.load(); }
	void update();
	void close();

	bool isInitialized() const { return initialized; }
	bool isFrameNew() const { return frameNew; }
	const ofTexture& getTexture() const { return texture; }
	const ofPixels& getPixels() const { return latestPixels; }

	unsigned int getFrameCounter() const { return frameCounter.load(); }
	unsigned int getErrorCounter() const { return errorCounter.load(); }
	unsigned int getDroppedFrameCounter() const { return droppedFrameCounter.load(); }

	ProcessingMode getProcessingMode() const;
	void setProcessingMode(ProcessingMode mode);

	OutputFormat getOutputFormat() const;
	void setOutputFormat(OutputFormat format);

	/// Opt-in preset: LatestOnly + RGB (does not change camera exposure/WB or app vsync).
	void applyLowLatencyPreset(OutputFormat format = OutputFormat::RGB);

	/// Bracket a bulk write into `parameters.group` (e.g. ofDeserialize on
	/// config reload). beginParameterBatch() detaches the per-parameter
	/// listeners so the write does not trigger a storm of applyParameters()
	/// and, critically, a reconfigureOutputFormat() buffer realloc that would
	/// race the live capture thread and crash. endParameterBatch() re-attaches
	/// the listeners and applies the tunable camera parameters exactly once
	/// (output format / buffer layout are intentionally left untouched).
	void beginParameterBatch();
	void endParameterBatch();

	/// Choose which physical camera setup() opens. Must be called before setup().
	/// value is the serial/model string; index is used only for DeviceSelect::Index.
	void setDeviceSelector(DeviceSelect mode, const std::string & value = "", int index = 0);

	void setRawMode(bool enabled);
	bool getRawMode() const { return rawMode; }

	Parameters parameters;

protected:
	void threadedFunction() override;

private:
	struct OutputFormatInfo {
		peak::ipl::PixelFormatName peakFormat;
		ofImageType ofType;
	};

	/// The full open sequence shared by setup() and setupAsync(). May run on
	/// the init thread, so it must not touch GL state (texture) or
	/// latestPixels directly; display-side effects go through the
	/// displayClearRequested / textureReallocRequested flags that update()
	/// (main thread) consumes.
	bool setupInternal();
	bool openDevice();
	void closeDevice();
	/// Releases the device/stream/capture thread but keeps the peak library
	/// reference, the frame channel and the parameter listeners alive, so the
	/// grabber can re-open later (hot-plug). Requests a display clear so the
	/// downstream "waiting for camera" states re-engage instead of freezing
	/// on the last frame. Safe to call from the init thread.
	void teardownDevice();
	bool configureDevice();
	bool startAcquisition();
	void stopAcquisition();
	void applyParameters();
	void rebuildAvailableParameters();
	bool nodeExists(const std::string & name) const;
	void applyGainManual();
	void registerParameterListeners();
	void reconfigureOutputFormat();
	void allocatePixelBuffers();
	ofPixels& acquireConversionBuffer();
	OutputFormatInfo getOutputFormatInfo() const;
	OutputFormatInfo getOutputFormatInfo(OutputFormat format) const;

	std::shared_ptr<peak::core::Device> device;
	std::shared_ptr<peak::core::DataStream> dataStream;
	std::shared_ptr<peak::core::NodeMap> nodemapRemoteDevice;

	std::unique_ptr<peak::ipl::ImageConverter> imageConverter;

	ofThreadChannel<ofPixels> frameChannel;
	ofTexture texture;
	ofPixels latestPixels;

	/// Rotating pool used by the capture thread for IPL conversion (no per-frame alloc).
	std::vector<ofPixels> conversionPool;
	size_t conversionPoolIndex = 0;
	/// Handoff buffer moved into frameChannel (reallocated after each send).
	ofPixels channelSendBuffer;

	std::mutex nodemapMutex;

	std::atomic<bool> initialized{false};
	std::atomic<bool> acquisitionRunning{false};
	std::atomic<bool> frameNew{false};
	std::atomic<unsigned int> frameCounter{0};
	std::atomic<unsigned int> errorCounter{0};
	std::atomic<unsigned int> droppedFrameCounter{0};

	/// Set by the capture thread after kMaxConsecutiveCaptureErrors failures
	/// in a row (typically an unplugged camera); update() then tears the
	/// device down so a later setup() can reconnect.
	std::atomic<bool> deviceLost{false};
	std::atomic<unsigned int> consecutiveCaptureErrors{0};

	/// Background open (setupAsync). initThread is joined before a new
	/// attempt starts and in close(); setupRunning guards double-starts.
	std::thread initThread;
	std::atomic<bool> setupRunning{false};
	/// Cross-thread requests consumed by update() on the main/GL thread:
	/// clear the displayed pixels/texture (device torn down), and force a
	/// texture reallocation on the next frame (buffer layout changed).
	std::atomic<bool> displayClearRequested{false};
	std::atomic<bool> textureReallocRequested{false};

	/// True while this instance holds a reference on the (process-wide,
	/// refcounted) peak library.
	bool peakLibraryInitialized = false;
	bool rawMode = false;

	/// rebuildAvailableParameters() only runs during the FIRST setup()
	/// attempt: on a late (hot-plug) open the GUI/JSON already own the
	/// parameter group and a rebuild would clear it under them.
	bool firstSetupAttemptDone = false;
	/// Rate-limits "no device" retry logging: warn once per failure onset,
	/// verbose afterwards, reset on a successful open.
	bool openFailureLogged = false;
	/// Signature of the last enumerated device list, so retries only log the
	/// list when it actually changed.
	std::string lastEnumSignature;

	static constexpr unsigned int kMaxConsecutiveCaptureErrors = 5;

	DeviceSelect deviceSelect = DeviceSelect::Any;
	std::string deviceSelectValue;
	int deviceSelectIndex = 0;

	size_t imageWidth = 0;
	size_t imageHeight = 0;
	peak::ipl::PixelFormatName inputPixelFormat;
	OutputFormatInfo activeOutputFormat{};

	ofEventListeners parameterListeners;

	static constexpr size_t kConversionPoolSize = 3;
};

} // namespace ofxIdsPeak

#endif // !defined(__APPLE__)
