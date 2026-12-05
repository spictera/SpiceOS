include(CheckCXXSourceCompiles)

file(READ "${CMAKE_CURRENT_LIST_DIR}/SasosThreadsProbe.cpp" _sasos_threads_source)
check_cxx_source_compiles("#include <sasos/exec_pthread.h>\n${_sasos_threads_source}" SASOS_HAVE_EXEC_PTHREAD)
unset(_sasos_threads_source)
if (NOT SASOS_HAVE_EXEC_PTHREAD)
    message(FATAL_ERROR "The SASOS Exec pthread adapter failed the target link check")
endif ()

if (NOT TARGET Threads::Threads)
    add_library(Threads::Threads INTERFACE IMPORTED)
    target_compile_options(Threads::Threads INTERFACE "SHELL:-include sasos/exec_pthread.h")
endif ()
