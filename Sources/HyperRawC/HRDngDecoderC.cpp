/*
Copyright (c) 2026-present Creaceed SRL and other HyperRAW contributors.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:
    * Redistributions of source code must retain the above copyright
      notice, this list of conditions and the following disclaimer.
    * Redistributions in binary form must reproduce the above copyright
      notice, this list of conditions and the following disclaimer in the
      documentation and/or other materials provided with the distribution.
    * Neither the name of Creaceed SRL nor the names of its contributors may be
      used to endorse or promote products derived from this software without
      specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL CREACEED SRL OR CONTRIBUTORS BE LIABLE FOR ANY
DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
*/

#include "HRDngDecoderC.h"

#ifndef qMacOS
#define qMacOS 1
#endif

#include "DngDecoder.h"
#include "dng_exceptions.h"

#include <cstring>
#include <exception>
#include <new>
#include <stdexcept>
#include <string>
#include <vector>

struct HRDngCDecoder {
	std::string lastError;
	std::string lastProbeCfaPattern;
	std::vector<uint8_t> lastProbeAuxiliaryInfo;
	std::vector<std::string> lastProbeFrameCfaPatterns;
	std::vector<HRDngCFrameProbeInfo> lastProbeFrames;
	std::string decodeProbeCfaPattern;
	std::vector<uint8_t> decodeProbeAuxiliaryInfo;
	std::vector<std::string> decodeProbeFrameCfaPatterns;
	std::vector<HRDngCFrameProbeInfo> decodeProbeFrames;
};

static DngDataView dataView_(const void *data, size_t size) {
	DngDataView view;
	view.data = static_cast<const uint8_t *>(data);
	view.size = size;
	return view;
}

static void setError_(HRDngCDecoderRef decoder, const char *message) {
	if (!decoder) return;
	decoder->lastError = message ? message : "Unknown DNG decoder error.";
}

static void setError_(HRDngCDecoderRef decoder, const std::exception &e) {
	if (!decoder) return;
	decoder->lastError = e.what();
}

static void setError_(HRDngCDecoderRef decoder, const dng_exception &e) {
	if (!decoder) return;
	decoder->lastError = std::string("DNG SDK exception (code=") + std::to_string(e.ErrorCode()) + ")";
}

static HRDngCRawImage rawImage_(const DngImageData &image) {
	HRDngCRawImage info{};
	info.data = image.data.empty() ? nullptr : image.data.data();
	info.size = image.data.size();
	info.width = image.view.width;
	info.height = image.view.height;
	info.rowStrideSamples = image.view.rowStrideSamples;
	info.sampleType = image.view.sampleType;
	info.sampleBitShift = 0;
	info.cfaPattern = image.cfaPattern.empty() ? nullptr : image.cfaPattern.c_str();
	return info;
}

static HRDngCProcessedImage processedImage_(const DngImageData &image,
											HRDngCImageType type,
											HRDngCImageSubtype subtype) {
	HRDngCProcessedImage info{};
	info.data = image.data.empty() ? nullptr : image.data.data();
	info.size = image.data.size();
	info.width = image.view.width;
	info.height = image.view.height;
	info.rowStrideSamples = image.view.rowStrideSamples;
	info.sampleType = image.view.sampleType;
	info.sampleBitShift = 0;
	info.layout = image.layout;
	info.type = type;
	info.subtype = subtype;
	return info;
}

static HRDngCMetadataRef metadataRef_(HRDngCMetadataContextRef context, const MetadataDict &dict) {
	if (!context) return nullptr;
	return HRDngCMetadataCreateValue(context, MetadataValue::MakeDict(dict));
}

static HRDngCFrameProbeInfo frameProbeInfo_(const DngFrameProbeInfo &frame,
											const std::string &cfaPattern,
											HRDngCMetadataContextRef metadataContext) {
	HRDngCFrameProbeInfo info{};
	info.role = frame.role;
	info.index = frame.index;
	info.imageType = frame.imageType;
	info.imageSubtype = frame.imageSubtype;
	info.width = frame.width;
	info.height = frame.height;
	info.rowStrideSamples = frame.rowStrideSamples;
	info.bitsPerSample = frame.bitsPerSample;
	info.sampleType = frame.sampleType;
	info.pixelLayout = frame.pixelLayout;
	info.compression = frame.compression;
	info.encodedByteCount = frame.encodedByteCount;
	info.cfaPattern = cfaPattern.empty() ? nullptr : cfaPattern.c_str();
	info.metadata = frame.metadata.empty() ? nullptr : metadataRef_(metadataContext, frame.metadata);
	return info;
}

