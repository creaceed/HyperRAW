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
	
	
	public struct EncoderOptions: Sendable {
		public var rawCompression: HyperRaw.Compression
		public var processedCompression: HyperRaw.Compression
		public var writeRenderedPreview: Bool
		public var rawUsesTiles: Bool
		public var rawTileWidth: Int
		public var rawTileHeight: Int
		public var validateBeforeWrite: Bool
		public var validateJxlRuntime: Bool
		public var logRawChecksum: Bool
		public var make: String
		public var model: String
		public var software: String
		
		public init(rawCompression: HyperRaw.Compression = .legacyLosslessJPEG,
					processedCompression: HyperRaw.Compression = .deflate,
					writeRenderedPreview: Bool = true,
					rawUsesTiles: Bool = true,
					rawTileWidth: Int = 512,
					rawTileHeight: Int = 512,
					validateBeforeWrite: Bool = false,
					validateJxlRuntime: Bool = false,
					logRawChecksum: Bool = false,
					make: String = "",
					model: String = "",
					software: String = "") {
			self.rawCompression = rawCompression
			self.processedCompression = processedCompression
			self.writeRenderedPreview = writeRenderedPreview
			self.rawUsesTiles = rawUsesTiles
			self.rawTileWidth = rawTileWidth
			self.rawTileHeight = rawTileHeight
			self.validateBeforeWrite = validateBeforeWrite
			self.validateJxlRuntime = validateJxlRuntime
			self.logRawChecksum = logRawChecksum
			self.make = make
			self.model = model
			self.software = software
		}
	}
	
	
	public final class Encoder {
		public let containerType: HyperRaw.ContainerType
		public let containerVersion: Int
		public let captureVariation: HyperRaw.CaptureVariation
		
		private let encoder: HRDngCEncoderRef
		private var primarySet = false
		private var firstBracket: RawImage?
		private var bracketCount = 0
		private var processedImages: [HyperRaw.ImageType] = []
		private var previewConfig: (image: CGImage, compress: Bool, jpegQuality: Int)?
		private var auxiliaryInfo: [HRDngAuxiliaryInfoKey: Any]?
		private var identityMetadata: [String: Any] = [:]
		
		private init(containerType: HyperRaw.ContainerType = .none,
					 containerVersion: Int = 0,
					 captureVariation: HyperRaw.CaptureVariation = .none) throws {
			self.containerType = containerType
			self.containerVersion = containerVersion
			self.captureVariation = captureVariation
			let cVersion = try uint32Value(containerVersion, name: "containerVersion")
			guard let encoder = HRDngCEncoderCreate(containerType, cVersion) else {
				throw HRDngSwiftEncoderError.encoder("Could not create DNG encoder.")
			}
			self.encoder = encoder
			if captureVariation != .none && !HRDngCEncoderSetCaptureVariation(encoder, captureVariation) {
				throw self.encoderError()
			}
		}
		
		deinit {
			HRDngCEncoderDestroy(encoder)
		}
		
		/// Convenience one-shot wrapper for borrowed buffers. Any buffer registered
		/// by `body` must remain valid until this method returns.
		public static func encode(to url: URL,
								  containerType: HyperRaw.ContainerType = .none,
								  containerVersion: Int = 0,
								  captureVariation: HyperRaw.CaptureVariation = .none,
								  options: EncoderOptions = EncoderOptions(),
								  _ body: (Encoder) throws -> Void) throws {
			let encoder = try Encoder(containerType: containerType,
									  containerVersion: containerVersion,
									  captureVariation: captureVariation)
			try body(encoder)
			try encoder.encode(to: url, options: options)
		}
		
		public func setPrimaryImage(_ image: RawImage) throws {
			if containerType == .bracket {
				throw HRDngSwiftEncoderError.invalidConfiguration("setPrimaryImage is not allowed for bracket containers; add bracket images only.")
			}
			if primarySet {
				throw HRDngSwiftEncoderError.invalidConfiguration("Primary image is already set.")
			}
			try validateRawImage(image, name: "Primary image")
			try withMetadataRoot(image.metadata) { metadata in
				try image.cfaPattern.withCString { cfa in
					var cImage = try rawImageC(from: image, cfaPattern: cfa)
					if !HRDngCEncoderSetPrimaryImage(encoder, &cImage, metadata) {
						throw encoderError()
					}
				}
			}
			primarySet = true
			identityMetadata = image.metadata
		}
		
		public func addBracketImage(_ image: RawImage) throws {
			if containerType != .bracket {
				throw HRDngSwiftEncoderError.invalidConfiguration("addBracketImage is only valid for bracket containers.")
			}
			try validateRawImage(image, name: "Bracket image")
			if let firstBracket {
				guard image.width == firstBracket.width,
					  image.height == firstBracket.height,
					  image.rowStrideSamples == firstBracket.rowStrideSamples,
					  image.sampleType == firstBracket.sampleType,
					  image.sampleBitShift == firstBracket.sampleBitShift,
					  image.cfaPattern == firstBracket.cfaPattern else {
					throw HRDngSwiftEncoderError.invalidConfiguration("Bracket image geometry and CFA must match the first bracket image.")
				}
			} else {
				firstBracket = image
				identityMetadata = image.metadata
			}
			try withMetadataRoot(image.metadata) { metadata in
				try image.cfaPattern.withCString { cfa in
					var cImage = try rawImageC(from: image, cfaPattern: cfa)
					if !HRDngCEncoderAddBracketImage(encoder, &cImage, metadata) {
						throw encoderError()
					}
				}
			}
			bracketCount += 1
		}
		
		public func addProcessedImage(_ image: ProcessedImage) throws {
			if containerType == .bracket || containerType == .none {
				throw HRDngSwiftEncoderError.invalidConfiguration("Processed images are only valid for fusion or developed containers.")
			}
			guard primarySet else {
				throw HRDngSwiftEncoderError.invalidConfiguration("Primary image must be set before adding processed images.")
			}
			guard image.width > 0, image.height > 0, image.rowStrideSamples > 0 else {
				throw HRDngSwiftEncoderError.invalidConfiguration("Processed image geometry is invalid.")
			}
			guard image.buffer.baseAddress != nil, image.buffer.count > 0 else {
				throw HRDngSwiftEncoderError.invalidConfiguration("Processed image buffer is empty.")
			}
			if image.sampleBitShift != 0 && image.sampleType != .uint16 {
				throw HRDngSwiftEncoderError.invalidConfiguration("Processed image sampleBitShift is only valid for UInt16 samples.")
			}
			var cImage = try processedImageC(from: image)
			if !HRDngCEncoderAddProcessedImage(encoder, &cImage) {
				throw encoderError()
			}
			processedImages.append(image.type)
		}
		
		public func setRenderedPreview(_ image: CGImage, compress: Bool, jpegQuality: Int) throws {
			previewConfig = (image: image, compress: compress, jpegQuality: min(max(jpegQuality, 1), 100))
		}
		
		public func setAuxiliaryInfo(_ auxiliaryInfo: [HRDngAuxiliaryInfoKey: Any]?) throws {
			if let auxiliaryInfo {
				try validateAuxiliaryInfo(auxiliaryInfo)
			}
			self.auxiliaryInfo = auxiliaryInfo
		}
		
		private func encode(to url: URL, options: EncoderOptions = EncoderOptions()) throws {
			try validateContainerBeforeEncode()
			var resolvedOptions = options
			applyMetadataIdentityFallbacks(to: &resolvedOptions)
			
			if let auxiliaryInfo {
				let data = try serializedAuxiliaryInfo(auxiliaryInfo)
				try withDataBytes(data) { pointer, count in
					if !HRDngCEncoderSetAuxiliaryInfoData(encoder, pointer, count) {
						throw encoderError()
					}
				}
			}
			
			if let previewConfig, resolvedOptions.writeRenderedPreview {
				let image = previewConfig.image
				let preview = try makePreviewData(from: image)
				try withDataBytes(preview.data) { pointer, count in
					if !HRDngCEncoderSetRenderedPreviewRGBA8(encoder,
															 pointer,
															 count,
															 try uint32Value(preview.width, name: "preview width"),
															 try uint32Value(preview.height, name: "preview height"),
															 try uint32Value(preview.rowStrideBytes, name: "preview row stride"),
															 previewConfig.compress,
															 Int32(previewConfig.jpegQuality)) {
						throw encoderError()
					}
					try encodeWithRegisteredImages(to: url, options: resolvedOptions)
				}
				return
			}
			
			try encodeWithRegisteredImages(to: url, options: resolvedOptions)
		}
	}
}


