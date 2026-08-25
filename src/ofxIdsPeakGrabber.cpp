#include "ofxIdsPeakGrabber.h"

// The IDS peak SDK is Linux-only; on other platforms this whole translation
// unit compiles to nothing (see the matching guard in the header).
#if !defined(__APPLE__)

#include <algorithm>
#include <cctype>
#include <cstring>

#if defined(TARGET_LINUX)
#include <cstdlib>
#include <filesystem>
#endif

namespace ofxIdsPeak {

namespace {

template<typename NodeT>
std::shared_ptr<NodeT> findNode(const std::shared_ptr<peak::core::NodeMap>& nodemap, const std::string& name) {
	return nodemap->FindNode<NodeT>(name);
}

float clampFloat(float value, float minValue, float maxValue) {
	return std::max(minValue, std::min(maxValue, value));
}

ProcessingMode processingModeFromInt(int value) {
	return value == static_cast<int>(ProcessingMode::LatestOnly) ? ProcessingMode::LatestOnly : ProcessingMode::ProcessAll;
}

OutputFormat outputFormatFromInt(int value) {
	switch (value) {
	case static_cast<int>(OutputFormat::RGB):
		return OutputFormat::RGB;
	case static_cast<int>(OutputFormat::Mono):
		return OutputFormat::Mono;
	default:
		return OutputFormat::RGBA;
	}
}

int processingModeToInt(ProcessingMode mode) {
	return static_cast<int>(mode);
}

int outputFormatToInt(OutputFormat format) {
	return static_cast<int>(format);
}

// Process-wide peak library lifetime, shared by all Grabber instances. The
// library must stay initialized as long as ANY grabber uses it: a per-grabber
// Library::Close() (the old behavior) would shut it down under a sibling
// camera that is still capturing. The same mutex also serializes
// DeviceManager::Update() + OpenDevice so two grabbers can't enumerate/claim
// devices concurrently.
std::mutex& peakLibraryMutex() {
	static std::mutex m;
	return m;
}

int gPeakLibraryRefCount = 0; // guarded by peakLibraryMutex()

bool acquirePeakLibraryRef() {
	std::lock_guard<std::mutex> lock(peakLibraryMutex());
	if (gPeakLibraryRefCount == 0) {
		try {
			peak::Library::Initialize();
		} catch (const std::exception& e) {
			ofLogError("ofxIdsPeak") << "Library::Initialize failed: " << e.what();
			return false;
		}
	}
	++gPeakLibraryRefCount;
	return true;
}

void releasePeakLibraryRef() {
	std::lock_guard<std::mutex> lock(peakLibraryMutex());
	if (gPeakLibraryRefCount <= 0) {
		return;
	}
	if (--gPeakLibraryRefCount == 0) {
		try {
			peak::Library::Close();
		} catch (const std::exception& e) {
			ofLogWarning("ofxIdsPeak") << "Library::Close failed: " << e.what();
		}
	}
}

#if defined(TARGET_LINUX)
namespace fs = std::filesystem;

bool gentl64PathUnsetOrEmpty() {
	const char* p = std::getenv("GENICAM_GENTL64_PATH");
	if (p == nullptr) {
		return true;
	}
	while (*p != '\0' && std::isspace(static_cast<unsigned char>(*p))) {
		++p;
	}
	return *p == '\0';
}

bool directoryHasCti(const char* path) {
	try {
		if (!fs::is_directory(path)) {
			return false;
		}
		for (const auto& entry : fs::directory_iterator(path)) {
			if (!entry.is_regular_file()) {
				continue;
			}
			std::string ext = entry.path().extension().string();
			std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			if (ext == ".cti") {
				return true;
			}
		}
	} catch (...) {
	}
	return false;
}

void ensureGenicamGentl64Path() {
	if (!gentl64PathUnsetOrEmpty()) {
		return;
	}
	static const char* candidates[] = {
		"/usr/local/lib/x86_64-linux-gnu/ids-peak/cti",
		"/usr/lib/x86_64-linux-gnu/ids-peak/cti",
		"/opt/ids-peak/lib/cti",
	};
	for (const char* dir : candidates) {
		if (!fs::is_directory(dir)) {
			continue;
		}
		if (!directoryHasCti(dir)) {
			continue;
		}
		if (setenv("GENICAM_GENTL64_PATH", dir, 1) != 0) {
			ofLogWarning("ofxIdsPeak") << "setenv GENICAM_GENTL64_PATH failed for " << dir;
			continue;
		}
		ofLogNotice("ofxIdsPeak") << "GENICAM_GENTL64_PATH was unset; using " << dir;
		return;
	}
	for (const char* dir : candidates) {
		if (!fs::is_directory(dir)) {
			continue;
		}
		if (setenv("GENICAM_GENTL64_PATH", dir, 1) != 0) {
			ofLogWarning("ofxIdsPeak") << "setenv GENICAM_GENTL64_PATH failed for " << dir;
			continue;
		}
		ofLogNotice("ofxIdsPeak") << "GENICAM_GENTL64_PATH was unset; using " << dir << " (no .cti files found in scan)";
		return;
	}
	ofLogWarning("ofxIdsPeak") << "GENICAM_GENTL64_PATH is unset and no default CTI directory was found; set it to your ids-peak .../cti folder";
}
#endif

} // namespace

Grabber::Grabber() {
	parameters.group.add(parameters.exposureAuto);
	parameters.group.add(parameters.exposureUs);
	parameters.group.add(parameters.gainAuto);
	parameters.group.add(parameters.gain);
	parameters.group.add(parameters.gamma);
	parameters.group.add(parameters.wbAuto);
	parameters.group.add(parameters.wbR);
	parameters.group.add(parameters.wbG);
	parameters.group.add(parameters.wbB);
	parameters.group.add(parameters.fps);
	parameters.group.add(parameters.blackLevel);
	parameters.group.add(parameters.reverseX);
	parameters.group.add(parameters.reverseY);
	parameters.group.add(parameters.saturation);
	parameters.group.add(parameters.sharpness);
	parameters.group.add(parameters.exposureAutoUpperUs);
	parameters.group.add(parameters.exposureAutoLowerUs);
	parameters.group.add(parameters.gainAutoUpper);
	parameters.group.add(parameters.gainAutoLower);
	parameters.group.add(parameters.processingMode);
	parameters.group.add(parameters.outputFormat);
}

Grabber::~Grabber() {
	close();
}

ProcessingMode Grabber::getProcessingMode() const {
	return processingModeFromInt(parameters.processingMode.get());
}

void Grabber::setProcessingMode(ProcessingMode mode) {
	parameters.processingMode = processingModeToInt(mode);
}

OutputFormat Grabber::getOutputFormat() const {
	return outputFormatFromInt(parameters.outputFormat.get());
}

void Grabber::setOutputFormat(OutputFormat format) {
	parameters.outputFormat = outputFormatToInt(format);
	if (initialized) {
		reconfigureOutputFormat();
	}
}

void Grabber::applyLowLatencyPreset(OutputFormat format) {
	setProcessingMode(ProcessingMode::LatestOnly);
	setOutputFormat(format);
}

void Grabber::setRawMode(bool enabled) {
	rawMode = enabled;
}

void Grabber::setDeviceSelector(DeviceSelect mode, const std::string& value, int index) {
	deviceSelect = mode;
	deviceSelectValue = value;
	deviceSelectIndex = index;
}

Grabber::OutputFormatInfo Grabber::getOutputFormatInfo() const {
	return getOutputFormatInfo(getOutputFormat());
}

Grabber::OutputFormatInfo Grabber::getOutputFormatInfo(OutputFormat format) const {
	OutputFormatInfo info{};
	switch (format) {
	case OutputFormat::RGB:
		info.peakFormat = peak::ipl::PixelFormatName::RGB8;
		info.ofType = OF_IMAGE_COLOR;
		break;
	case OutputFormat::Mono:
		info.peakFormat = peak::ipl::PixelFormatName::Mono8;
		info.ofType = OF_IMAGE_GRAYSCALE;
		break;
	case OutputFormat::RGBA:
	default:
		info.peakFormat = peak::ipl::PixelFormatName::RGBa8;
		info.ofType = OF_IMAGE_COLOR_ALPHA;
		break;
	}
	return info;
}

void Grabber::allocatePixelBuffers() {
	activeOutputFormat = getOutputFormatInfo();

	conversionPool.clear();
	conversionPool.resize(kConversionPoolSize);
	for (auto& pixels : conversionPool) {
		pixels.allocate(imageWidth, imageHeight, activeOutputFormat.ofType);
	}
	conversionPoolIndex = 0;

	// latestPixels/texture are main-thread state and this may run on the init
	// thread: latestPixels is simply replaced by the first arriving frame, and
	// update() reallocates the texture when this flag (or a size change) says
	// the buffer layout changed.
	textureReallocRequested = true;
}

void Grabber::reconfigureOutputFormat() {
	if (imageWidth == 0 || imageHeight == 0) {
		return;
	}

	allocatePixelBuffers();
	channelSendBuffer.clear();

	if (imageConverter && nodemapRemoteDevice) {
		try {
			std::lock_guard<std::mutex> lock(nodemapMutex);
			imageConverter->PreAllocateConversion(
				inputPixelFormat,
				activeOutputFormat.peakFormat,
				imageWidth,
				imageHeight,
				1);
		} catch (const std::exception& e) {
			ofLogWarning("ofxIdsPeak") << "reconfigureOutputFormat failed: " << e.what();
		}
	}
}

bool Grabber::setup() {
	if (setupRunning.load()) {
		// An async attempt is in flight; don't run a second open concurrently.
		return initialized.load();
	}
	return setupInternal();
}

void Grabber::setupAsync() {
	if (initialized.load() || setupRunning.exchange(true)) {
		return;
	}
	// Reap the previous (finished) attempt before launching a new one.
	if (initThread.joinable()) {
		initThread.join();
	}
	initThread = std::thread([this] {
		setupInternal();
		setupRunning = false;
	});
}

bool Grabber::setupInternal() {
	if (initialized) {
		return true;
	}

#if defined(TARGET_LINUX)
	ensureGenicamGentl64Path();
#endif

	if (!peakLibraryInitialized) {
		if (!acquirePeakLibraryRef()) {
			firstSetupAttemptDone = true;
			return false;
		}
		peakLibraryInitialized = true;
	}

	// Failed attempts release the device but NOT the library or the frame
	// channel, so a later setup() (hot-plug retry) starts from a clean slate.
	bool ok = openDevice();
	if (ok) {
		ok = configureDevice();
	}
	if (ok) {
		registerParameterListeners();
		applyParameters();
		ok = startAcquisition();
	}
	firstSetupAttemptDone = true;
	if (!ok) {
		teardownDevice();
		return false;
	}

	openFailureLogged = false;
	consecutiveCaptureErrors = 0;
	deviceLost = false;
	acquisitionRunning = true;
	startThread();
	initialized = true;
	return true;
}

void Grabber::update() {
	// Capture thread flagged a lost device (unplug): release it here on the
	// main thread so a later setup() can reconnect once it reappears.
	if (deviceLost.load()) {
		ofLogWarning("ofxIdsPeak") << "device lost after repeated acquisition errors; "
			<< "releasing camera and waiting for reconnect";
		teardownDevice();
	}

	// Deferred display clear from teardownDevice(): executed here because
	// teardown may run on the init thread, and the texture (GL) plus
	// latestPixels (read by the app all over the main thread) must only be
	// touched from the main thread.
	if (displayClearRequested.exchange(false)) {
		latestPixels.clear();
		texture.clear();
	}

	frameNew = false;

	ofPixels received;
	bool gotFrame = false;

	if (getProcessingMode() == ProcessingMode::LatestOnly) {
		while (frameChannel.tryReceive(received)) {
			latestPixels = std::move(received);
			gotFrame = true;
		}
	} else if (frameChannel.tryReceive(received)) {
		latestPixels = std::move(received);
		gotFrame = true;
	}

	if (gotFrame) {
		if (textureReallocRequested.exchange(false)
			|| !texture.isAllocated()
			|| texture.getWidth() != static_cast<int>(latestPixels.getWidth())
			|| texture.getHeight() != static_cast<int>(latestPixels.getHeight())) {
			texture.clear();
			texture.allocate(latestPixels);
		}
		texture.loadData(latestPixels);
		frameNew = true;
	}
}

void Grabber::teardownDevice() {
	if (isThreadRunning()) {
		acquisitionRunning = false;
		stopAcquisition();
		stopThread();
		waitForThread(false);
	} else if (acquisitionRunning) {
		stopAcquisition();
	}

	closeDevice();

	// Drop stale frames, and ask update() (main/GL thread) to clear the
	// displayed pixels/texture so the app's "waiting for camera" state
	// re-engages instead of freezing on the last frame. Texture/latestPixels
	// are NOT touched here: teardown may run on the init thread.
	{
		ofPixels discarded;
		while (frameChannel.tryReceive(discarded)) {}
	}
	displayClearRequested = true;

	initialized = false;
	acquisitionRunning = false;
	deviceLost = false;
	consecutiveCaptureErrors = 0;
}

void Grabber::close() {
	// Wait for a possibly in-flight async open before tearing down. Attempts
	// are bounded (enumeration + open), so this join terminates.
	if (initThread.joinable()) {
		initThread.join();
	}

	teardownDevice();

	parameterListeners.unsubscribeAll();

	if (peakLibraryInitialized) {
		releasePeakLibraryRef();
		peakLibraryInitialized = false;
	}

	frameChannel.close();
	conversionPool.clear();
	channelSendBuffer.clear();
}

bool Grabber::openDevice() {
	// One-shot warning per failure onset, verbose while the failure persists
	// (hot-plug retries run every couple of seconds and must not flood).
	auto logOpenFailure = [this](const std::string& msg) {
		if (openFailureLogged) {
			ofLogVerbose("ofxIdsPeak") << msg;
		} else {
			ofLogWarning("ofxIdsPeak") << msg << " - will keep retrying";
			openFailureLogged = true;
		}
	};

	try {
		// Serialize enumeration/open across grabbers: DeviceManager is a
		// process-wide singleton and two eyes may retry around the same time.
		std::lock_guard<std::mutex> enumLock(peakLibraryMutex());

		auto& deviceManager = peak::DeviceManager::Instance();
		deviceManager.Update();

		const auto& devices = deviceManager.Devices();
		if (devices.empty()) {
			lastEnumSignature.clear();
			logOpenFailure("No IDS peak device found");
			return false;
		}

		// Safe identifier readers: the descriptor may throw for unsupported
		// fields depending on the transport layer, so default to empty.
		auto serialOf = [](const auto& desc) -> std::string {
			try { return desc->SerialNumber(); } catch (const std::exception&) { return {}; }
		};
		auto modelOf = [](const auto& desc) -> std::string {
			try { return desc->ModelName(); } catch (const std::exception&) { return {}; }
		};

		// Log every enumerated device so users can discover the serial/model
		// strings to put into the per-eye JSON "camera" block. Retries only
		// log when the device list actually changed.
		std::string enumSignature;
		for (const auto& d : devices) {
			enumSignature += serialOf(d) + "|" + modelOf(d) + "|"
				+ (d->IsOpenable() ? "1" : "0") + ";";
		}
		if (enumSignature != lastEnumSignature) {
			lastEnumSignature = enumSignature;
			for (size_t i = 0; i < devices.size(); ++i) {
				ofLogNotice("ofxIdsPeak") << "device[" << i << "] serial='" << serialOf(devices[i])
					<< "' model='" << modelOf(devices[i]) << "' openable="
					<< (devices[i]->IsOpenable() ? "yes" : "no");
			}
		}

		int openableSeen = 0;
		for (const auto& candidate : devices) {
			if (!candidate->IsOpenable()) {
				continue;
			}

			bool match = false;
			switch (deviceSelect) {
			case DeviceSelect::Serial:
				match = !deviceSelectValue.empty() && serialOf(candidate) == deviceSelectValue;
				break;
			case DeviceSelect::Model:
				match = !deviceSelectValue.empty()
					&& modelOf(candidate).find(deviceSelectValue) != std::string::npos;
				break;
			case DeviceSelect::Index:
				match = (openableSeen == deviceSelectIndex);
				break;
			case DeviceSelect::Any:
			default:
				match = true;
				break;
			}
			++openableSeen;

			if (match) {
				device = candidate->OpenDevice(peak::core::DeviceAccessType::Control);
				ofLogNotice("ofxIdsPeak") << "opened device serial='" << serialOf(candidate)
					<< "' model='" << modelOf(candidate) << "'";
				break;
			}
		}

		if (!device) {
			logOpenFailure("No matching openable IDS peak device found"
				" (select mode=" + std::to_string(static_cast<int>(deviceSelect))
				+ " value='" + deviceSelectValue + "' index=" + std::to_string(deviceSelectIndex) + ")");
			return false;
		}

		const auto dataStreams = device->DataStreams();
		if (dataStreams.empty()) {
			ofLogError("ofxIdsPeak") << "Device has no data stream";
			device.reset();
			return false;
		}

		dataStream = dataStreams.at(0)->OpenDataStream();
		nodemapRemoteDevice = device->RemoteDevice()->NodeMaps().at(0);

		try {
			findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "UserSetSelector")->SetCurrentEntry("Default");
			findNode<peak::core::nodes::CommandNode>(nodemapRemoteDevice, "UserSetLoad")->Execute();
			findNode<peak::core::nodes::CommandNode>(nodemapRemoteDevice, "UserSetLoad")->WaitUntilDone();
		} catch (const peak::core::NotFoundException&) {
			// Optional userset.
		}

		// Trim the GUI parameter group to only the nodes this specific camera
		// exposes. Only during the FIRST setup() attempt: on a late (hot-plug)
		// open the GUI/JSON already consumed the group, and a rebuild's
		// group.clear() would pull the parameters out from under them.
		if (!firstSetupAttemptDone) {
			rebuildAvailableParameters();
		}

		const auto payloadSize = findNode<peak::core::nodes::IntegerNode>(nodemapRemoteDevice, "PayloadSize")->Value();
		const auto bufferCount = dataStream->NumBuffersAnnouncedMinRequired();

		for (size_t i = 0; i < bufferCount; ++i) {
			auto buffer = dataStream->AllocAndAnnounceBuffer(static_cast<size_t>(payloadSize), nullptr);
			dataStream->QueueBuffer(buffer);
		}

		imageWidth = static_cast<size_t>(findNode<peak::core::nodes::IntegerNode>(nodemapRemoteDevice, "Width")->Value());
		imageHeight = static_cast<size_t>(findNode<peak::core::nodes::IntegerNode>(nodemapRemoteDevice, "Height")->Value());
		inputPixelFormat = static_cast<peak::ipl::PixelFormatName>(
			findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "PixelFormat")->CurrentEntry()->Value());

