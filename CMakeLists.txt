# Re:coded on Mac and Windows. From any folder of this repository's root:
#
#   cmake -G Ninja -B build
#   cmake --build build --target mac windows
#
# "mac" and "windows" make build/Recoded-mac.dmg (.zip when not made on a Mac) and
# build/Recoded-windows.zip.
# Both are compiled with zig, so that either can be made on any system
# (cmake/zig.cmake). CMakePresets.json has the same for editors. Without a target, Linux gets the programs for tests.
#
# The game's sources go through tools/wasm_build.py first, which writes them as
# C for 64-bit machines (docs/HOW_IT_WORKS.md). That is done again when the
# port's files or the decompilation change; the target "convert" always does it,
# for changes made in build/game.
cmake_minimum_required(VERSION 3.20...3.28)

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/.git" AND NOT EXISTS "${CMAKE_SOURCE_DIR}/decomp/.git")
    message(FATAL_ERROR "This copy was not made with git, and cannot find the decompilation. Take it with:\n"
                        "  git clone https://github.com/zozo787/recoded-port")
endif()
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "")
endif()
if(NOT CMAKE_C_COMPILER AND NOT CMAKE_TOOLCHAIN_FILE AND NOT DEFINED ENV{CC})
    find_program(CMAKE_C_COMPILER NAMES clang cc) # clang is needed anyway, and is what the tests are made with
endif()
file(STRINGS src/app.h version REGEX "#define KH_VERSION")
string(REGEX MATCH "[0-9.]+" version "${version}")
if(CMAKE_HOST_WIN32 AND NOT CMAKE_TOOLCHAIN_FILE) # zig compiles everything: Visual Studio is not needed
    project(Recoded VERSION ${version} LANGUAGES NONE)
else()
    project(Recoded VERSION ${version} LANGUAGES C)
endif()
set(CMAKE_C_FLAGS_RELEASE "-O2")
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(PYTHON "${Python3_EXECUTABLE}" -X utf8) # Windows would read the files in another encoding

