# WebCore's generators run on the host. Its libraries come from the target sysroot.
find_package(Gperf 3.0.1 QUIET)
find_package(LibXml2 QUIET)
find_package(SQLite3 QUIET)
if (TARGET SQLite::SQLite3 AND NOT TARGET SQLite3::SQLite3)
    add_library(SQLite3::SQLite3 ALIAS SQLite::SQLite3)
endif ()
find_package(ZLIB QUIET)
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
