# Re:coded on Mac and Windows. From any folder of this repository's root:
#
#   cmake -G Ninja -B build
#   cmake --build build --target mac windows
#
# "mac" and "windows" make build/Recoded-mac.dmg (.zip when not made on a Mac) and
# build/Recoded-windows.zip.
# Both are compiled with zig, so that either can be made on any system
# (cmake/zig.cmake). CMakePresets.json has the same for editors. Without a target,
# Linux gets the programs for tests.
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
                                "On Windows, LLVM 18.1.8: see docs/BUILDING.md")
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
    # but for those that are not in the converted game (NATIVE_FILES in tools/eu_units.py)
    list(FILTER port_files EXCLUDE REGEX
         "src/(app|controls|files|front|gpu|gpu_vulkan|journal|main_headless|picture|raster_gpu|raster_hlsl|raster_native|raster_shader|runtime_native|saved_game|settings|update|vulkan_part|vulkan_program|words)\\.[ch]$")
    list(FILTER port_files EXCLUDE REGEX "src/(platform_linux|raster)\\.c$")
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
    set(shared_sources ${game_sources} "${WABT}/wasm-rt-impl.c" src/runtime_native.c src/front.c src/journal.c src/raster_native.c src/gpu_vulkan.c
                       src/controls.c src/words.c src/picture.c src/files.c src/saved_game.c src/settings.c)
    set(main src/mac/main_macos.c src/mac/update_macos.c) # Linux too: it runs there under GNUstep, to try it
    if(NOT RECODED_SYSTEM MATCHES "^windows")
        list(APPEND shared_sources src/mac/gpu_metal.c)
    else()
        list(APPEND shared_sources src/windows/pads_windows.c src/windows/pad_reports.c src/windows/gpu_direct3d.c)
        set(main src/windows/main_windows.c src/windows/update_windows.c)
    endif()

    add_library(shared OBJECT ${shared_sources})
    add_dependencies(shared game)
    add_executable(kh_eu_headless src/main_headless.c $<TARGET_OBJECTS:shared>)
    add_executable(Recoded ${main} src/app.c src/update.c $<TARGET_OBJECTS:shared>)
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

# macOS has no Vulkan of its own: MoltenVK, as its authors build it, goes into the
# application (src/gpu_vulkan.c). It is downloaded, never in git.
include(ExternalProject)
set(moltenvk "${BUILD}/cmake/moltenvk")
set(moltenvk_library "${moltenvk}/files/MoltenVK/dynamic/dylib/macOS/libMoltenVK.dylib")
ExternalProject_Add(moltenvk EXCLUDE_FROM_ALL TRUE
    URL https://github.com/KhronosGroup/MoltenVK/releases/download/v1.4.2/MoltenVK-macos.tar
    URL_HASH SHA256=f95765a6229cb7b915990a2890ce12ebe36a730b021545d3d52ae69ce4c4024e
    DOWNLOAD_NO_PROGRESS TRUE PREFIX "${moltenvk}" SOURCE_DIR "${moltenvk}/files"
    CONFIGURE_COMMAND "" BUILD_COMMAND "" INSTALL_COMMAND "")

add_custom_target(mac COMMAND ${PYTHON} "${CMAKE_SOURCE_DIR}/src/mac/mac_app.py" --moltenvk "${moltenvk}/files" VERBATIM)
add_dependencies(mac macos-arm64 macos-x86_64 moltenvk)
add_custom_target(windows COMMAND ${PYTHON} "${CMAKE_SOURCE_DIR}/src/windows/windows_app.py" VERBATIM)
add_dependencies(windows windows-x86_64)

# ------------------------------------------------------------------ the tests
# Those of the parts come before anything else is built, and stop the build when
# one fails; they are run again only when something of theirs has changed.

