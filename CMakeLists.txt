cmake_minimum_required(VERSION 3.28)
include(cmake/LLVMToolchain.cmake)
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" bytr_version LIMIT_COUNT 1)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS VERSION)
project(Bytr VERSION "${bytr_version}" LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_SCAN_FOR_MODULES ON)

find_package(LLVM REQUIRED CONFIG PATHS "${LLVM_ROOT}/lib/cmake/llvm" NO_DEFAULT_PATH)
find_package(Clang REQUIRED CONFIG PATHS "${LLVM_ROOT}/lib/cmake/clang" "${LLVM_DIR}/../clang" NO_DEFAULT_PATH)
if(LLVM_VERSION_MAJOR LESS 18 OR NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR
   NOT CMAKE_CXX_COMPILER_VERSION MATCHES "^${LLVM_VERSION_MAJOR}\\.")
    message(FATAL_ERROR "Use matching LLVM/Clang 18+ tools and libraries. Configure with --fresh -DLLVM_ROOT=<prefix>.")
endif()

if(APPLE)
    execute_process(COMMAND xcrun --show-sdk-path OUTPUT_VARIABLE sdk
        OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
elseif(WIN32)
    add_compile_definitions(NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00)
    # Some LLVM archives embed the build machine's absolute DIA SDK path
    # (llvm/llvm-project#86250). Use the active Visual Studio installation.
    if(TARGET LLVMDebugInfoPDB AND DEFINED ENV{VSINSTALLDIR})
        get_target_property(pdb_libs LLVMDebugInfoPDB INTERFACE_LINK_LIBRARIES)
        if(pdb_libs MATCHES "/diaguids[.]lib")
            find_library(dia_guids NAMES diaguids HINTS "$ENV{VSINSTALLDIR}/DIA SDK/lib/amd64" REQUIRED)
            string(REGEX REPLACE "[A-Za-z]:/[^;<>]*/diaguids[.]lib" "${dia_guids}" pdb_libs "${pdb_libs}")
            set_property(TARGET LLVMDebugInfoPDB PROPERTY INTERFACE_LINK_LIBRARIES "${pdb_libs}")
        endif()
    endif()
endif()
execute_process(COMMAND "${CMAKE_CXX_COMPILER}" -print-resource-dir OUTPUT_VARIABLE resource_dir
    OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
file(TO_CMAKE_PATH "${resource_dir}" resource_dir)

# The frontend and core share one definition of the types crossing the backend boundary.
add_library(bytr-model STATIC)
target_sources(bytr-model PUBLIC FILE_SET CXX_MODULES FILES src/bytr-core/model.cppm)
target_compile_features(bytr-model PUBLIC cxx_std_23)
set_target_properties(bytr-model PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(WIN32)
    # The official Windows SDK uses a static CRT. Keep ownership of STL values
    # within a single executable rather than passing allocations across DLLs.
    add_library(bytr_clang STATIC)
    target_link_libraries(bytr_clang PRIVATE clangTooling)
    set(toolchain "${CMAKE_CXX_COMPILER}")
else()
    add_library(bytr_clang MODULE)
    target_link_libraries(bytr_clang PRIVATE clang-cpp LLVM)
    set(toolchain "$<TARGET_FILE:clang-cpp>")
    set(llvm_rpath "$<TARGET_FILE_DIR:clang-cpp>;$<TARGET_FILE_DIR:LLVM>")
    # LLVM's CMake exports and -print-resource-dir resolve Homebrew's opt
    # symlink. Keep that stable prefix across compatible patch upgrades.
    if(IS_SYMLINK "${LLVM_ROOT}" AND IS_DIRECTORY "${LLVM_ROOT}/lib/clang/${LLVM_VERSION_MAJOR}")
        set(llvm_rpath "${LLVM_ROOT}/lib")
        set(toolchain "${llvm_rpath}/$<TARGET_FILE_NAME:clang-cpp>")
        set(resource_dir "${llvm_rpath}/clang/${LLVM_VERSION_MAJOR}")
    endif()
endif()
target_sources(bytr_clang
    PRIVATE
        src/bytr-core/clang/backend.cpp
        src/bytr-core/clang/database.cpp
        src/bytr-core/clang/arguments.cpp
        src/bytr-core/clang/visitor.cpp
        src/bytr-core/clang/records.cpp
        src/bytr-core/clang/edits.cpp
    PRIVATE FILE_SET CXX_MODULES FILES src/bytr-core/clang/frontend.cppm)
target_link_libraries(bytr_clang PRIVATE bytr-model)
target_include_directories(bytr_clang SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${CLANG_INCLUDE_DIRS})
target_compile_definitions(bytr_clang PRIVATE BYTR_CLANG="${CMAKE_CXX_COMPILER}"
    BYTR_RESOURCE="${resource_dir}" BYTR_SDK="${sdk}")

add_library(bytr-core STATIC
    src/bytr-core/load_backend.cpp
    src/bytr-core/index/index.cpp
    src/bytr-core/layout.cpp
    src/bytr-core/optimize.cpp)
target_sources(bytr-core
    PUBLIC FILE_SET CXX_MODULES FILES src/bytr-core/core.cppm
    PRIVATE FILE_SET internal_modules TYPE CXX_MODULES FILES
        src/bytr-core/files.cppm
        src/bytr-core/index/open.cppm
        src/bytr-core/index/build.cppm
        src/bytr-core/index/snapshot.cppm
        src/bytr-core/index/units.cppm
        src/bytr-core/index/dependencies.cppm
        src/bytr-core/index/format.cppm)
target_link_libraries(bytr-core PUBLIC bytr-model)
if(WIN32)
    target_link_libraries(bytr-core PRIVATE bytr_clang advapi32)
    target_compile_definitions(bytr-core PRIVATE BYTR_STATIC_BACKEND)
else()
    add_dependencies(bytr-core bytr_clang)
    target_link_libraries(bytr-core PRIVATE ${CMAKE_DL_LIBS})
endif()
target_compile_options(bytr-core PRIVATE -Wall -Wextra -Wpedantic)
target_compile_definitions(bytr-core PRIVATE BYTR_TOOLCHAIN="${toolchain}" BYTR_VERSION="${LLVM_PACKAGE_VERSION}")

add_executable(bytr src/main.cpp src/view.cpp)
target_sources(bytr PRIVATE FILE_SET CXX_MODULES FILES
    src/terminal.cppm src/theme.cppm src/view.cppm)
if(WIN32)
    configure_file(src/bytr.manifest.in bytr.manifest @ONLY)
    target_sources(bytr PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/bytr.manifest")
    target_include_directories(bytr SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
    target_link_libraries(bytr PRIVATE LLVMSupport)
endif()
target_link_libraries(bytr PRIVATE bytr-core)
target_compile_definitions(bytr PRIVATE BYTR_APP_VERSION="${PROJECT_VERSION}")
target_compile_options(bytr PRIVATE -Wall -Wextra -Wpedantic)

# A parent project linking bytr-core owns its tests and target names.
if(NOT PROJECT_IS_TOP_LEVEL)
    # A bytr-core consumer can put its executable anywhere in its build tree.
    if(NOT WIN32)
        target_compile_definitions(bytr-core PRIVATE BYTR_MODULE="$<TARGET_FILE:bytr_clang>")
    endif()
    return()
endif()

install(TARGETS bytr RUNTIME DESTINATION bin)
if(NOT WIN32)
    set(plugin_dir libexec/bytr)
    target_compile_definitions(bytr-core PRIVATE
        BYTR_PLUGIN="$<TARGET_FILE_NAME:bytr_clang>" BYTR_PLUGIN_DIR="../${plugin_dir}")
    set_target_properties(bytr_clang PROPERTIES INSTALL_RPATH "${llvm_rpath}")
    install(TARGETS bytr_clang LIBRARY DESTINATION ${plugin_dir})
endif()

include(CTest)
if(BUILD_TESTING)
    add_test(NAME version COMMAND bytr --version)
    set_tests_properties(version PROPERTIES PASS_REGULAR_EXPRESSION "bytr ${PROJECT_VERSION}")
    add_subdirectory(sample)
    find_package(Python3 3.9 REQUIRED COMPONENTS Interpreter)
    set(bytr_tests cache project optimize modules watch install)
    if(UNIX)
        list(APPEND bytr_tests terminal)
    endif()
    foreach(test IN LISTS bytr_tests)
        add_test(NAME ${test} COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_${test}.py $<TARGET_FILE:bytr>)
        set_tests_properties(${test} PROPERTIES TIMEOUT 75 ENVIRONMENT
            "PYTHONUTF8=1;CMAKE_GENERATOR=Ninja;CC=${CMAKE_C_COMPILER};CXX=${CMAKE_CXX_COMPILER}")
    endforeach()
endif()