		allocatePixelBuffers();
		return true;
	} catch (const std::exception& e) {
		logOpenFailure(std::string("openDevice failed: ") + e.what());
		device.reset();
		dataStream.reset();
		nodemapRemoteDevice.reset();
		return false;
	}
}

bool Grabber::configureDevice() {
	if (!nodemapRemoteDevice) {
		return false;
	}

	try {
		std::lock_guard<std::mutex> lock(nodemapMutex);

		try {
			const auto fpsNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "AcquisitionFrameRate");
			const double maxFps = fpsNode->Maximum();
			const double targetFps = std::min(maxFps, static_cast<double>(parameters.fps.get()));
			fpsNode->SetValue(targetFps);
		} catch (const peak::core::NotFoundException&) {
			ofLogWarning("ofxIdsPeak") << "AcquisitionFrameRate not supported";
		}

		try {
			findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "ExposureAuto")->SetCurrentEntry("Continuous");
		} catch (const peak::core::NotFoundException&) {
			ofLogWarning("ofxIdsPeak") << "ExposureAuto not supported";
		}

		try {
			findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "GainAuto")->SetCurrentEntry("Continuous");
		} catch (const peak::core::NotFoundException&) {
			ofLogWarning("ofxIdsPeak") << "GainAuto not supported";
		}

		try {
			findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "BalanceWhiteAuto")->SetCurrentEntry("Continuous");
		} catch (const peak::core::NotFoundException&) {
			ofLogWarning("ofxIdsPeak") << "BalanceWhiteAuto not supported";
		}

		try {
			findNode<peak::core::nodes::BooleanNode>(nodemapRemoteDevice, "LUTEnable")->SetValue(false);
		} catch (const peak::core::NotFoundException&) {
			// Optional.
		}

		try {
			const auto gammaNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "Gamma");
			gammaNode->SetValue(clampFloat(parameters.gamma.get(), gammaNode->Minimum(), gammaNode->Maximum()));
		} catch (const peak::core::NotFoundException&) {
			ofLogWarning("ofxIdsPeak") << "Gamma not supported";
		}

		return true;
	} catch (const std::exception& e) {
		ofLogError("ofxIdsPeak") << "configureDevice failed: " << e.what();
		return false;
	}
}

