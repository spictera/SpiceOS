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
    accessibility/spiceos/AccessibilitySpiceOS.cpp
    editing/spiceos/EditingSpiceOS.cpp
    platform/network/spiceos/DNSResolveQueueSpiceOS.cpp
    platform/network/spiceos/ResourceHandleSpiceOS.cpp
    platform/network/spiceos/PublicSuffixStoreSpiceOS.cpp
    platform/network/spiceos/ResourceRequest.cpp
    platform/network/spiceos/ResourceResponse.cpp
    platform/network/spiceos/SharedMemorySpiceOS.cpp
    platform/network/spiceos/SpiceOSDNS.c
    platform/network/spiceos/SpiceOSFetch.c
    platform/network/spiceos/SpiceOSGzip.c
    platform/network/spiceos/SpiceOSHttp.c
    platform/network/spiceos/adler32.c
    platform/network/spiceos/crc32.c
    platform/network/spiceos/tinflate.c
    platform/spiceos/PlatformScreenSpiceOS.cpp
    platform/spiceos/GraphicsLayerSpiceOS.cpp
    platform/spiceos/SpiceOSDisplay.c
    platform/text/Hyphenation.cpp
    platform/text/LocaleICU.cpp
)

set_source_files_properties(
    platform/network/spiceos/SpiceOSDNS.c
    platform/network/spiceos/SpiceOSFetch.c
    platform/network/spiceos/SpiceOSGzip.c
    platform/network/spiceos/SpiceOSHttp.c
    platform/network/spiceos/adler32.c
    platform/network/spiceos/crc32.c
    platform/network/spiceos/tinflate.c
    platform/spiceos/SpiceOSDisplay.c
    PROPERTIES
    INCLUDE_DIRECTORIES "${SPICEOS_PROJECT_ROOT}"
    SKIP_PRECOMPILE_HEADERS ON
)

set(spiceos_quirk_table "${WEBCORE_DIR}/page/QuirkTable.json")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${spiceos_quirk_table}")
file(READ "${spiceos_quirk_table}" SPICEOS_QUIRK_TABLE_JSON)
string(FIND "${SPICEOS_QUIRK_TABLE_JSON}" [=[)SpiceOSQuirks"]=] spiceos_quirk_delimiter)
if (NOT spiceos_quirk_delimiter EQUAL -1)
    message(FATAL_ERROR "QuirkTable.json contains the SpiceOS C++ raw string delimiter")
endif ()
set(spiceos_quirk_source "${WebCore_DERIVED_SOURCES_DIR}/QuirkTableSpiceOS.cpp")
configure_file(page/spiceos/QuirkTableSpiceOS.cpp.in "${spiceos_quirk_source}" @ONLY)
list(APPEND WebCore_SOURCES "${spiceos_quirk_source}")

include(platform/OpenSSL.cmake)
list(APPEND WebCore_LIBRARIES OpenSSL::Crypto)

if (USE_CAIRO)
    find_package(JPEG REQUIRED)
    find_package(WebP REQUIRED COMPONENTS demux)
    include(platform/ImageDecoders.cmake)
    include(platform/Cairo.cmake)
    include(platform/FreeType.cmake)
endif ()