enable_testing()
file(GLOB test_files CONFIGURE_DEPENDS src/*.c src/*.h src/mac/update* src/mac/gpu* src/windows/gpu* src/windows/pad* src/windows/update* tests/* tools/gx_alone.h)
set(test_programs)
set(exe "")
if(CMAKE_HOST_WIN32)
    set(exe .exe)
endif()
function(add_part name flags) # name, flags, sources beside its own, then ARGS and what the test is given
    cmake_parse_arguments(PARSE_ARGV 2 this "" "" "ARGS")
    set(sources "${CMAKE_SOURCE_DIR}/tests/${name}_test.c" ${this_UNPARSED_ARGUMENTS})
    set(options -O2 -w -fno-strict-aliasing -fwrapv ${flags})
    set(program "${CMAKE_CURRENT_BINARY_DIR}/tests/${name}_test${exe}")
    if(CMAKE_HOST_WIN32)
        add_custom_command(OUTPUT "${program}" COMMAND "${CMAKE_COMMAND}" -E make_directory tests
                           COMMAND "${RECODED_ZIG}" cc ${options} -I "${CMAKE_SOURCE_DIR}/src" ${sources} -o "${program}" -lpthread
                           DEPENDS ${test_files} VERBATIM COMMENT "Building the test ${name}")
    else()
        add_executable(${name}_test ${sources})
        target_include_directories(${name}_test PRIVATE src)
        target_compile_options(${name}_test PRIVATE ${options})
        target_link_libraries(${name}_test PRIVATE m pthread)
        set_target_properties(${name}_test PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/tests")
    endif()
    add_test(NAME ${name} COMMAND "${program}" ${this_ARGS})
    set_tests_properties(${name} PROPERTIES LABELS parts TIMEOUT 300)
    set(test_programs ${test_programs} "${program}" PARENT_SCOPE)
endfunction()
set(src "${CMAKE_SOURCE_DIR}/src")
set(notes "${CMAKE_CURRENT_BINARY_DIR}/tests")
add_part(controls "" "${src}/controls.c" "${src}/words.c")
add_part(picture "" "${src}/controls.c" "${src}/words.c" "${src}/settings.c" "${src}/files.c" ARGS "${notes}/picture.txt")
add_part(raster "" "${src}/journal.c")
if(CMAKE_HOST_WIN32)
    set(engines "${src}/windows/gpu_direct3d.c" "${src}/gpu_vulkan.c")
else()
    set(engines "${src}/mac/gpu_metal.c" "${src}/gpu_vulkan.c")
endif()
add_part(gpu "" "${src}/journal.c" ${engines}) # on Linux: skipped
add_part(vulkan "" "${src}/journal.c" ${engines}) # where there is Vulkan
if(CMAKE_HOST_WIN32)
    set_tests_properties(gpu PROPERTIES ENVIRONMENT KH_GPU=warp) # every Windows has it
elseif(CMAKE_HOST_APPLE)
    set_tests_properties(vulkan PROPERTIES ENVIRONMENT "KH_VULKAN=${moltenvk_library}")
endif()
set_tests_properties(gpu vulkan PROPERTIES LABELS "parts;chip" SKIP_RETURN_CODE 77)
add_test(NAME vulkan_program COMMAND ${PYTHON} "${CMAKE_SOURCE_DIR}/tools/shader_spirv.py" --check)
set_tests_properties(vulkan_program PROPERTIES LABELS parts)
add_part(front "" "${src}/journal.c")
add_part(journal "")
add_part(settings "" "${src}/settings.c" "${src}/files.c" ARGS "${notes}/settings")
add_part(between -DKH_HOST=1)
add_part(console -fno-builtin)
add_part(pads "" "${src}/controls.c" "${src}/words.c" ARGS "${src}/windows/pads.txt")
add_part(files "" "${src}/files.c" ARGS "${notes}/files")
add_part(saved_game "" "${src}/saved_game.c" "${src}/files.c" "${src}/words.c" ARGS "${notes}/saved_game.nds")
if(CMAKE_HOST_WIN32)
    set(update_here "${src}/windows/update_windows.c" "${src}/files.c" "${src}/journal.c")
else()
    set(update_here "${src}/mac/update_macos.c" "${src}/journal.c")
endif()
add_part(update "" "${src}/update.c" ${update_here} ARGS "${notes}/update")
add_test(NAME words COMMAND ${PYTHON} "${CMAKE_SOURCE_DIR}/tests/words_test.py")
set_tests_properties(words PROPERTIES LABELS parts)

add_custom_command(OUTPUT "${notes}/passed" COMMAND "${CMAKE_CTEST_COMMAND}" -L parts -LE chip --output-on-failure
                   COMMAND "${CMAKE_CTEST_COMMAND}" -L chip --verbose # says which chip has drawn
                   COMMAND "${CMAKE_COMMAND}" -E touch "${notes}/passed"
                   DEPENDS ${test_programs} ${test_files} VERBATIM USES_TERMINAL COMMENT "Testing the parts")
add_custom_target(check DEPENDS "${notes}/passed")
if(CMAKE_HOST_APPLE)
    add_dependencies(check moltenvk)
endif()
add_dependencies(game check)
add_dependencies(convert check)

# The game itself, as far as it starts without a ROM: on the machine that builds it.
set(here linux)
if(CMAKE_HOST_WIN32)
    set(here windows-x86_64)
elseif(CMAKE_HOST_APPLE)
    set(here macos-arm64)
    if(CMAKE_HOST_SYSTEM_PROCESSOR STREQUAL "x86_64")
        set(here macos-x86_64)
    endif()
endif()
set(start ${PYTHON} "${CMAKE_SOURCE_DIR}/tests/start_test.py"
          "${BUILD}/native/${here}/kh_eu_headless${exe}")
add_test(NAME start COMMAND ${start})
if(TARGET ${here})
    add_custom_command(TARGET ${here} POST_BUILD COMMAND ${start} VERBATIM COMMENT "Starting the game without a ROM")
elseif(TARGET kh_eu_headless)
    add_custom_command(TARGET kh_eu_headless POST_BUILD COMMAND ${start} VERBATIM COMMENT "Starting the game without a ROM")
endif()
