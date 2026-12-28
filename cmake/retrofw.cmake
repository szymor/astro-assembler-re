# Cross-compiling for RetroFW handhelds (Ingenic JZ4760: MIPS32, little-endian,
# with an FPU) with the RetroFW SDK, which has SDL 1.2 and zlib in its sysroot.
# RETROFW_ROOT: where the SDK is (default /opt/retrofw).
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR mipsel)

if(NOT DEFINED RETROFW_ROOT)
    if(DEFINED ENV{RETROFW_ROOT})
        set(RETROFW_ROOT $ENV{RETROFW_ROOT})
    else()
        set(RETROFW_ROOT /opt/retrofw)
    endif()
endif()
set(ENV{RETROFW_ROOT} ${RETROFW_ROOT})    # for CMake's test projects, which do not get the variable
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES RETROFW_ROOT)

set(CMAKE_C_COMPILER ${RETROFW_ROOT}/bin/mipsel-linux-gcc)

execute_process(COMMAND ${CMAKE_C_COMPILER} --print-sysroot
                OUTPUT_VARIABLE RETROFW_SYSROOT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT RETROFW_SYSROOT)
    message(FATAL_ERROR "No RetroFW SDK in ${RETROFW_ROOT} (set RETROFW_ROOT)")
endif()
set(CMAKE_FIND_ROOT_PATH ${RETROFW_SYSROOT})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
