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

#include "DngEncoder.h"
#include "DngGainMap.h"
#include "DngMetadataSchema.h"

#ifndef qMacOS
#define qMacOS 1
#endif

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#if defined(__ANDROID__)
#include <jxl/encode.h>
#endif
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include <sstream>
#include <cinttypes>
#include <stdexcept>

#include "dng_camera_profile.h"
#include "dng_date_time.h"
#include "dng_exceptions.h"
#include "dng_exif.h"
#include "dng_fingerprint.h"
#include "dng_file_stream.h"
#include "dng_host.h"
#include "dng_ifd.h"
#include "dng_image_writer.h"
#include "dng_jxl.h"
#include "dng_lens_correction.h"
#include "dng_matrix.h"
#include "dng_memory_stream.h"
#include "dng_negative.h"
#include "dng_opcode_list.h"
#include "dng_orientation.h"
#include "dng_pixel_buffer.h"
#include "dng_preview.h"
#include "dng_rect.h"
#include "dng_simple_image.h"
#include "dng_tag_codes.h"
#include "dng_sdk_limits.h"
#include "dng_tag_types.h"
#include "dng_tag_values.h"

namespace {

static const uint16 kCeedContainerTypeTag = 65000;
static const uint16 kCeedContainerVersionTag = 65001;
static const uint16 kCeedSubIFDTypeTag = 65002;
static const uint16 kCeedSubIFDSubtypeTag = 65003;
static const uint16 kCeedCaptureVariationTag = 65004;

static uint32 sampleFormatForPixelType_(HRDngCPixelType type) {
	return (type == HRDngCPixelTypeFloat32) ? sfFloatingPoint : sfUnsignedInteger;
}

struct MosaicTags {
	uint16 repeatDimData[2] = {0, 0};
	tag_uint16_ptr repeatDim;
	std::vector<uint8> patternData;
	tag_uint8_ptr pattern;
	uint8 planeColorData[kMaxColorPlanes] = {0, 0, 0, 0};
	tag_uint8_ptr planeColor;
	tag_uint16 cfaLayout;
	tag_uint32 greenSplit;

	MosaicTags(dng_tiff_directory &dir, const dng_ifd &ifd)
	: repeatDim(tcCFARepeatPatternDim, repeatDimData, 2)
	, pattern(tcCFAPattern, nullptr)
	, planeColor(tcCFAPlaneColor, planeColorData)
	, cfaLayout(tcCFALayout, (uint16) ifd.fCFALayout)
	, greenSplit(tcBayerGreenSplit, ifd.fBayerGreenSplit) {
		if (ifd.fCFARepeatPatternRows == 0 || ifd.fCFARepeatPatternCols == 0) {
			return;
		}
		repeatDimData[0] = (uint16)ifd.fCFARepeatPatternRows;
		repeatDimData[1] = (uint16)ifd.fCFARepeatPatternCols;
		dir.Add(&repeatDim);

		uint32 count = ifd.fCFARepeatPatternRows * ifd.fCFARepeatPatternCols;
		patternData.resize(count);
		for (uint32 r = 0; r < ifd.fCFARepeatPatternRows; ++r) {
			for (uint32 c = 0; c < ifd.fCFARepeatPatternCols; ++c) {
				patternData[r * ifd.fCFARepeatPatternCols + c] = ifd.fCFAPattern[r][c];
			}
		}
		pattern.SetData(patternData.data());
		pattern.SetCount(count);
		dir.Add(&pattern);

		uint32 planeCount = ifd.fSamplesPerPixel ? ifd.fSamplesPerPixel : 3;
		if (ifd.fPhotometricInterpretation == piCFA) {
			planeCount = 3;
		}
		if (planeCount > kMaxColorPlanes) planeCount = kMaxColorPlanes;
		for (uint32 i = 0; i < planeCount; ++i) {
			planeColorData[i] = ifd.fCFAPlaneColor[i];
		}
		planeColor.SetCount(planeCount);
		dir.Add(&planeColor);

		dir.Add(&cfaLayout);

		if (ifd.fCFARepeatPatternRows == 2 && ifd.fCFARepeatPatternCols == 2) {
			dir.Add(&greenSplit);
		}
	}
};

struct RangeTags {
	uint16 blackRepeatDimData[2] = {0, 0};
	tag_uint16_ptr blackRepeatDim;
	std::vector<dng_urational> blackLevelData;
	tag_urational_ptr blackLevel;
	std::vector<uint16> whiteLevel16;
	std::vector<uint32> whiteLevel32;
	tag_uint16_ptr whiteLevel16Tag;
	tag_uint32_ptr whiteLevel32Tag;
	bool useWhite32 = false;

	RangeTags(dng_tiff_directory &dir, const dng_ifd &ifd, uint32 planes)
	: blackRepeatDim(tcBlackLevelRepeatDim, blackRepeatDimData, 2)
	, blackLevel(tcBlackLevel, nullptr)
	, whiteLevel16Tag(tcWhiteLevel, nullptr)
	, whiteLevel32Tag(tcWhiteLevel, nullptr) {
		if (ifd.fBlackLevelRepeatRows > 0 && ifd.fBlackLevelRepeatCols > 0) {
			blackRepeatDimData[0] = (uint16)ifd.fBlackLevelRepeatRows;
			blackRepeatDimData[1] = (uint16)ifd.fBlackLevelRepeatCols;
			dir.Add(&blackRepeatDim);

			uint32 count = ifd.fBlackLevelRepeatRows * ifd.fBlackLevelRepeatCols * planes;
			blackLevelData.resize(count);
			uint32 index = 0;
			for (uint32 r = 0; r < ifd.fBlackLevelRepeatRows; ++r) {
				for (uint32 c = 0; c < ifd.fBlackLevelRepeatCols; ++c) {
					for (uint32 p = 0; p < planes; ++p) {
						dng_urational value;
						value.Set_real64(ifd.fBlackLevel[r][c][p]);
						blackLevelData[index++] = value;
					}
				}
			}
			blackLevel.SetData(blackLevelData.data());
			blackLevel.SetCount(count);
			dir.Add(&blackLevel);
		}

		if (planes == 0) return;
		whiteLevel16.resize(planes);
		whiteLevel32.resize(planes);
		for (uint32 p = 0; p < planes; ++p) {
			whiteLevel32[p] = (uint32)ifd.fWhiteLevel[p];
			if (whiteLevel32[p] > 0x0FFFF) useWhite32 = true;
			whiteLevel16[p] = (uint16)std::min<uint32>(whiteLevel32[p], 0xFFFF);
		}
		if (useWhite32) {
			whiteLevel32Tag.SetData(whiteLevel32.data());
			whiteLevel32Tag.SetCount(planes);
			dir.Add(&whiteLevel32Tag);
		} else {
			whiteLevel16Tag.SetData(whiteLevel16.data());
			whiteLevel16Tag.SetCount(planes);
			dir.Add(&whiteLevel16Tag);
		}
	}
};

struct ColorTags {
	std::vector<dng_urational> analogBalanceData;
	tag_urational_ptr analogBalance;
	std::vector<dng_urational> asShotNeutralData;
	tag_urational_ptr asShotNeutral;

	ColorTags(dng_tiff_directory &dir, const dng_negative &neg, uint32 channels)
	: analogBalance(tcAnalogBalance, nullptr)
	, asShotNeutral(tcAsShotNeutral, nullptr) {
		if (channels == 0 || channels > kMaxColorPlanes) return;

		bool anyAnalog = false;
		analogBalanceData.resize(channels);
		for (uint32 c = 0; c < channels; ++c) {
			analogBalanceData[c] = neg.AnalogBalanceR(c);
			if (analogBalanceData[c].As_real64() != 1.0) {
				anyAnalog = true;
			}
		}
		if (anyAnalog) {
			analogBalance.SetData(analogBalanceData.data());
			analogBalance.SetCount(channels);
			dir.Add(&analogBalance);
		}

		if (neg.HasCameraNeutral()) {
			asShotNeutralData.resize(channels);
			for (uint32 c = 0; c < channels; ++c) {
				asShotNeutralData[c] = neg.CameraNeutralR(c);
			}
			asShotNeutral.SetData(asShotNeutralData.data());
			asShotNeutral.SetCount(channels);
			dir.Add(&asShotNeutral);
		}
	}
};

struct DngProfileTags {
	std::unique_ptr<tag_uint16> calibIlluminant1;
	std::unique_ptr<tag_uint16> calibIlluminant2;
	std::unique_ptr<tag_matrix> colorMatrix1;
	std::unique_ptr<tag_matrix> colorMatrix2;
	std::unique_ptr<tag_matrix> forwardMatrix1;
	std::unique_ptr<tag_matrix> forwardMatrix2;
	std::unique_ptr<tag_matrix> cameraCalibration1;
	std::unique_ptr<tag_matrix> cameraCalibration2;
	std::unique_ptr<tag_string> uniqueModel;

	DngProfileTags(dng_tiff_directory &dir, const dng_negative &neg) {
		if (neg.ProfileCount() > 0) {
			const dng_camera_profile &profile = neg.ProfileByIndex(0);
			uint32 illum = profile.CalibrationIlluminant1();
			if (illum != 0) {
				calibIlluminant1.reset(new tag_uint16(tcCalibrationIlluminant1, (uint16)illum));
				dir.Add(calibIlluminant1.get());
			}
			illum = profile.CalibrationIlluminant2();
			if (illum != 0) {
				calibIlluminant2.reset(new tag_uint16(tcCalibrationIlluminant2, (uint16)illum));
				dir.Add(calibIlluminant2.get());
			}
			if (profile.HasColorMatrix1()) {
				colorMatrix1.reset(new tag_matrix(tcColorMatrix1, profile.ColorMatrix1()));
				dir.Add(colorMatrix1.get());
			}
			if (profile.HasColorMatrix2()) {
				colorMatrix2.reset(new tag_matrix(tcColorMatrix2, profile.ColorMatrix2()));
				dir.Add(colorMatrix2.get());
			}
			if (profile.ForwardMatrix1().Rows() > 0 && profile.ForwardMatrix1().Cols() > 0) {
				forwardMatrix1.reset(new tag_matrix(tcForwardMatrix1, profile.ForwardMatrix1()));
				dir.Add(forwardMatrix1.get());
			}
			if (profile.ForwardMatrix2().Rows() > 0 && profile.ForwardMatrix2().Cols() > 0) {
				forwardMatrix2.reset(new tag_matrix(tcForwardMatrix2, profile.ForwardMatrix2()));
				dir.Add(forwardMatrix2.get());
			}
		}

		if (neg.CameraCalibration1().Rows() > 0 && neg.CameraCalibration1().Cols() > 0) {
			cameraCalibration1.reset(new tag_matrix(tcCameraCalibration1, neg.CameraCalibration1()));
			dir.Add(cameraCalibration1.get());
		}
		if (neg.CameraCalibration2().Rows() > 0 && neg.CameraCalibration2().Cols() > 0) {
			cameraCalibration2.reset(new tag_matrix(tcCameraCalibration2, neg.CameraCalibration2()));
			dir.Add(cameraCalibration2.get());
		}

		if (neg.ModelName().Length() > 0) {
			uniqueModel.reset(new tag_string(tcUniqueCameraModel, neg.ModelName()));
			dir.Add(uniqueModel.get());
		}
	}
};

struct ExtraDngTagsData {
	bool hasActiveArea = false;
	bool hasDefaultCropOrigin = false;
	bool hasDefaultCropSize = false;
	bool hasDefaultScale = false;
	bool hasAntiAliasStrength = false;
	bool hasBestQualityScale = false;
	bool hasLinearResponseLimit = false;
	bool hasShadowScale = false;
	bool hasBaselineNoise = false;
	bool hasBaselineSharpness = false;
	bool hasNoiseProfile = false;
	bool hasLocalizedCameraModel = false;
	std::string localizedCameraModel;
	bool hasLensInfo = false;
	dng_urational lensInfo[4];
	bool hasProfileName = false;
	std::string profileName;
	bool hasProfileEmbedPolicy = false;
	uint32 profileEmbedPolicy = 0;
	bool hasAsShotProfileName = false;
	std::string asShotProfileName;
	bool hasNoiseReductionApplied = false;
	uint16 noiseReductionApplied = 0;
	bool hasOpcodeList2 = false;
	std::vector<uint8_t> opcodeList2;
	bool hasOpcodeList3 = false;
	std::vector<uint8_t> opcodeList3;
	bool hasRawDataUniqueID = false;
	std::vector<uint8_t> rawDataUniqueID;
	bool hasNewRawImageDigest = false;
	std::vector<uint8_t> newRawImageDigest;
};

struct DngExtraTags {
	uint32 activeAreaData[4] = {0, 0, 0, 0};
	tag_uint32_ptr activeArea;
	dng_urational cropOriginData[2];
	dng_urational cropSizeData[2];
	tag_urational_ptr cropOrigin;
	tag_urational_ptr cropSize;
	dng_urational defaultScaleData[2];
	tag_urational_ptr defaultScale;
	std::unique_ptr<tag_urational> antiAliasStrength;
	std::unique_ptr<tag_urational> bestQualityScale;
	std::unique_ptr<tag_urational> linearResponseLimit;
	std::unique_ptr<tag_urational> shadowScale;
	std::unique_ptr<tag_urational> baselineNoise;
	std::unique_ptr<tag_urational> baselineSharpness;
	std::unique_ptr<tag_dng_noise_profile> noiseProfile;
	tag_urational_ptr lensInfo;
	std::unique_ptr<tag_string> localizedCameraModel;
	std::unique_ptr<tag_string> profileName;
	std::unique_ptr<tag_uint16> profileEmbedPolicy;
	std::unique_ptr<tag_string> asShotProfileName;
	std::unique_ptr<tag_uint16> noiseReductionApplied;
	std::unique_ptr<tag_data_ptr> opcodeList2;
	std::unique_ptr<tag_data_ptr> opcodeList3;
	uint8 rawDataUniqueIDData[dng_fingerprint::kDNGFingerprintSize] = {};
	tag_uint8_ptr rawDataUniqueID;
	uint8 newRawImageDigestData[dng_fingerprint::kDNGFingerprintSize] = {};
	tag_uint8_ptr newRawImageDigest;

	DngExtraTags(dng_tiff_directory &dir,
				 const dng_ifd &ifd,
				 const dng_negative &neg,
				 const ExtraDngTagsData &extra)
	: activeArea(tcActiveArea, activeAreaData, 4)
	, cropOrigin(tcDefaultCropOrigin, cropOriginData, 2)
	, cropSize(tcDefaultCropSize, cropSizeData, 2)
	, defaultScale(tcDefaultScale, defaultScaleData, 2)
	, lensInfo(tcLensInfo, nullptr, 4)
	, rawDataUniqueID(tcRawDataUniqueID, nullptr, dng_fingerprint::kDNGFingerprintSize)
	, newRawImageDigest(tcNewRawImageDigest, nullptr, dng_fingerprint::kDNGFingerprintSize) {
		if (extra.hasActiveArea && !ifd.fActiveArea.IsZero()) {
			activeAreaData[0] = (uint32)ifd.fActiveArea.t;
			activeAreaData[1] = (uint32)ifd.fActiveArea.l;
			activeAreaData[2] = (uint32)ifd.fActiveArea.b;
			activeAreaData[3] = (uint32)ifd.fActiveArea.r;
			activeArea.SetData(activeAreaData);
			activeArea.SetCount(4);
			dir.Add(&activeArea);
		}
		if (extra.hasDefaultCropOrigin &&
			ifd.fDefaultCropOriginH.IsValid() &&
			ifd.fDefaultCropOriginV.IsValid()) {
			cropOriginData[0] = ifd.fDefaultCropOriginH;
			cropOriginData[1] = ifd.fDefaultCropOriginV;
			cropOrigin.SetData(cropOriginData);
			cropOrigin.SetCount(2);
			dir.Add(&cropOrigin);
		}
		if (extra.hasDefaultCropSize &&
			ifd.fDefaultCropSizeH.IsValid() &&
			ifd.fDefaultCropSizeV.IsValid()) {
			cropSizeData[0] = ifd.fDefaultCropSizeH;
			cropSizeData[1] = ifd.fDefaultCropSizeV;
			cropSize.SetData(cropSizeData);
			cropSize.SetCount(2);
			dir.Add(&cropSize);
		}

		if (extra.hasDefaultScale &&
			ifd.fDefaultScaleH.IsValid() &&
			ifd.fDefaultScaleV.IsValid()) {
			defaultScaleData[0] = ifd.fDefaultScaleH;
			defaultScaleData[1] = ifd.fDefaultScaleV;
			defaultScale.SetData(defaultScaleData);
			defaultScale.SetCount(2);
			dir.Add(&defaultScale);
		}

		if (extra.hasAntiAliasStrength && ifd.fAntiAliasStrength.IsValid()) {
			antiAliasStrength.reset(new tag_urational(tcAntiAliasStrength, ifd.fAntiAliasStrength));
			dir.Add(antiAliasStrength.get());
		}

		if (extra.hasBestQualityScale && ifd.fBestQualityScale.IsValid()) {
			bestQualityScale.reset(new tag_urational(tcBestQualityScale, ifd.fBestQualityScale));
			dir.Add(bestQualityScale.get());
		}
		dng_urational lrl = neg.LinearResponseLimitR();
		if (extra.hasLinearResponseLimit && lrl.IsValid() && lrl.As_real64() != 0.0) {
			linearResponseLimit.reset(new tag_urational(tcLinearResponseLimit, lrl));
			dir.Add(linearResponseLimit.get());
		}
		dng_urational ss = neg.ShadowScaleR();
		if (extra.hasShadowScale && ss.IsValid() && ss.As_real64() != 0.0) {
			shadowScale.reset(new tag_urational(tcShadowScale, ss));
			dir.Add(shadowScale.get());
		}

		dng_urational bn = neg.BaselineNoiseR();
		if (extra.hasBaselineNoise && bn.IsValid() && bn.As_real64() != 0.0) {
			baselineNoise.reset(new tag_urational(tcBaselineNoise, bn));
			dir.Add(baselineNoise.get());
		}
		dng_urational bs = neg.BaselineSharpnessR();
		if (extra.hasBaselineSharpness && bs.IsValid() && bs.As_real64() != 0.0) {
			baselineSharpness.reset(new tag_urational(tcBaselineSharpness, bs));
			dir.Add(baselineSharpness.get());
		}

		if (extra.hasNoiseProfile && neg.HasNoiseProfile()) {
			noiseProfile.reset(new tag_dng_noise_profile(neg.NoiseProfile()));
			dir.Add(noiseProfile.get());
		}

		if (extra.hasLensInfo) {
			lensInfo.SetData(extra.lensInfo);
			lensInfo.SetCount(4);
			dir.Add(&lensInfo);
		}
		if (extra.hasLocalizedCameraModel) {
			dng_string model;
			model.Set(extra.localizedCameraModel.c_str());
			localizedCameraModel.reset(new tag_string(tcLocalizedCameraModel, model));
			dir.Add(localizedCameraModel.get());
		}
		if (extra.hasProfileName) {
			dng_string name;
			name.Set(extra.profileName.c_str());
			profileName.reset(new tag_string(tcProfileName, name));
			dir.Add(profileName.get());
		}
		if (extra.hasProfileEmbedPolicy) {
			profileEmbedPolicy.reset(new tag_uint16(tcProfileEmbedPolicy, (uint16)extra.profileEmbedPolicy));
			dir.Add(profileEmbedPolicy.get());
		}
		if (extra.hasAsShotProfileName) {
			dng_string name;
			name.Set(extra.asShotProfileName.c_str());
			asShotProfileName.reset(new tag_string(tcAsShotProfileName, name));
			dir.Add(asShotProfileName.get());
		}
		if (extra.hasNoiseReductionApplied) {
			noiseReductionApplied.reset(new tag_uint16(tcNoiseReductionApplied, extra.noiseReductionApplied));
			dir.Add(noiseReductionApplied.get());
		}
		if (extra.hasOpcodeList2 && !extra.opcodeList2.empty()) {
			opcodeList2.reset(new tag_data_ptr(tcOpcodeList2,
											  ttUndefined,
											  (uint32)extra.opcodeList2.size(),
											  extra.opcodeList2.data()));
			dir.Add(opcodeList2.get());
		}
		if (extra.hasOpcodeList3 && !extra.opcodeList3.empty()) {
			opcodeList3.reset(new tag_data_ptr(tcOpcodeList3,
											  ttUndefined,
											  (uint32)extra.opcodeList3.size(),
											  extra.opcodeList3.data()));
			dir.Add(opcodeList3.get());
		}
		if (extra.hasRawDataUniqueID && extra.rawDataUniqueID.size() == dng_fingerprint::kDNGFingerprintSize) {
			std::memcpy(rawDataUniqueIDData, extra.rawDataUniqueID.data(), dng_fingerprint::kDNGFingerprintSize);
			rawDataUniqueID.SetData(rawDataUniqueIDData);
			rawDataUniqueID.SetCount(dng_fingerprint::kDNGFingerprintSize);
			dir.Add(&rawDataUniqueID);
		}
		if (extra.hasNewRawImageDigest && extra.newRawImageDigest.size() == dng_fingerprint::kDNGFingerprintSize) {
			std::memcpy(newRawImageDigestData, extra.newRawImageDigest.data(), dng_fingerprint::kDNGFingerprintSize);
			newRawImageDigest.SetData(newRawImageDigestData);
			newRawImageDigest.SetCount(dng_fingerprint::kDNGFingerprintSize);
			dir.Add(&newRawImageDigest);
		}
	}
};

class HRExifTagSet : public exif_tag_set {
public:
	tag_uint32 fPixelXDimensionTag;
	tag_uint32 fPixelYDimensionTag;

