cmake_minimum_required(VERSION 3.25...4.0)

set(CMAKE_MODULE_PATH ${CMAKE_MODULE_PATH} "${CMAKE_SOURCE_DIR}/cmake/")

include(FeatureSummary)
include(CMakeDependentOption)

# We don't support in tree builds, so help people make the right choice.
if (CMAKE_BINARY_DIR STREQUAL CMAKE_SOURCE_DIR)
    message(FATAL_ERROR "Building in-source is not supported! Create a build dir and remove ${CMAKE_SOURCE_DIR}/CMakeCache.txt")
endif()

project(commando LANGUAGES C CXX)

include(CTest)
add_feature_info(OpenW3DTests BUILD_TESTING "Build OpenW3D automated tests")

list(APPEND CMAKE_MODULE_PATH "${PROJECT_SOURCE_DIR}/cmake")

# This file handles extra settings wanted/needed for different compilers.
include(compilers)

# This file allows embedding resources
include(embed)

# Set where the build results will end up
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}" CACHE PATH "Where to output archives")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}" CACHE PATH "Where to output libraries")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}" CACHE PATH "Where to output binaries")

option(W3D_CLIENT "Build full game client." ON)
add_feature_info(OpenW3DClient W3D_CLIENT "Build OpenW3D game client")

option(W3D_FDS "Build as headless server." ON)
add_feature_info(OpenW3DHeadless W3D_FDS "Build OpenW3D headless server")

# Do we want to build extra SDK stuff or just the game binary?
option(W3D_TOOLS "Build additional tools." ON)
add_feature_info(OpenW3DTools W3D_TOOLS "Build OpenW3D Mod Tools")

option(W3D_BUILD_DOCS "Enable the API documentation target." OFF)
add_feature_info(OpenW3DDocs W3D_BUILD_DOCS "Build OpenW3D API documentation")
if(W3D_BUILD_DOCS)
    add_subdirectory(docs)
endif()

# Do we want to embed git information into the binary?
option(W3D_EMBED_GIT_INFO "Embed information from git." ON)
add_feature_info(W3DEmbedGit W3D_EMBED_GIT_INFO "Embed information from git")

option(SYNTAX_CHECK_ONLY "Syntax check the files only?" OFF)
add_feature_info(SyntaxCheck SYNTAX_CHECK_ONLY "Syntax check files only")
if(SYNTAX_CHECK_ONLY)
    add_compile_options("-fsyntax-only")
endif(SYNTAX_CHECK_ONLY)

# Do we want to build with SDL3 for windows and inputs?
cmake_dependent_option(W3D_BUILD_OPTION_SDL3 "Build OpenW3D with SDL3." OFF WIN32 ON)
add_feature_info(SDL3Build W3D_BUILD_OPTION_SDL3 "Build OpenW3D with SDL3")

# Do we want to build with webbrowser?
cmake_dependent_option(W3D_BUILD_OPTION_WEBBROWSER "Build OpenW3D with webbrowser." ON WIN32 OFF)
add_feature_info(BrowserBuild W3D_BUILD_OPTION_WEBBROWSER "Build OpenW3D with webbrowser")

# Do we want to build with ffmpeg for audio/video decoding? Forced on for native Linux/macOS builds
# (no Miles there); left as a normal, overridable option on Windows and Emscripten (web port M1 skips
# it: video/audio come later, see docs/WEB_STATUS.md).
cmake_dependent_option(W3D_BUILD_OPTION_FFMPEG "Build with ffmpeg." OFF "WIN32 OR EMSCRIPTEN" ON)
add_feature_info(FFMpegBuild W3D_BUILD_OPTION_FFMPEG "Build OpenW3D with FFMpeg")

# Do we want to build with OpenAL/ffmpeg for audio playback?
cmake_dependent_option(W3D_BUILD_OPTION_OPENAL "Build with openal." ON W3D_BUILD_OPTION_FFMPEG OFF)
add_feature_info(OpenALBuild W3D_BUILD_OPTION_OPENAL "Build OpenW3D with OpenAL")

# Do we want to build with freetype for font rendering? Same reasoning as FFmpeg above.
cmake_dependent_option(W3D_BUILD_OPTION_FREETYPE "Build with freetype." OFF "WIN32 OR EMSCRIPTEN" ON)
add_feature_info(FreetypeBuild W3D_BUILD_OPTION_FREETYPE "Build OpenW3D with freetype")

option(W3D_BUILD_QT_TOOLS "Build Qt-based GUI tools." OFF)
add_feature_info(QtTools W3D_BUILD_QT_TOOLS "Build Qt front-end tools")

