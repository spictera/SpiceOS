include(CheckCXXSourceCompiles)

file(READ "${CMAKE_CURRENT_LIST_DIR}/SpiceOSThreadsProbe.cpp" _spiceos_threads_source)
check_cxx_source_compiles("#include <spiceos/exec_pthread.h>\n${_spiceos_threads_source}" SPICEOS_HAVE_EXEC_PTHREAD)
unset(_spiceos_threads_source)
if (NOT SPICEOS_HAVE_EXEC_PTHREAD)
    message(FATAL_ERROR "The SPICEOS Exec pthread adapter failed the target link check")
endif ()

if (NOT TARGET Threads::Threads)
    add_library(Threads::Threads INTERFACE IMPORTED)
    target_compile_options(Threads::Threads INTERFACE "SHELL:-include spiceos/exec_pthread.h")
endif ()
