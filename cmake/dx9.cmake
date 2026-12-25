# Direct3D 9 headers only: the renderer is Vulkan, but the engine keeps D3D9's enums and plain structs as its
# vocabulary for formats and render states. No d3d9 or d3dx9 library is linked.
if(WIN32)
    if(NOT MINGW)
        FetchContent_Declare(
            dx9
            GIT_REPOSITORY https://github.com/madebr/min-dx9-sdk.git
            GIT_TAG        efa003f57d5c6282c45559b50616b24f32c4f442
        )

        FetchContent_MakeAvailable(dx9)
        set_property(TARGET d3d9lib PROPERTY INTERFACE_LINK_LIBRARIES dinput8 dxguid)	# DirectInput
    else()
        add_library(d3d9lib INTERFACE)
    endif()
elseif(LINUX)
    find_package(PkgConfig REQUIRED)

    pkg_check_modules(dxvk REQUIRED IMPORTED_TARGET dxvk-d3d9)
    add_library(d3d9lib INTERFACE)
    target_link_libraries(d3d9lib INTERFACE PkgConfig::dxvk)
elseif(EMSCRIPTEN)
    # Header-only D3D9 vocabulary for the web port (see docs/RHI_DESIGN.md): nothing in this codebase
    # calls a real D3D9/D3DX function any more, only the enums and plain structs are used as data, so
    # no library needs linking, just portable headers. Source: DXVK's own portable Windows-compatibility
    # headers (include/native/windows, used to build DXVK itself without real Windows) and the MinGW
    # D3D9 headers DXVK's include/native/directx submodule points at. Both zlib/MIT-style licensed;
    # see their own COPYING files once fetched.
    FetchContent_Declare(
        dxvk_native_windows_headers
        GIT_REPOSITORY https://github.com/doitsujin/dxvk.git
        GIT_TAG        master
        GIT_SUBMODULES ""
        GIT_SHALLOW    TRUE
    )
    FetchContent_Declare(
        mingw_directx_headers
        GIT_REPOSITORY https://github.com/Joshua-Ashton/mingw-directx-headers.git
        GIT_TAG        main
        GIT_SHALLOW    TRUE
    )
    FetchContent_MakeAvailable(dxvk_native_windows_headers mingw_directx_headers)

    set(_web_d3d9_headers_dir "${CMAKE_BINARY_DIR}/web_d3d9_headers")
    file(MAKE_DIRECTORY "${_web_d3d9_headers_dir}/dxvk")
    file(GLOB _dxvk_windows_hdrs "${dxvk_native_windows_headers_SOURCE_DIR}/include/native/windows/*.h")
    file(COPY ${_dxvk_windows_hdrs} DESTINATION "${_web_d3d9_headers_dir}/dxvk")
    file(COPY
        "${mingw_directx_headers_SOURCE_DIR}/d3d9.h"
        "${mingw_directx_headers_SOURCE_DIR}/d3d9types.h"
        "${mingw_directx_headers_SOURCE_DIR}/d3d9caps.h"
        DESTINATION "${_web_d3d9_headers_dir}/dxvk"
    )

    add_library(d3d9lib INTERFACE)
    target_include_directories(d3d9lib INTERFACE
        "${PROJECT_SOURCE_DIR}/Code/dxvk_wrapper"
        "${_web_d3d9_headers_dir}/dxvk"
        "${_web_d3d9_headers_dir}"
    )
else()
    find_path(DXVK_INCLUDE_PATH NAMES "dxvk/d3d9.h" REQUIRED)
    find_library(DXVK_D3D9_LIBRARY NAMES "dxvk_d3d9" REQUIRED)
    add_library(d3d9 UNKNOWN IMPORTED)
    set_property(TARGET d3d9 PROPERTY IMPORTED_LOCATION "${DXVK_D3D9_LIBRARY}")
    set_property(TARGET d3d9 PROPERTY INTERFACE_INCLUDE_DIRECTORIES "${DXVK_INCLUDE_PATH}")

    add_library(d3d9lib INTERFACE)
    target_link_libraries(d3d9lib INTERFACE d3d9)
    target_include_directories(d3d9lib INTERFACE "${PROJECT_SOURCE_DIR}/Code/dxvk_wrapper")
    target_include_directories(d3d9lib INTERFACE "${DXVK_INCLUDE_PATH}/dxvk")
endif()
