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

import Foundation
import CoreGraphics
import HyperRawC

extension HyperRaw {
	public struct FrameProbeInfo {
		public var role: FrameRole
		public var index: Int
		public var imageType: ImageType
		public var imageSubtype: ImageSubtype
		public var width: Int
		public var height: Int
		public var rowStrideSamples: Int
		public var bitsPerSample: Int
		public var sampleType: PixelSampleType
		public var pixelLayout: PixelLayout
		public var compression: Compression
		public var cfaPattern: String?
		public var metadata: [String: Any]?
		/// Stored strip/tile payload bytes, excluding headers/metadata; zero if unavailable.
		public var encodedByteCount: UInt64 = 0
	}

	public struct ProbeInfo {
		public var hasPreview: Bool
		public var previewWidth: Int
		public var previewHeight: Int
		public var bracketedCount: Int
		public var processedCount: Int
		public var containerType: ContainerType
		public var containerVersion: Int
		public var captureVariation: CaptureVariation
		public var width: Int
		public var height: Int
		public var orientation: Int
		public var sampleType: PixelSampleType
		public var rowStrideSamples: Int
		public var cfaPattern: String?
		public var auxiliaryInfo: [HRDngAuxiliaryInfoKey: Any]
		public var frames: [FrameProbeInfo]

		public init(hasPreview: Bool = false,
					previewWidth: Int = 0,
					previewHeight: Int = 0,
					bracketedCount: Int = 0,
					processedCount: Int = 0,
					containerType: ContainerType = .none,
					containerVersion: Int = 0,
					captureVariation: CaptureVariation = .none,
					width: Int = 0,
					height: Int = 0,
					orientation: Int = 1,
					sampleType: PixelSampleType = .uint16,
					rowStrideSamples: Int = 0,
					cfaPattern: String? = nil,
					auxiliaryInfo: [HRDngAuxiliaryInfoKey: Any] = [:],
					frames: [FrameProbeInfo] = []) {
			self.hasPreview = hasPreview
			self.previewWidth = previewWidth
			self.previewHeight = previewHeight
			self.bracketedCount = bracketedCount
			self.processedCount = processedCount
			self.containerType = containerType
			self.containerVersion = containerVersion
			self.captureVariation = captureVariation
			self.width = width
			self.height = height
			self.orientation = orientation
			self.sampleType = sampleType
			self.rowStrideSamples = rowStrideSamples
			self.cfaPattern = cfaPattern
			self.auxiliaryInfo = auxiliaryInfo
			self.frames = frames
		}
	}

	public enum DecodeEvent {
		case probe(ProbeInfo)
		case primary(RawImage)
		case bracket(index: Int, image: RawImage)
		case processed(index: Int, image: ProcessedImage)
	}

	public final class Decoder {
		public init() {
		}

		public static func probe(url: URL, options: ProbeOptions = .default) throws -> ProbeInfo {
			let data = try Data(contentsOf: url, options: .mappedIfSafe)
			return try probe(data: data, options: options)
		}

		public static func probe(data: Data, options: ProbeOptions = .default) throws -> ProbeInfo {
			try withDecoder { decoder in
				try withMetadataContext { context in
					try data.withUnsafeBytes { bytes in
						var probe = HRDngCProbeInfo()
						guard HRDngCDecoderProbeData(decoder,
													  context,
													  bytes.baseAddress,
													  bytes.count,
													  options,
													  &probe) else {
							throw decoderError(decoder)
						}
						return probeInfo(from: probe)
					}
				}
			}
		}

		public static func copyPreviewImage(from url: URL) throws -> CGImage? {
			let data = try Data(contentsOf: url, options: .mappedIfSafe)
			return try copyPreviewImage(from: data)
		}

		public static func copyPreviewImage(from data: Data) throws -> CGImage? {
			try withDecoder { decoder in
				let box = PreviewCallbackBox()
				let userInfo = Unmanaged.passUnretained(box).toOpaque()
				let ok = data.withUnsafeBytes { bytes in
					HRDngCDecoderDecodePreviewData(decoder,
												   bytes.baseAddress,
												   bytes.count,
												   previewCallback_,
												   userInfo)
				}
				if !ok {
					throw box.error ?? decoderError(decoder)
				}
				return box.image
			}
		}

