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

import HyperRawC

public struct HRDngAuxiliaryInfoKey: RawRepresentable, Hashable, Sendable, ExpressibleByStringLiteral {
	public let rawValue: String

	public init(rawValue: String) {
		self.rawValue = rawValue
	}

	public init(stringLiteral value: StringLiteralType) {
		self.rawValue = value
	}

	public static let capturedPhotoCount: Self = "public.capturedPhotoCount"
}

public enum HyperRaw {
	public typealias PixelSampleType = HRDngCPixelType
	public typealias PixelLayout = HRDngCPixelLayout
	public typealias Compression = HRDngCCompression
	public typealias ContainerType = HRDngCContainerType
	public typealias CaptureVariation = HRDngCCaptureVariation
	public typealias ImageType = HRDngCImageType
	public typealias ImageSubtype = HRDngCImageSubtype
	public typealias FrameRole = HRDngCFrameRole
	public typealias ProbeOptions = HRDngCProbeOptions
	public typealias DecodeOptions = HRDngCDecodeOptions

	// inherits from "com.adobe.raw-image"
	public static let utiIdentifier: String = "com.creaceed.hyper-raw"
	
	/// Borrowed mosaiced raw image data.
	/// Encoder inputs must remain valid until `encode(to:options:)` returns.
	/// Decoder outputs are valid only during the decode event handler call.
	public struct RawImage {
		public var buffer: UnsafeRawBufferPointer
		public var width: Int
		public var height: Int
		public var rowStrideSamples: Int
		public var sampleType: HyperRaw.PixelSampleType
		/// Optional bit shift already applied to the supplied buffer.
		/// Only valid for UInt16 encoder inputs. Decoded images report zero.
		/// The encoder reverses it when writing: positive values are right-shifted,
		/// negative values are left-shifted.
		public var sampleBitShift: Int
		public var cfaPattern: String
		public var metadata: [String: Any]

		public init(buffer: UnsafeRawBufferPointer,
					width: Int,
					height: Int,
					rowStrideSamples: Int,
					sampleType: HyperRaw.PixelSampleType = .uint16,
					sampleBitShift: Int = 0,
					cfaPattern: String = "RGGB",
					metadata: [String: Any] = [:]) {
			self.buffer = buffer
			self.width = width
			self.height = height
			self.rowStrideSamples = rowStrideSamples
			self.sampleType = sampleType
			self.sampleBitShift = sampleBitShift
			self.cfaPattern = cfaPattern
			self.metadata = metadata
		}
	}

	/// Borrowed processed image data.
	/// Encoder inputs must remain valid until `encode(to:options:)` returns.
	/// Decoder outputs are valid only during the decode event handler call.
	public struct ProcessedImage {
		public var type: HyperRaw.ImageType
		public var subtype: HyperRaw.ImageSubtype
		public var buffer: UnsafeRawBufferPointer
		public var width: Int
		public var height: Int
		public var rowStrideSamples: Int
		public var sampleType: HyperRaw.PixelSampleType
		/// Optional bit shift already applied to the supplied buffer.
		/// Only valid for UInt16 encoder inputs. Decoded images report zero.
		/// The encoder reverses it when writing: positive values are right-shifted,
		/// negative values are left-shifted.
		public var sampleBitShift: Int
		public var layout: PixelLayout

		public init(type: HyperRaw.ImageType,
					subtype: HyperRaw.ImageSubtype = .none,
					buffer: UnsafeRawBufferPointer,
					width: Int,
					height: Int,
					rowStrideSamples: Int,
					sampleType: HyperRaw.PixelSampleType,
					sampleBitShift: Int = 0,
					layout: PixelLayout) {
			self.type = type
			self.subtype = subtype
			self.buffer = buffer
			self.width = width
			self.height = height
			self.rowStrideSamples = rowStrideSamples
			self.sampleType = sampleType
			self.sampleBitShift = sampleBitShift
			self.layout = layout
		}
	}

}

public extension HyperRaw.ProbeOptions {
	static let `default`: Self = []
}

public extension HyperRaw.DecodeOptions {
	static let `default`: Self = [.emitProbe, .decodeRawFrames, .decodeProcessed]
	static let defaultNoProbe: Self = [.decodeRawFrames, .decodeProcessed]
}
