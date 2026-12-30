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

#ifndef HRSwiftUtils_h
#define HRSwiftUtils_h

//Re-using Apple's if they exist.
#if defined(__APPLE__) && defined(__has_include)
	#if __has_include(<CoreFoundation/CFAvailability.h>)
		#include <CoreFoundation/CFAvailability.h>
	#endif
#endif


#ifndef HR_SWIFT_NAME
	#if defined(CF_SWIFT_NAME)
		#define HR_SWIFT_NAME(_name) CF_SWIFT_NAME(_name)
	#elif defined(NS_SWIFT_NAME)
		#define HR_SWIFT_NAME(_name) NS_SWIFT_NAME(_name)
	#elif defined(__has_attribute)
		#if __has_attribute(swift_name)
			#define HR_SWIFT_NAME(_name) __attribute__((swift_name(#_name)))
		#else
			#define HR_SWIFT_NAME(_name)
		#endif
	#else
		#define HR_SWIFT_NAME(_name)
	#endif
#endif

#ifndef HR_SWIFT_CLOSED_ENUM
	#if defined(CF_ENUM)
		#define HR_SWIFT_CLOSED_ENUM(_type, _name) CF_ENUM(_type, _name)
	#elif defined(NS_ENUM)
		#define HR_SWIFT_CLOSED_ENUM(_type, _name) NS_ENUM(_type, _name)
	#elif defined(__cplusplus)
		#if defined(__has_attribute) && __has_attribute(enum_extensibility)
			#define HR_SWIFT_CLOSED_ENUM(_type, _name) \
				_type _name; \
				enum __attribute__((enum_extensibility(closed))) : _type
		#else
			#define HR_SWIFT_CLOSED_ENUM(_type, _name) \
				_type _name; \
				enum : _type
		#endif
	#elif defined(__has_attribute)
		#if __has_attribute(enum_extensibility)
			#define HR_SWIFT_CLOSED_ENUM(_type, _name) \
				_type _name; \
				enum __attribute__((enum_extensibility(closed))) _name
		#else
			#define HR_SWIFT_CLOSED_ENUM(_type, _name) _type _name; enum
		#endif
	#else
		#define HR_SWIFT_CLOSED_ENUM(_type, _name) _type _name; enum
	#endif
#endif

#ifndef HR_SWIFT_OPTIONS
	#if defined(CF_OPTIONS)
		#define HR_SWIFT_OPTIONS(_type, _name) CF_OPTIONS(_type, _name)
	#elif defined(NS_OPTIONS)
		#define HR_SWIFT_OPTIONS(_type, _name) NS_OPTIONS(_type, _name)
	#elif defined(__cplusplus)
		#define HR_SWIFT_OPTIONS(_type, _name) \
			_type _name; \
			enum : _type
	#else
		#define HR_SWIFT_OPTIONS(_type, _name) _type _name; enum
	#endif
#endif

#endif