		public static func decode(url: URL,
								  options: DecodeOptions = .default,
								  _ handler: (DecodeEvent) throws -> Void) throws {
			let data = try Data(contentsOf: url, options: .mappedIfSafe)
			try decode(data: data, options: options, handler)
		}

		public static func decode(data: Data,
								  options: DecodeOptions = .default,
								  _ handler: (DecodeEvent) throws -> Void) throws {
			try withoutActuallyEscaping(handler) { handler in
				try decodeImpl(data: data, options: options, handler: handler)
			}
		}

		private static func decodeImpl(data: Data,
									   options: DecodeOptions,
									   handler: @escaping (DecodeEvent) throws -> Void) throws {
			try withDecoder { decoder in
				try withMetadataContext { context in
					let box = DecodeCallbackBox(handler: handler)
					let userInfo = Unmanaged.passUnretained(box).toOpaque()
					let ok = data.withUnsafeBytes { bytes in
						HRDngCDecoderDecodeData(decoder,
												context,
												bytes.baseAddress,
												bytes.count,
												options,
												decodeEventCallback_,
												userInfo)
					}
					if !ok {
						throw box.error ?? decoderError(decoder)
					}
				}
			}
		}

	}
}

public enum HRDngSwiftDecoderError: Error, LocalizedError {
	case decoder(String)
	case metadata(String)
	case previewConversionFailed

	public var errorDescription: String? {
		switch self {
		case .decoder(let message),
			 .metadata(let message):
			return message
		case .previewConversionFailed:
			return "Could not convert decoded preview to CGImage."
		}
	}
}

private final class PreviewCallbackBox {
	var image: CGImage?
	var error: Error?
}

private final class DecodeCallbackBox {
	let handler: (HyperRaw.DecodeEvent) throws -> Void
	var error: Error?

	init(handler: @escaping (HyperRaw.DecodeEvent) throws -> Void) {
		self.handler = handler
	}
}

private let decodeEventCallback_: HRDngCDecodeEventCallback = { userInfo, event in
	guard let userInfo, let event else { return false }
	let box = Unmanaged<DecodeCallbackBox>.fromOpaque(userInfo).takeUnretainedValue()
	do {
		try box.handler(decodeEvent(from: event.pointee))
		return true
	} catch {
		box.error = error
		return false
	}
}

private let previewCallback_: HRDngCPreviewCallback = { userInfo, image in
	guard let userInfo, let image else { return false }
	do {
		let cgImage = try previewImage(from: image.pointee)
		let box = Unmanaged<PreviewCallbackBox>.fromOpaque(userInfo).takeUnretainedValue()
		box.image = cgImage
		return true
	} catch {
		Unmanaged<PreviewCallbackBox>.fromOpaque(userInfo).takeUnretainedValue().error = error
		return false
	}
}

private func withDecoder<T>(_ body: (HRDngCDecoderRef) throws -> T) throws -> T {
	guard let decoder = HRDngCDecoderCreate() else {
		throw HRDngSwiftDecoderError.decoder("Could not create DNG decoder.")
	}
	defer { HRDngCDecoderDestroy(decoder) }
	return try body(decoder)
}

private func withMetadataContext<T>(_ body: (HRDngCMetadataContextRef) throws -> T) throws -> T {
	guard let context = HRDngCMetadataContextCreate() else {
		throw HRDngSwiftDecoderError.metadata("Could not create metadata context.")
	}
	defer { HRDngCMetadataContextDestroy(context) }
	return try body(context)
}

private func decoderError(_ decoder: HRDngCDecoderRef) -> HRDngSwiftDecoderError {
	let count = HRDngCDecoderCopyLastError(decoder, nil, 0)
	var buffer = [CChar](repeating: 0, count: count + 1)
	HRDngCDecoderCopyLastError(decoder, &buffer, buffer.count)
	let message = String(
		decoding: buffer.prefix { $0 != 0 }.map { UInt8(bitPattern: $0) },
		as: UTF8.self
	)
	return .decoder(message.isEmpty ? "DNG decoder failed." : message)
}