bool Grabber::startAcquisition() {
	if (!dataStream || !nodemapRemoteDevice) {
		return false;
	}

	try {
		std::lock_guard<std::mutex> lock(nodemapMutex);

		findNode<peak::core::nodes::IntegerNode>(nodemapRemoteDevice, "TLParamsLocked")->SetValue(1);

		if (!imageConverter) {
			imageConverter = std::make_unique<peak::ipl::ImageConverter>();
		}

		activeOutputFormat = getOutputFormatInfo();
		imageConverter->PreAllocateConversion(
			inputPixelFormat,
			activeOutputFormat.peakFormat,
			imageWidth,
			imageHeight,
			1);

		dataStream->StartAcquisition();
		findNode<peak::core::nodes::CommandNode>(nodemapRemoteDevice, "AcquisitionStart")->Execute();
		findNode<peak::core::nodes::CommandNode>(nodemapRemoteDevice, "AcquisitionStart")->WaitUntilDone();
		return true;
	} catch (const std::exception& e) {
		ofLogError("ofxIdsPeak") << "startAcquisition failed: " << e.what();
		return false;
	}
}

void Grabber::stopAcquisition() {
	if (dataStream && nodemapRemoteDevice) {
		try {
			std::lock_guard<std::mutex> lock(nodemapMutex);
			findNode<peak::core::nodes::CommandNode>(nodemapRemoteDevice, "AcquisitionStop")->Execute();
			dataStream->KillWait();
			dataStream->StopAcquisition(peak::core::AcquisitionStopMode::Default);
			dataStream->Flush(peak::core::DataStreamFlushMode::DiscardAll);
			findNode<peak::core::nodes::IntegerNode>(nodemapRemoteDevice, "TLParamsLocked")->SetValue(0);
		} catch (const std::exception& e) {
			ofLogWarning("ofxIdsPeak") << "stopAcquisition failed: " << e.what();
		}
	}

	acquisitionRunning = false;
}