public enum HRDngSwiftEncoderError: Error, LocalizedError {
	case invalidConfiguration(String)
	case unsupportedMetadataValue(String)
	case unsupportedAuxiliaryInfoValue(String)
	case previewConversionFailed
	case encoder(String)

	public var errorDescription: String? {
		switch self {
		case .invalidConfiguration(let message),
			 .unsupportedMetadataValue(let message),
			 .unsupportedAuxiliaryInfoValue(let message),
			 .encoder(let message):
			return message
		case .previewConversionFailed:
			return "Could not convert CGImage preview to RGB pixel data."
		}
	}
}


private struct HRPreviewData {
	var data: Data
	var width: Int
	var height: Int
	var rowStrideBytes: Int
}

private func validateRawImage(_ image: HyperRaw.RawImage, name: String) throws {
	guard image.sampleType == .uint16 else {
		throw HRDngSwiftEncoderError.invalidConfiguration("\(name) must use UInt16 samples; other raw sample types are not supported yet.")
	}
	guard image.width > 0, image.height > 0, image.rowStrideSamples > 0 else {
		throw HRDngSwiftEncoderError.invalidConfiguration("\(name) geometry is invalid.")
	}
	guard image.buffer.baseAddress != nil, image.buffer.count > 0 else {
		throw HRDngSwiftEncoderError.invalidConfiguration("\(name) buffer is empty.")
	}
}