private func probeInfo(from probe: HRDngCProbeInfo) -> HyperRaw.ProbeInfo {
	let cfa = probe.cfaPattern.flatMap { String(cString: $0) }
	let auxiliaryInfo = auxiliaryInfo(from: probe.auxiliaryInfoData, size: probe.auxiliaryInfoSize)
	let frames = frameProbeInfos(from: probe.frames, count: probe.frameCount)
	return HyperRaw.ProbeInfo(hasPreview: probe.hasPreview,
							  previewWidth: Int(probe.previewWidth),
							  previewHeight: Int(probe.previewHeight),
							  bracketedCount: Int(probe.bracketedCount),
							  processedCount: Int(probe.processedCount),
							  containerType: probe.containerType,
							  containerVersion: Int(probe.containerVersion),
							  captureVariation: probe.captureVariation,
							  width: Int(probe.width),
							  height: Int(probe.height),
							  orientation: Int(probe.orientation),
							  sampleType: probe.sampleType,
							  rowStrideSamples: Int(probe.rowStrideSamples),
							  cfaPattern: cfa,
							  auxiliaryInfo: auxiliaryInfo,
							  frames: frames)
}

private func frameProbeInfos(from pointer: UnsafePointer<HRDngCFrameProbeInfo>?,
							 count: Int) -> [HyperRaw.FrameProbeInfo] {
	guard let pointer, count > 0 else {
		return []
	}
	return (0..<count).map { index in
		let frame = pointer[index]
		return HyperRaw.FrameProbeInfo(role: frame.role,
									   index: Int(frame.index),
									   imageType: frame.imageType,
									   imageSubtype: frame.imageSubtype,
									   width: Int(frame.width),
									   height: Int(frame.height),
									   rowStrideSamples: Int(frame.rowStrideSamples),
									   bitsPerSample: Int(frame.bitsPerSample),
									   sampleType: frame.sampleType,
									   pixelLayout: frame.pixelLayout,
									   compression: frame.compression,
									   cfaPattern: frame.cfaPattern.map { String(cString: $0) },
									   metadata: frame.metadata.flatMap { metadataObject(from: $0) as? [String: Any] },
									   encodedByteCount: frame.encodedByteCount)
	}
}

private func decodeEvent(from event: HRDngCDecodeEvent) -> HyperRaw.DecodeEvent {
	switch event.type {
	case .probe:
		if let probe = event.probe {
			return .probe(probeInfo(from: probe.pointee))
		}
		return .probe(HyperRaw.ProbeInfo())
	case .primary:
		return .primary(rawImage(from: event.rawImage, metadata: event.metadata))
	case .bracket:
		return .bracket(index: Int(event.index), image: rawImage(from: event.rawImage, metadata: event.metadata))
	case .processed:
		return .processed(index: Int(event.index), image: processedImage(from: event.processedImage))
	default:
		return .probe(HyperRaw.ProbeInfo())
	}
}

private func rawImage(from image: HRDngCRawImage,
					  metadata: HRDngCMetadataRef?) -> HyperRaw.RawImage {
	HyperRaw.RawImage(buffer: pixelBuffer(data: image.data, size: image.size),
					  width: Int(image.width),
					  height: Int(image.height),
					  rowStrideSamples: Int(image.rowStrideSamples),
					  sampleType: image.sampleType,
					  sampleBitShift: Int(image.sampleBitShift),
					  cfaPattern: image.cfaPattern.map { String(cString: $0) } ?? "",
					  metadata: metadata.flatMap { metadataObject(from: $0) as? [String: Any] } ?? [:])
}

private func processedImage(from image: HRDngCProcessedImage) -> HyperRaw.ProcessedImage {
	HyperRaw.ProcessedImage(type: image.type,
							subtype: image.subtype,
							buffer: pixelBuffer(data: image.data, size: image.size),
							width: Int(image.width),
							height: Int(image.height),
							rowStrideSamples: Int(image.rowStrideSamples),
							sampleType: image.sampleType,
							sampleBitShift: Int(image.sampleBitShift),
							layout: image.layout)
}

