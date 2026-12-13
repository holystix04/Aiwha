# the engine side every port shares: client, viewports, render device, audio and movies. it reaches the host only
# through PortApp.h, PortGfx.h and PortAudio.h, which each host implements below.
set(PORT_COMMON
    Common/UnPortClient.cpp
    Common/PortAutoTest.cpp
    Common/PortAiTrace.cpp
    Common/UnPortAudio.cpp
    Common/UnPortMovie.cpp
    Common/UnPortRenderDevice.cpp
    Movie/XmvMovie.cpp
    Audio/I3DL2Reverb.cpp
)

if(VITA)
    add_library(PortDrv STATIC
        ${PORT_COMMON}
        Vita/VitaApp.cpp
        Vita/VitaAudio.cpp
        Vita/VitaGfx.cpp
        Vita/VitaGfxThread.cpp
        Vita/VitaLog.cpp
        Vita/HardwareShaderGlsl.cpp
        Vita/ShaderPack.cpp
    )
    target_include_directories(PortDrv PUBLIC Inc Movie Audio)
    target_link_libraries(PortDrv PUBLIC Core Engine vitaGL vitashark SceShaccCgExt mathneon taihen_stub SceShaccCg_stub
        SceKernelDmacMgr_stub SceGxm_stub SceDisplay_stub SceCommonDialog_stub SceAppMgr_stub SceCtrl_stub SceRtc_stub SceAudio_stub SceTouch_stub)
    return()
endif()

enable_language(OBJCXX)

add_library(PortDrv STATIC
    ${PORT_COMMON}
    Mac/MacAudio.cpp
    Mac/HardwareShaderMsl.cpp
    Mac/MacApp.mm
    Mac/MetalGfx.mm
)
target_include_directories(PortDrv PUBLIC Inc Movie Audio)
target_compile_options(PortDrv PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
target_link_libraries(PortDrv PUBLIC Core Engine "-framework Cocoa" "-framework Metal" "-framework QuartzCore" "-framework GameController" "-framework AudioToolbox")
