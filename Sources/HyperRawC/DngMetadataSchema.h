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

// Central list of metadata keys that are intended to round-trip through the
// public metadata dictionaries. Encoder and decoder should evolve this surface
// together.

#define HR_DNG_TIFF_STRING_FIELDS(X) \
	X(tcMake, "Make") \
	X(tcModel, "Model") \
	X(tcSoftware, "Software") \
	X(tcArtist, "Artist") \
	X(tcCopyright, "Copyright") \
	X(tcImageDescription, "ImageDescription") \
	X(tcDateTime, "DateTime")

#define HR_DNG_TIFF_RATIONAL_FIELDS(X) \
	X(tcXResolution, "XResolution") \
	X(tcYResolution, "YResolution")

#define HR_DNG_TIFF_SHORT_FIELDS(X) \
	X(tcOrientation, "Orientation") \
	X(tcResolutionUnit, "ResolutionUnit")

#define HR_DNG_EXIF_RATIONAL_FIELDS(X) \
	X(tcExposureTime, "ExposureTime") \
	X(tcFNumber, "FNumber") \
	X(tcApertureValue, "ApertureValue") \
	X(tcShutterSpeedValue, "ShutterSpeedValue") \
	X(tcBrightnessValue, "BrightnessValue") \
	X(tcMaxApertureValue, "MaxApertureValue") \
	X(tcFocalLength, "FocalLength") \
	X(tcFocalPlaneXResolution, "FocalPlaneXResolution") \
	X(tcFocalPlaneYResolution, "FocalPlaneYResolution") \
	X(tcSubjectDistance, "SubjectDistance") \
	X(tcDigitalZoomRatio, "DigitalZoomRatio") \
	X(tcExposureIndex, "ExposureIndex")

#define HR_DNG_EXIF_SRATIONAL_FIELDS(X) \
	X(tcExposureBiasValue, "ExposureBiasValue")

#define HR_DNG_EXIF_ASCII_FIELDS(X) \
	X(tcDateTimeOriginal, "DateTimeOriginal") \
	X(tcDateTimeDigitized, "DateTimeDigitized") \
	X(tcSubsecTimeOriginal, "SubsecTimeOriginal") \
	X(tcSubsecTimeDigitized, "SubsecTimeDigitized") \
	X(tcOffsetTime, "OffsetTime") \
	X(tcOffsetTimeOriginal, "OffsetTimeOriginal") \
	X(tcOffsetTimeDigitized, "OffsetTimeDigitized") \
	X(tcLensMakeExif, "LensMake") \
	X(tcLensModelExif, "LensModel") \
	X(tcLensSerialNumberExif, "LensSerialNumber") \
	X(tcCameraSerialNumberExif, "BodySerialNumber") \
	X(tcCameraOwnerNameExif, "CameraOwnerName") \
	X(tcUserComment, "UserComment")

#define HR_DNG_EXIF_UNSIGNED_FIELDS(X) \
	X(tcExposureProgram, "ExposureProgram") \
	X(tcMeteringMode, "MeteringMode") \
	X(tcLightSource, "LightSource") \
	X(tcFlash, "Flash") \
	X(tcSensingMethod, "SensingMethod") \
	X(tcWhiteBalance, "WhiteBalance") \
	X(tcSceneCaptureType, "SceneCaptureType") \
	X(tcExposureMode, "ExposureMode") \
	X(tcCustomRendered, "CustomRendered") \
	X(tcGainControl, "GainControl") \
	X(tcContrast, "Contrast") \
	X(tcSaturation, "Saturation") \
	X(tcSharpness, "Sharpness") \
	X(tcSubjectDistanceRange, "SubjectDistRange") \
	X(tcFocalLengthIn35mmFilm, "FocalLenIn35mmFilm") \
	X(tcPixelXDimension, "PixelXDimension") \
	X(tcPixelYDimension, "PixelYDimension") \
	X(tcFocalPlaneResolutionUnit, "FocalPlaneResolutionUnit") \
	X(tcSceneType, "SceneType")

#define HR_DNG_GPS_STRING_FIELDS(X) \
	X(tcGPSLatitudeRef, "LatitudeRef") \
	X(tcGPSLongitudeRef, "LongitudeRef") \
	X(tcGPSDateStamp, "DateStamp") \
	X(tcGPSSatellites, "Satellites") \
	X(tcGPSStatus, "Status") \
	X(tcGPSMeasureMode, "MeasureMode") \
	X(tcGPSSpeedRef, "SpeedRef") \
	X(tcGPSTrackRef, "TrackRef") \
	X(tcGPSImgDirectionRef, "ImgDirectionRef") \
	X(tcGPSMapDatum, "MapDatum")

#define HR_DNG_GPS_RATIONAL_FIELDS(X) \
	X(tcGPSDOP, "DOP") \
	X(tcGPSSpeed, "Speed") \
	X(tcGPSTrack, "Track") \
	X(tcGPSImgDirection, "ImgDirection")

#define HR_DNG_GPS_UNSIGNED_FIELDS(X) \
	X(tcGPSAltitudeRef, "AltitudeRef")
