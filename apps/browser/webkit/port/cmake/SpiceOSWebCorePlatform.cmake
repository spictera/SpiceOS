list(APPEND WebCore_PRIVATE_INCLUDE_DIRECTORIES
    "${WEBCORE_DIR}/platform/network/spiceos"
)

list(APPEND WebCore_PRIVATE_FRAMEWORK_HEADERS
    platform/network/spiceos/AuthenticationChallenge.h
    platform/network/spiceos/CertificateInfo.h
    platform/network/spiceos/ResourceError.h
    platform/network/spiceos/ResourceRequest.h
    platform/network/spiceos/ResourceResponse.h
)

list(APPEND WebCore_SOURCES
    platform/network/spiceos/DNSResolveQueueSpiceOS.cpp
    platform/network/spiceos/ResourceRequest.cpp
    platform/network/spiceos/ResourceResponse.cpp
    platform/network/spiceos/SharedMemorySpiceOS.cpp
    platform/network/spiceos/SpiceOSDNS.c
    platform/spiceos/PlatformScreenSpiceOS.cpp
    platform/spiceos/SpiceOSDisplay.c
    platform/text/Hyphenation.cpp
    platform/text/LocaleICU.cpp
)

set_source_files_properties(
    platform/network/spiceos/SpiceOSDNS.c
    platform/spiceos/SpiceOSDisplay.c
    PROPERTIES
    INCLUDE_DIRECTORIES "${SPICEOS_PROJECT_ROOT}"
    SKIP_PRECOMPILE_HEADERS ON
)

include(platform/OpenSSL.cmake)
list(APPEND WebCore_LIBRARIES OpenSSL::Crypto)

if (USE_CAIRO)
    find_package(JPEG REQUIRED)
    find_package(WebP REQUIRED COMPONENTS demux)
    include(platform/ImageDecoders.cmake)
    include(platform/Cairo.cmake)
    include(platform/FreeType.cmake)
endif ()