void Grabber::closeDevice() {
	if (dataStream) {
		try {
			for (const auto& buffer : dataStream->AnnouncedBuffers()) {
				dataStream->RevokeBuffer(buffer);
			}
		} catch (const std::exception& e) {
			ofLogWarning("ofxIdsPeak") << "RevokeBuffer failed: " << e.what();
		}
	}

	dataStream.reset();
	device.reset();
	nodemapRemoteDevice.reset();
	imageConverter.reset();
}

bool Grabber::nodeExists(const std::string & name) const {
	if (!nodemapRemoteDevice) {
		return false;
	}
	try {
		auto node = nodemapRemoteDevice->FindNode<peak::core::nodes::Node>(name);
		return node != nullptr;
	} catch (const peak::core::NotFoundException&) {
		return false;
	} catch (const std::exception&) {
		return false;
	}
}

void Grabber::rebuildAvailableParameters() {
	if (!nodemapRemoteDevice) {
		return;
	}

	// Snapshot of probed nodes for one summary log line.
	std::vector<std::string> kept;
	std::vector<std::string> dropped;

	auto keepIf = [&](bool present, ofAbstractParameter & param) {
		const std::string name = param.getName();
		if (present) {
			parameters.group.add(param);
			kept.push_back(name);
		} else {
			dropped.push_back(name);
		}
	};

	parameters.group.clear();

	// Order chosen to keep the GUI layout intuitive.
	keepIf(nodeExists("ExposureAuto"), parameters.exposureAuto);
	keepIf(nodeExists("ExposureTime"), parameters.exposureUs);
	keepIf(nodeExists("GainAuto"), parameters.gainAuto);
	keepIf(nodeExists("Gain"), parameters.gain);
	keepIf(nodeExists("Gamma"), parameters.gamma);

	const bool hasWb = nodeExists("BalanceWhiteAuto");
	keepIf(hasWb, parameters.wbAuto);
	keepIf(hasWb, parameters.wbR);
	keepIf(hasWb, parameters.wbG);
	keepIf(hasWb, parameters.wbB);

	keepIf(nodeExists("AcquisitionFrameRate"), parameters.fps);
	keepIf(nodeExists("BlackLevel"), parameters.blackLevel);
	keepIf(nodeExists("ReverseX"), parameters.reverseX);
	keepIf(nodeExists("ReverseY"), parameters.reverseY);
	keepIf(nodeExists("Saturation"), parameters.saturation);
	keepIf(nodeExists("Sharpness"), parameters.sharpness);
	keepIf(nodeExists("ExposureAutoUpperLimit"), parameters.exposureAutoUpperUs);
	keepIf(nodeExists("ExposureAutoLowerLimit"), parameters.exposureAutoLowerUs);
	keepIf(nodeExists("GainAutoUpperLimit"), parameters.gainAutoUpper);
	keepIf(nodeExists("GainAutoLowerLimit"), parameters.gainAutoLower);

	// Always available - addon-side, no camera node.
	parameters.group.add(parameters.processingMode);
	parameters.group.add(parameters.outputFormat);

	if (!dropped.empty()) {
		std::string joined;
		for (size_t i = 0; i < dropped.size(); ++i) {
			if (i > 0) joined += ", ";
			joined += dropped[i];
		}
		ofLogNotice("ofxIdsPeak") << "Hiding unsupported parameters: " << joined;
	}
}