if(NOT WIN32)
    add_compile_definitions(stricmp=strcasecmp)
    add_compile_definitions(strnicmp=strncasecmp)
    add_compile_definitions(strcmpi=strcasecmp)
    add_compile_definitions(_stricmp=strcasecmp)
    add_compile_definitions(_strnicmp=strncasecmp)
    add_compile_definitions(_wcsicmp=wcscasecmp)
    add_compile_definitions(_wcsnicmp=wcsncasecmp)
    # MSVC's <stdlib.h> path-length limits (used for fixed-size filename buffers), same values
    # as on Windows.
    add_compile_definitions(_MAX_PATH=260)
    add_compile_definitions(_MAX_DRIVE=3)
    add_compile_definitions(_MAX_DIR=256)
    add_compile_definitions(_MAX_FNAME=256)
    add_compile_definitions(_MAX_EXT=256)
    # winuser.h style-bit constants, reused by the engine's own D3D-rendered dialog controls
    # (wwui) as plain flag values, not for any real Win32 window; values are the stable
    # ones winuser.h has always defined.
    add_compile_definitions(WS_VISIBLE=0x10000000L)
    add_compile_definitions(WS_BORDER=0x00800000L)
    add_compile_definitions(SS_LEFT=0x00000000L)
    add_compile_definitions(SS_CENTER=0x00000001L)
    add_compile_definitions(SS_RIGHT=0x00000002L)
    add_compile_definitions(SS_LEFTNOWORDWRAP=0x0000000CL)
    add_compile_definitions(SS_BLACKFRAME=0x00000007L)
    add_compile_definitions(SS_ETCHEDHORZ=0x00000010L)
    add_compile_definitions(SS_TYPEMASK=0x0000001FL)
    add_compile_definitions(SS_CENTERIMAGE=0x00000200L)
endif()

include(FetchContent)

if(W3D_BUILD_OPTION_FFMPEG)
    include(ffmpeg)
endif()

if(W3D_BUILD_OPTION_SDL3)
    include(sdl3)
    add_compile_definitions(OPENW3D_SDL3=1)
elseif(WIN32)
    add_compile_definitions(OPENW3D_WIN32=1)
else()
    message(FATAL_ERROR "Invalid backend")
endif()

add_compile_definitions(WEBBROWSER_ENABLED=$<BOOL:${W3D_BUILD_OPTION_WEBBROWSER}>)

if(W3D_BUILD_OPTION_OPENAL)
    include(openal)
endif()

if(W3D_BUILD_OPTION_FREETYPE)
    include(freetype)
endif()

if(W3D_BUILD_QT_TOOLS)
    if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
        message(FATAL_ERROR "Qt tooling is only supported for 64-bit builds. Configure with a 64-bit generator or set W3D_BUILD_QT_TOOLS=OFF.")
    endif()
    include(qt_tools)
endif()

if(WIN32)
    # Do we want to build with bink for video decoding?
    cmake_dependent_option(W3D_BUILD_OPTION_BINK "Build with bink." ON "NOT W3D_BUILD_OPTION_FFMPEG" OFF)
    add_feature_info(BinkBuild W3D_BUILD_OPTION_BINK "Build OpenW3D with Bink")

    if(W3D_BUILD_OPTION_BINK)
        include(bink)
        target_compile_definitions(binkstub INTERFACE W3D_HAS_BINK)
    endif()

    # Do we want to build with miles for audio playback?
    cmake_dependent_option(W3D_BUILD_OPTION_MILES "Build with miles." ON "NOT W3D_BUILD_OPTION_OPENAL" OFF)
    add_feature_info(MilesBuild W3D_BUILD_OPTION_MILES "Build OpenW3D with Miles Audio")

    if(W3D_BUILD_OPTION_MILES)
        include(miles)
    endif()

    option(W3D_BUILD_OPTION_ICU "Build with ICU." OFF)
    add_feature_info(ICUBuild W3D_BUILD_OPTION_ICU "Build OpenW3D with ICU")

    if(W3D_BUILD_OPTION_ICU)
        include(icu)
    endif()
else()
    # Web (Emscripten): skip ICU for the first port (adds a long wasm32 vcpkg build of its own);
    # wwcommon's fallback "wwlib/wchar" path covers text handling instead. Desktop Linux/macOS keep ICU.
    cmake_dependent_option(W3D_BUILD_OPTION_ICU "Build with ICU." ON "NOT EMSCRIPTEN" OFF)
    add_feature_info(ICUBuild W3D_BUILD_OPTION_ICU "Build OpenW3D with ICU")

    if(W3D_BUILD_OPTION_ICU)
        include(icu)
    endif()
endif()

include(dx9)

# GameSpy SDK (WOL/matchmaking, see WWOnline): multiplayer is milestone M7, after the campaign is
# playable (CLAUDE.md), and its SDK headers refuse to compile for a platform they don't recognize,
# wasm32-emscripten included. Skip it for the web port for now; a real fix means porting GameSpy's
# sockets to Emscripten's, which is its own, later task.
cmake_dependent_option(W3D_BUILD_OPTION_GAMESPY "Build with the GameSpy SDK (WOL/matchmaking)." ON "NOT EMSCRIPTEN" OFF)
add_feature_info(GamespyBuild W3D_BUILD_OPTION_GAMESPY "Build OpenW3D with the GameSpy SDK")
if(W3D_BUILD_OPTION_GAMESPY)
    include(gamespy)
endif()

# Add main build targets
add_subdirectory(Code)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

feature_summary(WHAT ENABLED_FEATURES DESCRIPTION "Enabled features:")
feature_summary(WHAT DISABLED_FEATURES DESCRIPTION "Disabled features:")
