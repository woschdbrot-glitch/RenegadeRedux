if(EMSCRIPTEN)
    # Emscripten's own port of the library
    add_library(freetype_port INTERFACE)
    target_compile_options(freetype_port INTERFACE "-sUSE_FREETYPE=1")
    target_link_options(freetype_port INTERFACE "-sUSE_FREETYPE=1")
    add_library(Freetype::Freetype ALIAS freetype_port)
else()
    find_package(Freetype REQUIRED)
endif()
