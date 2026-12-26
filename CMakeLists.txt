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
cmake_dependent_option(W3D_BUILD_OPTION_OPENAL "Build with openal." ON "W3D_BUILD_OPTION_FFMPEG OR EMSCRIPTEN" OFF)
add_feature_info(OpenALBuild W3D_BUILD_OPTION_OPENAL "Build OpenW3D with OpenAL")

# Do we want to build with freetype for font rendering? Windows draws the letters itself.
cmake_dependent_option(W3D_BUILD_OPTION_FREETYPE "Build with freetype." OFF "WIN32" ON)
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
    add_compile_definitions(MAX_PATH=260)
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
    add_compile_definitions(SS_BITMAP=0x0000000EL)
    add_compile_definitions(WS_DISABLED=0x08000000L)
    add_compile_definitions(WS_TABSTOP=0x00010000L)
    add_compile_definitions(WS_CHILD=0x40000000L)
    add_compile_definitions(BS_PUSHBUTTON=0x00000000L)
    add_compile_definitions(BS_CENTER=0x00000300L)
    add_compile_definitions(BS_DEFPUSHBUTTON=0x00000001L)
    add_compile_definitions(CBS_DROPDOWNLIST=0x0003L)
    add_compile_definitions(CBS_SORT=0x0100L)
    add_compile_definitions(ES_AUTOHSCROLL=0x0080L)
    add_compile_definitions(LVS_ALIGNTOP=0x0000L)
    add_compile_definitions(LVS_AUTOARRANGE=0x0100L)
    add_compile_definitions(LVS_NOSORTHEADER=0x8000L)
    add_compile_definitions(LVS_REPORT=0x0001L)
    add_compile_definitions(LVS_SHOWSELALWAYS=0x0008L)
    add_compile_definitions(LVS_SINGLESEL=0x0004L)
    add_compile_definitions(LVS_SORTASCENDING=0x0010L)
    add_compile_definitions(SS_REALSIZEIMAGE=0x00000800L)
    add_compile_definitions(WS_CAPTION=0x00C00000L)
    add_compile_definitions(WS_VSCROLL=0x00200000L)
    add_compile_definitions(TBS_AUTOTICKS=0x0001L)
    add_compile_definitions(TBS_HORZ=0x0000L)
    add_compile_definitions(TBS_BOTTOM=0x0000L)
    add_compile_definitions(TBS_BOTH=0x0008L)
    add_compile_definitions(TBS_NOTICKS=0x0010L)
    add_compile_definitions(TBS_RIGHT=0x0200L)
    add_compile_definitions(PBS_SMOOTH=0x01L)
    add_compile_definitions(VK_F1=0x70)
    add_compile_definitions(BN_CLICKED=0)
    add_compile_definitions(BS_CHECKBOX=0x00000002L)
    add_compile_definitions(BS_AUTOCHECKBOX=0x00000003L)
    add_compile_definitions(BS_BITMAP=0x00000080L)
    add_compile_definitions(BS_FLAT=0x00008000L)
    add_compile_definitions(CBS_DROPDOWN=0x00000002L)
    add_compile_definitions(CBS_OEMCONVERT=0x00000800L)
    add_compile_definitions(ES_PASSWORD=0x00000020L)
    add_compile_definitions(ES_MULTILINE=0x00000004L)
    add_compile_definitions(ES_AUTOVSCROLL=0x00000040L)
    add_compile_definitions(ES_OEMCONVERT=0x00000400L)
    add_compile_definitions(ES_NUMBER=0x00002000L)
    add_compile_definitions(LVS_NOCOLUMNHEADER=0x00004000L)
    # winuser.h virtual-key codes, same reuse-as-plain-constants situation as above.
    add_compile_definitions(VK_LBUTTON=0x01)
    add_compile_definitions(VK_RBUTTON=0x02)
    add_compile_definitions(VK_MBUTTON=0x04)
    add_compile_definitions(VK_BACK=0x08)
    add_compile_definitions(VK_RETURN=0x0D)
    add_compile_definitions(VK_SHIFT=0x10)
    add_compile_definitions(VK_CONTROL=0x11)
    add_compile_definitions(VK_ESCAPE=0x1B)
    add_compile_definitions(VK_SPACE=0x20)
    add_compile_definitions(VK_END=0x23)
    add_compile_definitions(VK_HOME=0x24)
    add_compile_definitions(VK_LEFT=0x25)
    add_compile_definitions(VK_UP=0x26)
    add_compile_definitions(VK_RIGHT=0x27)
    add_compile_definitions(VK_DOWN=0x28)
    add_compile_definitions(VK_DELETE=0x2E)
    add_compile_definitions(VK_PRIOR=0x21)
    add_compile_definitions(VK_NEXT=0x22)
    add_compile_definitions(VK_TAB=0x09)
    add_compile_definitions(IDOK=1)
    add_compile_definitions(IDCANCEL=2)
    add_compile_definitions(IDYES=6)
    add_compile_definitions(IDNO=7)
    add_compile_definitions(WS_GROUP=0x00020000L)
    add_compile_definitions(BS_OWNERDRAW=0x0000000BL)
    add_compile_definitions(BS_LEFT=0x00000100L)
    add_compile_definitions(ES_CENTER=0x00000001L)
    add_compile_definitions(SPI_GETWHEELSCROLLLINES=0x0068)
    add_compile_definitions(WHEEL_DELTA=120)
    add_compile_definitions(WM_KEYDOWN=0x0100)
    add_compile_definitions(WM_KEYUP=0x0101)
    add_compile_definitions(WM_CHAR=0x0102)
    add_compile_definitions(GL_LEVEL_NOGUIDELINE=0x0000000FL)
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
    add_compile_definitions(OPENW3D_GAMESPY=1)
endif()

# Add main build targets
add_subdirectory(Code)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

feature_summary(WHAT ENABLED_FEATURES DESCRIPTION "Enabled features:")
feature_summary(WHAT DISABLED_FEATURES DESCRIPTION "Disabled features:")
