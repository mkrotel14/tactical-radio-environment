cmake_minimum_required (VERSION 3.10)
project (ACRE)

set(CMAKE_MODULE_PATH ${PROJECT_SOURCE_DIR}/CMakeModules)
include(${PROJECT_SOURCE_DIR}/CMakeModules/cxx_compiler_functions.cmake)

option(USE_64BIT_BUILD "USE_64BIT_BUILD" OFF)
option(USE_STATIC_LINKING "USE_STATIC_LINKING" ON)
# Test build: separate pipe names (never meets a real game or TeamSpeak), outputs stay in the build folder
# instead of being copied into the mod, and the test tools in tests/ are built.
option(TRE_TEST_BUILD "Build for the automated tests" OFF)
option(TRE_RR_ONLY "Build only the Windows x64 Arma client DLLs for the Linux RR candidate" OFF)

set(CMAKE_BUILD_TYPE "RelWithDebInfo")
set(TRE_RR_BUILD_RESOURCE "")

if(TRE_RR_ONLY)
    if(TRE_TEST_BUILD OR NOT USE_STATIC_LINKING)
        message(FATAL_ERROR "TRE_RR_ONLY requires release pipes and the static Windows CRT (no TRE_TEST_BUILD)")
    endif()
    string(TOLOWER "${MSVC_CXX_ARCHITECTURE_ID}" TRE_RR_ARCH)
    if(NOT WIN32 OR NOT MSVC OR NOT TRE_RR_ARCH STREQUAL "x64")
        message(FATAL_ERROR "TRE_RR_ONLY requires x64 MSVC-compatible C++ tools, Windows SDK and static CRT")
    endif()
    set(USE_64BIT_BUILD ON)
    if(CMAKE_CONFIGURATION_TYPES)
        set(CMAKE_CONFIGURATION_TYPES RelWithDebInfo)
    endif()

    find_package(Git REQUIRED)
    execute_process(COMMAND "${GIT_EXECUTABLE}" rev-parse --verify HEAD
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE TRE_RR_SOURCE_COMMIT
        OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE TRE_RR_GIT_RESULT)
    string(LENGTH "${TRE_RR_SOURCE_COMMIT}" TRE_RR_SOURCE_COMMIT_LENGTH)
    if(NOT TRE_RR_GIT_RESULT STREQUAL "0" OR NOT TRE_RR_SOURCE_COMMIT_LENGTH EQUAL 40
       OR NOT TRE_RR_SOURCE_COMMIT MATCHES "^[0-9a-f]+$")
        message(FATAL_ERROR "TRE_RR_ONLY requires a Git source revision")
    endif()
    execute_process(COMMAND "${GIT_EXECUTABLE}" --no-optional-locks status --porcelain --untracked-files=normal
        WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE TRE_RR_GIT_STATUS
        RESULT_VARIABLE TRE_RR_GIT_RESULT)
    if(NOT TRE_RR_GIT_RESULT STREQUAL "0" OR NOT TRE_RR_GIT_STATUS STREQUAL "")
        message(FATAL_ERROR "TRE_RR_ONLY requires a clean source checkout; configure in an external build directory")
    endif()
    string(RANDOM LENGTH 32 ALPHABET "0123456789abcdef" TRE_RR_BUILD_ID)
    set(TRE_RR_BUILD_RESOURCE "VALUE \"PrivateBuild\", \"TRE rr-only-x64 ${TRE_RR_SOURCE_COMMIT} ${TRE_RR_BUILD_ID}\"")
endif()

# X3DAudio comes from the Windows SDK (XAudio2 2.9, part of Windows 10 and later); the old DirectX SDK is not needed

if(USE_STATIC_LINKING)
    message("WARNING: Linking statically")
    set(ACRE_LINK_TYPE "static")
else()
    message("WARNING: Linking dynamically")
    set(ACRE_LINK_TYPE "dynamic")
endif()

if(CMAKE_GENERATOR_PLATFORM MATCHES "x64")
    set(USE_64BIT_BUILD ON)
endif()

message("GENERATOR USED: ${CMAKE_GENERATOR}")