void Grabber::registerParameterListeners() {
	parameterListeners.unsubscribeAll();
	// Every listener body is gated on `initialized`: after a device loss the
	// listeners stay registered while the init thread re-opens the camera,
	// and an ungated GUI change would then race the init thread's assignment
	// of the device/nodemap pointers. `initialized` is atomic and set LAST in
	// the open sequence, so initialized == true implies the nodemap is valid.
	// Values changed while waiting still land in the ofParameters and are
	// applied by the applyParameters() call of the next successful open.
	auto applyIfLive = [this] {
		if (initialized) {
			applyParameters();
		}
	};
	parameterListeners.push(parameters.exposureAuto.newListener([applyIfLive](bool&) { applyIfLive(); }));
	parameterListeners.push(parameters.exposureUs.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.gainAuto.newListener([applyIfLive](bool&) { applyIfLive(); }));
	parameterListeners.push(parameters.gain.newListener([this](float&) {
		if (initialized) {
			applyGainManual();
		}
	}));
	parameterListeners.push(parameters.gamma.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.wbAuto.newListener([applyIfLive](bool&) { applyIfLive(); }));
	parameterListeners.push(parameters.wbR.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.wbG.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.wbB.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.fps.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.blackLevel.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.reverseX.newListener([applyIfLive](bool&) { applyIfLive(); }));
	parameterListeners.push(parameters.reverseY.newListener([applyIfLive](bool&) { applyIfLive(); }));
	parameterListeners.push(parameters.saturation.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.sharpness.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.exposureAutoUpperUs.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.exposureAutoLowerUs.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.gainAutoUpper.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.gainAutoLower.newListener([applyIfLive](float&) { applyIfLive(); }));
	parameterListeners.push(parameters.outputFormat.newListener([this](int&) {
		if (initialized) {
			reconfigureOutputFormat();
		}
	}));
}

