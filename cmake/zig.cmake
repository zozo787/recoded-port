# Compiles for a Mac or for Windows from any system, with zig, which brings what
# each needs. CMakeLists.txt uses this file for its targets "mac" and "windows".
# To work on one system alone:
#
#   cmake -B build/macos-arm64 -DCMAKE_TOOLCHAIN_FILE=cmake/zig.cmake -DRECODED_SYSTEM=macos-arm64
#
# RECODED_SYSTEM: macos-arm64, macos-x86_64 or windows-x86_64. RECODED_ZIG: the
# program zig, when it is neither in the PATH nor installed with pip.
set(CMAKE_TRY_COMPILE_PLATFORM_VARIABLES RECODED_SYSTEM RECODED_ZIG)
include("${CMAKE_CURRENT_LIST_DIR}/find_zig.cmake")
if(NOT RECODED_ZIG)
    message(FATAL_ERROR "zig is needed: python3 -m pip install ziglang, or give -DRECODED_ZIG=<the program>")
endif()

set(triple_macos-arm64 aarch64-macos.11.0)
set(triple_macos-x86_64 x86_64-macos.11.0)
set(triple_windows-x86_64 x86_64-windows-gnu)
if(NOT DEFINED triple_${RECODED_SYSTEM})
    message(FATAL_ERROR "RECODED_SYSTEM: macos-arm64, macos-x86_64 or windows-x86_64, not \"${RECODED_SYSTEM}\"")
endif()

# "Generic": zig knows the system, and CMake adds nothing of its own for it.
set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_C_COMPILER "${RECODED_ZIG}" cc -target ${triple_${RECODED_SYSTEM}})
set(CMAKE_C_COMPILER_WORKS TRUE)
