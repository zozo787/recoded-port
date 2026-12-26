# RECODED_ZIG: the program zig, in the PATH or installed with pip.
if(NOT RECODED_ZIG)
    find_program(RECODED_ZIG zig DOC "The program zig")
endif()
if(NOT RECODED_ZIG)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    execute_process(COMMAND "${Python3_EXECUTABLE}" -c "import os, ziglang; print(os.path.dirname(ziglang.__file__))"
                    OUTPUT_VARIABLE folder OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
    find_program(RECODED_ZIG zig HINTS "${folder}" NO_DEFAULT_PATH DOC "The program zig")
endif()