static void prepareFrameProbeStorage_(std::vector<HRDngCFrameProbeInfo> &outFrames,
									  std::vector<std::string> &outCfaPatterns,
									  HRDngCMetadataContextRef metadataContext,
									  const DngProbeInfo &probe) {
	outFrames.clear();
	outCfaPatterns.clear();
	outFrames.reserve(probe.frames.size());
	outCfaPatterns.reserve(probe.frames.size());
	for (const auto &frame : probe.frames) {
		outCfaPatterns.push_back(frame.cfaPattern);
		outFrames.push_back(frameProbeInfo_(frame, outCfaPatterns.back(), metadataContext));
	}
}

static HRDngCProbeInfo probeInfo_(HRDngCDecoderRef decoder,
								  const DngProbeInfo &probe,
								  HRDngCMetadataContextRef metadataContext) {
	decoder->decodeProbeCfaPattern = probe.cfaPattern;
	decoder->decodeProbeAuxiliaryInfo = probe.auxiliaryInfoData;
	prepareFrameProbeStorage_(decoder->decodeProbeFrames,
							  decoder->decodeProbeFrameCfaPatterns,
							  metadataContext,
							  probe);

	HRDngCProbeInfo info{};
	info.hasPreview = probe.hasPreview;
	info.previewWidth = probe.previewWidth;
	info.previewHeight = probe.previewHeight;
	info.bracketedCount = probe.bracketedCount;
	info.processedCount = probe.processedCount;
	info.containerType = probe.containerType;
	info.containerVersion = probe.containerVersion;
	info.captureVariation = probe.captureVariation;
	info.width = probe.width;
	info.height = probe.height;
	info.orientation = probe.orientation;
	info.sampleType = probe.sampleType;
	info.rowStrideSamples = probe.rowStrideSamples;
	info.cfaPattern = decoder->decodeProbeCfaPattern.empty() ? nullptr : decoder->decodeProbeCfaPattern.c_str();
	info.auxiliaryInfoData = decoder->decodeProbeAuxiliaryInfo.empty() ? nullptr : decoder->decodeProbeAuxiliaryInfo.data();
	info.auxiliaryInfoSize = decoder->decodeProbeAuxiliaryInfo.size();
	info.frames = decoder->decodeProbeFrames.empty() ? nullptr : decoder->decodeProbeFrames.data();
	info.frameCount = decoder->decodeProbeFrames.size();
	return info;
}

static bool callPreview_(HRDngCPreviewCallback callback, void *userInfo, const DngImageData &image) {
	if (!callback) return true;
	HRDngCProcessedImage info = processedImage_(image, HRDngCImageTypePreview, HRDngCImageSubtypeNone);
	return callback(userInfo, &info);
}

class CBracketSink : public DngFrameSink {
public:
	HRDngCMetadataContextRef metadataContext = nullptr;
	HRDngCDecodeOptions options = (HRDngCDecodeOptions)0;
	HRDngCDecodeEventCallback eventCallback = nullptr;
	void *userInfo = nullptr;

	void OnContainer(HRDngCContainerType type, uint32_t version, HRDngCCaptureVariation captureVariation) override {
		(void)type;
		(void)version;
		(void)captureVariation;
	}

	void OnPrimary(const DngFrameData &frame) override {
		emitBracket(frame, 0);
	}

	void OnBracketed(const DngFrameData &frame, uint32_t index) override {
		emitBracket(frame, index + 1);
	}

	void OnProcessed(const DngProcessedFrameData &, uint32_t) override {}

