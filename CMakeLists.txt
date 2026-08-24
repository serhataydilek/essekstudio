cmake_minimum_required(VERSION 3.29)

project(essekstudio VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "essekstudio requires a 64-bit build.")
endif()

include(CTest)
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/Warnings.cmake")

set(JUCE_BUILD_EXAMPLES OFF CACHE BOOL "Disable JUCE examples" FORCE)
set(JUCE_BUILD_EXTRAS OFF CACHE BOOL "Disable JUCE extras" FORCE)
add_subdirectory(third_party/JUCE)

set(CATCH_INSTALL_DOCS OFF CACHE BOOL "Disable Catch2 docs install" FORCE)
set(CATCH_INSTALL_EXTRAS OFF CACHE BOOL "Disable Catch2 extras install" FORCE)
add_subdirectory(third_party/Catch2)

add_subdirectory(libs/essekstudio_core)
add_subdirectory(libs/essekstudio_engine)
add_subdirectory(apps/essekstudio_app)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