	HRExifTagSet(dng_tiff_directory &directory,
				 const dng_exif &exif,
				 uint32 fallbackWidth,
				 uint32 fallbackHeight,
				 bool makerNoteSafe = false,
				 const void *makerNoteData = nullptr,
				 uint32 makerNoteLength = 0,
				 bool insideDNG = false)
	: exif_tag_set(directory, exif, makerNoteSafe, makerNoteData, makerNoteLength, insideDNG)
	, fPixelXDimensionTag(tcPixelXDimension, exif.fPixelXDimension ? exif.fPixelXDimension : fallbackWidth)
	, fPixelYDimensionTag(tcPixelYDimension, exif.fPixelYDimension ? exif.fPixelYDimension : fallbackHeight) {
		uint32 x = exif.fPixelXDimension ? exif.fPixelXDimension : fallbackWidth;
		uint32 y = exif.fPixelYDimension ? exif.fPixelYDimension : fallbackHeight;
		if (x > 0) {
			fPixelXDimensionTag.Set(x);
			fExifIFD.Add(&fPixelXDimensionTag);
		}
		if (y > 0) {
			fPixelYDimensionTag.Set(y);
			fExifIFD.Add(&fPixelYDimensionTag);
		}
	}
};

struct FrameIFDContext {
	dng_ifd ifd;
	AutoPtr<dng_image> image;
	dng_exif exif;
	AutoPtr<dng_negative> negative;
	dng_tiff_directory dir;
	std::unique_ptr<dng_basic_tag_set> basic;
	std::unique_ptr<exif_tag_set> exifTags;
	std::unique_ptr<MosaicTags> mosaicTags;
	std::unique_ptr<RangeTags> rangeTags;
	std::unique_ptr<ColorTags> colorTags;
	std::unique_ptr<DngProfileTags> profileTags;
	std::unique_ptr<DngExtraTags> extraTags;
	ExtraDngTagsData extraData;
	std::unique_ptr<tag_srational> baselineExposure;
	std::unique_ptr<tag_uint16> orientationTag;
	std::unique_ptr<tag_uint32> ceedSubIFDType;
	std::unique_ptr<tag_uint32> ceedSubIFDSubtype;
	uint64 ifdOffset = 0;
	uint64 exifOffset = 0;
};

struct MainIFDContext {
	dng_ifd ifd;
	dng_exif exif;
	dng_tiff_directory dir;
	std::unique_ptr<dng_basic_tag_set> basic;
	std::unique_ptr<exif_tag_set> exifTags;
	std::unique_ptr<MosaicTags> mosaicTags;
	std::unique_ptr<RangeTags> rangeTags;
	std::unique_ptr<ColorTags> colorTags;
	std::unique_ptr<DngProfileTags> profileTags;
	std::unique_ptr<DngExtraTags> extraTags;
	std::unique_ptr<tag_srational> baselineExposure;
	std::unique_ptr<tag_uint16> orientationTag;
	std::unique_ptr<tag_uint8_ptr> dngVersionTag;
	std::unique_ptr<tag_uint8_ptr> dngBackwardTag;
	std::unique_ptr<tag_uint32> ceedContainerType;
	std::unique_ptr<tag_uint32> ceedContainerVersion;
	std::unique_ptr<tag_uint32> ceedCaptureVariation;
	std::unique_ptr<tag_data_ptr> auxiliaryInfoTag;
	std::vector<uint8_t> auxiliaryInfoData;
	std::array<uint8, 4> dngVersionData{};
	std::array<uint8, 4> dngBackwardData{};
	uint64 ifdOffset = 0;
	uint64 exifOffset = 0;
};

struct PreviewIFDContext {
	std::shared_ptr<dng_preview> preview;
	dng_tiff_directory dir;
	std::unique_ptr<dng_basic_tag_set> basic;
	dng_exif exif;
	std::unique_ptr<HRExifTagSet> exifTags;
	std::unique_ptr<ColorTags> colorTags;
	std::unique_ptr<DngProfileTags> profileTags;
	std::unique_ptr<tag_uint16> orientationTag;
	std::unique_ptr<tag_uint8_ptr> dngVersionTag;
	std::unique_ptr<tag_uint8_ptr> dngBackwardTag;
	std::unique_ptr<tag_uint32> ceedContainerType;
	std::unique_ptr<tag_uint32> ceedContainerVersion;
	std::unique_ptr<tag_uint32> ceedCaptureVariation;
	std::unique_ptr<tag_data_ptr> auxiliaryInfoTag;
	std::vector<uint8_t> auxiliaryInfoData;
	std::array<uint8, 4> dngVersionData{};
	std::array<uint8, 4> dngBackwardData{};
	std::unique_ptr<tag_uint32> ceedSubIFDType;
	std::unique_ptr<tag_uint32> ceedSubIFDSubtype;
	uint64 ifdOffset = 0;
	uint64 exifOffset = 0;
};

struct ProcessedIFDContext {
	dng_ifd ifd;
	AutoPtr<dng_image> image;
	dng_tiff_directory dir;
	std::unique_ptr<dng_basic_tag_set> basic;
	std::unique_ptr<MosaicTags> mosaicTags;
	std::unique_ptr<RangeTags> rangeTags;
	std::unique_ptr<tag_uint32> ceedSubIFDType;
	std::unique_ptr<tag_uint32> ceedSubIFDSubtype;
	uint64 ifdOffset = 0;
};

static void addBaselineExposureTag_(dng_tiff_directory &dir,
									const dng_negative &neg,
									std::unique_ptr<tag_srational> &outTag) {
	dng_srational be = neg.BaselineExposureR();
	if (be.IsValid() && be.As_real64() != 0.0) {
		outTag.reset(new tag_srational(tcBaselineExposure, be));
		dir.Add(outTag.get());
	}
}

static void addOrientationTag_(dng_tiff_directory &dir,
							   const dng_ifd &ifd,
							   std::unique_ptr<tag_uint16> &outTag) {
	if (ifd.fOrientation > 0) {
		outTag.reset(new tag_uint16(tcOrientation, (uint16)ifd.fOrientation));
		dir.Add(outTag.get());
	}
}

static void addDngVersionTags_(dng_tiff_directory &dir, uint32 dngVersion, uint32 dngBackwardVersion,
							   std::unique_ptr<tag_uint8_ptr> &dngVersionTag,
							   std::unique_ptr<tag_uint8_ptr> &dngBackwardTag,
							   std::array<uint8, 4> &dngVersionData,
							   std::array<uint8, 4> &dngBackwardData) {
	dngVersionData[0] = (uint8)(dngVersion >> 24);
	dngVersionData[1] = (uint8)(dngVersion >> 16);
	dngVersionData[2] = (uint8)(dngVersion >> 8);
	dngVersionData[3] = (uint8)(dngVersion);

	dngBackwardData[0] = (uint8)(dngBackwardVersion >> 24);
	dngBackwardData[1] = (uint8)(dngBackwardVersion >> 16);
	dngBackwardData[2] = (uint8)(dngBackwardVersion >> 8);
	dngBackwardData[3] = (uint8)(dngBackwardVersion);

	dngVersionTag.reset(new tag_uint8_ptr(tcDNGVersion, dngVersionData.data(), 4));
	dngBackwardTag.reset(new tag_uint8_ptr(tcDNGBackwardVersion, dngBackwardData.data(), 4));
	dir.Add(dngVersionTag.get());
	dir.Add(dngBackwardTag.get());
}

static void addCeedContainerTags_(dng_tiff_directory &dir,
								  HRDngCContainerType type,
								  uint32 version,
								  HRDngCCaptureVariation captureVariation,
								  std::unique_ptr<tag_uint32> &typeTag,
								  std::unique_ptr<tag_uint32> &versionTag,
								  std::unique_ptr<tag_uint32> &captureVariationTag) {
	if (type != HRDngCContainerTypeNone) {
		typeTag.reset(new tag_uint32(kCeedContainerTypeTag, (uint32)type));
		dir.Add(typeTag.get());
	}
	if (version > 0) {
		versionTag.reset(new tag_uint32(kCeedContainerVersionTag, version));
		dir.Add(versionTag.get());
	}
	if (captureVariation != HRDngCCaptureVariationNone) {
		captureVariationTag.reset(new tag_uint32(kCeedCaptureVariationTag, (uint32)captureVariation));
		dir.Add(captureVariationTag.get());
	}
}

static void addCeedSubIFDTags_(dng_tiff_directory &dir,
							   HRDngCImageType type,
							   uint32 subtype,
							   std::unique_ptr<tag_uint32> &typeTag,
							   std::unique_ptr<tag_uint32> &subtypeTag) {
	if (type == HRDngCImageTypeUnknown && subtype == 0) return;
	if (type != HRDngCImageTypeUnknown) {
		typeTag.reset(new tag_uint32(kCeedSubIFDTypeTag, (uint32)type));
		dir.Add(typeTag.get());
	}
	if (subtype != 0) {
		subtypeTag.reset(new tag_uint32(kCeedSubIFDSubtypeTag, subtype));
		dir.Add(subtypeTag.get());
	}
}

static void applyBayerPattern_(dng_negative &neg, const std::string &pattern);
static void configurePrimaryRawIFD_(dng_ifd &ifd, const ImageView &view, const std::string &pattern, const DngEncoder::Options &opt);
static void setActiveAreaFallback_(dng_negative &neg, dng_ifd &ifd, const ImageView &image);
static void applyDNGMetadata_(dng_negative *neg, dng_ifd &ifd, const MetadataDict &dng);
static void fillExtraDngTagsData_(const MetadataDict &dng, ExtraDngTagsData &out);
static void fillExtraTiffTagsData_(const MetadataDict &tiff, ExtraDngTagsData &out);
static uint32 pixelTypeToDngType_(HRDngCPixelType pt);
static bool parseCfaPattern_(const std::string &pattern, bool &isQuad, uint32 &phase);
static void setBayerPatternIFD_(dng_ifd &ifd, uint32 phase);
static void setQuadBayerPatternIFD_(dng_ifd &ifd, uint32 phase);
static void splitFrameMetadata_(const MetadataDict &root,
								const MetadataDict *&tiff,
								const MetadataDict *&exif,
								const MetadataDict *&gps,
								const MetadataDict *&dng);
static void applyEXIFMetadata_(dng_exif &exif, const MetadataDict &exifDict);
static AutoPtr<dng_image> makeDngImageFromView_(dng_host &host, const ImageView &view);
static AutoPtr<dng_image> makeDngImageFromInterleavedRGBA8_(dng_host &host, const ImageView &view);

static void buildFrameContext_(FrameIFDContext &ctx,
							   dng_host &host,
							   const ImageView &view,
							   const std::string &pattern,
							   const MetadataDict &metadata,
							   HRDngCImageType subType,
							   uint32 subtype,
							   const DngEncoder::Options &opt,
							   const dng_ifd &fallbackIFD,
							   const dng_negative &primaryNegative) {
	const char *stage = "init";
	try {
		stage = "init ifd";
		ctx.ifd = dng_ifd();
		stage = "create bracket negative";
		try {
			ctx.negative.Reset(host.Make_dng_negative());
		} catch (const dng_exception &) {
			ctx.negative.Reset();
		}
		if (ctx.negative.Get()) {
			stage = "apply bayer pattern";
			applyBayerPattern_(*ctx.negative, pattern);
		}
		stage = "configure ifd";
		configurePrimaryRawIFD_(ctx.ifd, view, pattern, opt);
		stage = "active area fallback";
		if (ctx.negative.Get()) {
			setActiveAreaFallback_(*ctx.negative, ctx.ifd, view);
		} else {
			ctx.ifd.fActiveArea = fallbackIFD.fActiveArea;
			if (ctx.ifd.fActiveArea.IsZero()) {
				ctx.ifd.fActiveArea = dng_rect(0, 0, (int32)view.height, (int32)view.width);
			}
		}

		const MetadataDict *tiff = nullptr;
		const MetadataDict *exif = nullptr;
		const MetadataDict *gps = nullptr;
		const MetadataDict *dng = nullptr;
		stage = "split metadata";
		splitFrameMetadata_(metadata, tiff, exif, gps, dng);

		if (dng) {
			stage = "apply dng metadata";
			applyDNGMetadata_(ctx.negative.Get(), ctx.ifd, *dng);
		}
		if (tiff) {
			stage = "apply tiff orientation";
			uint32 orientation = 0;
			auto orientationIt = tiff->find("Orientation");
			if (orientationIt != tiff->end() &&
				orientationIt->second.type == MetadataValue::Type::Number &&
				orientationIt->second.number > 0.0) {
				orientation = (uint32)std::llround(orientationIt->second.number);
				if (ctx.negative.Get()) {
					dng_orientation o;
					o.SetTIFF(orientation);
					ctx.negative->SetBaseOrientation(o);
				}
				ctx.ifd.fOrientation = orientation;
			}
		}
		if (exif) {
			stage = "apply exif metadata";
			applyEXIFMetadata_(ctx.exif, *exif);
		}
		if (dng) {
			fillExtraDngTagsData_(*dng, ctx.extraData);
			const bool hasFixVignette = (dng->find("FixVignetteRadial") != dng->end());
			const bool hasOpcodeList3Input = (dng->find("OpcodeList3") != dng->end());
			if (hasFixVignette &&
				!ctx.extraData.hasOpcodeList3 &&
				!hasOpcodeList3Input) {
				throw std::runtime_error("FixVignetteRadial provided but could not be encoded into OpcodeList3.");
			}
			if (opt.validateBeforeWrite && ctx.extraData.hasOpcodeList3) {
				std::fprintf(stderr,
							 "[HRDngEncoder] SubIFD OpcodeList3 present (%u bytes)%s\n",
							 (uint32)ctx.extraData.opcodeList3.size(),
							 hasFixVignette ? " [from FixVignetteRadial or provided bytes]" : "");
			}
		}
		if (tiff) {
			fillExtraTiffTagsData_(*tiff, ctx.extraData);
		}

		stage = "fill black/white level";
		if (ctx.ifd.fBlackLevelRepeatRows == 0 || ctx.ifd.fBlackLevelRepeatCols == 0) {
			ctx.ifd.fBlackLevelRepeatRows = fallbackIFD.fBlackLevelRepeatRows;
			ctx.ifd.fBlackLevelRepeatCols = fallbackIFD.fBlackLevelRepeatCols;
			for (uint32 r = 0; r < kMaxBlackPattern; ++r) {
				for (uint32 c = 0; c < kMaxBlackPattern; ++c) {
					for (uint32 p = 0; p < kMaxColorPlanes; ++p) {
						ctx.ifd.fBlackLevel[r][c][p] = fallbackIFD.fBlackLevel[r][c][p];
					}
				}
			}
		}
		for (uint32 p = 0; p < kMaxColorPlanes; ++p) {
			if (ctx.ifd.fWhiteLevel[p] == 0) {
				ctx.ifd.fWhiteLevel[p] = fallbackIFD.fWhiteLevel[p];
			}
		}

		stage = "create image";
		ctx.image.Reset(makeDngImageFromView_(host, view).Release());

		stage = "basic tags";
		ctx.basic.reset(new dng_basic_tag_set(ctx.dir, ctx.ifd));
		stage = "orientation tag";
		addOrientationTag_(ctx.dir, ctx.ifd, ctx.orientationTag);
		stage = "exif tags";
		ctx.exifTags.reset(new HRExifTagSet(ctx.dir,
										   ctx.exif,
										   ctx.ifd.fImageWidth,
										   ctx.ifd.fImageLength,
										   false,
										   nullptr,
										   0,
										   true));
		stage = "mosaic tags";
		ctx.mosaicTags.reset(new MosaicTags(ctx.dir, ctx.ifd));
		uint32 planes = ctx.ifd.fSamplesPerPixel ? ctx.ifd.fSamplesPerPixel : 1;
		stage = "range tags";
		ctx.rangeTags.reset(new RangeTags(ctx.dir, ctx.ifd, planes));
		stage = "color tags";
		{
			const dng_negative &tagNeg = ctx.negative.Get() ? *ctx.negative : primaryNegative;
			ctx.colorTags.reset(new ColorTags(ctx.dir, tagNeg, tagNeg.ColorChannels()));
		}
		stage = "profile tags";
		if (ctx.negative.Get()) {
			ctx.profileTags.reset(new DngProfileTags(ctx.dir, *ctx.negative));
		}
		stage = "extra tags";
		if (ctx.negative.Get()) {
			ctx.extraTags.reset(new DngExtraTags(ctx.dir, ctx.ifd, *ctx.negative, ctx.extraData));
		}
		stage = "baseline exposure";
		{
			const dng_negative &tagNeg = ctx.negative.Get() ? *ctx.negative : primaryNegative;
			addBaselineExposureTag_(ctx.dir, tagNeg, ctx.baselineExposure);
		}
		stage = "ceed subifd tags";
		addCeedSubIFDTags_(ctx.dir, subType, (uint32)subtype,
						   ctx.ceedSubIFDType, ctx.ceedSubIFDSubtype);
	} catch (const dng_exception &e) {
		std::ostringstream oss;
		oss << "Bracket context failed at " << stage << " (code=" << e.ErrorCode() << ")";
		throw std::runtime_error(oss.str());
	}
}

static void configureProcessedIFD_(dng_ifd &ifd,
								   const ProcessedImageSpec &spec,
								   const std::string &cfaPattern,
								   const dng_ifd &primaryIFD,
								   const DngEncoder::Options &opt) {
	ifd.fImageWidth = spec.image.width;
	ifd.fImageLength = spec.image.height;
	ifd.fSamplesPerPixel = spec.image.planes;
	ifd.fBitsPerSample[0] = (uint16)(TagTypeSize(pixelTypeToDngType_(spec.image.sampleType)) * 8);
	ifd.fPlanarConfiguration = pcInterleaved;
	ifd.fCompression = ccUncompressed;
	ifd.fNewSubFileType = 0x0001u; // Reduced-resolution/auxiliary by default.
	ifd.fUsesTiles = false;
	ifd.fUsesStrips = true;
	ifd.SetSingleStrip();

	switch (opt.processedCompression) {
		case HRDngCCompressionUncompressed:
			ifd.fCompression = ccUncompressed;
			break;
		case HRDngCCompressionLegacyLosslessJPEG:
			ifd.fCompression = ccJPEG;
			break;
		case HRDngCCompressionDeflate:
			ifd.fCompression = ccDeflate;
			break;
		case HRDngCCompressionJXLLossless:
		case HRDngCCompressionJXLLossy:
			ifd.fCompression = ccJXL;
			ifd.fUsesTiles = true;
			ifd.fUsesStrips = false;
			if (ifd.fTileWidth == 0) ifd.fTileWidth = 512;
			if (ifd.fTileLength == 0) ifd.fTileLength = 512;
			break;
	}

	if (spec.layout == HRDngCPixelLayoutCFA) {
		ifd.fPhotometricInterpretation = piCFA;
		bool isQuad = false;
		uint32 phase = 0;
		if (!parseCfaPattern_(cfaPattern, isQuad, phase)) {
			isQuad = false;
			phase = 0;
		}
		if (isQuad) {
			setQuadBayerPatternIFD_(ifd, phase);
		} else {
			setBayerPatternIFD_(ifd, phase);
		}
	} else {
		if (spec.layout == HRDngCPixelLayoutRGB) {
			ifd.fPhotometricInterpretation = piRGB;
		} else {
			ifd.fPhotometricInterpretation = piBlackIsZero;
		}
	}

	uint32 format = sampleFormatForPixelType_(spec.image.sampleType);
	for (uint32 p = 0; p < kMaxSamplesPerPixel; ++p) {
		ifd.fSampleFormat[p] = format;
	}

	(void)opt;
}

static void buildProcessedContext_(ProcessedIFDContext &ctx,
							   dng_host &host,
							   const ProcessedImageSpec &spec,
							   const std::string &cfaPattern,
							   const dng_ifd &primaryIFD,
							   const DngEncoder::Options &opt) {
	ctx.ifd = dng_ifd();
	configureProcessedIFD_(ctx.ifd, spec, cfaPattern, primaryIFD, opt);
	ctx.image.Reset(makeDngImageFromView_(host, spec.image).Release());

	ctx.basic.reset(new dng_basic_tag_set(ctx.dir, ctx.ifd));
	if (spec.layout == HRDngCPixelLayoutCFA) {
		ctx.mosaicTags.reset(new MosaicTags(ctx.dir, ctx.ifd));
	}
	addCeedSubIFDTags_(ctx.dir, spec.type, (uint32)spec.subtype,
				   ctx.ceedSubIFDType, ctx.ceedSubIFDSubtype);
}

static void applyJXLEncodeSettings_(dng_host &host,
						 dng_ifd &ifd,
						 const dng_image &image,
						 bool isMosaic,
						 bool lossless,
						 const dng_negative *negative) {
	if (ifd.fCompression != ccJXL) return;
	dng_host::use_case_enum useCase;
	if (isMosaic) {
		useCase = lossless ? dng_host::use_case_LosslessMosaic
						: dng_host::use_case_LossyMosaic;
	} else {
		useCase = lossless ? dng_host::use_case_LosslessEnhancedImage
						: dng_host::use_case_EnhancedImage;
	}
	std::shared_ptr<const dng_jxl_encode_settings> settings(
		host.MakeJXLEncodeSettings(useCase, image, negative));
	if (settings) {
		ifd.fJXLEncodeSettings = settings;
		ifd.fJXLDistance = settings->Distance();
		ifd.fJXLEffort = (int32)settings->Effort();
		ifd.fJXLDecodeSpeed = (int32)settings->DecodeSpeed();
	}
}

static void writeDngWithSubIFDs_(dng_host &host,
								 dng_file_stream &out,
								 dng_negative &negative,
								 const dng_ifd &primaryIFD,
								 const ImageView &primaryView,
								 const std::string &cfaPattern,
								 const std::vector<BracketedFrame> &frames,
								 const std::vector<ProcessedImageSpec> &processed,
								 HRDngCContainerType containerType,
								 uint32 containerVersion,
								 HRDngCCaptureVariation captureVariation,
								 const DngEncoder::Options &opt,
								 const ExtraDngTagsData &extraTags,
								 const std::vector<uint8_t> &auxiliaryInfoData,
								 const MetadataDict &primaryMetadataRoot,
								 uint32 saveVersion,
								 bool forceUncompressed,
								 bool hasPreview,
								 const ImageView &previewView,
								 bool previewIsInterleavedRGBA8,
								 bool previewCompress,
								 int previewJpegQuality,
								 bool previewAsMainIFD,
								 std::string *errorContext) {
	(void)forceUncompressed;
	auto setErrorContext = [&](const char *label) {
		if (errorContext) *errorContext = label;
	};
	setErrorContext("build SubIFD contexts");
	auto logIFD = [&](const char *label, const dng_ifd &ifd) {
		if (!opt.validateBeforeWrite) return;
		std::fprintf(stderr,
					 "[HRDngEncoder] %s ifd(w=%u h=%u samples=%u bits=%u comp=%u tiles=%u strips=%u tile=%ux%u photo=%u)\n",
					 label,
					 ifd.fImageWidth,
					 ifd.fImageLength,
					 ifd.fSamplesPerPixel,
					 ifd.fBitsPerSample[0],
					 ifd.fCompression,
					 ifd.fUsesTiles ? 1u : 0u,
					 ifd.fUsesStrips ? 1u : 0u,
					 ifd.fTileWidth,
					 ifd.fTileLength,
					 ifd.fPhotometricInterpretation);
	};
	try {
	MainIFDContext mainCtx;
	mainCtx.ifd = primaryIFD;
	if (!negative.RawDataUniqueID().IsValid()) {
		negative.FindRawDataUniqueID(host);
	}
	if (!negative.NewRawImageDigest().IsValid()) {
		negative.FindNewRawImageDigest(host);
	}
	if (negative.GetExif()) {
		mainCtx.exif = *negative.GetExif();
	}
	mainCtx.basic.reset(new dng_basic_tag_set(mainCtx.dir, mainCtx.ifd));
	addOrientationTag_(mainCtx.dir, mainCtx.ifd, mainCtx.orientationTag);
	mainCtx.exifTags.reset(new HRExifTagSet(mainCtx.dir,
										   mainCtx.exif,
										   mainCtx.ifd.fImageWidth,
										   mainCtx.ifd.fImageLength,
										   false,
										   nullptr,
										   0,
										   true));
	mainCtx.mosaicTags.reset(new MosaicTags(mainCtx.dir, mainCtx.ifd));
	uint32 mainPlanes = mainCtx.ifd.fSamplesPerPixel ? mainCtx.ifd.fSamplesPerPixel : 1;
	mainCtx.rangeTags.reset(new RangeTags(mainCtx.dir, mainCtx.ifd, mainPlanes));
	mainCtx.colorTags.reset(new ColorTags(mainCtx.dir, negative, negative.ColorChannels()));
	mainCtx.profileTags.reset(new DngProfileTags(mainCtx.dir, negative));
	mainCtx.extraTags.reset(new DngExtraTags(mainCtx.dir, mainCtx.ifd, negative, extraTags));
	addBaselineExposureTag_(mainCtx.dir, negative, mainCtx.baselineExposure);
	addDngVersionTags_(mainCtx.dir, saveVersion, saveVersion, mainCtx.dngVersionTag,
					   mainCtx.dngBackwardTag, mainCtx.dngVersionData, mainCtx.dngBackwardData);
	addCeedContainerTags_(mainCtx.dir, containerType, containerVersion, captureVariation,
						  mainCtx.ceedContainerType, mainCtx.ceedContainerVersion,
						  mainCtx.ceedCaptureVariation);
	if (!auxiliaryInfoData.empty()) {
		mainCtx.auxiliaryInfoData = auxiliaryInfoData;
		mainCtx.auxiliaryInfoTag.reset(new tag_data_ptr(tcDNGPrivateData,
														ttUndefined,
														(uint32)mainCtx.auxiliaryInfoData.size(),
														mainCtx.auxiliaryInfoData.data()));
		mainCtx.dir.Add(mainCtx.auxiliaryInfoTag.get());
	}

	std::unique_ptr<PreviewIFDContext> previewCtx;
	if (hasPreview) {
		setErrorContext("build preview context");
		AutoPtr<dng_image> previewImage(previewIsInterleavedRGBA8
										? makeDngImageFromInterleavedRGBA8_(host, previewView)
										: makeDngImageFromView_(host, previewView));
		dng_image_writer writer;
		if (previewCompress) {
			AutoPtr<dng_jpeg_preview> jpegPreview(new dng_jpeg_preview());
			writer.EncodeJPEGPreview(host, *previewImage, *jpegPreview, previewJpegQuality);
			jpegPreview->SetImage(host, previewImage);
			previewCtx.reset(new PreviewIFDContext());
			previewCtx->preview = std::shared_ptr<dng_preview>(jpegPreview.Release());
		} else {
			AutoPtr<dng_image_preview> imagePreview(new dng_image_preview());
			imagePreview->SetImage(host, previewImage);
			previewCtx.reset(new PreviewIFDContext());
			previewCtx->preview = std::shared_ptr<dng_preview>(imagePreview.Release());
		}
		previewCtx->basic.reset(previewCtx->preview->AddTagSet(host, previewCtx->dir));
		if (previewAsMainIFD) {
			previewCtx->exif = mainCtx.exif;
			previewCtx->exifTags.reset(new HRExifTagSet(previewCtx->dir,
													 previewCtx->exif,
													 previewView.width,
													 previewView.height,
													 false,
													 nullptr,
													 0,
													 true));
			if (primaryIFD.fOrientation > 0) {
				previewCtx->orientationTag.reset(new tag_uint16(tcOrientation, (uint16)primaryIFD.fOrientation));
				previewCtx->dir.Add(previewCtx->orientationTag.get());
			}
			previewCtx->colorTags.reset(new ColorTags(previewCtx->dir, negative, negative.ColorChannels()));
			previewCtx->profileTags.reset(new DngProfileTags(previewCtx->dir, negative));
			addDngVersionTags_(previewCtx->dir, saveVersion, saveVersion,
							   previewCtx->dngVersionTag, previewCtx->dngBackwardTag,
							   previewCtx->dngVersionData, previewCtx->dngBackwardData);
			addCeedContainerTags_(previewCtx->dir, containerType, containerVersion, captureVariation,
								  previewCtx->ceedContainerType, previewCtx->ceedContainerVersion,
								  previewCtx->ceedCaptureVariation);
			if (!auxiliaryInfoData.empty()) {
				previewCtx->auxiliaryInfoData = auxiliaryInfoData;
				previewCtx->auxiliaryInfoTag.reset(new tag_data_ptr(tcDNGPrivateData,
																 ttUndefined,
																 (uint32)previewCtx->auxiliaryInfoData.size(),
																 previewCtx->auxiliaryInfoData.data()));
				previewCtx->dir.Add(previewCtx->auxiliaryInfoTag.get());
			}
		} else {
			addCeedSubIFDTags_(previewCtx->dir, HRDngCImageTypePreview, 0,
							   previewCtx->ceedSubIFDType, previewCtx->ceedSubIFDSubtype);
		}
	}

	std::vector<std::unique_ptr<FrameIFDContext>> subCtxs;
	subCtxs.reserve(frames.size() + ((previewAsMainIFD && containerType != HRDngCContainerTypeBracket) ? 1u : 0u));
	if (previewAsMainIFD && containerType != HRDngCContainerTypeBracket) {
		setErrorContext("build primary raw SubIFD context");
		std::unique_ptr<FrameIFDContext> ctx(new FrameIFDContext());
		buildFrameContext_(*ctx, host, primaryView, cfaPattern, primaryMetadataRoot,
						   HRDngCImageTypeUnknown, 0, opt, primaryIFD, negative);
		subCtxs.push_back(std::move(ctx));
	}
	for (const auto &frame : frames) {
		setErrorContext("build bracket context");
		std::unique_ptr<FrameIFDContext> ctx(new FrameIFDContext());
		buildFrameContext_(*ctx, host, frame.image, cfaPattern, frame.metadata,
						   HRDngCImageTypeBracketedFrame, 0, opt, primaryIFD, negative);
		subCtxs.push_back(std::move(ctx));
	}

	std::vector<std::unique_ptr<ProcessedIFDContext>> processedCtxs;
	processedCtxs.reserve(processed.size());
	for (const auto &image : processed) {
		setErrorContext("build processed context");
		std::unique_ptr<ProcessedIFDContext> ctx(new ProcessedIFDContext());
		buildProcessedContext_(*ctx, host, image, cfaPattern, primaryIFD, opt);
		processedCtxs.push_back(std::move(ctx));
	}

	uint32 subCount = (uint32)subCtxs.size() + (uint32)processedCtxs.size() + ((previewCtx && !previewAsMainIFD) ? 1u : 0u);
	tag_big_uints tagSubIFDs(tcSubIFDs, subCount);
	if (subCount > 0) {
		if (previewAsMainIFD && previewCtx) {
			previewCtx->dir.Add(&tagSubIFDs);
		} else {
			mainCtx.dir.Add(&tagSubIFDs);
		}
	}

	const uint64 kMaxTarget32BitDNGSize = 0xFFFFFFFF - 256 * 1024 * 1024;
	auto computeHeaderSize = [&](bool isBigTIFF) -> uint64 {
		setErrorContext("compute header size");
		mainCtx.dir.SetBigTIFF(isBigTIFF);
		mainCtx.exifTags->SetBigTIFF(isBigTIFF);
		if (previewCtx) {
			previewCtx->dir.SetBigTIFF(isBigTIFF);
			if (previewCtx->exifTags) {
				previewCtx->exifTags->SetBigTIFF(isBigTIFF);
			}
		}
		for (auto &ctx : subCtxs) {
			ctx->dir.SetBigTIFF(isBigTIFF);
			ctx->exifTags->SetBigTIFF(isBigTIFF);
		}
		for (auto &ctx : processedCtxs) {
			ctx->dir.SetBigTIFF(isBigTIFF);
		}

		uint64 offset = isBigTIFF ? 16 : 8;
		if (previewAsMainIFD && previewCtx) {
			previewCtx->ifdOffset = offset;
			offset += previewCtx->dir.Size();
			if (previewCtx->exifTags) {
				previewCtx->exifTags->Locate(offset);
				previewCtx->exifOffset = offset;
				offset += previewCtx->exifTags->Size();
			}
		} else {
			mainCtx.ifdOffset = offset;
			offset += mainCtx.dir.Size();
			mainCtx.exifTags->Locate(offset);
			mainCtx.exifOffset = offset;
			offset += mainCtx.exifTags->Size();
		}

		uint32 subIndex = 0;
		if (previewCtx && !previewAsMainIFD) {
			previewCtx->ifdOffset = offset;
			tagSubIFDs.Set(subIndex++, offset);
			offset += previewCtx->dir.Size();
		}
		for (size_t i = 0; i < subCtxs.size(); ++i) {
			subCtxs[i]->ifdOffset = offset;
			tagSubIFDs.Set(subIndex++, offset);
			offset += subCtxs[i]->dir.Size();
			subCtxs[i]->exifTags->Locate(offset);
			subCtxs[i]->exifOffset = offset;
			offset += subCtxs[i]->exifTags->Size();
		}
		for (size_t i = 0; i < processedCtxs.size(); ++i) {
			processedCtxs[i]->ifdOffset = offset;
			tagSubIFDs.Set(subIndex++, offset);
			offset += processedCtxs[i]->dir.Size();
		}
		return offset;
	};

	uint64 headerSize32 = computeHeaderSize(false);
	uint64 maxNonHeaderSize = previewAsMainIFD ? 0 : mainCtx.ifd.MaxImageDataByteCount();
	if (previewCtx) {
		maxNonHeaderSize += previewCtx->preview->MaxImageDataByteCount();
	}
	for (const auto &ctx : subCtxs) {
		maxNonHeaderSize += ctx->ifd.MaxImageDataByteCount();
	}
	for (const auto &ctx : processedCtxs) {
		maxNonHeaderSize += ctx->ifd.MaxImageDataByteCount();
	}
	bool isBigTIFF = (headerSize32 + maxNonHeaderSize > kMaxTarget32BitDNGSize);
	uint64 headerSize = computeHeaderSize(isBigTIFF);

	out.SetLittleEndian(true);
	out.SetWritePosition(headerSize);

	dng_image_writer writer;
	AutoPtr<dng_image> primaryImageLocal;
	const dng_image *primaryImage = negative.Stage1Image();
	if (!primaryImage) {
		primaryImageLocal.Reset(makeDngImageFromView_(host, primaryView).Release());
		primaryImage = primaryImageLocal.Get();
	}
	if (!primaryImage) {
		std::ostringstream oss;
		oss << "Primary Stage1Image missing. "
			<< "primaryIFD(w=" << primaryIFD.fImageWidth
			<< ", h=" << primaryIFD.fImageLength
			<< ", samples=" << primaryIFD.fSamplesPerPixel
			<< ", bits=" << primaryIFD.fBitsPerSample[0]
			<< ")";
		throw std::runtime_error(oss.str());
	}
	if (!previewAsMainIFD) {
		applyJXLEncodeSettings_(host,
							 mainCtx.ifd,
							 *primaryImage,
							 mainCtx.ifd.fPhotometricInterpretation == piCFA,
							 opt.rawCompression == HRDngCCompressionJXLLossless,
							 &negative);
		logIFD("primary", mainCtx.ifd);
		setErrorContext("primary WriteImage");
		try {
			writer.WriteImage(host, mainCtx.ifd, *mainCtx.basic, out, *primaryImage);
		} catch (const dng_exception &e) {
			if (opt.validateBeforeWrite) {
				std::fprintf(stderr, "[HRDngEncoder] primary WriteImage error=%d\n", e.ErrorCode());
			}
			std::ostringstream oss;
			oss << "Primary WriteImage failed with DNG SDK error " << e.ErrorCode();
			throw std::runtime_error(oss.str());
		}
	}
	if (previewCtx) {
		setErrorContext("preview WriteData");
		previewCtx->preview->WriteData(host, writer, *previewCtx->basic, out);
	}
	for (auto &ctx : subCtxs) {
		applyJXLEncodeSettings_(host,
						 ctx->ifd,
						 *ctx->image,
						 ctx->ifd.fPhotometricInterpretation == piCFA,
						 opt.rawCompression == HRDngCCompressionJXLLossless,
						 ctx->negative.Get());
		logIFD("bracket", ctx->ifd);
		setErrorContext("bracket WriteImage");
		try {
			writer.WriteImage(host, ctx->ifd, *ctx->basic, out, *ctx->image);
		} catch (const dng_exception &e) {
			if (opt.validateBeforeWrite) {
				std::fprintf(stderr, "[HRDngEncoder] bracket WriteImage error=%d\n", e.ErrorCode());
			}
			std::ostringstream oss;
			oss << "Bracket WriteImage failed with DNG SDK error " << e.ErrorCode();
			throw std::runtime_error(oss.str());
		}
	}
	for (auto &ctx : processedCtxs) {
		applyJXLEncodeSettings_(host,
						 ctx->ifd,
						 *ctx->image,
						 ctx->ifd.fPhotometricInterpretation == piCFA,
						 opt.processedCompression == HRDngCCompressionJXLLossless,
						 &negative);
		logIFD("processed", ctx->ifd);
		setErrorContext("processed WriteImage");
		try {
			writer.WriteImage(host, ctx->ifd, *ctx->basic, out, *ctx->image);
		} catch (const dng_exception &e) {
			if (opt.validateBeforeWrite) {
				std::fprintf(stderr, "[HRDngEncoder] processed WriteImage error=%d\n", e.ErrorCode());
			}
			std::ostringstream oss;
			oss << "Processed WriteImage failed with DNG SDK error " << e.ErrorCode();
			throw std::runtime_error(oss.str());
		}
	}

	out.SetWritePosition(0);
	setErrorContext("write header");
	out.Put_uint16(out.BigEndian() ? byteOrderMM : byteOrderII);
	out.Put_uint16(isBigTIFF ? magicBigTIFF : magicTIFF);
	if (isBigTIFF) {
		out.Put_uint16(8);
		out.Put_uint16(0);
		out.Put_uint64((previewAsMainIFD && previewCtx) ? previewCtx->ifdOffset : mainCtx.ifdOffset);
	} else {
		out.Put_uint32((uint32)((previewAsMainIFD && previewCtx) ? previewCtx->ifdOffset : mainCtx.ifdOffset));
	}

	if (previewAsMainIFD && previewCtx) {
		out.SetWritePosition(previewCtx->ifdOffset);
		setErrorContext("write preview main IFD");
		previewCtx->dir.Put(out);
		if (previewCtx->exifTags) {
			previewCtx->exifTags->Put(out);
		}
	} else {
		out.SetWritePosition(mainCtx.ifdOffset);
		setErrorContext("write main IFD");
		mainCtx.dir.Put(out);
		mainCtx.exifTags->Put(out);
	}
	if (previewCtx && !previewAsMainIFD) {
		if (out.Position() < previewCtx->ifdOffset) {
			out.PutZeros(previewCtx->ifdOffset - out.Position());
		}
		setErrorContext("write preview IFD");
		previewCtx->dir.Put(out);
	}
	for (auto &ctx : subCtxs) {
		if (out.Position() < ctx->ifdOffset) {
			out.PutZeros(ctx->ifdOffset - out.Position());
		}
		setErrorContext("write bracket IFD");
		ctx->dir.Put(out);
		ctx->exifTags->Put(out);
	}
	for (auto &ctx : processedCtxs) {
		if (out.Position() < ctx->ifdOffset) {
			out.PutZeros(ctx->ifdOffset - out.Position());
		}
		setErrorContext("write processed IFD");
		ctx->dir.Put(out);
	}
	if (out.Position() < headerSize) {
		out.PutZeros(headerSize - out.Position());
	}

	setErrorContext("flush output");
	out.Flush();
	} catch (const dng_exception &e) {
		std::ostringstream oss;
		std::string stage = (errorContext && !errorContext->empty())
								? *errorContext
								: std::string("unknown");
		oss << "DNG SDK exception (code=" << e.ErrorCode()
			<< ", stage=" << stage << ")";
		throw std::runtime_error(oss.str());
	}
}
static const MetadataValue* findValue_(const MetadataDict &md, const char *key) {
	auto it = md.find(key);
	if (it == md.end()) return nullptr;
	return &it->second;
}

static bool numberToReal_(const MetadataValue *obj, real64 &out) {
	if (!obj || obj->type != MetadataValue::Type::Number) return false;
	out = obj->number;
	return true;
}

static bool numberToUInt32_(const MetadataValue *obj, uint32 &out) {
	if (!obj || obj->type != MetadataValue::Type::Number) return false;
	double v = obj->number;
	if (v < 0.0) return false;
	out = (uint32)std::llround(v);
	return true;
}

static bool dataFromMetadata_(const MetadataValue *obj, std::vector<uint8_t> &out) {
	out.clear();
	if (!obj) return false;
	if (obj->type == MetadataValue::Type::Data) {
		out = obj->data;
		return !out.empty();
	}
	if (obj->type == MetadataValue::Type::Array) {
		out.reserve(obj->array.size());
		for (const auto &entry : obj->array) {
			if (entry.type != MetadataValue::Type::Number) return false;
			double v = entry.number;
			if (v < 0.0) v = 0.0;
			if (v > 255.0) v = 255.0;
			out.push_back((uint8_t)std::llround(v));
		}
		return !out.empty();
	}
	return false;
}

static bool stringFromMetadata_(const MetadataValue *obj, std::string &out) {
	if (!obj || obj->type != MetadataValue::Type::String) return false;
	out = obj->string;
	return true;
}

static std::string stringOrEmpty_(const MetadataDict &md, const char *key) {
	std::string out;
	stringFromMetadata_(findValue_(md, key), out);
	return out;
}

static void setDngString_(dng_string &dst, const MetadataValue *src);

static void applyStringMetadataField_(dng_string &dst,
									  const MetadataDict &md,
									  const char *key) {
	setDngString_(dst, findValue_(md, key));
}

static void applyUnsignedMetadataField_(uint32 &dst,
										const MetadataDict &md,
										const char *key) {
	numberToUInt32_(findValue_(md, key), dst);
}

static void applyRealMetadataField_(real64 &dst,
									const MetadataDict &md,
									const char *key) {
	numberToReal_(findValue_(md, key), dst);
}

static void applyDateTime_(dng_date_time_info &dst,
						   const std::string &dateString,
						   const std::string &subsecString,
						   const std::string &offsetString);
static void applyExifCfaFromIFD_(dng_negative &neg, const dng_ifd &ifd);
static void fillExtraDngTagsData_(const MetadataDict &dng, ExtraDngTagsData &out);
static bool makeFixVignetteOpcodeList3_(const MetadataValue *obj, std::vector<uint8_t> &out);
static bool hasFixVignetteRadial_(const MetadataDict &dng);

static const MetadataDict *findSubDict_(const MetadataDict &root, const char *keyA, const char *keyB) {
	const MetadataValue *value = findValue_(root, keyA);
	if (!value && keyB) value = findValue_(root, keyB);
	if (!value || value->type != MetadataValue::Type::Dict) return nullptr;
	return &value->dict;
}

static bool hasAnyDngKey_(const MetadataDict &root) {
	static const char *keys[] = {
		"AsShotNeutral",
		"AnalogBalance",
		"BlackLevel",
		"WhiteLevel",
		"ActiveArea",
		"AntiAliasStrength",
		"DefaultCropOrigin",
		"DefaultCropSize",
		"ColorMatrix1",
		"ColorMatrix2",
		"ForwardMatrix1",
		"ForwardMatrix2",
		"CameraCalibration1",
		"CameraCalibration2",
		"CalibrationIlluminant1",
		"CalibrationIlluminant2",
		"BaselineExposure",
		"BaselineNoise",
		"BaselineSharpness",
		"NoiseProfile",
		"UniqueCameraModel",
		"FixVignetteRadial",
		"GainMap",
		"GainMaps",
		"OpcodeList2",
		"OpcodeList3"
	};
	for (const char *key : keys) {
		if (findValue_(root, key)) return true;
	}
	return false;
}

static bool hasFixVignetteRadial_(const MetadataDict &dng) {
	return findValue_(dng, "FixVignetteRadial") != nullptr;
}

static void splitFrameMetadata_(const MetadataDict &root,
								const MetadataDict *&tiff,
								const MetadataDict *&exif,
								const MetadataDict *&gps,
								const MetadataDict *&dng) {
	tiff = findSubDict_(root, "{TIFF}", "TIFF");
	exif = findSubDict_(root, "{Exif}", "Exif");
	gps = findSubDict_(root, "{GPS}", "GPS");
	dng = findSubDict_(root, "{DNG}", "DNG");

	if (!exif) {
		if (findValue_(root, "ExposureTime") || findValue_(root, "ISOSpeedRatings") ||
			findValue_(root, "WhiteBalance")) {
			exif = &root;
		}
	}
	if (!dng) {
		if (hasAnyDngKey_(root)) {
			dng = &root;
		}
	}
}

static void applyEXIFMetadata_(dng_exif &exif, const MetadataDict &exifDict) {
	std::string dateOriginal = stringOrEmpty_(exifDict, "DateTimeOriginal");
	std::string subsecOriginal = stringOrEmpty_(exifDict, "SubsecTimeOriginal");
	applyDateTime_(exif.fDateTimeOriginal, dateOriginal, subsecOriginal, "");

	real64 val = 0.0;
	if (numberToReal_(findValue_(exifDict, "ExposureTime"), val)) {
		exif.SetExposureTime(val, true);
	}
	if (numberToReal_(findValue_(exifDict, "ShutterSpeedValue"), val)) {
		exif.SetShutterSpeedValue(val);
	}
	if (numberToReal_(findValue_(exifDict, "FNumber"), val)) {
		exif.SetFNumber(val);
	}
	if (numberToReal_(findValue_(exifDict, "ApertureValue"), val)) {
		exif.SetApertureValue(val);
	}
	if (numberToReal_(findValue_(exifDict, "ExposureBiasValue"), val)) {
		exif.fExposureBiasValue.Set_real64(val);
	}

	uint32 uval = 0;
	if (numberToUInt32_(findValue_(exifDict, "WhiteBalance"), uval)) exif.fWhiteBalance = uval;

	const MetadataValue *isoObj = findValue_(exifDict, "ISOSpeedRatings");
	if (isoObj && isoObj->type == MetadataValue::Type::Array && !isoObj->array.empty()) {
		numberToUInt32_(&isoObj->array[0], exif.fISOSpeedRatings[0]);
	} else if (numberToUInt32_(isoObj, exif.fISOSpeedRatings[0])) {
	}

	exif.SetVersion0231();
}

static void setPrimaryMetadata_(const MetadataDict *tiff,
								const MetadataDict *exif,
								const MetadataDict *gps,
								const MetadataDict *dng,
								MetadataDict &tiffOut,
								MetadataDict &exifOut,
								MetadataDict &gpsOut,
								MetadataDict &dngOut,
								bool &hasTiff,
								bool &hasExif,
								bool &hasGps,
								bool &hasDng) {
	if (tiff) {
		tiffOut = *tiff;
		hasTiff = true;
	} else {
		tiffOut.clear();
		hasTiff = false;
	}
	if (exif) {
		exifOut = *exif;
		hasExif = true;
	} else {
		exifOut.clear();
		hasExif = false;
	}
	if (gps) {
		gpsOut = *gps;
		hasGps = true;
	} else {
		gpsOut.clear();
		hasGps = false;
	}
	if (dng) {
		dngOut = *dng;
		hasDng = true;
	} else {
		dngOut.clear();
		hasDng = false;
	}
}

static void setDngString_(dng_string &dst, const MetadataValue *src) {
	if (!src || src->type != MetadataValue::Type::String) return;
	if (!src->string.empty()) dst.Set(src->string.c_str());
}

static void setDngString_(dng_string &dst, const std::string &src) {
	if (!src.empty()) dst.Set(src.c_str());
}

static bool parseDateTime_(const std::string &src, dng_date_time_info &dst) {
	if (src.empty()) return false;
	dng_date_time dt;
	if (!dt.Parse(src.c_str())) return false;
	dst.SetDateTime(dt);
	return true;
}

static void applyDateTime_(dng_date_time_info &dst,
						   const std::string &dateString,
						   const std::string &subsecString,
						   const std::string &offsetString) {
	if (parseDateTime_(dateString, dst)) {
		if (!subsecString.empty()) {
			dng_string ss;
			ss.Set(subsecString.c_str());
			dst.SetSubseconds(ss);
		}
		if (!offsetString.empty()) {
			dng_string os;
			os.Set(offsetString.c_str());
			dst.SetOffsetTime(os);
		}
	}
}

static dng_exif *ensureExif_(dng_negative &neg) {
	dng_exif *exif = neg.GetExif();
	if (!exif) {
		neg.ResetExif(new dng_exif());
		exif = neg.GetExif();
	}
	return exif;
}

static void applyExifCfaFromIFD_(dng_negative &neg, const dng_ifd &ifd) {
	if (ifd.fCFARepeatPatternRows == 0 || ifd.fCFARepeatPatternCols == 0) return;
	dng_exif *exif = ensureExif_(neg);
	exif->fCFARepeatPatternRows = ifd.fCFARepeatPatternRows;
	exif->fCFARepeatPatternCols = ifd.fCFARepeatPatternCols;
	for (uint32 r = 0; r < ifd.fCFARepeatPatternRows; ++r) {
		for (uint32 c = 0; c < ifd.fCFARepeatPatternCols; ++c) {
			exif->fCFAPattern[r][c] = ifd.fCFAPattern[r][c];
		}
	}
}

static bool parseVector_(const MetadataValue *obj, dng_vector &out) {
	if (!obj || obj->type != MetadataValue::Type::Array) return false;
	const std::vector<MetadataValue> &arr = obj->array;
	if (arr.empty() || arr.size() > kMaxColorPlanes) return false;
	dng_vector v((uint32)arr.size());
	for (size_t i = 0; i < arr.size(); ++i) {
		real64 val = 0.0;
		if (!numberToReal_(&arr[i], val)) return false;
		v[(uint32)i] = val;
	}
	out = v;
	return true;
}

static void fillExtraDngTagsData_(const MetadataDict &dng, ExtraDngTagsData &out) {
	if (findValue_(dng, "ActiveArea")) out.hasActiveArea = true;
	if (findValue_(dng, "DefaultCropOrigin")) out.hasDefaultCropOrigin = true;
	if (findValue_(dng, "DefaultCropSize")) out.hasDefaultCropSize = true;
	if (findValue_(dng, "DefaultScale")) out.hasDefaultScale = true;
	if (findValue_(dng, "AntiAliasStrength")) out.hasAntiAliasStrength = true;
	if (findValue_(dng, "BestQualityScale")) out.hasBestQualityScale = true;
	if (findValue_(dng, "LinearResponseLimit")) out.hasLinearResponseLimit = true;
	if (findValue_(dng, "ShadowScale")) out.hasShadowScale = true;
	if (findValue_(dng, "BaselineNoise")) out.hasBaselineNoise = true;
	if (findValue_(dng, "BaselineSharpness")) out.hasBaselineSharpness = true;
	if (findValue_(dng, "NoiseProfile")) out.hasNoiseProfile = true;

	std::string value;
	if (stringFromMetadata_(findValue_(dng, "LocalizedCameraModel"), value)) {
		out.hasLocalizedCameraModel = true;
		out.localizedCameraModel = value;
	}
	if (stringFromMetadata_(findValue_(dng, "ProfileName"), value)) {
		out.hasProfileName = true;
		out.profileName = value;
	}
	uint32 policy = 0;
	if (numberToUInt32_(findValue_(dng, "ProfileEmbedPolicy"), policy)) {
		out.hasProfileEmbedPolicy = true;
		out.profileEmbedPolicy = policy;
	}
	if (stringFromMetadata_(findValue_(dng, "AsShotProfileName"), value)) {
		out.hasAsShotProfileName = true;
		out.asShotProfileName = value;
	}

	const MetadataValue *lensInfo = findValue_(dng, "LensInfo");
	if (!lensInfo) lensInfo = findValue_(dng, "DNGLensInfo");
	if (lensInfo && lensInfo->type == MetadataValue::Type::Array && lensInfo->array.size() >= 4) {
		for (size_t i = 0; i < 4; ++i) {
			real64 v = 0.0;
			if (!numberToReal_(&lensInfo->array[i], v)) {
				return;
			}
			out.lensInfo[i].Set_real64(v);
		}
		out.hasLensInfo = true;
	}

	std::vector<uint8_t> opcode;
	if (dataFromMetadata_(findValue_(dng, "OpcodeList3"), opcode)) {
		out.hasOpcodeList3 = true;
		out.opcodeList3 = std::move(opcode);
	} else if (makeFixVignetteOpcodeList3_(findValue_(dng, "FixVignetteRadial"), opcode)) {
		out.hasOpcodeList3 = true;
		out.opcodeList3 = std::move(opcode);
	}
	std::vector<uint8_t> opcode2;
	if (dataFromMetadata_(findValue_(dng, "OpcodeList2"), opcode2)) {
		out.hasOpcodeList2 = true;
		out.opcodeList2 = std::move(opcode2);
	}

	std::vector<DngGainMapRecord> gainMaps;
	std::string gainError;
	if (!DngGainMapsFromMetadata(dng, gainMaps, gainError)) {
		throw std::runtime_error("Invalid GainMap metadata: " + gainError);
	}
	if (!gainMaps.empty()) {
		std::vector<DngGainMapRecord> maps2;
		std::vector<DngGainMapRecord> maps3;
		for (const DngGainMapRecord &record : gainMaps) {
			if (record.opcodeList == 2) {
				maps2.push_back(record);
			} else {
				maps3.push_back(record);
			}
		}

		auto mergeList = [&](std::vector<uint8_t> &list,
							 const std::vector<DngGainMapRecord> &maps,
							 const char *label) {
			std::vector<uint8_t> merged;
			if (!DngMergeGainMapsIntoOpcodeList(list, maps, merged, gainError)) {
				throw std::runtime_error(std::string("Could not merge GainMap into ") +
										 label + ": " + gainError);
			}
			// An empty opcode list (count only) carries no useful information.
			if (merged.size() <= 4) merged.clear();
			list = std::move(merged);
		};

		if (!out.opcodeList3.empty() || !maps3.empty()) {
			mergeList(out.opcodeList3, maps3, "OpcodeList3");
			out.hasOpcodeList3 = !out.opcodeList3.empty();
		}
		if (!out.opcodeList2.empty() || !maps2.empty()) {
			mergeList(out.opcodeList2, maps2, "OpcodeList2");
			out.hasOpcodeList2 = !out.opcodeList2.empty();
		}
	}

	std::vector<uint8_t> rawId;
	if (dataFromMetadata_(findValue_(dng, "RawDataUniqueID"), rawId)) {
		out.hasRawDataUniqueID = true;
		out.rawDataUniqueID = std::move(rawId);
	}
	std::vector<uint8_t> digest;
	if (dataFromMetadata_(findValue_(dng, "NewRawImageDigest"), digest)) {
		out.hasNewRawImageDigest = true;
		out.newRawImageDigest = std::move(digest);
	}
}

static bool makeFixVignetteOpcodeList3_(const MetadataValue *obj, std::vector<uint8_t> &out) {
	out.clear();
	if (!obj || obj->type != MetadataValue::Type::Array) return false;
	if (obj->array.size() < 7) return false;

	dng_std_vector<real64> terms(dng_vignette_radial_params::kNumTerms);
	for (uint32 i = 0; i < dng_vignette_radial_params::kNumTerms; ++i) {
		real64 value = 0.0;
		if (!numberToReal_(&obj->array[i], value)) return false;
		terms[i] = value;
	}

	real64 centerX = 0.0;
	real64 centerY = 0.0;
	if (!numberToReal_(&obj->array[5], centerX) ||
		!numberToReal_(&obj->array[6], centerY)) {
		return false;
	}

	dng_vignette_radial_params params(terms, dng_point_real64(centerX, centerY));
	if (!params.IsValid()) return false;

	dng_host host;
	dng_opcode_list list(3);
	AutoPtr<dng_opcode> opcode(new dng_opcode_FixVignetteRadial(params, dng_opcode::kFlag_None));
	list.Append(opcode);

	AutoPtr<dng_memory_block> block(list.Spool(host));
	if (!block.Get() || block->LogicalSize() == 0) return false;

	const uint8 *bytes = block->Buffer_uint8();
	out.assign(bytes, bytes + block->LogicalSize());
	return true;
}

static void fillExtraTiffTagsData_(const MetadataDict &tiff, ExtraDngTagsData &out) {
	uint32 value = 0;
	if (numberToUInt32_(findValue_(tiff, "NoiseReductionApplied"), value)) {
		out.hasNoiseReductionApplied = true;
		out.noiseReductionApplied = (uint16)value;
	}
}

static bool parseMatrix_(const MetadataValue *obj, dng_matrix &out) {
	if (!obj || obj->type != MetadataValue::Type::Array) return false;
	const std::vector<MetadataValue> &arr = obj->array;
	if (arr.empty()) return false;
	if (arr[0].type == MetadataValue::Type::Array) {
		uint32 rows = (uint32)arr.size();
		uint32 cols = (uint32)arr[0].array.size();
		if (rows == 0 || cols == 0 || rows > kMaxColorPlanes || cols > kMaxColorPlanes) return false;
		dng_matrix m(rows, cols);
		for (uint32 r = 0; r < rows; ++r) {
			const std::vector<MetadataValue> &row = arr[r].array;
			if (row.size() < cols) return false;
			for (uint32 c = 0; c < cols; ++c) {
				real64 val = 0.0;
				if (!numberToReal_(&row[c], val)) return false;
				m[r][c] = val;
			}
		}
		out = m;
		return true;
	}
	uint32 count = (uint32)arr.size();
	uint32 rows = 0;
	uint32 cols = 0;
	if (count == 9) { rows = 3; cols = 3; }
	else if (count == 12) { rows = 4; cols = 3; }
	else return false;
	dng_matrix m(rows, cols);
	for (uint32 i = 0; i < count; ++i) {
		real64 val = 0.0;
		if (!numberToReal_(&arr[i], val)) return false;
		m[i / cols][i % cols] = val;
	}
	out = m;
	return true;
}

static void applyTIFFMetadata_(dng_negative &neg, dng_ifd &ifd, const MetadataDict &md) {
	dng_exif *exif = ensureExif_(neg);

#define HR_APPLY_TIFF_STRING(tag, key) \
	if (false) { (void)tag; } else if (std::strcmp(key, "Make") == 0) applyStringMetadataField_(exif->fMake, md, key); \
	else if (std::strcmp(key, "Model") == 0) applyStringMetadataField_(exif->fModel, md, key); \
	else if (std::strcmp(key, "Software") == 0) applyStringMetadataField_(exif->fSoftware, md, key); \
	else if (std::strcmp(key, "Artist") == 0) applyStringMetadataField_(exif->fArtist, md, key); \
	else if (std::strcmp(key, "Copyright") == 0) applyStringMetadataField_(exif->fCopyright, md, key); \
	else if (std::strcmp(key, "ImageDescription") == 0) applyStringMetadataField_(exif->fImageDescription, md, key);
	HR_DNG_TIFF_STRING_FIELDS(HR_APPLY_TIFF_STRING)
#undef HR_APPLY_TIFF_STRING

	std::string dateStr = stringOrEmpty_(md, "DateTime");
	if (!dateStr.empty()) {
		parseDateTime_(dateStr, exif->fDateTime);
	}

	uint32 orientation = 0;
	if (numberToUInt32_(findValue_(md, "Orientation"), orientation)) {
		dng_orientation o;
		o.SetTIFF(orientation);
		neg.SetBaseOrientation(o);
		ifd.fOrientation = orientation;
	}

#define HR_APPLY_TIFF_RATIONAL(tag, key) \
	if (false) { (void)tag; } else if (std::strcmp(key, "XResolution") == 0) applyRealMetadataField_(ifd.fXResolution, md, key); \
	else if (std::strcmp(key, "YResolution") == 0) applyRealMetadataField_(ifd.fYResolution, md, key);
	HR_DNG_TIFF_RATIONAL_FIELDS(HR_APPLY_TIFF_RATIONAL)
#undef HR_APPLY_TIFF_RATIONAL

	uint32 resUnit = 0;
	if (numberToUInt32_(findValue_(md, "ResolutionUnit"), resUnit)) {
		ifd.fResolutionUnit = resUnit;
	}
}

static void applyEXIFMetadata_(dng_negative &neg, const MetadataDict &exifDict) {
	dng_exif *exif = ensureExif_(neg);

	std::string dateOriginal = stringOrEmpty_(exifDict, "DateTimeOriginal");
	std::string dateDigitized = stringOrEmpty_(exifDict, "DateTimeDigitized");
	std::string subsecOriginal = stringOrEmpty_(exifDict, "SubsecTimeOriginal");
	std::string subsecDigitized = stringOrEmpty_(exifDict, "SubsecTimeDigitized");
	std::string offsetOriginal = stringOrEmpty_(exifDict, "OffsetTimeOriginal");
	std::string offsetDigitized = stringOrEmpty_(exifDict, "OffsetTimeDigitized");
	std::string offsetTime = stringOrEmpty_(exifDict, "OffsetTime");

	applyDateTime_(exif->fDateTimeOriginal, dateOriginal, subsecOriginal, offsetOriginal);
	applyDateTime_(exif->fDateTimeDigitized, dateDigitized, subsecDigitized, offsetDigitized);
	if (!offsetTime.empty()) {
		dng_string os;
		os.Set(offsetTime.c_str());
		exif->fDateTime.SetOffsetTime(os);
	}

#define HR_APPLY_EXIF_RATIONAL(tag, key) \
	{ \
		(void)tag; \
		real64 value = 0.0; \
		if (numberToReal_(findValue_(exifDict, key), value)) { \
			if (std::strcmp(key, "ExposureTime") == 0) exif->SetExposureTime(value, true); \
			else if (std::strcmp(key, "ShutterSpeedValue") == 0) exif->SetShutterSpeedValue(value); \
			else if (std::strcmp(key, "FNumber") == 0) exif->SetFNumber(value); \
			else if (std::strcmp(key, "ApertureValue") == 0) exif->SetApertureValue(value); \
			else if (std::strcmp(key, "BrightnessValue") == 0) exif->fBrightnessValue.Set_real64(value); \
			else if (std::strcmp(key, "MaxApertureValue") == 0) exif->fMaxApertureValue.Set_real64(value); \
			else if (std::strcmp(key, "FocalLength") == 0) exif->fFocalLength.Set_real64(value); \
			else if (std::strcmp(key, "FocalPlaneXResolution") == 0) exif->fFocalPlaneXResolution.Set_real64(value); \
			else if (std::strcmp(key, "FocalPlaneYResolution") == 0) exif->fFocalPlaneYResolution.Set_real64(value); \
			else if (std::strcmp(key, "SubjectDistance") == 0) exif->fSubjectDistance.Set_real64(value); \
			else if (std::strcmp(key, "DigitalZoomRatio") == 0) exif->fDigitalZoomRatio.Set_real64(value); \
			else if (std::strcmp(key, "ExposureIndex") == 0) exif->fExposureIndex.Set_real64(value); \
		} \
	}
	HR_DNG_EXIF_RATIONAL_FIELDS(HR_APPLY_EXIF_RATIONAL)
#undef HR_APPLY_EXIF_RATIONAL

#define HR_APPLY_EXIF_SRATIONAL(tag, key) \
	{ \
		(void)tag; \
		real64 value = 0.0; \
		if (numberToReal_(findValue_(exifDict, key), value) && std::strcmp(key, "ExposureBiasValue") == 0) { \
			exif->fExposureBiasValue.Set_real64(value); \
		} \
	}
	HR_DNG_EXIF_SRATIONAL_FIELDS(HR_APPLY_EXIF_SRATIONAL)
#undef HR_APPLY_EXIF_SRATIONAL

#define HR_APPLY_EXIF_UNSIGNED(tag, key) \
	{ \
		(void)tag; \
		uint32 value = 0; \
		if (numberToUInt32_(findValue_(exifDict, key), value)) { \
			if (std::strcmp(key, "ExposureProgram") == 0) exif->fExposureProgram = value; \
			else if (std::strcmp(key, "MeteringMode") == 0) exif->fMeteringMode = value; \
			else if (std::strcmp(key, "LightSource") == 0) exif->fLightSource = value; \
			else if (std::strcmp(key, "Flash") == 0) exif->fFlash = value; \
			else if (std::strcmp(key, "SensingMethod") == 0) exif->fSensingMethod = value; \
			else if (std::strcmp(key, "WhiteBalance") == 0) exif->fWhiteBalance = value; \
			else if (std::strcmp(key, "SceneCaptureType") == 0) exif->fSceneCaptureType = value; \
			else if (std::strcmp(key, "ExposureMode") == 0) exif->fExposureMode = value; \
			else if (std::strcmp(key, "CustomRendered") == 0) exif->fCustomRendered = value; \
			else if (std::strcmp(key, "GainControl") == 0) exif->fGainControl = value; \
			else if (std::strcmp(key, "Contrast") == 0) exif->fContrast = value; \
			else if (std::strcmp(key, "Saturation") == 0) exif->fSaturation = value; \
			else if (std::strcmp(key, "Sharpness") == 0) exif->fSharpness = value; \
			else if (std::strcmp(key, "SubjectDistRange") == 0) exif->fSubjectDistanceRange = value; \
			else if (std::strcmp(key, "FocalLenIn35mmFilm") == 0) exif->fFocalLengthIn35mmFilm = value; \
			else if (std::strcmp(key, "PixelXDimension") == 0) exif->fPixelXDimension = value; \
			else if (std::strcmp(key, "PixelYDimension") == 0) exif->fPixelYDimension = value; \
			else if (std::strcmp(key, "FocalPlaneResolutionUnit") == 0) exif->fFocalPlaneResolutionUnit = value; \
			else if (std::strcmp(key, "SceneType") == 0) exif->fSceneType = value; \
		} \
	}
	HR_DNG_EXIF_UNSIGNED_FIELDS(HR_APPLY_EXIF_UNSIGNED)
#undef HR_APPLY_EXIF_UNSIGNED

	const MetadataValue *isoObj = findValue_(exifDict, "ISOSpeedRatings");
	if (isoObj && isoObj->type == MetadataValue::Type::Array && !isoObj->array.empty()) {
		numberToUInt32_(&isoObj->array[0], exif->fISOSpeedRatings[0]);
	} else if (numberToUInt32_(isoObj, exif->fISOSpeedRatings[0])) {
	}

	const MetadataValue *lensInfo = findValue_(exifDict, "LensSpecification");
	if (!lensInfo) lensInfo = findValue_(exifDict, "LensInfo");
	if (lensInfo && lensInfo->type == MetadataValue::Type::Array && lensInfo->array.size() >= 4) {
		for (uint32 i = 0; i < 4; ++i) {
			real64 lval = 0.0;
			if (numberToReal_(&lensInfo->array[i], lval)) {
				exif->fLensInfo[i].Set_real64(lval);
			}
		}
	}

	const MetadataValue *subjectArea = findValue_(exifDict, "SubjectArea");
	if (subjectArea && subjectArea->type == MetadataValue::Type::Array) {
		size_t count = subjectArea->array.size();
		if (count >= 2 && count <= 4) {
			exif->fSubjectAreaCount = (uint32)count;
			for (uint32 i = 0; i < exif->fSubjectAreaCount; ++i) {
				numberToUInt32_(&subjectArea->array[i], exif->fSubjectArea[i]);
			}
		}
	}
#define HR_APPLY_EXIF_ASCII(tag, key) \
	if (false) { (void)tag; } else if (std::strcmp(key, "LensMake") == 0) applyStringMetadataField_(exif->fLensMake, exifDict, key); \
	else if (std::strcmp(key, "LensModel") == 0) applyStringMetadataField_(exif->fLensName, exifDict, key); \
	else if (std::strcmp(key, "LensSerialNumber") == 0) applyStringMetadataField_(exif->fLensSerialNumber, exifDict, key); \
	else if (std::strcmp(key, "BodySerialNumber") == 0) applyStringMetadataField_(exif->fCameraSerialNumber, exifDict, key); \
	else if (std::strcmp(key, "CameraOwnerName") == 0) applyStringMetadataField_(exif->fOwnerName, exifDict, key); \
	else if (std::strcmp(key, "UserComment") == 0) applyStringMetadataField_(exif->fUserComment, exifDict, key);
	HR_DNG_EXIF_ASCII_FIELDS(HR_APPLY_EXIF_ASCII)
#undef HR_APPLY_EXIF_ASCII

	exif->SetVersion0231();
}

static void decimalToDMS_(real64 value, dng_urational out[3]) {
	real64 v = std::fabs(value);
	real64 deg = std::floor(v);
	real64 minFloat = (v - deg) * 60.0;
	real64 min = std::floor(minFloat);
	real64 sec = (minFloat - min) * 60.0;
	out[0].Set_real64(deg);
	out[1].Set_real64(min);
	out[2].Set_real64(sec);
}

static void applyGPSMetadata_(dng_negative &neg, const MetadataDict &gps) {
	dng_exif *exif = ensureExif_(neg);

	bool anyGPS = false;
	real64 val = 0.0;

	const MetadataValue *latObj = findValue_(gps, "Latitude");
	const MetadataValue *lonObj = findValue_(gps, "Longitude");
	std::string latRef;
	std::string lonRef;
	stringFromMetadata_(findValue_(gps, "LatitudeRef"), latRef);
	stringFromMetadata_(findValue_(gps, "LongitudeRef"), lonRef);

	if (numberToReal_(latObj, val)) {
		decimalToDMS_(val, exif->fGPSLatitude);
		if (latRef.empty()) latRef = (val < 0.0) ? "S" : "N";
		setDngString_(exif->fGPSLatitudeRef, latRef);
		anyGPS = true;
	}
	if (numberToReal_(lonObj, val)) {
		decimalToDMS_(val, exif->fGPSLongitude);
		if (lonRef.empty()) lonRef = (val < 0.0) ? "W" : "E";
		setDngString_(exif->fGPSLongitudeRef, lonRef);
		anyGPS = true;
	}

	if (numberToReal_(findValue_(gps, "Altitude"), val)) {
		exif->fGPSAltitude.Set_real64(std::fabs(val));
		exif->fGPSAltitudeRef = (val < 0.0) ? 1 : 0;
		anyGPS = true;
	}
	uint32 altRef = 0;
	if (numberToUInt32_(findValue_(gps, "AltitudeRef"), altRef)) {
		exif->fGPSAltitudeRef = altRef;
		anyGPS = true;
	}

	const MetadataValue *timeStamp = findValue_(gps, "TimeStamp");
	if (timeStamp && timeStamp->type == MetadataValue::Type::Array && timeStamp->array.size() >= 3) {
		for (uint32 i = 0; i < 3; ++i) {
			real64 tval = 0.0;
			if (numberToReal_(&timeStamp->array[i], tval)) {
				exif->fGPSTimeStamp[i].Set_real64(tval);
			}
		}
		anyGPS = true;
	}
#define HR_APPLY_GPS_STRING(tag, key) \
	if (false) { (void)tag; } else if (std::strcmp(key, "DateStamp") == 0) applyStringMetadataField_(exif->fGPSDateStamp, gps, key); \
	else if (std::strcmp(key, "Satellites") == 0) applyStringMetadataField_(exif->fGPSSatellites, gps, key); \
	else if (std::strcmp(key, "Status") == 0) applyStringMetadataField_(exif->fGPSStatus, gps, key); \
	else if (std::strcmp(key, "MeasureMode") == 0) applyStringMetadataField_(exif->fGPSMeasureMode, gps, key); \
	else if (std::strcmp(key, "SpeedRef") == 0) applyStringMetadataField_(exif->fGPSSpeedRef, gps, key); \
	else if (std::strcmp(key, "TrackRef") == 0) applyStringMetadataField_(exif->fGPSTrackRef, gps, key); \
	else if (std::strcmp(key, "ImgDirectionRef") == 0) applyStringMetadataField_(exif->fGPSImgDirectionRef, gps, key); \
	else if (std::strcmp(key, "MapDatum") == 0) applyStringMetadataField_(exif->fGPSMapDatum, gps, key);
	HR_DNG_GPS_STRING_FIELDS(HR_APPLY_GPS_STRING)
#undef HR_APPLY_GPS_STRING

#define HR_APPLY_GPS_RATIONAL(tag, key) \
	{ \
		(void)tag; \
		real64 value = 0.0; \
		if (numberToReal_(findValue_(gps, key), value)) { \
			if (std::strcmp(key, "DOP") == 0) exif->fGPSDOP.Set_real64(value); \
			else if (std::strcmp(key, "Speed") == 0) exif->fGPSSpeed.Set_real64(value); \
			else if (std::strcmp(key, "Track") == 0) exif->fGPSTrack.Set_real64(value); \
			else if (std::strcmp(key, "ImgDirection") == 0) exif->fGPSImgDirection.Set_real64(value); \
			anyGPS = true; \
		} \
	}
	HR_DNG_GPS_RATIONAL_FIELDS(HR_APPLY_GPS_RATIONAL)
#undef HR_APPLY_GPS_RATIONAL

	if (anyGPS) {
		exif->fGPSVersionID = 0x02030000;
	}
}

static void applyDNGMetadata_(dng_negative *neg, dng_ifd &ifd, const MetadataDict &dng) {
	const MetadataValue *bl = findValue_(dng, "BlackLevel");
	auto write2x2AllPlanes = [&](real64 b00, real64 b01, real64 b10, real64 b11) {
		uint32 planes = ifd.fSamplesPerPixel > 0 ? ifd.fSamplesPerPixel : 1;
		if (planes > 4) planes = 4;
		for (uint32 p = 0; p < planes; ++p) {
			ifd.fBlackLevel[0][0][p] = b00;
			ifd.fBlackLevel[0][1][p] = b01;
			ifd.fBlackLevel[1][0][p] = b10;
			ifd.fBlackLevel[1][1][p] = b11;
		}
	};
	if (bl && bl->type == MetadataValue::Type::Number) {
		real64 v = bl->number;
		ifd.fBlackLevelRepeatRows = 1;
		ifd.fBlackLevelRepeatCols = 1;
		write2x2AllPlanes(v, v, v, v);
		if (neg) neg->SetBlackLevel(v);
	} else if (bl && bl->type == MetadataValue::Type::Array) {
		const std::vector<MetadataValue> &arr = bl->array;
		bool filled2D = false;
		if (arr.size() >= 2 &&
			arr[0].type == MetadataValue::Type::Array &&
			arr[1].type == MetadataValue::Type::Array) {
			real64 b00 = 0.0, b01 = 0.0, b10 = 0.0, b11 = 0.0;
			const std::vector<MetadataValue> &row0 = arr[0].array;
			const std::vector<MetadataValue> &row1 = arr[1].array;
			numberToReal_(row0.size() > 0 ? &row0[0] : nullptr, b00);
			numberToReal_(row0.size() > 1 ? &row0[1] : nullptr, b01);
			numberToReal_(row1.size() > 0 ? &row1[0] : nullptr, b10);
			numberToReal_(row1.size() > 1 ? &row1[1] : nullptr, b11);
			write2x2AllPlanes(b00, b01, b10, b11);
			ifd.fBlackLevelRepeatRows = 2;
			ifd.fBlackLevelRepeatCols = 2;
			if (neg) neg->SetQuadBlacks(b00, b01, b10, b11);
			filled2D = true;
		}
		if (!filled2D && arr.size() >= 4) {
			real64 b00 = 0.0, b01 = 0.0, b10 = 0.0, b11 = 0.0;
			numberToReal_(&arr[0], b00);
			numberToReal_(&arr[1], b01);
			numberToReal_(&arr[2], b10);
			numberToReal_(&arr[3], b11);
			write2x2AllPlanes(b00, b01, b10, b11);
			ifd.fBlackLevelRepeatRows = 2;
			ifd.fBlackLevelRepeatCols = 2;
			if (neg) neg->SetQuadBlacks(b00, b01, b10, b11);
		}
	}

	real64 w = 0.0;
	if (numberToReal_(findValue_(dng, "WhiteLevel"), w)) {
		uint32 planes = ifd.fSamplesPerPixel > 0 ? ifd.fSamplesPerPixel : 1;
		if (planes > 4) planes = 4;
		for (uint32 p = 0; p < planes; ++p) {
			ifd.fWhiteLevel[p] = w;
		}
		if (neg) neg->SetWhiteLevel((uint32)std::llround(w));
	}

	dng_vector vec;
	if (parseVector_(findValue_(dng, "AnalogBalance"), vec)) {
		if (neg) neg->SetAnalogBalance(vec);
	}
	if (parseVector_(findValue_(dng, "AsShotNeutral"), vec)) {
		if (neg) neg->SetCameraNeutral(vec);
	}

	real64 rval = 0.0;
	if (numberToReal_(findValue_(dng, "BaselineExposure"), rval)) {
		if (neg) neg->SetBaselineExposure(rval);
	}
	if (numberToReal_(findValue_(dng, "BaselineNoise"), rval)) {
		if (neg) neg->SetBaselineNoise(rval);
	}
	if (numberToReal_(findValue_(dng, "BaselineSharpness"), rval)) {
		if (neg) neg->SetBaselineSharpness(rval);
	}

	const MetadataValue *aa = findValue_(dng, "AntiAliasStrength");
	if (aa && aa->type == MetadataValue::Type::Number) {
		dng_urational aaR;
		aaR.Set_real64(aa->number);
		ifd.fAntiAliasStrength = aaR;
	}

	const MetadataValue *noiseProfile = findValue_(dng, "NoiseProfile");
	if (noiseProfile && noiseProfile->type == MetadataValue::Type::Array && noiseProfile->array.size() >= 2) {
		real64 scale = 0.0, offset = 0.0;
		if (numberToReal_(&noiseProfile->array[0], scale) &&
			numberToReal_(&noiseProfile->array[1], offset)) {
			dng_noise_function fn(scale, offset);
			dng_std_vector<dng_noise_function> fns;
			fns.push_back(fn);
			dng_noise_profile profile(fns);
			ifd.fNoiseProfile = profile;
			if (neg) neg->SetNoiseProfile(profile);
		}
	}

	const MetadataValue *activeArea = findValue_(dng, "ActiveArea");
	if (activeArea && activeArea->type == MetadataValue::Type::Array && activeArea->array.size() >= 4) {
		uint32 t = 0, l = 0, b = 0, r = 0;
		numberToUInt32_(&activeArea->array[0], t);
		numberToUInt32_(&activeArea->array[1], l);
		numberToUInt32_(&activeArea->array[2], b);
		numberToUInt32_(&activeArea->array[3], r);
		dng_rect rect((int32)t, (int32)l, (int32)b, (int32)r);
		if (neg) neg->SetActiveArea(rect);
		ifd.fActiveArea = rect;
	}

	const MetadataValue *cropOrigin = findValue_(dng, "DefaultCropOrigin");
	const MetadataValue *cropSize = findValue_(dng, "DefaultCropSize");
	const MetadataValue *defaultScale = findValue_(dng, "DefaultScale");
	const MetadataValue *bestQualityScale = findValue_(dng, "BestQualityScale");
	if (cropOrigin && cropOrigin->type == MetadataValue::Type::Array && cropOrigin->array.size() >= 2) {
		real64 h = 0.0, v = 0.0;
		if (numberToReal_(&cropOrigin->array[0], h) &&
			numberToReal_(&cropOrigin->array[1], v)) {
			dng_urational rh, rv;
			rh.Set_real64(h);
			rv.Set_real64(v);
			if (neg) neg->SetDefaultCropOrigin(rh, rv);
			ifd.fDefaultCropOriginH.Set_real64(h);
			ifd.fDefaultCropOriginV.Set_real64(v);
		}
	}
	if (cropSize && cropSize->type == MetadataValue::Type::Array && cropSize->array.size() >= 2) {
		real64 h = 0.0, v = 0.0;
		if (numberToReal_(&cropSize->array[0], h) &&
			numberToReal_(&cropSize->array[1], v)) {
			dng_urational rh, rv;
			rh.Set_real64(h);
			rv.Set_real64(v);
			if (neg) neg->SetDefaultCropSize(rh, rv);
			ifd.fDefaultCropSizeH.Set_real64(h);
			ifd.fDefaultCropSizeV.Set_real64(v);
		}
	}

	if (defaultScale && defaultScale->type == MetadataValue::Type::Array && defaultScale->array.size() >= 2) {
		real64 h = 0.0, v = 0.0;
		if (numberToReal_(&defaultScale->array[0], h) &&
			numberToReal_(&defaultScale->array[1], v)) {
			dng_urational rh, rv;
			rh.Set_real64(h);
			rv.Set_real64(v);
			ifd.fDefaultScaleH = rh;
			ifd.fDefaultScaleV = rv;
			if (neg) neg->SetDefaultScale(rh, rv);
		}
	}

	if (bestQualityScale && bestQualityScale->type == MetadataValue::Type::Number) {
		dng_urational s;
		s.Set_real64(bestQualityScale->number);
		ifd.fBestQualityScale = s;
		if (neg) neg->SetBestQualityScale(s);
	}

	std::string uniqueModel;
	if (stringFromMetadata_(findValue_(dng, "UniqueCameraModel"), uniqueModel)) {
		if (neg) {
			neg->SetModelName(uniqueModel.c_str());
			neg->SetLocalName(uniqueModel.c_str());
		}
	}

	std::string asShotProfile;
	if (stringFromMetadata_(findValue_(dng, "AsShotProfileName"), asShotProfile)) {
		if (neg) neg->SetAsShotProfileName(asShotProfile.c_str());
	}
	dng_matrix m;
	AutoPtr<dng_camera_profile> profile;
	bool haveProfile = false;
	auto ensureProfile = [&]() -> dng_camera_profile * {
		if (!profile.Get()) profile.Reset(new dng_camera_profile());
		return profile.Get();
	};

	if (parseMatrix_(findValue_(dng, "CameraCalibration1"), m)) {
		if (neg) neg->SetCameraCalibration1(m);
	}
	if (parseMatrix_(findValue_(dng, "CameraCalibration2"), m)) {
		if (neg) neg->SetCameraCalibration2(m);
	}
	if (parseMatrix_(findValue_(dng, "ColorMatrix1"), m)) {
		ensureProfile()->SetColorMatrix1(m);
		haveProfile = true;
	}
	if (parseMatrix_(findValue_(dng, "ColorMatrix2"), m)) {
		ensureProfile()->SetColorMatrix2(m);
		haveProfile = true;
	}
	if (parseMatrix_(findValue_(dng, "ForwardMatrix1"), m)) {
		ensureProfile()->SetForwardMatrix1(m);
		haveProfile = true;
	}
	if (parseMatrix_(findValue_(dng, "ForwardMatrix2"), m)) {
		ensureProfile()->SetForwardMatrix2(m);
		haveProfile = true;
	}

	uint32 illum = 0;
	if (numberToUInt32_(findValue_(dng, "CalibrationIlluminant1"), illum)) {
		ensureProfile()->SetCalibrationIlluminant1(illum);
		haveProfile = true;
	}
	if (numberToUInt32_(findValue_(dng, "CalibrationIlluminant2"), illum)) {
		ensureProfile()->SetCalibrationIlluminant2(illum);
		haveProfile = true;
	}

	std::string profileName;
	if (stringFromMetadata_(findValue_(dng, "ProfileName"), profileName)) {
		ensureProfile()->SetName(profileName.c_str());
		haveProfile = true;
	}
	uint32 embedPolicy = 0;
	if (numberToUInt32_(findValue_(dng, "ProfileEmbedPolicy"), embedPolicy)) {
		ensureProfile()->SetEmbedPolicy(embedPolicy);
		haveProfile = true;
	}

	real64 limit = 0.0;
	if (numberToReal_(findValue_(dng, "LinearResponseLimit"), limit)) {
		if (neg) neg->SetLinearResponseLimit(limit);
	}
	real64 shadowScale = 0.0;
	if (numberToReal_(findValue_(dng, "ShadowScale"), shadowScale)) {
		dng_urational s;
		s.Set_real64(shadowScale);
		if (neg) neg->SetShadowScale(s);
	}

	if (haveProfile && neg) {
		if (ensureProfile()->Name().Length() == 0) {
			ensureProfile()->SetName(kProfileName_Embedded);
		}
		neg->AddProfile(profile);
	}
}

static void applyIdentity_(dng_negative &neg, const DngEncoder::Options &opt) {
	if (!opt.model.empty()) {
		neg.SetModelName(opt.model.c_str());
		neg.SetLocalName(opt.model.c_str());
	}
	if (!opt.make.empty() || !opt.model.empty() || !opt.software.empty()) {
		dng_exif *exif = ensureExif_(neg);
		if (!opt.make.empty()) {
			exif->fMake.Set(opt.make.c_str());
		}
		if (!opt.model.empty()) {
			exif->fModel.Set(opt.model.c_str());
		}
		if (!opt.software.empty()) {
			exif->fSoftware.Set(opt.software.c_str());
		}
	}
}

static bool parseCfaPattern_(const std::string &pattern, bool &isQuad, uint32 &phase) {
	std::string p = pattern;
	for (char &c : p) {
		if (c >= 'a' && c <= 'z') c = (char)(c - ('a' - 'A'));
	}
	isQuad = false;
	if (p.rfind("QUAD_", 0) == 0) {
		isQuad = true;
		p = p.substr(5);
	} else if (p.rfind("QUAD", 0) == 0) {
		isQuad = true;
		p = p.substr(4);
	} else if (p.rfind("Q", 0) == 0 && p.size() == 5) {
		isQuad = true;
		p = p.substr(1);
	}
	if (p == "RGGB") {
		phase = 0;
		return true;
	}
	if (p == "GRBG") {
		phase = 1;
		return true;
	}
	if (p == "GBRG") {
		phase = 2;
		return true;
	}
	if (p == "BGGR") {
		phase = 3;
		return true;
	}
	return false;
}

static void setBayerPattern_(dng_negative &neg, uint32 phase) {
	neg.SetColorChannels(3);
	neg.SetColorKeys(colorKeyRed, colorKeyGreen, colorKeyBlue);
	neg.SetBayerMosaic(phase);
}

static void setQuadBayerPattern_(dng_negative &neg, uint32 phase) {
	neg.SetColorChannels(3);
	neg.SetColorKeys(colorKeyRed, colorKeyGreen, colorKeyBlue);
	neg.SetQuadMosaic(phase);
}

static void applyBayerPattern_(dng_negative &neg, const std::string &pattern) {
	bool isQuad = false;
	uint32 phase = 0;
	if (!parseCfaPattern_(pattern, isQuad, phase)) {
		setBayerPattern_(neg, 0);
		return;
	}
	if (isQuad) {
		setQuadBayerPattern_(neg, phase);
	} else {
		setBayerPattern_(neg, phase);
	}
}

static void setActiveAreaFallback_(dng_negative &neg, dng_ifd &ifd, const ImageView &image) {
	dng_rect fullActive(0, 0, (int32)image.height, (int32)image.width);
	ifd.fActiveArea = fullActive;
	neg.SetActiveArea(fullActive);
}

static std::string cfaPatternFromIFD_(const dng_ifd &ifd) {
	if (ifd.fCFARepeatPatternRows < 2 || ifd.fCFARepeatPatternCols < 2) return "unknown";
	auto c = [&](uint32 r, uint32 c) -> char {
		uint8 v = ifd.fCFAPattern[r][c];
		if (v == (uint8)colorKeyRed) return 'R';
		if (v == (uint8)colorKeyGreen) return 'G';
		if (v == (uint8)colorKeyBlue) return 'B';
		return '?';
	};
	char p0 = c(0, 0), p1 = c(0, 1), p2 = c(1, 0), p3 = c(1, 1);
	std::string out;
	out.push_back(p0);
	out.push_back(p1);
	out.push_back(p2);
	out.push_back(p3);
	return out;
}

static std::string cfaPatternFromNegative_(const dng_negative &neg) {
	const dng_mosaic_info *info = neg.GetMosaicInfo();
	if (!info || info->fCFAPatternSize.h < 2 || info->fCFAPatternSize.v < 2) {
		return "unknown";
	}
	auto c = [&](uint32 r, uint32 c) -> char {
		uint8 v = info->fCFAPattern[r][c];
		if (v == (uint8)colorKeyRed) return 'R';
		if (v == (uint8)colorKeyGreen) return 'G';
		if (v == (uint8)colorKeyBlue) return 'B';
		return '?';
	};
	char p0 = c(0, 0), p1 = c(0, 1), p2 = c(1, 0), p3 = c(1, 1);
	std::string out;
	out.push_back(p0);
	out.push_back(p1);
	out.push_back(p2);
	out.push_back(p3);
	return out;
}

static void ensureMinimalColorProfile_(dng_negative &neg) {
	if (neg.ProfileCount() > 0) return;
	dng_matrix_3by3 identity(1.0, 1.0, 1.0);
	AutoPtr<dng_camera_profile> profile(new dng_camera_profile());
	profile->SetName(kProfileName_Embedded);
	profile->SetCalibrationIlluminant1(21); // D65
	profile->SetColorMatrix1(identity);
	neg.AddProfile(profile);
}

static uint32 pixelTypeToDngType_(HRDngCPixelType pt) {
	switch (pt) {
		case HRDngCPixelTypeUInt8: return ttByte;
		case HRDngCPixelTypeUInt16: return ttShort;
		case HRDngCPixelTypeFloat32: return ttFloat;
	}
	return ttShort;
}

static AutoPtr<dng_image> makeDngImageFromView_(dng_host &host, const ImageView &view) {
	(void)host;
	if (!view.data || view.width == 0 || view.height == 0 || view.planes == 0) {
		throw std::runtime_error("Invalid ImageView.");
	}
	if (view.sampleBitShift != 0 && view.sampleType != HRDngCPixelTypeUInt16) {
		throw std::runtime_error("Sample bit shift is only valid for UInt16 images.");
	}
	uint32 pixelType = pixelTypeToDngType_(view.sampleType);
	dng_rect bounds(0, 0, (int32)view.height, (int32)view.width);
	AutoPtr<dng_simple_image> image(new dng_simple_image(bounds, (int32)view.planes, pixelType));

	if (view.sampleBitShift != 0) {
		dng_pixel_buffer dst;
		image->GetPixelBuffer(dst);
		const uint16 *base = (const uint16 *)view.data;
		const int32 shift = -view.sampleBitShift;
		const uint32 leftShift = shift > 0 ? (uint32)shift : 0;
		const uint32 rightShift = shift < 0 ? (uint32)(-shift) : 0;

		for (uint32 p = 0; p < view.planes; ++p) {
			const uint16 *srcPlane = base + (size_t)p * (size_t)view.rowStrideSamples * (size_t)view.height;
			for (uint32 y = 0; y < view.height; ++y) {
				const uint16 *src = srcPlane + (size_t)y * (size_t)view.rowStrideSamples;
				uint16 *dstRow = dst.DirtyPixel_uint16((int32)y, 0, p);
				for (uint32 x = 0; x < view.width; ++x) {
					uint32 v = src[x];
					if (leftShift > 0) {
						v = leftShift >= 16 ? 0xFFFFu : (v << leftShift);
						if (v > 0xFFFFu) v = 0xFFFFu;
					} else if (rightShift > 0) {
						v = rightShift >= 16 ? 0u : (v >> rightShift);
					}
					dstRow[x] = (uint16)v;
				}
			}
		}

		return AutoPtr<dng_image>(image.Release());
	}

	for (uint32 p = 0; p < view.planes; ++p) {
		dng_pixel_buffer pb;
		pb.fArea = image->Bounds();
		pb.fPlane = (int32)p;
		pb.fPlanes = 1;
		pb.fRowStep = (int32)view.rowStrideSamples;
		pb.fColStep = 1;
		pb.fPlaneStep = (int32)(view.rowStrideSamples * view.height);
		pb.fPixelType = (uint32)pixelType;
		pb.fPixelSize = TagTypeSize((uint32)pixelType);

		const uint8 *base = (const uint8 *)view.data;
		size_t bytesPerSample = 2;
		if (view.sampleType == HRDngCPixelTypeUInt8) bytesPerSample = 1;
		if (view.sampleType == HRDngCPixelTypeFloat32) bytesPerSample = 4;

		const size_t planeOffsetBytes = (size_t)p * (size_t)view.rowStrideSamples * (size_t)view.height * bytesPerSample;
		pb.fData = (void *)(base + planeOffsetBytes);
		image->Put(pb);
	}

	return AutoPtr<dng_image>(image.Release());
}

static AutoPtr<dng_image> makeDngImageFromInterleavedRGBA8_(dng_host &host, const ImageView &view) {
	(void)host;
	if (!view.data || view.width == 0 || view.height == 0 || view.rowStrideSamples == 0) {
		throw std::runtime_error("Invalid RGBA preview ImageView.");
	}
	dng_rect bounds(0, 0, (int32)view.height, (int32)view.width);
	AutoPtr<dng_simple_image> image(new dng_simple_image(bounds, 3, ttByte));

	dng_pixel_buffer pb;
	pb.fArea = image->Bounds();
	pb.fPlane = 0;
	pb.fPlanes = 3;
	pb.fRowStep = (int32)view.rowStrideSamples;
	pb.fColStep = 4;
	pb.fPlaneStep = 1;
	pb.fPixelType = ttByte;
	pb.fPixelSize = 1;
	pb.fData = (void *)view.data;
	image->Put(pb);

	return AutoPtr<dng_image>(image.Release());
}

static uint64 fnv1a64_(const void *data, size_t length) {
	const uint8 *bytes = static_cast<const uint8 *>(data);
	uint64 hash = 14695981039346656037ull;
	for (size_t i = 0; i < length; ++i) {
		hash ^= bytes[i];
		hash *= 1099511628211ull;
	}
	return hash;
}

static double meanSampleUInt16_(const ImageView &view) {
	if (!view.data || view.width == 0 || view.height == 0) return 0.0;
	if (view.sampleType != HRDngCPixelTypeUInt16 || view.planes != 1) return 0.0;
	const uint16 *base = static_cast<const uint16 *>(view.data);
	const size_t count = (size_t)view.width * (size_t)view.height;
	uint64 sum = 0;
	for (uint32 y = 0; y < view.height; ++y) {
		const uint16 *row = base + (size_t)view.rowStrideSamples * y;
		for (uint32 x = 0; x < view.width; ++x) {
			sum += row[x];
		}
	}
	if (count == 0) return 0.0;
	return (double)sum / (double)count;
}

static void setBayerPatternIFD_(dng_ifd &ifd, uint32 phase) {
	ifd.fCFARepeatPatternRows = 2;
	ifd.fCFARepeatPatternCols = 2;
	ifd.fCFAPattern[0][0] = (uint8)colorKeyRed;
	ifd.fCFAPattern[0][1] = (uint8)colorKeyGreen;
	ifd.fCFAPattern[1][0] = (uint8)colorKeyGreen;
	ifd.fCFAPattern[1][1] = (uint8)colorKeyBlue;

	switch (phase) {
		case 1: // GRBG
			ifd.fCFAPattern[0][0] = (uint8)colorKeyGreen;
			ifd.fCFAPattern[0][1] = (uint8)colorKeyRed;
			ifd.fCFAPattern[1][0] = (uint8)colorKeyBlue;
			ifd.fCFAPattern[1][1] = (uint8)colorKeyGreen;
			break;
		case 2: // GBRG
			ifd.fCFAPattern[0][0] = (uint8)colorKeyGreen;
			ifd.fCFAPattern[0][1] = (uint8)colorKeyBlue;
			ifd.fCFAPattern[1][0] = (uint8)colorKeyRed;
			ifd.fCFAPattern[1][1] = (uint8)colorKeyGreen;
			break;
		case 3: // BGGR
			ifd.fCFAPattern[0][0] = (uint8)colorKeyBlue;
			ifd.fCFAPattern[0][1] = (uint8)colorKeyGreen;
			ifd.fCFAPattern[1][0] = (uint8)colorKeyGreen;
			ifd.fCFAPattern[1][1] = (uint8)colorKeyRed;
			break;
		case 0: // RGGB
		default:
			break;
	}

	ifd.fCFAPlaneColor[0] = (uint8)colorKeyRed;
	ifd.fCFAPlaneColor[1] = (uint8)colorKeyGreen;
	ifd.fCFAPlaneColor[2] = (uint8)colorKeyBlue;
}

static void setQuadBayerPatternIFD_(dng_ifd &ifd, uint32 phase) {
	ifd.fCFARepeatPatternRows = 4;
	ifd.fCFARepeatPatternCols = 4;

	const uint8 R = (uint8)colorKeyRed;
	const uint8 G = (uint8)colorKeyGreen;
	const uint8 B = (uint8)colorKeyBlue;

	uint8 base[2][2] = {{R, G}, {G, B}};
	switch (phase) {
		case 1: // GRBG
			base[0][0] = G; base[0][1] = R;
			base[1][0] = B; base[1][1] = G;
			break;
		case 2: // GBRG
			base[0][0] = G; base[0][1] = B;
			base[1][0] = R; base[1][1] = G;
			break;
		case 3: // BGGR
			base[0][0] = B; base[0][1] = G;
			base[1][0] = G; base[1][1] = R;
			break;
		case 0: // RGGB
		default:
			break;
	}

	for (uint32 r = 0; r < 4; ++r) {
		for (uint32 c = 0; c < 4; ++c) {
			ifd.fCFAPattern[r][c] = base[r / 2][c / 2];
		}
	}

	ifd.fCFAPlaneColor[0] = R;
	ifd.fCFAPlaneColor[1] = G;
	ifd.fCFAPlaneColor[2] = B;
}

static void configurePrimaryRawIFD_(dng_ifd &ifd, const ImageView &view, const std::string &pattern, const DngEncoder::Options &opt) {
	ifd.fImageWidth = view.width;
	ifd.fImageLength = view.height;
	ifd.fSamplesPerPixel = view.planes;
	ifd.fBitsPerSample[0] = (uint16)(TagTypeSize(pixelTypeToDngType_(view.sampleType)) * 8);
	ifd.fPhotometricInterpretation = piCFA;
	ifd.fPlanarConfiguration = pcInterleaved;
	ifd.fCompression = ccUncompressed;
	if (opt.rawUsesTiles) {
		ifd.fUsesTiles = true;
		ifd.fUsesStrips = false;
		ifd.fTileWidth = opt.rawTileWidth;
		ifd.fTileLength = opt.rawTileHeight;
	} else {
		ifd.fUsesTiles = false;
		ifd.fUsesStrips = true;
		ifd.SetSingleStrip();
	}
	uint32 format = sampleFormatForPixelType_(view.sampleType);
	for (uint32 p = 0; p < kMaxSamplesPerPixel; ++p) {
		ifd.fSampleFormat[p] = format;
	}

	bool isQuad = false;
	uint32 phase = 0;
	if (!parseCfaPattern_(pattern, isQuad, phase)) {
		isQuad = false;
		phase = 0;
	}
	if (isQuad) {
		setQuadBayerPatternIFD_(ifd, phase);
	} else {
		setBayerPatternIFD_(ifd, phase);
	}

	switch (opt.rawCompression) {
		case HRDngCCompressionUncompressed:
			ifd.fCompression = ccUncompressed;
			break;
		case HRDngCCompressionLegacyLosslessJPEG:
			ifd.fCompression = ccJPEG;
			break;
		case HRDngCCompressionDeflate:
			ifd.fCompression = ccDeflate;
			break;
		case HRDngCCompressionJXLLossless:
		case HRDngCCompressionJXLLossy:
			ifd.fCompression = ccJXL;
			ifd.fUsesTiles = true;
			ifd.fUsesStrips = false;
			if (ifd.fTileWidth == 0) ifd.fTileWidth = 512;
			if (ifd.fTileLength == 0) ifd.fTileLength = 512;
			break;
	}
}

static bool SupportsJXLPixel_(const dng_image &image) {
	switch (image.PixelType()) {
		case ttByte:
		case ttShort:
		case ttSShort:
		case ttLong:
			break;
		default:
			return false;
	}
	return true;
}

static void validateJxlRuntime_() {
#if defined(__ANDROID__)
	// Android links JXL privately into the JNI library; its symbols are hidden.
	JxlEncoder *encoder = JxlEncoderCreate(nullptr);
	if (!encoder) {
		throw std::runtime_error("Unable to create a libjxl encoder.");
	}
	JxlEncoderDestroy(encoder);
#else
	void *handle = dlopen(nullptr, RTLD_LAZY);
	if (!handle) return;
	void *encCreate = dlsym(handle, "JxlEncoderCreate");
	void *encDestroy = dlsym(handle, "JxlEncoderDestroy");
	dlclose(handle);
	if (!encCreate || !encDestroy) {
		throw std::runtime_error("libjxl symbols missing: ensure libjxl is linked.");
	}
#endif
}

static bool hasPrimaryRaw_(const ImageView &view) {
	return view.data != nullptr && view.width > 0 && view.height > 0;
}

static void validateInputs_(const ImageView &primaryRaw,
							const std::vector<ProcessedImageSpec> &processed,
							const std::vector<BracketedFrame> &bracketedFrames) {
	if (!primaryRaw.data || primaryRaw.width == 0 || primaryRaw.height == 0) {
		throw std::runtime_error("Primary raw not set.");
	}
	if (primaryRaw.sampleType != HRDngCPixelTypeUInt16 || primaryRaw.planes != 1) {
		throw std::runtime_error("Primary raw must be UInt16 and single-plane.");
	}
	if (primaryRaw.rowStrideSamples == 0 || primaryRaw.rowStrideSamples < primaryRaw.width) {
		throw std::runtime_error("Invalid primary raw row stride.");
	}
	for (const auto &p : processed) {
		if (!p.image.data || p.image.width == 0 || p.image.height == 0 ||
			p.image.planes == 0 || p.image.rowStrideSamples == 0) {
			throw std::runtime_error("Invalid processed image.");
		}
		if (p.image.rowStrideSamples < p.image.width) {
			throw std::runtime_error("Invalid processed image row stride.");
		}
		if (p.layout == HRDngCPixelLayoutRGB && p.image.planes != 3) {
			throw std::runtime_error("RGB processed images must have 3 planes.");
		}
		if ((p.layout == HRDngCPixelLayoutGray ||
			 p.layout == HRDngCPixelLayoutCFA) &&
			p.image.planes != 1) {
			throw std::runtime_error("Gray/CFA processed images must be single-plane.");
		}
		if (p.type == HRDngCImageTypeAccumulation && p.layout != HRDngCPixelLayoutCFA) {
			throw std::runtime_error("Accumulation processed images must use CFA layout.");
		}
		if (p.type == HRDngCImageTypeDeveloped && p.layout != HRDngCPixelLayoutRGB) {
			throw std::runtime_error("Developed processed images must use RGB layout.");
		}
	}
	for (const auto &b : bracketedFrames) {
		if (!b.image.data || b.image.width == 0 || b.image.height == 0 ||
			b.image.planes == 0 || b.image.rowStrideSamples == 0) {
			throw std::runtime_error("Invalid bracketed mosaic frame.");
		}
		if (b.image.rowStrideSamples < b.image.width) {
			throw std::runtime_error("Invalid bracketed mosaic row stride.");
		}
		if (b.image.sampleType != HRDngCPixelTypeUInt16 || b.image.planes != 1) {
			throw std::runtime_error("Bracketed mosaic frames must be UInt16 and single-plane.");
		}
	}
}

static HRDngCContainerType resolveContainerType_(HRDngCContainerType type,
											  const std::vector<BracketedFrame> &bracketedFrames,
											  const std::vector<ProcessedImageSpec> &processed) {
	if (type == HRDngCContainerTypeNone && !bracketedFrames.empty()) {
		return HRDngCContainerTypeBracket;
	}
	if (type == HRDngCContainerTypeNone && !processed.empty()) {
		throw std::runtime_error("Processed images require a container type.");
	}
	return type;
}

static void validateContainerConfig_(HRDngCContainerType type,
									 const std::vector<BracketedFrame> &bracketedFrames,
									 const std::vector<ProcessedImageSpec> &processed) {
	if (type == HRDngCContainerTypeNone) {
		if (!processed.empty()) {
			throw std::runtime_error("Processed images require a container type.");
		}
		return;
	}
	if (type == HRDngCContainerTypeBracket) {
		if (!processed.empty()) {
			throw std::runtime_error("Bracket container does not allow processed images.");
		}
		return;
	}
	if (!bracketedFrames.empty()) {
		throw std::runtime_error("Bracketed frames are only allowed with Bracket container type.");
	}
	if (type == HRDngCContainerTypeFusion) {
		if (processed.size() != 1) {
			throw std::runtime_error("Fusion container requires exactly one processed image.");
		}
		if (processed[0].type != HRDngCImageTypeAccumulation) {
			throw std::runtime_error("Fusion container requires an Accumulation processed image.");
		}
		return;
	}
	if (type == HRDngCContainerTypeDeveloped) {
		if (processed.empty()) {
			throw std::runtime_error("Developed container requires processed images.");
		}
		for (const auto &p : processed) {
			if (p.type != HRDngCImageTypeDeveloped) {
				throw std::runtime_error("Developed container only allows Developed processed images.");
			}
		}
		return;
	}
}

static void validateBeforeWrite_(const dng_negative &neg,
								 const dng_ifd &ifd,
								 bool hasPrimary,
								 const std::string &pattern,
								 size_t dataLength,
								 uint32 rowStrideSamples,
								 uint32 height,
								 uint32 planes,
								 HRDngCCompression compression,
								 bool stage1SupportsJxl) {
	std::string msg;
	if (!hasPrimary) msg += "Missing primary raw image. ";
	if (neg.ModelName().Length() == 0) msg += "Missing camera model. ";
	if (ifd.fWhiteLevel[0] == 0) msg += "Missing DNG WhiteLevel. ";
	if (ifd.fBlackLevelRepeatRows == 0 || ifd.fBlackLevelRepeatCols == 0) msg += "Missing DNG BlackLevel. ";
	if (ifd.fActiveArea.IsZero()) msg += "Missing DNG ActiveArea. ";
	if (pattern.empty()) msg += "Missing CFA pattern. ";
	if (planes != 1) msg += "Primary raw planes must be 1. ";

	if (rowStrideSamples > 0 && height > 0 && planes > 0 && dataLength > 0) {
		size_t minBytes = (size_t)rowStrideSamples * (size_t)height * (size_t)planes * sizeof(uint16);
		if (dataLength < minBytes) {
			msg += "Primary raw buffer length smaller than expected. ";
		}
	}

	if ((compression == HRDngCCompressionJXLLossless ||
		 compression == HRDngCCompressionJXLLossy) &&
		!stage1SupportsJxl) {
		msg += "Stage1Image pixel type not supported by JXL. ";
	}

	if (!msg.empty()) {
		throw std::runtime_error(msg);
	}
}

class HRDngNegative : public dng_negative {
public:
	explicit HRDngNegative(dng_host &host) : dng_negative(host) {}
	void EnsureMosaicInfo() { NeedMosaicInfo(); }
	void SetMosaicFromIFD(const dng_ifd &ifd) {
		if (ifd.fCFARepeatPatternRows == 0 || ifd.fCFARepeatPatternCols == 0) return;
		NeedMosaicInfo();
		dng_mosaic_info *info = fMosaicInfo.Get();
		if (!info) return;
		info->fCFAPatternSize = dng_point((int32)ifd.fCFARepeatPatternCols,
										 (int32)ifd.fCFARepeatPatternRows);
		for (uint32 r = 0; r < ifd.fCFARepeatPatternRows; ++r) {
			for (uint32 c = 0; c < ifd.fCFARepeatPatternCols; ++c) {
				info->fCFAPattern[r][c] = ifd.fCFAPattern[r][c];
			}
		}
		info->fColorPlanes = 3;
		for (uint32 i = 0; i < 3; ++i) {
			info->fCFAPlaneColor[i] = ifd.fCFAPlaneColor[i];
		}
		info->fCFALayout = ifd.fCFALayout;
		info->fBayerGreenSplit = ifd.fBayerGreenSplit;
	}
};

class HRDngHost : public dng_host {
public:
#if qDNGUseXMP
	dng_xmp * Make_dng_xmp() override {
		return nullptr;
	}
#endif
	dng_negative * Make_dng_negative() override {
		return new HRDngNegative(*this);
	}
};

} // namespace

