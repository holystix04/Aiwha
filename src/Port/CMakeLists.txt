# the engine side every host shares: client, viewports, render device, audio and movies. it reaches the host only
# through PortApp.h, PortGfx.h and PortAudio.h, which each host implements below.
add_library(PortDrv STATIC
    Common/GameThread.cpp
    Common/UnPortClient.cpp
    Common/PortAutoTest.cpp
    Common/PortAiTrace.cpp
    Common/UnPortAudio.cpp
    Common/UnPortMovie.cpp
    Common/UnPortRenderDevice.cpp
    Movie/XmvMovie.cpp
    Audio/I3DL2Reverb.cpp
)
target_include_directories(PortDrv PUBLIC Inc Movie Audio)
target_link_libraries(PortDrv PUBLIC Core Engine)

if(APPLE)
    # unsupported: kept as the working example of the renderer until the opengl one matches it
    enable_language(OBJCXX)
    target_sources(PortDrv PRIVATE
        Mac/MacAudio.cpp
        Mac/HardwareShaderMsl.cpp
        Mac/MacApp.mm
        Mac/MetalGfx.mm
    )
    target_compile_options(PortDrv PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    target_link_libraries(PortDrv PUBLIC "-framework Cocoa" "-framework Metal" "-framework QuartzCore" "-framework GameController" "-framework AudioToolbox")
else()
    # sdl3 gives linux and windows a window, input and sound, and the opengl renderer draws in it. without it, or with
    # AIWHA_HEADLESS, the port has no window and no sound: for servers, tests and machines without a display.
    option(AIWHA_HEADLESS "Build without a window or sound" OFF)
    option(AIWHA_FETCH_SDL3 "Download and build SDL3 when it is not installed" OFF)
    if(NOT AIWHA_HEADLESS)
        find_package(SDL3 CONFIG QUIET)
        if(NOT SDL3_FOUND AND AIWHA_FETCH_SDL3)
            include(FetchContent)
            set(SDL_SHARED OFF CACHE BOOL "" FORCE)
            set(SDL_STATIC ON CACHE BOOL "" FORCE)
            set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
            FetchContent_Declare(SDL3
                URL https://github.com/libsdl-org/SDL/releases/download/release-3.2.28/SDL3-3.2.28.tar.gz
                URL_HASH SHA256=1330671214d146f8aeb1ed399fc3e081873cdb38b5189d1f8bb6ab15bbc04211)
            FetchContent_MakeAvailable(SDL3)
            set(SDL3_FOUND TRUE)
        endif()
        if(NOT SDL3_FOUND)
            message(WARNING "SDL3 was not found, so the game builds without a window or sound. Install SDL3, or configure with -DAIWHA_FETCH_SDL3=ON.")
        endif()
    endif()
    if(SDL3_FOUND AND NOT AIWHA_HEADLESS)
        target_sources(PortDrv PRIVATE
            SDL/SdlApp.cpp
            SDL/SdlAudio.cpp
            OpenGL/OpenGLGfx.cpp
            OpenGL/HardwareShaderGlsl.cpp
        )
        target_include_directories(PortDrv PRIVATE SDL OpenGL)
        # the gl functions come from the context through sdl, so nothing links an opengl library
        target_link_libraries(PortDrv PUBLIC SDL3::SDL3)
    else()
        target_sources(PortDrv PRIVATE
            Null/NullApp.cpp
            Null/NullAudio.cpp
            Null/NullGfx.cpp
        )
    endif()
endif()
