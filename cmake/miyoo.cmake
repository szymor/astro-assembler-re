# Cross-compiling for the Bittboy and other MiyooCFW handhelds (Allwinner
# F1C100s: ARM926EJ-S, ARMv5TE, no FPU) with the MiyooCFW SDK, which has SDL 1.2
# and zlib in its sysroot. MIYOO_ROOT: where the SDK is (default /opt/miyoo).
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR arm)

if(NOT DEFINED MIYOO_ROOT)
    if(DEFINED ENV{MIYOO_ROOT})
        set(MIYOO_ROOT $ENV{MIYOO_ROOT})
    else()
        set(MIYOO_ROOT /opt/miyoo)
    endif()
endif()
set(ENV{MIYOO_ROOT} ${MIYOO_ROOT})    # for CMake's test projects, which do not get the variable
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES MIYOO_ROOT)

set(CMAKE_C_COMPILER ${MIYOO_ROOT}/bin/arm-linux-gcc)
set(CMAKE_C_FLAGS_INIT "-march=armv5te -mtune=arm926ej-s")

execute_process(COMMAND ${CMAKE_C_COMPILER} --print-sysroot
                OUTPUT_VARIABLE MIYOO_SYSROOT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT MIYOO_SYSROOT)
    message(FATAL_ERROR "No MiyooCFW SDK in ${MIYOO_ROOT} (set MIYOO_ROOT)")
endif()
set(CMAKE_FIND_ROOT_PATH ${MIYOO_SYSROOT})
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