set(CMAKE_CL_64 ${USE_64BIT_BUILD})

if(USE_64BIT_BUILD)
    message("INFO: Building 64-bit projects")
    set(ACRE_ARCH "x64")
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/build/win64/")
    if(TRE_TEST_BUILD OR TRE_RR_ONLY)
        set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/")
    endif()
else()
    message("INFO: Building 32-bit projects")
    set(ACRE_ARCH "x86")
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${PROJECT_SOURCE_DIR}/build/win32/")
    if(TRE_TEST_BUILD)
        set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin/")
    endif()
endif()

if(TRE_TEST_BUILD)
    message("INFO: Test build, pipe names end in _tretest")
    add_compile_definitions(ACRE_PIPE_SUFFIX="_tretest")
endif()

if(MSVC)
    # Link-time code generation (/GL, /LTCG) for the optimized configurations: inlining and dead code removal across
    # source files and the static libraries (ACRE2Core, ACRE2Shared) linked into each DLL.
    include(CheckIPOSupported)
    check_ipo_supported(RESULT TRE_IPO_SUPPORTED OUTPUT TRE_IPO_ERROR LANGUAGES CXX)
    if(TRE_IPO_SUPPORTED)
        message("INFO: Link-time code generation enabled")
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELEASE ON)
        set(CMAKE_INTERPROCEDURAL_OPTIMIZATION_RELWITHDEBINFO ON)
    else()
        message(WARNING "Link-time code generation not supported: ${TRE_IPO_ERROR}")
    endif()
    # RelWithDebInfo links with /DEBUG, which turns off removal of unused code and folding of identical code, and
    # links incrementally (ignored with /LTCG, with a warning). Restore what a release build does.
    foreach(TRE_LINK_TYPE SHARED MODULE EXE)
        set(CMAKE_${TRE_LINK_TYPE}_LINKER_FLAGS_RELWITHDEBINFO
            "${CMAKE_${TRE_LINK_TYPE}_LINKER_FLAGS_RELWITHDEBINFO} /INCREMENTAL:NO /OPT:REF /OPT:ICF")
    endforeach()
endif()

set(CMAKE_INCLUDE_CURRENT_DIR ON)
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# Windows file details
if(MSVC)
    string(TIMESTAMP ACRE_BUILDSTAMP "%Y-%m-%dT%H:%M:%SZ")
    configure_file(
        "${CMAKE_CURRENT_SOURCE_DIR}/src/ACRE2Arma/common/acre_version_win32.rc.in"
        "${CMAKE_CURRENT_BINARY_DIR}/src/ACRE2Arma/common/acre_version_win32.rc"
      @ONLY)
    set(GLOBAL_RC ${CMAKE_CURRENT_BINARY_DIR}/src/ACRE2Arma/common/acre_version_win32.rc)
    set(GLOBAL_SOURCES ${GLOBAL_RC})
endif()

include_directories(src/ACRE2Shared)
include_directories(src/ACRE2Core)

if(TRE_RR_ONLY)
    add_subdirectory(src/ACRE2Arma EXCLUDE_FROM_ALL)
    set(TRE_RR_STAGE "${CMAKE_BINARY_DIR}/rr-client")
    add_custom_target(tre-rr-client ALL
        COMMAND ${CMAKE_COMMAND} -E make_directory "${TRE_RR_STAGE}"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:Arma2TS> "${TRE_RR_STAGE}/tre_arma_x64.dll"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:acre> "${TRE_RR_STAGE}/tre_x64.dll"
        DEPENDS Arma2TS acre
        VERBATIM)
    return()
endif()

# ACRE2 Core Functionality
add_subdirectory(src/ACRE2Shared)
add_subdirectory(src/ACRE2Core)

add_subdirectory(src/ACRE2Arma)
add_subdirectory(src/ACRE2Steam)

add_subdirectory(src/ACRE2TS)
add_subdirectory(src/ACRE2Stonks)

#Extras
add_subdirectory(src/Wav2B64)
if(TRE_TEST_BUILD)
    add_subdirectory(tests)
endif()
#add_subdirectory(src/ACRE2DistortionTestPlugin)