set(BUILD "${CMAKE_SOURCE_DIR}/build")
set(GAME "${BUILD}/native/c")
set(WABT "${BUILD}/native/wasm-rt")
if(NOT CMAKE_CROSSCOMPILING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    set(RECODED_SYSTEM linux)
endif()

# ------------------------------------------------------------------ the game

foreach(n RANGE 15)
    list(APPEND game_sources "${GAME}/game_${n}.c")
endforeach()
set(game_files ${game_sources} "${GAME}/game.h" "${GAME}/game-impl.h" "${GAME}/khn_layout.h" "${GAME}/khn_reset.h"
               "${WABT}/wasm-rt.h" "${WABT}/wasm-rt-impl.h" "${WABT}/wasm-rt-impl.c")

option(RECODED_CONVERT "Convert the game when its sources change (off: build/native/c is ready)" ON)
if(RECODED_CONVERT)
    if(CMAKE_HOST_WIN32)
        include(cmake/windows_tools.cmake)
    endif()
    foreach(program clang wasm-ld llvm-objcopy wasm-opt)
        string(TOUPPER "RECODED_${program}" name)
        string(MAKE_C_IDENTIFIER "${name}" name)
        find_program(${name} ${program} DOC "The program ${program}"
                     HINTS "$ENV{ProgramFiles}/LLVM/bin" /usr/lib/llvm-18/bin
                           /opt/homebrew/opt/llvm@18/bin /usr/local/opt/llvm@18/bin)
        if(NOT ${name})
            message(FATAL_ERROR "${program} is needed. On Ubuntu:\n  sudo apt install clang lld llvm wabt binaryen python3-venv\n"
                                "On a Mac:\n  brew install cmake ninja llvm@18 binaryen\n"
                                "On Windows, LLVM 18.1.8: see README.md")
        endif()
        get_filename_component(folder "${${name}}" DIRECTORY)
        list(APPEND folders "--path=${folder}")
    endforeach()

    # src/hooks.h goes into what wasm2c writes, which changes with its version:
    # when the system has another, this one is compiled here.
    set(wabt_version 1.0.34)
    find_program(RECODED_WASM2C wasm2c DOC "The program wasm2c, of wabt ${wabt_version}")
    set(is "")
    if(RECODED_WASM2C)
        execute_process(COMMAND "${RECODED_WASM2C}" --version OUTPUT_VARIABLE is OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    endif()
    if(is STREQUAL wabt_version)
        get_filename_component(folder "${RECODED_WASM2C}" DIRECTORY)
        list(APPEND folders "--path=${folder}")
    else()
        message(STATUS "wabt ${wabt_version} will be downloaded and compiled")
        include(ExternalProject)
        ExternalProject_Add(wabt EXCLUDE_FROM_ALL TRUE
            URL https://github.com/WebAssembly/wabt/releases/download/${wabt_version}/wabt-${wabt_version}.tar.xz
            URL_HASH SHA256=ec080d7e0f103c0a8e84f9c4f09340be77b89439b04c72b0f78f18991cd44359
            DOWNLOAD_NO_PROGRESS TRUE PREFIX "${BUILD}/cmake/wabt" INSTALL_DIR "${BUILD}/cmake/wabt/installed"
            CMAKE_ARGS -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTS=OFF -DBUILD_LIBWASM=OFF -DCMAKE_POLICY_VERSION_MINIMUM=3.5
                       "-DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>" -DCMAKE_INSTALL_BINDIR=bin
            ${wabt_compilers})
        set(wabt wabt)
        list(PREPEND folders "--path=${BUILD}/cmake/wabt/installed/bin") # ahead of the other one
    endif()
    list(REMOVE_DUPLICATES folders)
    execute_process(COMMAND "${RECODED_CLANG}" --version OUTPUT_VARIABLE is)
    if(NOT is MATCHES "version 18\\.")
        message(WARNING "The game is converted with clang 18; this is another, and was not tried: ${RECODED_CLANG}")
    endif()

    file(GLOB port_files CONFIGURE_DEPENDS src/*.c src/*.h patches/*.patch tools/*.py)
    list(FILTER port_files EXCLUDE REGEX
         "src/(app|controls|front|main_headless|picture|raster_native|runtime_native|words)\\.[ch]$")
    if(EXISTS "${CMAKE_SOURCE_DIR}/decomp/.git") # the version of the decompilation
        execute_process(COMMAND git -C "${CMAKE_SOURCE_DIR}/decomp" rev-parse --absolute-git-dir
                        OUTPUT_VARIABLE folder OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(EXISTS "${folder}/HEAD")
            list(APPEND port_files "${folder}/HEAD")
        endif()
    endif()
    set(convert ${PYTHON} "${CMAKE_SOURCE_DIR}/tools/wasm_build.py" ${folders})
    set(done "${BUILD}/native/converted")
    add_custom_command(OUTPUT "${done}" BYPRODUCTS ${game_files}
                       COMMAND ${convert} COMMAND "${CMAKE_COMMAND}" -E touch "${done}"
                       DEPENDS ${port_files} ${wabt} USES_TERMINAL VERBATIM
                       COMMENT "Converting the game (several minutes the first time)")
    add_custom_target(game DEPENDS "${done}")
    add_custom_target(convert COMMAND ${convert} USES_TERMINAL VERBATIM)
    if(wabt)
        add_dependencies(convert wabt)
    endif()
else()
    add_custom_target(game)
endif()
set_source_files_properties(${game_files} PROPERTIES GENERATED TRUE)

# -------------------------------------------------- the programs of one system

if(RECODED_SYSTEM)
    set(out "${BUILD}/native/${RECODED_SYSTEM}")
    set(shared_sources ${game_sources} "${WABT}/wasm-rt-impl.c" src/runtime_native.c src/front.c src/raster_native.c
                       src/controls.c src/words.c src/picture.c)
    set(main src/mac/main_macos.c) # Linux too: it runs there under GNUstep, to try it
    if(RECODED_SYSTEM MATCHES "^windows")
        list(APPEND shared_sources src/windows/pads_windows.c src/windows/pad_reports.c)
        set(main src/windows/main_windows.c)
    endif()

    add_library(shared OBJECT ${shared_sources})
    add_dependencies(shared game)
    add_executable(kh_eu_headless src/main_headless.c $<TARGET_OBJECTS:shared>)
    add_executable(Recoded ${main} src/app.c $<TARGET_OBJECTS:shared>)
    foreach(part shared kh_eu_headless Recoded)
        target_include_directories(${part} PRIVATE "${GAME}" src "${WABT}")
        target_compile_definitions(${part} PRIVATE WASM_RT_TRAP_HANDLER=khn_trap WASM_RT_USE_STACK_DEPTH_COUNT=0)
        target_compile_options(${part} PRIVATE -w -fno-strict-aliasing -fwrapv
                               "-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.") # no folder of the builder's in the program
        if(RECODED_SYSTEM MATCHES "^windows") # runtime_native.c looks at the game's faults, and at no others
            target_compile_definitions(${part} PRIVATE WASM_RT_SKIP_SIGNAL_RECOVERY=1)
        endif()
    endforeach()
    foreach(program kh_eu_headless Recoded)
        add_dependencies(${program} game)
        set_target_properties(${program} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${out}")
        target_link_libraries(${program} PRIVATE m)
        if(RECODED_SYSTEM MATCHES "^macos")
            target_link_options(${program} PRIVATE -Wl,-S)
        elseif(RECODED_SYSTEM MATCHES "^windows")
            set_target_properties(${program} PROPERTIES SUFFIX .exe)
            target_link_libraries(${program} PRIVATE pthread user32 gdi32 comdlg32 comctl32 winmm ole32 shell32 hid setupapi
                                                     uuid dxguid)
        else()
            set_target_properties(${program} PROPERTIES ENABLE_EXPORTS TRUE)
            target_link_libraries(${program} PRIVATE ${CMAKE_DL_LIBS})
        endif()
    endforeach()

    if(RECODED_SYSTEM MATCHES "^windows") # the icon, the version, the list of controllers
        set(resources "${out}/recoded.res")
        file(GLOB icon CONFIGURE_DEPENDS src/icon/*.png build/icon.png)
        add_custom_command(OUTPUT "${resources}"
                           COMMAND ${PYTHON} "${CMAKE_SOURCE_DIR}/src/windows/windows_app.py"
                                   --resources "${resources}" --zig "${RECODED_ZIG}"
                           DEPENDS src/windows/windows_app.py src/windows/recoded.rc src/windows/recoded.manifest
                                   src/windows/pads.txt src/app.h tools/app_common.py ${icon} VERBATIM)
        target_sources(Recoded PRIVATE "${resources}")
        set_source_files_properties("${resources}" PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
        target_link_options(Recoded PRIVATE -Wl,--subsystem,windows)
    endif()
endif()

if(CMAKE_CROSSCOMPILING)
    return()
endif()

# ------------------------------------------ the applications, from any system

include(cmake/find_zig.cmake)
if(CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
    set(generator "${CMAKE_GENERATOR}")
else()
    set(generator Ninja)
endif()
cmake_host_system_information(RESULT processors QUERY NUMBER_OF_LOGICAL_CORES)

foreach(system macos-arm64 macos-x86_64 windows-x86_64)
    set(folder "${BUILD}/cmake/${system}")
    add_custom_target(${system}
        COMMAND "${CMAKE_COMMAND}" -G "${generator}" -S "${CMAKE_SOURCE_DIR}" -B "${folder}"
                "-DCMAKE_TOOLCHAIN_FILE=${CMAKE_SOURCE_DIR}/cmake/zig.cmake" "-DRECODED_SYSTEM=${system}"
                "-DRECODED_ZIG=${RECODED_ZIG}" "-DPython3_EXECUTABLE=${Python3_EXECUTABLE}"
                -DRECODED_CONVERT=OFF -DCMAKE_BUILD_TYPE=Release
        COMMAND "${CMAKE_COMMAND}" --build "${folder}" --parallel ${processors}
        USES_TERMINAL VERBATIM COMMENT "Building for ${system}")
    add_dependencies(${system} game)
endforeach()
add_dependencies(macos-x86_64 macos-arm64) # one after the other: each takes every processor

add_custom_target(mac COMMAND ${PYTHON} "${CMAKE_SOURCE_DIR}/src/mac/mac_app.py" VERBATIM)
add_dependencies(mac macos-arm64 macos-x86_64)
add_custom_target(windows COMMAND ${PYTHON} "${CMAKE_SOURCE_DIR}/src/windows/windows_app.py" VERBATIM)
add_dependencies(windows windows-x86_64)

# ------------------------------------------------------------------- the test

enable_testing()
set(sources tests/controls_test.c src/controls.c src/words.c)
if(CMAKE_HOST_WIN32)
    set(test "${CMAKE_CURRENT_BINARY_DIR}/controls_test.exe")
    add_custom_command(OUTPUT "${test}" COMMAND "${RECODED_ZIG}" cc -w -I src ${sources} -o "${test}"
                       WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}" DEPENDS ${sources} src/controls.h src/words.h VERBATIM)
    add_custom_target(controls_test DEPENDS "${test}")
else()
    set(test controls_test)
    add_executable(controls_test ${sources})
    target_include_directories(controls_test PRIVATE src)
    target_compile_options(controls_test PRIVATE -w)
endif()
add_test(NAME controls COMMAND "${test}" "${CMAKE_CURRENT_BINARY_DIR}/controls_test.txt")
add_test(NAME words COMMAND ${PYTHON} "${CMAKE_CURRENT_SOURCE_DIR}/tests/words_test.py")