void DngEncoder::splitMetadata(const MetadataDict &root,
							   const MetadataDict *&tiff,
							   const MetadataDict *&exif,
							   const MetadataDict *&gps,
							   const MetadataDict *&dng) {
	splitFrameMetadata_(root, tiff, exif, gps, dng);
}

void DngEncoder::setAuxiliaryInfoData(const std::vector<uint8_t> &data) {
	auxiliaryInfoData_ = data;
}

void DngEncoder::setCaptureVariation(HRDngCCaptureVariation variation) {
	captureVariation_ = variation;
}

void DngEncoder::setPrimaryImage(const PrimaryImageSpec &spec) {
	if (containerType_ == HRDngCContainerTypeBracket) {
		throw std::runtime_error("setPrimaryImage is not allowed for Bracket container type.");
	}
	if (primaryRaw_.data) {
		throw std::runtime_error("Primary raw already set.");
	}
	if (!spec.image.data) {
		throw std::runtime_error("Primary raw data is null.");
	}
	if (spec.image.sampleType != HRDngCPixelTypeUInt16 || spec.image.planes != 1) {
		throw std::runtime_error("Primary raw must be UInt16 and single-plane.");
	}
	if (spec.image.sampleBitShift != 0 && spec.image.sampleType != HRDngCPixelTypeUInt16) {
		throw std::runtime_error("Primary raw sample shift is only valid for UInt16 data.");
	}
	primaryRaw_ = spec.image;
	cfaPattern_ = spec.cfaPattern;
	primaryRawDataLength_ = spec.dataLengthBytes;
	setPrimaryMetadata_(spec.tiff, spec.exif, spec.gps, spec.dng,
						tiffMD_, exifMD_, gpsMD_, dngMD_,
						hasTiffMD_, hasExifMD_, hasGpsMD_, hasDngMD_);
}