private func withDataBytes<T>(_ data: Data, _ body: (UnsafeRawPointer?, Int) throws -> T) throws -> T {
	try data.withUnsafeBytes { rawBuffer in
		try body(rawBuffer.baseAddress, rawBuffer.count)
	}
}

private func rawImageC(from image: HyperRaw.RawImage, cfaPattern: UnsafePointer<CChar>) throws -> HRDngCRawImage {
	var cImage = HRDngCRawImage()
	cImage.data = image.buffer.baseAddress
	cImage.size = image.buffer.count
	cImage.width = try uint32Value(image.width, name: "image width")
	cImage.height = try uint32Value(image.height, name: "image height")
	cImage.rowStrideSamples = try uint32Value(image.rowStrideSamples, name: "image row stride")
	cImage.sampleType = image.sampleType
	cImage.sampleBitShift = try int32Value(image.sampleBitShift, name: "sampleBitShift")
	cImage.cfaPattern = cfaPattern
	return cImage
}

private func processedImageC(from image: HyperRaw.ProcessedImage) throws -> HRDngCProcessedImage {
	var cImage = HRDngCProcessedImage()
	cImage.data = image.buffer.baseAddress
	cImage.size = image.buffer.count
	cImage.width = try uint32Value(image.width, name: "processed image width")
	cImage.height = try uint32Value(image.height, name: "processed image height")
	cImage.rowStrideSamples = try uint32Value(image.rowStrideSamples, name: "processed image row stride")
	cImage.sampleType = image.sampleType
	cImage.sampleBitShift = try int32Value(image.sampleBitShift, name: "sampleBitShift")
	cImage.layout = image.layout
	cImage.type = image.type
	cImage.subtype = image.subtype
	return cImage
}

private func uint32Value(_ value: Int, name: String) throws -> UInt32 {
	guard let result = UInt32(exactly: value) else {
		throw HRDngSwiftEncoderError.invalidConfiguration("\(name) is outside UInt32 range.")
	}
	return result
}

private func int32Value(_ value: Int, name: String) throws -> Int32 {
	guard let result = Int32(exactly: value) else {
		throw HRDngSwiftEncoderError.invalidConfiguration("\(name) is outside Int32 range.")
	}
	return result
}

