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

#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "DngEncoder.h"

class dng_stream;

struct DngFrameProbeInfo {
	HRDngCFrameRole role = HRDngCFrameRolePrimary;
	uint32_t index = 0;
	HRDngCImageType imageType = HRDngCImageTypeUnknown;
	HRDngCImageSubtype imageSubtype = HRDngCImageSubtypeNone;
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t rowStrideSamples = 0;
	uint32_t bitsPerSample = 0;
	HRDngCPixelType sampleType = HRDngCPixelTypeUInt16;
	HRDngCPixelLayout pixelLayout = HRDngCPixelLayoutGray;
	HRDngCCompression compression = HRDngCCompressionUncompressed;
	std::string cfaPattern;
	MetadataDict metadata;
	uint64_t encodedByteCount = 0;
};

struct DngProbeInfo {
	bool hasPreview = false;
	uint32_t previewWidth = 0;
	uint32_t previewHeight = 0;
	uint32_t bracketedCount = 0;
	uint32_t processedCount = 0;
	HRDngCContainerType containerType = HRDngCContainerTypeNone;
	uint32_t containerVersion = 0;
	HRDngCCaptureVariation captureVariation = HRDngCCaptureVariationNone;
	uint32_t width = 0;
	uint32_t height = 0;
	uint32_t orientation = 1;
	HRDngCPixelType sampleType = HRDngCPixelTypeUInt16;
	uint32_t rowStrideSamples = 0;
	std::string cfaPattern;
	std::vector<uint8_t> auxiliaryInfoData;
	std::vector<DngFrameProbeInfo> frames;
};

struct DngImageData {
	std::vector<uint8_t> data;
	ImageView view;
	uint16_t bitsPerSample = 0;
	HRDngCPixelLayout layout = HRDngCPixelLayoutGray;
	std::string cfaPattern;
};

struct DngFrameData {
	DngImageData image;
	MetadataDict metadata;
};

struct DngProcessedFrameData {
	DngImageData image;
	HRDngCImageType type = HRDngCImageTypeUnknown;
	HRDngCImageSubtype subtype = HRDngCImageSubtypeNone;
	HRDngCPixelLayout layout = HRDngCPixelLayoutGray;
};

struct DngDecodeResult {
	HRDngCContainerType containerType = HRDngCContainerTypeNone;
	uint32_t containerVersion = 0;
	HRDngCCaptureVariation captureVariation = HRDngCCaptureVariationNone;
	DngFrameData primary;
	std::vector<DngFrameData> bracketed;
	std::vector<DngProcessedFrameData> processed;
	bool hasPreview = false;
	DngImageData preview;
};

class DngFrameSink {
public:
	virtual ~DngFrameSink() = default;
	virtual void OnContainer(HRDngCContainerType type, uint32_t version, HRDngCCaptureVariation captureVariation) = 0;
	virtual void OnPrimary(const DngFrameData &frame) = 0;
	virtual void OnBracketed(const DngFrameData &frame, uint32_t index) = 0;
	virtual void OnProcessed(const DngProcessedFrameData &frame, uint32_t index) = 0;
	virtual void OnPreview(const DngImageData &preview) = 0;
};

class DngDecoder {
public:
	static DngProbeInfo Probe(const std::string &path, HRDngCProbeOptions options = (HRDngCProbeOptions)0);
	static DngProbeInfo ProbeData(DngDataView data, HRDngCProbeOptions options = (HRDngCProbeOptions)0);
	static DngProbeInfo ProbeStream(dng_stream &stream, HRDngCProbeOptions options = (HRDngCProbeOptions)0);
	static bool DecodePreview(const std::string &path, DngImageData &outPreview);
	static bool DecodePreviewData(DngDataView data, DngImageData &outPreview);
	static bool DecodePreviewStream(dng_stream &stream, DngImageData &outPreview);
	static DngDecodeResult DecodeBracketContainer(const std::string &path, bool includePreview);
	static DngDecodeResult DecodeBracketContainerData(DngDataView data, bool includePreview);
	static DngDecodeResult DecodeStandardContainer(const std::string &path, bool includePreview);
	static DngDecodeResult DecodeStandardContainerData(DngDataView data, bool includePreview);
	static void DecodeBracketContainerWithSink(const std::string &path, bool includePreview, DngFrameSink &sink);
	static void DecodeStandardContainerWithSink(const std::string &path, bool includePreview, DngFrameSink &sink);
	static void DecodeWithSink(const std::string &path, bool includePreview, DngFrameSink &sink);
	static void DecodeBracketContainerWithSinkData(DngDataView data, bool includePreview, DngFrameSink &sink);
	static void DecodeStandardContainerWithSinkData(DngDataView data, bool includePreview, DngFrameSink &sink);
	static void DecodeWithSinkData(DngDataView data, bool includePreview, DngFrameSink &sink);
	static void DecodeBracketContainerWithSinkStream(dng_stream &stream, bool includePreview, DngFrameSink &sink);
	static void DecodeStandardContainerWithSinkStream(dng_stream &stream, bool includePreview, DngFrameSink &sink);
	static void DecodeWithSinkStream(dng_stream &stream, bool includePreview, DngFrameSink &sink);
	static void SetLogRawChecksum(bool enabled);
	static bool LogRawChecksumEnabled();
};