void DngEncoder::addProcessedImage(const ProcessedImageSpec &spec) {
	if (!primaryRaw_.data || primaryRaw_.width == 0 || primaryRaw_.height == 0) {
		throw std::runtime_error("Primary raw must be set before adding processed images.");
	}
	if (!spec.image.data) {
		throw std::runtime_error("Processed image data is null.");
	}
	if (spec.image.sampleBitShift != 0 && spec.image.sampleType != HRDngCPixelTypeUInt16) {
		throw std::runtime_error("Processed image sample shift is only valid for UInt16 data.");
	}
	ProcessedImageSpec copy = spec;
	copy.image.planes = (spec.layout == HRDngCPixelLayoutRGB) ? 3 : 1;
	processedImages_.push_back(std::move(copy));
}

void DngEncoder::addBracketImage(const BracketImageSpec &spec) {
	if (!primaryRaw_.data || primaryRaw_.width == 0 || primaryRaw_.height == 0) {
		if (containerType_ != HRDngCContainerTypeBracket) {
			throw std::runtime_error("Primary raw must be set before adding bracketed frames.");
		}
		if (spec.image.width == 0 || spec.image.height == 0 || spec.image.rowStrideSamples == 0) {
			throw std::runtime_error("First bracket frame must include width/height/rowStrideSamples.");
		}
		if (!spec.cfaPattern.empty()) {
			cfaPattern_ = spec.cfaPattern;
		}
		primaryRaw_ = spec.image;
		primaryRawDataLength_ = spec.dataLengthBytes;
		primaryFromBracket_ = true;
		primaryFromBracketMD_ = spec.metadata;
	}
	if (!spec.image.data) {
		throw std::runtime_error("Bracketed frame data is null.");
	}
	if (spec.image.sampleType != HRDngCPixelTypeUInt16 || spec.image.planes != 1) {
		throw std::runtime_error("Bracketed frames must be UInt16 and single-plane.");
	}
	if (spec.image.sampleBitShift != 0 && spec.image.sampleType != HRDngCPixelTypeUInt16) {
		throw std::runtime_error("Bracketed frame sample shift is only valid for UInt16 data.");
	}
	ImageView view = spec.image;
	if (view.width == 0 || view.height == 0 || view.rowStrideSamples == 0) {
		view.width = primaryRaw_.width;
		view.height = primaryRaw_.height;
		view.rowStrideSamples = primaryRaw_.rowStrideSamples;
		view.planes = primaryRaw_.planes;
		view.sampleType = primaryRaw_.sampleType;
		view.sampleBitShift = primaryRaw_.sampleBitShift;
	}
	if (view.width != primaryRaw_.width ||
		view.height != primaryRaw_.height ||
		view.rowStrideSamples != primaryRaw_.rowStrideSamples ||
		view.planes != primaryRaw_.planes ||
		view.sampleType != primaryRaw_.sampleType ||
		view.sampleBitShift != primaryRaw_.sampleBitShift) {
		std::ostringstream oss;
		oss << "Bracketed frame image must match primary raw geometry. "
			<< "primary(w=" << primaryRaw_.width
			<< ", h=" << primaryRaw_.height
			<< ", stride=" << primaryRaw_.rowStrideSamples
			<< ", planes=" << primaryRaw_.planes
			<< ", sampleType=" << (int)primaryRaw_.sampleType
			<< ", shift=" << primaryRaw_.sampleBitShift
			<< ") vs bracket(w=" << view.width
			<< ", h=" << view.height
			<< ", stride=" << view.rowStrideSamples
			<< ", planes=" << view.planes
			<< ", sampleType=" << (int)view.sampleType
			<< ", shift=" << view.sampleBitShift
			<< ").";
		throw std::runtime_error(oss.str());
	}
	BracketedFrame frame;
	frame.image = view;
	frame.metadata = spec.metadata;
	bracketedFrames_.push_back(std::move(frame));
}

