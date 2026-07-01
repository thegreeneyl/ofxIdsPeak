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

	bool setup();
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

	bool openDevice();
	void closeDevice();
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

	bool peakLibraryInitialized = false;
	bool rawMode = false;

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