void Grabber::beginParameterBatch() {
	parameterListeners.unsubscribeAll();
}

void Grabber::endParameterBatch() {
	registerParameterListeners();
	// Apply the freshly-loaded tunable parameters to the device once. Output
	// format / buffer layout are deliberately not reconfigured here: doing so
	// reallocates buffers the capture thread is actively writing into.
	if (initialized) {
		applyParameters();
	}
}

void Grabber::applyParameters() {
	if (!nodemapRemoteDevice) {
		return;
	}

	try {
		std::lock_guard<std::mutex> lock(nodemapMutex);

		try {
			const auto fpsNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "AcquisitionFrameRate");
			const double maxFps = fpsNode->Maximum();
			const double targetFps = std::min(maxFps, static_cast<double>(parameters.fps.get()));
			fpsNode->SetValue(targetFps);
		} catch (const peak::core::NotFoundException&) {
		}

		try {
			auto exposureAutoNode = findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "ExposureAuto");
			if (parameters.exposureAuto.get()) {
				exposureAutoNode->SetCurrentEntry("Continuous");
			} else {
				exposureAutoNode->SetCurrentEntry("Off");
				auto exposureNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "ExposureTime");
				const double target = clampFloat(parameters.exposureUs.get(), exposureNode->Minimum(), exposureNode->Maximum());
				exposureNode->SetValue(target);
			}
		} catch (const peak::core::NotFoundException&) {
		}

		try {
			auto gainAutoNode = findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "GainAuto");
			if (parameters.gainAuto.get()) {
				gainAutoNode->SetCurrentEntry("Continuous");
			} else {
				gainAutoNode->SetCurrentEntry("Off");
				auto gainSelector = findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "GainSelector");
				gainSelector->SetCurrentEntry("AnalogAll");
				auto gainNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "Gain");
				const double target = clampFloat(parameters.gain.get(), gainNode->Minimum(), gainNode->Maximum());
				gainNode->SetValue(target);
			}
		} catch (const peak::core::NotFoundException&) {
		}

		try {
			auto wbAutoNode = findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "BalanceWhiteAuto");
			if (parameters.wbAuto.get()) {
				wbAutoNode->SetCurrentEntry("Continuous");
			} else {
				wbAutoNode->SetCurrentEntry("Off");
				auto gainSelector = findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "GainSelector");
				auto gainNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "Gain");

				gainSelector->SetCurrentEntry("DigitalRed");
				gainNode->SetValue(clampFloat(parameters.wbR.get(), gainNode->Minimum(), gainNode->Maximum()));
				gainSelector->SetCurrentEntry("DigitalGreen");
				gainNode->SetValue(clampFloat(parameters.wbG.get(), gainNode->Minimum(), gainNode->Maximum()));
				gainSelector->SetCurrentEntry("DigitalBlue");
				gainNode->SetValue(clampFloat(parameters.wbB.get(), gainNode->Minimum(), gainNode->Maximum()));
			}
		} catch (const peak::core::NotFoundException&) {
		}

		try {
			findNode<peak::core::nodes::BooleanNode>(nodemapRemoteDevice, "LUTEnable")->SetValue(false);
		} catch (const peak::core::NotFoundException&) {
		}

		try {
			auto gammaNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "Gamma");
			gammaNode->SetValue(clampFloat(parameters.gamma.get(), gammaNode->Minimum(), gammaNode->Maximum()));
		} catch (const peak::core::NotFoundException&) {
		}

		// Black level (subtractive). Camera units vary; node clamps to its own range.
		try {
			try {
				auto blackSelector = findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "BlackLevelSelector");
				blackSelector->SetCurrentEntry("All");
			} catch (const peak::core::NotFoundException&) {
				// Selector is optional on mono cameras.
			}
			auto blackNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "BlackLevel");
			blackNode->SetValue(clampFloat(parameters.blackLevel.get(), blackNode->Minimum(), blackNode->Maximum()));
		} catch (const peak::core::NotFoundException&) {
		}

		// Hardware sensor mirror (optional — replaces app-side mirror when present).
		try {
			findNode<peak::core::nodes::BooleanNode>(nodemapRemoteDevice, "ReverseX")->SetValue(parameters.reverseX.get());
		} catch (const peak::core::NotFoundException&) {
		}
		try {
			findNode<peak::core::nodes::BooleanNode>(nodemapRemoteDevice, "ReverseY")->SetValue(parameters.reverseY.get());
		} catch (const peak::core::NotFoundException&) {
		}

		// Camera-side saturation / sharpness — model-dependent; safely no-op if absent.
		try {
			auto saturationNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "Saturation");
			saturationNode->SetValue(clampFloat(parameters.saturation.get(), saturationNode->Minimum(), saturationNode->Maximum()));
		} catch (const peak::core::NotFoundException&) {
		}
		try {
			auto sharpnessNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "Sharpness");
			sharpnessNode->SetValue(clampFloat(parameters.sharpness.get(), sharpnessNode->Minimum(), sharpnessNode->Maximum()));
		} catch (const peak::core::NotFoundException&) {
		}

		// AEC clamping — caps the auto-exposure window so AEC can't overshoot.
		try {
			auto upper = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "ExposureAutoUpperLimit");
			upper->SetValue(clampFloat(parameters.exposureAutoUpperUs.get(), upper->Minimum(), upper->Maximum()));
		} catch (const peak::core::NotFoundException&) {
		}
		try {
			auto lower = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "ExposureAutoLowerLimit");
			lower->SetValue(clampFloat(parameters.exposureAutoLowerUs.get(), lower->Minimum(), lower->Maximum()));
		} catch (const peak::core::NotFoundException&) {
		}

		// AGC clamping — caps the auto-gain window so AGC can't push noise too high.
		try {
			auto upper = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "GainAutoUpperLimit");
			upper->SetValue(clampFloat(parameters.gainAutoUpper.get(), upper->Minimum(), upper->Maximum()));
		} catch (const peak::core::NotFoundException&) {
		}
		try {
			auto lower = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "GainAutoLowerLimit");
			lower->SetValue(clampFloat(parameters.gainAutoLower.get(), lower->Minimum(), lower->Maximum()));
		} catch (const peak::core::NotFoundException&) {
		}
	} catch (const std::exception& e) {
		ofLogWarning("ofxIdsPeak") << "applyParameters failed: " << e.what();
	}
}

