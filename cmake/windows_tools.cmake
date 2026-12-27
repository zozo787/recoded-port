# On Windows, what the conversion needs and no installer brings. All of it stays
# in build/, for this repository alone.

# binaryen: its authors' release.
set(folder "${CMAKE_SOURCE_DIR}/build/tools")
set(name binaryen-version_130)
if(NOT EXISTS "${folder}/${name}/bin/wasm-opt.exe")
    message(STATUS "Downloading ${name}")
    file(DOWNLOAD "https://github.com/WebAssembly/binaryen/releases/download/version_130/${name}-x86_64-windows.tar.gz"
         "${folder}/${name}.tar.gz" TLS_VERIFY ON
         EXPECTED_HASH SHA256=cc09c874f4332d00aa32ab72745a9b98c9a172f795762f21d03e70638a3f7f4c)
    file(ARCHIVE_EXTRACT INPUT "${folder}/${name}.tar.gz" DESTINATION "${folder}")
    file(REMOVE "${folder}/${name}.tar.gz")
endif()
list(PREPEND CMAKE_PROGRAM_PATH "${folder}/${name}/bin")

# wabt: its release asks for a file of OpenSSL that Windows has not. It is
# compiled instead, with zig: no Visual Studio is needed.
include("${CMAKE_CURRENT_LIST_DIR}/find_zig.cmake")
find_program(RECODED_AR llvm-ar DOC "The program llvm-ar" HINTS "$ENV{ProgramFiles}/LLVM/bin")
set(wabt_compilers CMAKE_CACHE_ARGS "-DCMAKE_C_COMPILER:STRING=${RECODED_ZIG};cc" "-DCMAKE_CXX_COMPILER:STRING=${RECODED_ZIG};c++"
                                    "-DCMAKE_AR:FILEPATH=${RECODED_AR}" "-DCMAKE_RANLIB:STRING=")
