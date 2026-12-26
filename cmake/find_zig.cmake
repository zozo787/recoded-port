# RECODED_ZIG: the program zig, as Python's package ziglang brings it. When it is
# not installed, it is put in build/python, for this repository alone.
set(zig_version 0.17.1)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

function(look_for_zig python)
    execute_process(COMMAND "${python}" -c "import os, ziglang; print(os.path.dirname(ziglang.__file__))"
                    OUTPUT_VARIABLE folder OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    find_program(RECODED_ZIG zig HINTS "${folder}" NO_DEFAULT_PATH DOC "The program zig")
endfunction()

if(NOT RECODED_ZIG)
    look_for_zig("${Python3_EXECUTABLE}")
endif()
if(NOT RECODED_ZIG)
    get_filename_component(folder "${CMAKE_CURRENT_LIST_DIR}/../build/python" ABSOLUTE)
    if(NOT EXISTS "${folder}/bin/python3")
        message(STATUS "Installing zig ${zig_version} in build/python")
        execute_process(COMMAND "${Python3_EXECUTABLE}" -m venv "${folder}" RESULT_VARIABLE failed)
        if(failed)
            file(REMOVE_RECURSE "${folder}")
            message(FATAL_ERROR "Python cannot make a venv (on Ubuntu: sudo apt install python3-venv)")
        endif()
    endif()
    look_for_zig("${folder}/bin/python3")
    if(NOT RECODED_ZIG)
        execute_process(COMMAND "${folder}/bin/python3" -m pip install -q --disable-pip-version-check ziglang==${zig_version}
                        RESULT_VARIABLE failed)
        look_for_zig("${folder}/bin/python3")
    endif()
endif()
if(NOT RECODED_ZIG)
    message(FATAL_ERROR "zig is needed: python3 -m pip install ziglang==${zig_version}, or give -DRECODED_ZIG=<the program>")
endif()