private func makeMetadataValue(from object: Any, in context: HRDngCMetadataContextRef) throws -> HRDngCMetadataRef {
	if let number = object as? NSNumber {
		guard let value = HRDngCMetadataCreateNumber(context, number.doubleValue) else {
			throw HRDngSwiftEncoderError.unsupportedMetadataValue("Could not create metadata number.")
		}
		return value
	}
	if let string = object as? String {
		return try string.withCString {
			guard let value = HRDngCMetadataCreateString(context, $0) else {
				throw HRDngSwiftEncoderError.unsupportedMetadataValue("Could not create metadata string.")
			}
			return value
		}
	}
	if let data = object as? Data {
		return try withDataBytes(data) { pointer, count in
			guard let value = HRDngCMetadataCreateData(context, pointer, count) else {
				throw HRDngSwiftEncoderError.unsupportedMetadataValue("Could not create metadata data.")
			}
			return value
		}
	}
	if let array = object as? [Any] {
		guard let value = HRDngCMetadataCreateArray(context) else {
			throw HRDngSwiftEncoderError.unsupportedMetadataValue("Could not create metadata array.")
		}
		for item in array {
			let child = try makeMetadataValue(from: item, in: context)
			if !HRDngCMetadataArrayAppend(value, child) {
				throw HRDngSwiftEncoderError.unsupportedMetadataValue("Could not append metadata array value.")
			}
		}
		return value
	}
	if let dictionary = object as? [String: Any] {
		guard let value = HRDngCMetadataCreateDict(context) else {
			throw HRDngSwiftEncoderError.unsupportedMetadataValue("Could not create metadata dictionary.")
		}
		for (key, item) in dictionary {
			let child = try makeMetadataValue(from: item, in: context)
			let ok = key.withCString { HRDngCMetadataDictSet(value, $0, child) }
			if !ok {
				throw HRDngSwiftEncoderError.unsupportedMetadataValue("Could not set metadata dictionary value.")
			}
		}
		return value
	}
	throw HRDngSwiftEncoderError.unsupportedMetadataValue("Unsupported metadata value type: \(type(of: object)).")
}

private func withMetadataRoot<T>(_ metadata: [String: Any], _ body: (HRDngCMetadataRef) throws -> T) throws -> T {
	guard let context = HRDngCMetadataContextCreate() else {
		throw HRDngSwiftEncoderError.unsupportedMetadataValue("Could not create metadata context.")
	}
	defer { HRDngCMetadataContextDestroy(context) }
	let root = try makeMetadataValue(from: metadata, in: context)
	return try body(root)
}

private extension HyperRaw.Encoder {
	func encoderError() -> HRDngSwiftEncoderError {
		let count = HRDngCEncoderCopyLastError(encoder, nil, 0)
		var buffer = [CChar](repeating: 0, count: count + 1)
		HRDngCEncoderCopyLastError(encoder, &buffer, buffer.count)
		let bytes = buffer.prefix { $0 != 0 }.map { UInt8(bitPattern: $0) }
		let message = String(decoding: bytes, as: UTF8.self)
		return .encoder(message.isEmpty ? "DNG encoder failed." : message)
	}

	func validateContainerBeforeEncode() throws {
		switch containerType {
		case .none:
			guard primarySet else {
				throw HRDngSwiftEncoderError.invalidConfiguration("None container requires a primary image.")
			}
			guard bracketCount == 0, processedImages.isEmpty else {
				throw HRDngSwiftEncoderError.invalidConfiguration("None container cannot contain bracket or processed images.")
			}
		case .bracket:
			guard !primarySet else {
				throw HRDngSwiftEncoderError.invalidConfiguration("Bracket container must not use setPrimaryImage; first bracket is the reference RAW frame.")
			}
			guard bracketCount > 0 else {
				throw HRDngSwiftEncoderError.invalidConfiguration("Bracket container requires at least one bracket image.")
			}
		case .fusion:
			guard primarySet else {
				throw HRDngSwiftEncoderError.invalidConfiguration("Fusion container requires a primary image.")
			}
			guard processedImages.count == 1, processedImages.first == .accumulation else {
				throw HRDngSwiftEncoderError.invalidConfiguration("Fusion container requires exactly one accumulation processed image.")
			}
		case .developed:
			guard primarySet else {
				throw HRDngSwiftEncoderError.invalidConfiguration("Developed container requires a primary image.")
			}
			guard processedImages.contains(.developed) else {
				throw HRDngSwiftEncoderError.invalidConfiguration("Developed container requires at least one developed processed image.")
			}
		@unknown default:
			fatalError()
		}
		if let count = auxiliaryInfo?[.capturedPhotoCount] as? NSNumber, containerType == .bracket {
			guard count.uintValue == UInt(bracketCount) else {
				throw HRDngSwiftEncoderError.invalidConfiguration("capturedPhotoCount must match the bracket image count.")
			}
		}
	}

