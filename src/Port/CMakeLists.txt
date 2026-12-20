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
    # no window, no sound: for servers, tests and machines without a display
    target_sources(PortDrv PRIVATE
        Null/NullApp.cpp
        Null/NullAudio.cpp
        Null/NullGfx.cpp
        OpenGL/HardwareShaderGlsl.cpp
    )
endif()