void Grabber::applyGainManual() {
	if (!nodemapRemoteDevice) {
		return;
	}

	try {
		std::lock_guard<std::mutex> lock(nodemapMutex);
		auto gainAutoNode = findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "GainAuto");
		gainAutoNode->SetCurrentEntry("Off");
		auto gainSelector = findNode<peak::core::nodes::EnumerationNode>(nodemapRemoteDevice, "GainSelector");
		gainSelector->SetCurrentEntry("AnalogAll");
		auto gainNode = findNode<peak::core::nodes::FloatNode>(nodemapRemoteDevice, "Gain");
		const double target = clampFloat(parameters.gain.get(), gainNode->Minimum(), gainNode->Maximum());
		gainNode->SetValue(target);
	} catch (const std::exception& e) {
		ofLogWarning("ofxIdsPeak") << "applyGainManual failed: " << e.what();
	}

	// Keep the GUI toggle in sync with the hardware state, but skip the
	// listener so we don't re-enter applyParameters().
	if (parameters.gainAuto.get()) {
		parameters.gainAuto.setWithoutEventNotifications(false);
	}
}

ofPixels& Grabber::acquireConversionBuffer() {
	if (conversionPool.empty()) {
		conversionPool.resize(kConversionPoolSize);
		for (auto& pixels : conversionPool) {
			pixels.allocate(imageWidth, imageHeight, activeOutputFormat.ofType);
		}
		conversionPoolIndex = 0;
	}

	ofPixels& buffer = conversionPool[conversionPoolIndex];
	conversionPoolIndex = (conversionPoolIndex + 1) % conversionPool.size();

	if (!buffer.isAllocated()
		|| buffer.getWidth() != imageWidth
		|| buffer.getHeight() != imageHeight
		|| buffer.getImageType() != activeOutputFormat.ofType) {
		buffer.allocate(imageWidth, imageHeight, activeOutputFormat.ofType);
	}

	return buffer;
}

