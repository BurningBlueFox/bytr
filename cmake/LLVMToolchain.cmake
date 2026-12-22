# Select Clang and its module scanner from the same distribution as LibTooling.
# This must run before project() picks the platform's default C++ compiler.
if(NOT LLVM_ROOT)
    file(TO_CMAKE_PATH "$ENV{LLVM_ROOT}" LLVM_ROOT)
endif()
if(NOT LLVM_ROOT)
    find_program(LLVM_CONFIG NAMES llvm-config llvm-config-23 llvm-config-22 llvm-config-21
        llvm-config-20 llvm-config-19 llvm-config-18
        HINTS /opt/homebrew/opt/llvm/bin /usr/local/opt/llvm/bin)
    if(LLVM_CONFIG)
        execute_process(COMMAND "${LLVM_CONFIG}" --prefix OUTPUT_VARIABLE LLVM_ROOT
            OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
        file(TO_CMAKE_PATH "${LLVM_ROOT}" LLVM_ROOT)
    endif()
endif()
if(NOT LLVM_ROOT)
    message(FATAL_ERROR "Set LLVM_ROOT to the LLVM/Clang development distribution (including bin/clang-scan-deps).")
endif()
set(LLVM_ROOT "${LLVM_ROOT}" CACHE PATH "LLVM/Clang development distribution")
find_program(CMAKE_C_COMPILER NAMES clang PATHS "${LLVM_ROOT}/bin" NO_DEFAULT_PATH REQUIRED)
find_program(CMAKE_CXX_COMPILER NAMES clang++ PATHS "${LLVM_ROOT}/bin" NO_DEFAULT_PATH REQUIRED)
find_program(CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS NAMES clang-scan-deps
    PATHS "${LLVM_ROOT}/bin" NO_DEFAULT_PATH REQUIRED)