	void OnPreview(const DngImageData &) override {}

private:
	void emitBracket(const DngFrameData &frame, uint32_t index) {
		if (!(options & HRDngCDecodeOptionDecodeRawFrames) || !eventCallback) return;
		HRDngCDecodeEvent event{};
		event.type = HRDngCDecodeEventTypeBracket;
		event.rawImage = rawImage_(frame.image);
		event.metadata = metadataRef_(metadataContext, frame.metadata);
		event.index = index;
		if (!eventCallback(userInfo, &event)) {
			throw std::runtime_error("Decode cancelled by event callback.");
		}
	}
};

class CStandardSink : public DngFrameSink {
public:
	HRDngCMetadataContextRef metadataContext = nullptr;
	HRDngCDecodeOptions options = (HRDngCDecodeOptions)0;
	HRDngCDecodeEventCallback eventCallback = nullptr;
	void *userInfo = nullptr;

	void OnContainer(HRDngCContainerType type, uint32_t version, HRDngCCaptureVariation captureVariation) override {
		(void)type;
		(void)version;
		(void)captureVariation;
	}

	void OnPrimary(const DngFrameData &frame) override {
		if (!(options & HRDngCDecodeOptionDecodeRawFrames) || !eventCallback) return;
		HRDngCDecodeEvent event{};
		event.type = HRDngCDecodeEventTypePrimary;
		event.rawImage = rawImage_(frame.image);
		event.metadata = metadataRef_(metadataContext, frame.metadata);
		event.index = 0;
		if (!eventCallback(userInfo, &event)) {
			throw std::runtime_error("Decode cancelled by event callback.");
		}
	}

	void OnBracketed(const DngFrameData &, uint32_t) override {}

	void OnProcessed(const DngProcessedFrameData &frame, uint32_t index) override {
		if (!(options & HRDngCDecodeOptionDecodeProcessed) || !eventCallback) return;
		HRDngCDecodeEvent event{};
		event.type = HRDngCDecodeEventTypeProcessed;
		event.processedImage = processedImage_(frame.image, frame.type, frame.subtype);
		event.index = index;
		if (!eventCallback(userInfo, &event)) {
			throw std::runtime_error("Decode cancelled by event callback.");
		}
	}

	void OnPreview(const DngImageData &) override {}
};