void DngEncoder::setRenderedPreview(const ImageView &preview, bool compress) {
	preview_ = preview;
	hasPreview_ = (preview.data != nullptr && preview.width > 0 && preview.height > 0);
	previewCompress_ = compress;
	previewIsInterleavedRGBA8_ = false;
}

void DngEncoder::setRenderedPreviewRGBA8(const ImageView &preview, bool compress) {
	preview_ = preview;
	hasPreview_ = (preview.data != nullptr && preview.width > 0 && preview.height > 0);
	previewCompress_ = compress;
	previewIsInterleavedRGBA8_ = true;
}

void DngEncoder::setRenderedPreviewJpegQuality(int quality) {
	if (quality < 1) quality = 1;
	if (quality > 100) quality = 100;
	previewJpegQuality_ = quality;
}

void DngEncoder::clearRenderedPreview() {
	preview_ = ImageView{};
	hasPreview_ = false;
	previewCompress_ = false;
	previewIsInterleavedRGBA8_ = false;
}

void DngEncoder::encodeToFile(const std::string& outputPath, const Options& opt) {
	lastErrorContext_.clear();
	HRDngCContainerType resolvedContainer = resolveContainerType_(containerType_, bracketedFrames_, processedImages_);
	bool previewAsMainIFD = opt.writeRenderedPreview && hasPreview_;
	if (primaryFromBracket_) {
		if (bracketedFrames_.empty()) {
			throw std::runtime_error("Bracket container requires at least one bracketed frame.");
		}
		BracketedFrame primary = bracketedFrames_.front();
		primaryRaw_ = primary.image;
		primaryRawDataLength_ = 0;

		const MetadataDict *tiff = nullptr;
		const MetadataDict *exif = nullptr;
		const MetadataDict *gps = nullptr;
		const MetadataDict *dng = nullptr;
		splitFrameMetadata_(primaryFromBracketMD_, tiff, exif, gps, dng);
		setPrimaryMetadata_(tiff, exif, gps, dng,
							tiffMD_, exifMD_, gpsMD_, dngMD_,
							hasTiffMD_, hasExifMD_, hasGpsMD_, hasDngMD_);
	}

	lastErrorContext_ = "validate inputs";
	validateInputs_(primaryRaw_, processedImages_, bracketedFrames_);
	validateContainerConfig_(resolvedContainer, bracketedFrames_, processedImages_);

	ImageView primaryView = primaryRaw_;
	std::vector<BracketedFrame> bracketFrames = bracketedFrames_;
	if (primaryFromBracket_ && !previewAsMainIFD && !bracketFrames.empty()) {
		bracketFrames.erase(bracketFrames.begin());
	}
	if (opt.logRawChecksum) {
		size_t bytesPerSample = 2;
		size_t byteCount = (size_t)primaryView.rowStrideSamples * (size_t)primaryView.height *
						   (size_t)primaryView.planes * bytesPerSample;
		uint64 hash = fnv1a64_(primaryView.data, byteCount);
		double mean = meanSampleUInt16_(primaryView);
		std::fprintf(stderr, "[HRDngEncoder] raw checksum primary=0x%016" PRIx64 " mean=%.3f\n", hash, mean);
		for (size_t i = 0; i < bracketFrames.size(); ++i) {
			const ImageView &bv = bracketFrames[i].image;
			size_t bCount = (size_t)bv.rowStrideSamples * (size_t)bv.height * (size_t)bv.planes * bytesPerSample;
			uint64 bHash = fnv1a64_(bv.data, bCount);
			double bMean = meanSampleUInt16_(bv);
			std::fprintf(stderr, "[HRDngEncoder] raw checksum bracket[%zu]=0x%016" PRIx64 " mean=%.3f\n", i, bHash, bMean);
		}
	}

	HRDngHost host;
	uint32 saveVersion = opt.maxBackwardVersion;
	if (saveVersion == 0) {
		saveVersion = dngVersion_1_4_0_0;
	}
	if (hasDngMD_ &&
		(findValue_(dngMD_, "GainMap") != nullptr ||
		 findValue_(dngMD_, "GainMaps") != nullptr) &&
		saveVersion < dngVersion_1_3_0_0) {
		saveVersion = dngVersion_1_3_0_0;
	}
	if ((opt.rawCompression == HRDngCCompressionJXLLossless ||
		 opt.rawCompression == HRDngCCompressionJXLLossy) &&
		saveVersion < dngVersion_1_7_0_0) {
		saveVersion = dngVersion_1_7_0_0;
	}
	if (opt.rawCompression == HRDngCCompressionJXLLossy &&
		saveVersion < dngVersion_1_7_1_0) {
		saveVersion = dngVersion_1_7_1_0;
	}
	host.SetSaveDNGVersion(saveVersion);
	if (opt.rawCompression == HRDngCCompressionJXLLossless) {
		if (!host.SetLosslessJXL(true)) {
			throw std::runtime_error("JXL lossless requested but not supported by this DNG SDK build.");
		}
	} else if (opt.rawCompression == HRDngCCompressionJXLLossy) {
		if (!host.SetLossyMosaicJXL(true)) {
			throw std::runtime_error("JXL lossy requested but not supported by this DNG SDK build.");
		}
	}
	if (opt.validateJxlRuntime &&
		(opt.rawCompression == HRDngCCompressionJXLLossless ||
		 opt.rawCompression == HRDngCCompressionJXLLossy)) {
		validateJxlRuntime_();
	}

	lastErrorContext_ = "create negative";
	std::unique_ptr<dng_negative> negative(host.Make_dng_negative());
	HRDngNegative *hrNegative = static_cast<HRDngNegative *>(negative.get());
	applyIdentity_(*negative, opt);
	applyBayerPattern_(*negative, cfaPattern_);
	if (hrNegative) {
		hrNegative->EnsureMosaicInfo();
	}

	lastErrorContext_ = "create Stage1 image";
	AutoPtr<dng_image> stage1(makeDngImageFromView_(host, primaryView));
	bool jxlStage1Supported = SupportsJXLPixel_(*stage1);
	negative->SetStage1Image(stage1);

	dng_ifd primaryIFD;
	configurePrimaryRawIFD_(primaryIFD, primaryView, cfaPattern_, opt);
	applyExifCfaFromIFD_(*negative, primaryIFD);
	if (hrNegative) {
		hrNegative->SetMosaicFromIFD(primaryIFD);
	}
	if (opt.validateBeforeWrite) {
		std::string ifdCfa = cfaPatternFromIFD_(primaryIFD);
		std::string negCfa = cfaPatternFromNegative_(*negative);
		std::fprintf(stderr, "[HRDngEncoder] CFA input='%s' ifd='%s' neg='%s'\n",
					 cfaPattern_.c_str(), ifdCfa.c_str(), negCfa.c_str());
	}
	setActiveAreaFallback_(*negative, primaryIFD, primaryView);

	if (hasTiffMD_) applyTIFFMetadata_(*negative, primaryIFD, tiffMD_);
	if (hasExifMD_) applyEXIFMetadata_(*negative, exifMD_);
	{
		dng_exif *exif = negative->GetExif();
		if (!exif) {
			negative->ResetExif(new dng_exif());
			exif = negative->GetExif();
		}
		if (exif) {
			if (exif->fPixelXDimension == 0 && primaryView.width > 0) {
				exif->fPixelXDimension = primaryView.width;
			}
			if (exif->fPixelYDimension == 0 && primaryView.height > 0) {
				exif->fPixelYDimension = primaryView.height;
			}
		}
	}
	if (hasGpsMD_) applyGPSMetadata_(*negative, gpsMD_);
	if (hasDngMD_) applyDNGMetadata_(negative.get(), primaryIFD, dngMD_);
	ensureMinimalColorProfile_(*negative);
	ExtraDngTagsData extraTags;
	MetadataDict primaryMetadataRoot;
	if (hasTiffMD_) primaryMetadataRoot["{TIFF}"] = MetadataValue::MakeDict(tiffMD_);
	if (hasExifMD_) primaryMetadataRoot["{Exif}"] = MetadataValue::MakeDict(exifMD_);
	if (hasGpsMD_) primaryMetadataRoot["{GPS}"] = MetadataValue::MakeDict(gpsMD_);
	if (hasDngMD_) primaryMetadataRoot["{DNG}"] = MetadataValue::MakeDict(dngMD_);
	if (hasDngMD_) {
		fillExtraDngTagsData_(dngMD_, extraTags);
		if (hasFixVignetteRadial_(dngMD_) &&
			!extraTags.hasOpcodeList3 &&
			findValue_(dngMD_, "OpcodeList3") == nullptr) {
			throw std::runtime_error("FixVignetteRadial provided but could not be encoded into OpcodeList3.");
		}
		if (opt.validateBeforeWrite && extraTags.hasOpcodeList3) {
			std::fprintf(stderr,
						 "[HRDngEncoder] OpcodeList3 present (%u bytes)%s\n",
						 (uint32)extraTags.opcodeList3.size(),
						 hasFixVignetteRadial_(dngMD_) ? " [from FixVignetteRadial or provided bytes]" : "");
		}
	}
	if (hasTiffMD_) {
		fillExtraTiffTagsData_(tiffMD_, extraTags);
	}

	negative->SynchronizeMetadata();
	// Re-apply CFA pattern after metadata sync to ensure mosaic info is populated for WriteDNG.
	applyBayerPattern_(*negative, cfaPattern_);
	if (hrNegative) {
		hrNegative->EnsureMosaicInfo();
		hrNegative->SetMosaicFromIFD(primaryIFD);
	}
	if (opt.validateBeforeWrite) {
		std::string negCfa = cfaPatternFromNegative_(*negative);
		std::fprintf(stderr, "[HRDngEncoder] CFA neg after sync='%s'\n", negCfa.c_str());
	}

	lastErrorContext_ = "open output stream";
	dng_file_stream out(outputPath.c_str(), true);
	dng_image_writer writer;

	if (opt.validateBeforeWrite) {
		size_t primaryDataLength = primaryRawDataLength_;
		if (primaryView.data != primaryRaw_.data) {
			primaryDataLength = (size_t)primaryView.rowStrideSamples *
								(size_t)primaryView.height *
								(size_t)primaryView.planes * sizeof(uint16);
		}
		validateBeforeWrite_(*negative,
							 primaryIFD,
							 hasPrimaryRaw_(primaryView),
							 cfaPattern_,
							 primaryDataLength,
							 primaryView.rowStrideSamples,
							 primaryView.height,
							 primaryView.planes,
							 opt.rawCompression,
							 jxlStage1Supported);
	}
	bool forceUncompressed = (opt.rawCompression == HRDngCCompressionUncompressed);
	bool needsSubIFDPath = true;
	if (opt.rawCompression == HRDngCCompressionJXLLossy && !needsSubIFDPath) {
		if (!negative->NeedLossyCompressMosaicJXL(host)) {
			throw std::runtime_error("NeedLossyCompressMosaicJXL returned false; SDK will not apply lossy JXL to mosaic.");
		}
		negative->LossyCompressMosaicJXL(host, writer);
		if (opt.validateBeforeWrite && negative->RawLossyCompressedImage() == nullptr) {
			throw std::runtime_error("JXL lossy compression did not produce RawLossyCompressedImage.");
		}
		if (opt.validateBeforeWrite && negative->RawLossyCompressedImage()) {
			const dng_lossy_compressed_image *lossy = negative->RawLossyCompressedImage();
			std::fprintf(stderr, "[HRDngEncoder] JXL distance=%.3f effort=%d decodeSpeed=%d\n",
						 lossy->JXLDistance(),
						 lossy->JXLEffort(),
						 lossy->JXLDecodeSpeed());
		}
	} else if (opt.rawCompression == HRDngCCompressionJXLLossless && !needsSubIFDPath) {
		negative->LosslessCompressJXL(host, writer, false);
	}
	if (needsSubIFDPath) {
		lastErrorContext_ = "write DNG with SubIFDs";
		try {
		writeDngWithSubIFDs_(host,
							 out,
							 *negative,
							 primaryIFD,
							 primaryView,
							 cfaPattern_,
							 bracketFrames,
							 processedImages_,
							 resolvedContainer,
							 containerVersion_,
							 captureVariation_,
							 opt,
							 extraTags,
							 auxiliaryInfoData_,
							 primaryMetadataRoot,
							 saveVersion,
							 forceUncompressed,
							 opt.writeRenderedPreview && hasPreview_,
							 preview_,
							 previewIsInterleavedRGBA8_,
							 previewCompress_,
							 previewJpegQuality_,
							 previewAsMainIFD,
							 &lastErrorContext_);
		} catch (const dng_exception &e) {
			std::ostringstream oss;
			oss << "DNG SDK exception (code=" << e.ErrorCode()
				<< ", stage=" << lastErrorContext_ << ")";
			throw std::runtime_error(oss.str());
		}
		out.Flush();
		clearRenderedPreview();
		return;
	}
}