	func applyMetadataIdentityFallbacks(to options: inout HyperRaw.EncoderOptions) {
		guard let tiff = identityMetadata["{TIFF}"] as? [String: Any] else {
			return
		}
		if options.make.isEmpty, let make = tiff["Make"] as? String {
			options.make = make
		}
		if options.model.isEmpty, let model = tiff["Model"] as? String {
			options.model = model
		}
		if options.software.isEmpty, let software = tiff["Software"] as? String {
			options.software = software
		}
	}

	func encodeWithRegisteredImages(to url: URL, options: HyperRaw.EncoderOptions) throws {
		try url.path.withCString { path in
			try options.make.withCString { make in
				try options.model.withCString { model in
					try options.software.withCString { software in
						var cOptions = HRDngCEncoderOptions()
						cOptions.rawCompression = options.rawCompression
						cOptions.processedCompression = options.processedCompression
						cOptions.writeRenderedPreview = options.writeRenderedPreview
						cOptions.rawUsesTiles = options.rawUsesTiles
						cOptions.rawTileWidth = try uint32Value(options.rawTileWidth, name: "rawTileWidth")
						cOptions.rawTileHeight = try uint32Value(options.rawTileHeight, name: "rawTileHeight")
						cOptions.validateBeforeWrite = options.validateBeforeWrite
						cOptions.validateJxlRuntime = options.validateJxlRuntime
						cOptions.logRawChecksum = options.logRawChecksum
						cOptions.make = make
						cOptions.model = model
						cOptions.software = software
						if !HRDngCEncoderEncodeToFile(encoder, path, &cOptions) {
							throw encoderError()
						}
					}
				}
			}
		}
	}
}

private func makePreviewData(from image: CGImage) throws -> HRPreviewData {
	let width = image.width
	let height = image.height
	guard width > 0, height > 0 else {
		throw HRDngSwiftEncoderError.previewConversionFailed
	}

	let bytesPerRow = width * 4
	var rgba = Data(count: bytesPerRow * height)
	let ok = rgba.withUnsafeMutableBytes { rawBuffer -> Bool in
		guard let base = rawBuffer.baseAddress,
			  let colorSpace = CGColorSpace(name: CGColorSpace.sRGB),
			  let context = CGContext(data: base,
									  width: width,
									  height: height,
									  bitsPerComponent: 8,
									  bytesPerRow: bytesPerRow,
									  space: colorSpace,
									  bitmapInfo: CGImageAlphaInfo.premultipliedLast.rawValue | CGBitmapInfo.byteOrder32Big.rawValue) else {
			return false
		}
		context.draw(image, in: CGRect(x: 0, y: 0, width: width, height: height))
		return true
	}
	guard ok else {
		throw HRDngSwiftEncoderError.previewConversionFailed
	}

	return HRPreviewData(data: rgba, width: width, height: height, rowStrideBytes: bytesPerRow)
}

private func validateAuxiliaryInfo(_ auxiliaryInfo: [HRDngAuxiliaryInfoKey: Any]) throws {
	for (key, value) in auxiliaryInfo {
		if key == .capturedPhotoCount {
			guard let number = value as? NSNumber, number.uintValue > 0 else {
				throw HRDngSwiftEncoderError.unsupportedAuxiliaryInfoValue("capturedPhotoCount expects a positive integer.")
			}
		}
		try validatePropertyListValue(value)
	}
}

private func validatePropertyListValue(_ value: Any) throws {
	if value is String || value is NSNumber || value is Data || value is Date {
		return
	}
	if let array = value as? [Any] {
		for item in array {
			try validatePropertyListValue(item)
		}
		return
	}
	if let dictionary = value as? [String: Any] {
		for (_, item) in dictionary {
			try validatePropertyListValue(item)
		}
		return
	}
	throw HRDngSwiftEncoderError.unsupportedAuxiliaryInfoValue("Unsupported auxiliary info value type: \(type(of: value)).")
}

private func serializedAuxiliaryInfo(_ auxiliaryInfo: [HRDngAuxiliaryInfoKey: Any]) throws -> Data {
	var plist: [String: Any] = [:]
	for (key, value) in auxiliaryInfo {
		plist[key.rawValue] = value
	}
	return try PropertyListSerialization.data(fromPropertyList: plist, format: .binary, options: 0)
}
