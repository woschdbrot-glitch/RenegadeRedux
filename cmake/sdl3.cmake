if(EMSCRIPTEN)
    # Emscripten ships its own SDL3 port (emscripten >= 4.0.5, see docs/WEB_STATUS.md); no vcpkg
    # package needed or available for wasm32.
    add_library(sdl3_headers INTERFACE)
    target_compile_options(sdl3_headers INTERFACE "-sUSE_SDL=3")
    target_link_options(sdl3_headers INTERFACE "-sUSE_SDL=3")
    add_library(SDL3::Headers ALIAS sdl3_headers)
    add_library(SDL3::SDL3-shared ALIAS sdl3_headers)
else()
    # DXVK needs a shared SDL3 library
    find_package(SDL3 REQUIRED COMPONENTS SDL3-shared Headers)
endif()
