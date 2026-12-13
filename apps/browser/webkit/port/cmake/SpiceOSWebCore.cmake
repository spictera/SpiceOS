# WebCore's generators run on the host. Its libraries come from the target sysroot.
find_package(Gperf 3.0.1 QUIET)
find_package(LibXml2 QUIET)
find_package(SQLite3 QUIET)
if (TARGET SQLite::SQLite3 AND NOT TARGET SQLite3::SQLite3)
    add_library(SQLite3::SQLite3 ALIAS SQLite::SQLite3)
endif ()
find_package(ZLIB QUIET)
set(OPENSSL_USE_STATIC_LIBS TRUE)
find_package(OpenSSL 3.0 REQUIRED COMPONENTS Crypto)
include(CheckCSourceCompiles)
include(CMakePushCheckState)

function(spiceos_check_webcore_library target result source)
    if (TARGET ${target})
        cmake_push_check_state(RESET)
        set(CMAKE_REQUIRED_LIBRARIES ${target})
        check_c_source_compiles("${source}" ${result})
        cmake_pop_check_state()
    endif ()
endfunction ()

spiceos_check_webcore_library(LibXml2::LibXml2 SPICEOS_WEBCORE_LIBXML2_LINK [=[
    #include <libxml/parser.h>
    int main(void) {
        xmlDoc *document = xmlReadMemory("<p/>", 4, "local.xml", 0, XML_PARSE_NONET);
        xmlFreeDoc(document);
        return document == 0;
    }
]=])
spiceos_check_webcore_library(SQLite3::SQLite3 SPICEOS_WEBCORE_SQLITE3_LINK [=[
    #include <sqlite3.h>
    int main(void) {
        sqlite3 *database = 0;
        int result = sqlite3_open(":memory:", &database);
        sqlite3_close(database);
        return result;
    }
]=])
spiceos_check_webcore_library(ZLIB::ZLIB SPICEOS_WEBCORE_ZLIB_LINK [=[
    #include <zlib.h>
    int main(void) {
        unsigned char output[64];
        unsigned long size = sizeof(output);
        return compress(output, &size, (const unsigned char *)"SpiceOS", 7);
    }
]=])
spiceos_check_webcore_library(OpenSSL::Crypto SPICEOS_WEBCORE_OPENSSL_LINK [=[
    #include <openssl/evp.h>
    #include <openssl/rand.h>
    int main(void) {
        unsigned char bytes[32];
        EVP_PKEY *key = EVP_PKEY_Q_keygen(0, 0, "EC", "prime256v1");
        int success = key && RAND_bytes(bytes, sizeof(bytes)) == 1;
        EVP_PKEY_free(key);
        return !success;
    }
]=])
if (NOT SPICEOS_WEBCORE_OPENSSL_LINK)
    message(FATAL_ERROR "SpiceOS WebCore target OpenSSL failed to link")
endif ()
SET_AND_EXPOSE_TO_BUILD(USE_OPENSSL ON)

set(spiceos_webcore_blockers)
if (NOT GPERF_EXECUTABLE)
    list(APPEND spiceos_webcore_blockers "host gperf missing")
endif ()
foreach (dependency LibXml2 SQLite3 ZLIB)
    string(TOUPPER ${dependency} upper_dependency)
    if (NOT TARGET ${dependency}::${dependency})
        list(APPEND spiceos_webcore_blockers "target ${dependency} missing")
    elseif (NOT SPICEOS_WEBCORE_${upper_dependency}_LINK)
        list(APPEND spiceos_webcore_blockers "target ${dependency} failed to link")
    endif ()
endforeach ()
if (spiceos_webcore_blockers)
    list(JOIN spiceos_webcore_blockers ", " spiceos_webcore_blockers)
    message(FATAL_ERROR "SpiceOS WebCore dependencies: ${spiceos_webcore_blockers}")
endif ()

find_package(Cairo QUIET)
find_package(PNG REQUIRED)
find_package(Fontconfig QUIET)
find_package(Freetype QUIET)
find_package(HarfBuzz QUIET COMPONENTS ICU)
find_package(ICU QUIET COMPONENTS uc data)
find_library(SPICEOS_PIXMAN_LIBRARY NAMES pixman-1)
if (TARGET Cairo::Cairo AND TARGET Fontconfig::Fontconfig AND TARGET Freetype::Freetype
    AND TARGET HarfBuzz::HarfBuzz AND TARGET HarfBuzz::ICU AND TARGET ICU::uc AND TARGET ICU::data
    AND SPICEOS_PIXMAN_LIBRARY)
    set_property(TARGET Cairo::Cairo APPEND PROPERTY INTERFACE_LINK_LIBRARIES
        "${SPICEOS_PIXMAN_LIBRARY}" Fontconfig::Fontconfig Freetype::Freetype PNG::PNG ZLIB::ZLIB)
    set_property(TARGET Fontconfig::Fontconfig APPEND PROPERTY INTERFACE_LINK_LIBRARIES
        Freetype::Freetype LibXml2::LibXml2 ZLIB::ZLIB)
    set_property(TARGET HarfBuzz::HarfBuzz APPEND PROPERTY INTERFACE_LINK_LIBRARIES
        Freetype::Freetype ZLIB::ZLIB)
    set_property(TARGET HarfBuzz::ICU APPEND PROPERTY INTERFACE_LINK_LIBRARIES
        HarfBuzz::HarfBuzz ICU::uc ICU::data)
    spiceos_check_webcore_library(Cairo::Cairo SPICEOS_WEBCORE_CAIRO_FONTCONFIG_LINK [=[
        #include <cairo-ft.h>
        int main(void) {
            FcPattern *pattern = FcPatternCreate();
            if (!pattern)
                return 1;
            cairo_font_face_t *face = cairo_ft_font_face_create_for_pattern(pattern);
            cairo_font_face_destroy(face);
            FcPatternDestroy(pattern);
            return 0;
        }
    ]=])
    if (SPICEOS_WEBCORE_CAIRO_FONTCONFIG_LINK)
        find_package(AVIF QUIET)
        find_package(JPEGXL QUIET)
        SET_AND_EXPOSE_TO_BUILD(USE_AVIF ${AVIF_FOUND})
        SET_AND_EXPOSE_TO_BUILD(USE_JPEGXL ${JPEGXL_FOUND})
        SET_AND_EXPOSE_TO_BUILD(USE_CAIRO ON)
        SET_AND_EXPOSE_TO_BUILD(USE_FREETYPE ON)
        SET_AND_EXPOSE_TO_BUILD(USE_HARFBUZZ ON)
    else ()
        message(STATUS "SpiceOS WebCore Cairo Fontconfig interface failed to link")
    endif ()
else ()
    message(STATUS "SpiceOS WebCore Cairo frontend requires target Cairo, Pixman, Fontconfig, FreeType, HarfBuzz and HarfBuzz ICU")
endif ()
