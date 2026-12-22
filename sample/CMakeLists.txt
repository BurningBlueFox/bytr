cmake_minimum_required(VERSION 3.20)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    project(BytrSample LANGUAGES CXX)
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
# This fixture intentionally tests header-based consumers, even before compilation.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_UNITY_BUILD OFF)

add_library(Game OBJECT Simulate.cpp Render.cpp Examples.cpp)
add_library(Editor OBJECT Simulate.cpp)

foreach(target IN ITEMS Game Editor)
    target_include_directories(${target} PRIVATE include)
    target_compile_features(${target} PRIVATE cxx_std_23)
    add_library(${target}Checks OBJECT LayoutChecks.cpp)
    set_target_properties(${target}Checks PROPERTIES EXPORT_COMPILE_COMMANDS OFF)
    target_compile_features(${target}Checks PRIVATE cxx_std_23)
    target_include_directories(${target}Checks PRIVATE include)
    target_compile_definitions(${target}Checks PRIVATE WITH_EDITOR=$<STREQUAL:${target},Editor>)
endforeach()

target_compile_definitions(Game PRIVATE WITH_EDITOR=0)
target_compile_definitions(Editor PRIVATE WITH_EDITOR=1)