void Grabber::threadedFunction() {
	while (isThreadRunning() && acquisitionRunning) {
		if (!dataStream || !imageConverter || rawMode) {
			ofThread::yield();
			continue;
		}

		try {
			auto buffer = dataStream->WaitForFinishedBuffer(5000);

			if (getProcessingMode() == ProcessingMode::LatestOnly) {
				while (true) {
					try {
						auto newerBuffer = dataStream->WaitForFinishedBuffer(0);
						dataStream->QueueBuffer(buffer);
						droppedFrameCounter++;
						buffer = newerBuffer;
					} catch (...) {
						break;
					}
				}
			}

			ofPixels& frame = acquireConversionBuffer();

			imageConverter->Convert(
				peak::BufferTo<peak::ipl::Image>(buffer),
				activeOutputFormat.peakFormat,
				frame.getData(),
				frame.size());

			dataStream->QueueBuffer(buffer);

			frameCounter++;
			consecutiveCaptureErrors = 0;
			if (!channelSendBuffer.isAllocated()
				|| channelSendBuffer.getWidth() != imageWidth
				|| channelSendBuffer.getHeight() != imageHeight
				|| channelSendBuffer.getImageType() != activeOutputFormat.ofType) {
				channelSendBuffer.allocate(imageWidth, imageHeight, activeOutputFormat.ofType);
			}
			std::memcpy(channelSendBuffer.getData(), frame.getData(), frame.size());
			frameChannel.send(std::move(channelSendBuffer));
			// Ensure the next iteration cannot write into memory that was moved
			// into the thread channel queue.
			channelSendBuffer.clear();
		} catch (const std::exception& e) {
			errorCounter++;
			ofLogVerbose("ofxIdsPeak") << "Acquisition error: " << e.what();
			// A run of back-to-back failures with no successful frame in
			// between almost always means the camera was unplugged. Flag the
			// loss and exit; update() (main thread) tears the device down so
			// a later setup() can reconnect.
			if (++consecutiveCaptureErrors >= kMaxConsecutiveCaptureErrors) {
				deviceLost = true;
				break;
			}
		}
	}
}

} // namespace ofxIdsPeak

#endif // !defined(__APPLE__)