private func pixelBuffer(data: UnsafeRawPointer?, size: Int) -> UnsafeRawBufferPointer {
	UnsafeRawBufferPointer(start: data, count: size)
}

private func metadataObject(from value: HRDngCMetadataRef) -> Any {
	switch HRDngCMetadataGetType(value) {
	case .number:
		return bridgedMetadataNumber(HRDngCMetadataGetNumber(value))
	case .string:
		guard let pointer = HRDngCMetadataGetString(value) else { return "" }
		return String(cString: pointer)
	case .data:
		var size = 0
		guard let pointer = HRDngCMetadataGetData(value, &size), size > 0 else { return Data() }
		return Data(bytes: pointer, count: size)
	case .array:
		let count = HRDngCMetadataGetArrayCount(value)
		guard let context = HRDngCMetadataContextCreate() else { return [] }
		defer { HRDngCMetadataContextDestroy(context) }
		return (0..<count).compactMap { index in
			HRDngCMetadataGetArrayValue(context, value, index).map { metadataObject(from: $0) }
		}
	case .dict:
		let count = HRDngCMetadataGetDictCount(value)
		guard let context = HRDngCMetadataContextCreate() else { return [:] as [String: Any] }
		defer { HRDngCMetadataContextDestroy(context) }
		var result: [String: Any] = [:]
		for index in 0..<count {
			guard let keyPointer = HRDngCMetadataGetDictKey(value, index),
				  let child = HRDngCMetadataGetDictValue(context, value, index) else {
				continue
			}
			result[String(cString: keyPointer)] = metadataObject(from: child)
		}
		return result
	default:
		return NSNull()
	}
}

private func bridgedMetadataNumber(_ value: Double) -> NSNumber {
	if value.isFinite,
	   value.rounded(.towardZero) == value,
	   value >= Double(Int64.min),
	   value <= Double(Int64.max) {
		return NSNumber(value: Int64(value))
	}
	return NSNumber(value: value)
}

private func auxiliaryInfo(from pointer: UnsafeRawPointer?, size: Int) -> [HRDngAuxiliaryInfoKey: Any] {
	guard let pointer, size > 0 else { return [:] }
	let data = Data(bytes: pointer, count: size)
	guard let plist = try? PropertyListSerialization.propertyList(from: data, options: [], format: nil),
		  let dict = plist as? [String: Any] else {
		return [:]
	}
	var result: [HRDngAuxiliaryInfoKey: Any] = [:]
	for (key, value) in dict {
		result[HRDngAuxiliaryInfoKey(rawValue: key)] = value
	}
	return result
}

private func previewImage(from image: HRDngCProcessedImage) throws -> CGImage {
	guard image.sampleType == .uint8,
		  image.width > 0,
		  image.height > 0,
		  let data = image.data,
		  image.size > 0 else {
		throw HRDngSwiftDecoderError.previewConversionFailed
	}
	let planes = image.layout == .rgb ? 3 : 1
	let rowBytes = Int(image.rowStrideSamples)
	let copiedData = Data(bytes: data, count: image.size) as CFData
	guard let provider = CGDataProvider(data: copiedData) else {
		throw HRDngSwiftDecoderError.previewConversionFailed
	}
	let colorSpace = planes == 1 ? CGColorSpaceCreateDeviceGray() : CGColorSpaceCreateDeviceRGB()
	let bitmapInfo: CGBitmapInfo = planes == 1 ? CGBitmapInfo(rawValue: CGImageAlphaInfo.none.rawValue) : [.byteOrderDefault]
	guard let cgImage = CGImage(width: Int(image.width),
								height: Int(image.height),
								bitsPerComponent: 8,
								bitsPerPixel: 8 * planes,
								bytesPerRow: rowBytes,
								space: colorSpace,
								bitmapInfo: bitmapInfo,
								provider: provider,
								decode: nil,
								shouldInterpolate: false,
								intent: .defaultIntent) else {
		throw HRDngSwiftDecoderError.previewConversionFailed
	}
	return cgImage
}