extern "C" {

HRDngCDecoderRef HRDngCDecoderCreate(void) {
	return new (std::nothrow) HRDngCDecoder();
}

void HRDngCDecoderDestroy(HRDngCDecoderRef decoder) {
	delete decoder;
}

bool HRDngCDecoderProbeData(HRDngCDecoderRef decoder,
							HRDngCMetadataContextRef metadataContext,
							const void *data,
							size_t size,
							HRDngCProbeOptions options,
							HRDngCProbeInfo *outInfo) {
	if (!decoder || !data || size == 0 || !outInfo) return false;
	try {
		decoder->lastError.clear();
		DngProbeInfo probe = DngDecoder::ProbeData(dataView_(data, size), options);
		decoder->lastProbeCfaPattern = probe.cfaPattern;
		decoder->lastProbeAuxiliaryInfo = probe.auxiliaryInfoData;
		prepareFrameProbeStorage_(decoder->lastProbeFrames,
								  decoder->lastProbeFrameCfaPatterns,
								  metadataContext,
								  probe);

		HRDngCProbeInfo info{};
		info.hasPreview = probe.hasPreview;
		info.previewWidth = probe.previewWidth;
		info.previewHeight = probe.previewHeight;
		info.bracketedCount = probe.bracketedCount;
		info.processedCount = probe.processedCount;
		info.containerType = probe.containerType;
		info.containerVersion = probe.containerVersion;
		info.captureVariation = probe.captureVariation;
		info.width = probe.width;
		info.height = probe.height;
		info.orientation = probe.orientation;
		info.sampleType = probe.sampleType;
		info.rowStrideSamples = probe.rowStrideSamples;
		info.cfaPattern = decoder->lastProbeCfaPattern.empty() ? nullptr : decoder->lastProbeCfaPattern.c_str();
		info.auxiliaryInfoData = decoder->lastProbeAuxiliaryInfo.empty() ? nullptr : decoder->lastProbeAuxiliaryInfo.data();
		info.auxiliaryInfoSize = decoder->lastProbeAuxiliaryInfo.size();
		info.frames = decoder->lastProbeFrames.empty() ? nullptr : decoder->lastProbeFrames.data();
		info.frameCount = decoder->lastProbeFrames.size();
		*outInfo = info;
		return true;
	} catch (const dng_exception &e) {
		setError_(decoder, e);
		return false;
	} catch (const std::exception &e) {
		setError_(decoder, e);
		return false;
	} catch (...) {
		setError_(decoder, "Unknown DNG decoder error.");
		return false;
	}
}

bool HRDngCDecoderDecodePreviewData(HRDngCDecoderRef decoder,
									const void *data,
									size_t size,
									HRDngCPreviewCallback previewCallback,
									void *userInfo) {
	if (!decoder || !data || size == 0 || !previewCallback) return false;
	try {
		decoder->lastError.clear();
		DngImageData preview;
		if (!DngDecoder::DecodePreviewData(dataView_(data, size), preview)) {
			setError_(decoder, "Preview image not found.");
			return false;
		}
		if (!callPreview_(previewCallback, userInfo, preview)) {
			setError_(decoder, "Decode cancelled by preview callback.");
			return false;
		}
		return true;
	} catch (const dng_exception &e) {
		setError_(decoder, e);
		return false;
	} catch (const std::exception &e) {
		setError_(decoder, e);
		return false;
	} catch (...) {
		setError_(decoder, "Unknown DNG decoder error.");
		return false;
	}
}

bool HRDngCDecoderDecodeData(HRDngCDecoderRef decoder,
							 HRDngCMetadataContextRef metadataContext,
							 const void *data,
							 size_t size,
							 HRDngCDecodeOptions options,
							 HRDngCDecodeEventCallback eventCallback,
							 void *userInfo) {
	if (!decoder || !data || size == 0 || !eventCallback) return false;
	try {
		decoder->lastError.clear();
		DngDataView view = dataView_(data, size);
		DngProbeInfo probe = DngDecoder::ProbeData(view);

		if (options & HRDngCDecodeOptionEmitProbe) {
			HRDngCProbeInfo cProbe = probeInfo_(decoder, probe, metadataContext);
			HRDngCDecodeEvent event{};
			event.type = HRDngCDecodeEventTypeProbe;
			event.probe = &cProbe;
			if (!eventCallback(userInfo, &event)) {
				setError_(decoder, "Decode cancelled by event callback.");
				return false;
			}
		}

		if (!(options & (HRDngCDecodeOptionDecodeRawFrames | HRDngCDecodeOptionDecodeProcessed))) {
			return true;
		}

		if (probe.containerType == HRDngCContainerTypeBracket) {
			CBracketSink sink;
			sink.metadataContext = metadataContext;
			sink.options = options;
			sink.eventCallback = eventCallback;
			sink.userInfo = userInfo;
			DngDecoder::DecodeBracketContainerWithSinkData(view, false, sink);
		} else {
			CStandardSink sink;
			sink.metadataContext = metadataContext;
			sink.options = options;
			sink.eventCallback = eventCallback;
			sink.userInfo = userInfo;
			DngDecoder::DecodeStandardContainerWithSinkData(view, false, sink);
		}
		return true;
	} catch (const dng_exception &e) {
		setError_(decoder, e);
		return false;
	} catch (const std::exception &e) {
		setError_(decoder, e);
		return false;
	} catch (...) {
		setError_(decoder, "Unknown DNG decoder error.");
		return false;
	}
}

void HRDngCDecoderSetLogRawChecksum(bool enabled) {
	DngDecoder::SetLogRawChecksum(enabled);
}

size_t HRDngCDecoderCopyLastError(HRDngCDecoderRef decoder, char *buffer, size_t bufferSize) {
	const std::string empty;
	const std::string &message = decoder ? decoder->lastError : empty;
	size_t needed = message.size();
	if (buffer && bufferSize > 0) {
		size_t count = (needed < bufferSize - 1) ? needed : bufferSize - 1;
		if (count > 0) {
			std::memcpy(buffer, message.data(), count);
		}
		buffer[count] = '\0';
	}
	return needed;
}

}
