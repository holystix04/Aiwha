# the engine side every host shares: client, viewports, render device, audio and movies. it reaches the host only
# through PortApp.h and PortGfx.h, which each host implements below.
add_library(PortDrv STATIC
    Common/GameThread.cpp
    Common/UnPortClient.cpp
    Common/PortAutoTest.cpp
    Common/PortAutopilot.cpp
    Common/PortNetTest.cpp
    Common/PortAiTrace.cpp
    Common/PortSave.cpp
    Common/PortVideo.cpp
    Common/UnPortMovie.cpp
    Common/UnPortRenderDevice.cpp
)
target_include_directories(PortDrv PUBLIC Inc Movie)
target_link_libraries(PortDrv PUBLIC Core Engine IpDrv)

if(APPLE)
    # unsupported: kept as the working example of the renderer until the opengl one matches it
    enable_language(OBJCXX)
    target_sources(PortDrv PRIVATE
        Mac/HardwareShaderMsl.cpp
        Mac/MacApp.mm
        Mac/MetalGfx.mm
    )
    target_compile_options(PortDrv PRIVATE $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>)
    target_link_libraries(PortDrv PUBLIC "-framework Cocoa" "-framework Metal" "-framework QuartzCore" "-framework GameController")
else()
    # sdl3 gives linux and windows a window, input and sound, and the opengl renderer draws in it. without it, or with
    # AIWHA_HEADLESS, the port has no window and no sound: for servers, tests and machines without a display.
    option(AIWHA_HEADLESS "Build without a window or sound" OFF)
    option(AIWHA_FETCH_DEPS "Download and build SDL3, OpenAL Soft, Ogg and Vorbis when they are not installed, and FFmpeg on Windows" OFF)
    # the release players download (.github/workflows/release.yml): the libraries are the ones fetched here, never the
    # build machine's, and they go with the program. on linux sdl3 and openal soft are shared libraries beside it, and
    # ffmpeg is the one tools/release/build_ffmpeg.sh built, named with CMAKE_PREFIX_PATH, or AIWHA_FFMPEG_DIR on windows.
    option(AIWHA_RELEASE "Build the release players download, which brings the libraries the port needs" OFF)
    if(AIWHA_RELEASE)
        if(AIWHA_HEADLESS)
            message(FATAL_ERROR "A release has a window and sound: AIWHA_RELEASE and AIWHA_HEADLESS cannot both be on")
        endif()
        set(AIWHA_FETCH_DEPS ON CACHE BOOL "" FORCE)
        if(NOT WIN32)
            # the libraries ask only for what they use: openal soft links libatomic wherever it is, and uses nothing
            # of it, and many desktops do not have it
            add_link_options(LINKER:--as-needed)
        endif()
    endif()
    # the versions of the libraries that are fetched, for the release's licenses/README.txt
    set(AIWHA_SDL3_VERSION 3.2.28 CACHE INTERNAL "")
    set(AIWHA_OPENAL_SOFT_VERSION 1.24.3 CACHE INTERNAL "")
    set(AIWHA_OGG_VERSION 1.3.6 CACHE INTERNAL "")
    set(AIWHA_VORBIS_VERSION 1.3.7 CACHE INTERNAL "")
    set(AIWHA_FFMPEG_WINDOWS_VERSION 8.1 CACHE INTERNAL "")
    if(NOT AIWHA_HEADLESS)
        include(FetchContent)
        if(NOT AIWHA_RELEASE)
            find_package(SDL3 CONFIG QUIET)
        endif()
        if(NOT SDL3_FOUND AND AIWHA_FETCH_DEPS)
            # sdl3 is in the program, except in a linux release, where it is a library beside it that a player or a
            # distribution can swap for a newer one
            if(AIWHA_RELEASE AND NOT WIN32)
                set(SDL_SHARED ON CACHE BOOL "" FORCE)
                set(SDL_STATIC OFF CACHE BOOL "" FORCE)
            else()
                set(SDL_SHARED OFF CACHE BOOL "" FORCE)
                set(SDL_STATIC ON CACHE BOOL "" FORCE)
            endif()
            set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
            FetchContent_Declare(SDL3
                URL https://github.com/libsdl-org/SDL/releases/download/release-${AIWHA_SDL3_VERSION}/SDL3-${AIWHA_SDL3_VERSION}.tar.gz
                URL_HASH SHA256=1330671214d146f8aeb1ed399fc3e081873cdb38b5189d1f8bb6ab15bbc04211)
            FetchContent_MakeAvailable(SDL3)
            set(SDL3_FOUND TRUE)
        endif()
        if(NOT SDL3_FOUND)
            message(WARNING "SDL3 was not found, so the game builds without a window or sound. Install SDL3, or configure with -DAIWHA_FETCH_DEPS=ON.")
        endif()
    endif()
    if(SDL3_FOUND AND NOT AIWHA_HEADLESS)
        # the pc release's sound: openal soft plays it and libvorbis decodes its music
        if(NOT AIWHA_RELEASE)
            find_package(OpenAL CONFIG QUIET)
        endif()
        if(NOT TARGET OpenAL::OpenAL AND NOT AIWHA_RELEASE)
            find_package(OpenAL MODULE QUIET)
            if(OPENAL_FOUND AND NOT TARGET OpenAL::OpenAL)
                add_library(OpenAL::OpenAL UNKNOWN IMPORTED)
                get_filename_component(OPENAL_PARENT_DIR "${OPENAL_INCLUDE_DIR}" DIRECTORY)
                set_target_properties(OpenAL::OpenAL PROPERTIES IMPORTED_LOCATION "${OPENAL_LIBRARY}"
                    INTERFACE_INCLUDE_DIRECTORIES "${OPENAL_PARENT_DIR};${OPENAL_INCLUDE_DIR}")
            endif()
        endif()
        if(NOT TARGET OpenAL::OpenAL AND AIWHA_FETCH_DEPS)
            # a dll or shared library beside the game, as openal soft's licence asks of a program that does not ship
            # its source
            set(ALSOFT_UTILS OFF CACHE BOOL "" FORCE)
            set(ALSOFT_EXAMPLES OFF CACHE BOOL "" FORCE)
            set(ALSOFT_TESTS OFF CACHE BOOL "" FORCE)
            set(ALSOFT_INSTALL OFF CACHE BOOL "" FORCE)
            set(ALSOFT_INSTALL_CONFIG OFF CACHE BOOL "" FORCE)
            set(ALSOFT_INSTALL_HRTF_DATA OFF CACHE BOOL "" FORCE)
            set(ALSOFT_INSTALL_AMBDEC_PRESETS OFF CACHE BOOL "" FORCE)
            set(ALSOFT_INSTALL_EXAMPLES OFF CACHE BOOL "" FORCE)
            set(ALSOFT_INSTALL_UTILS OFF CACHE BOOL "" FORCE)
            FetchContent_Declare(openal-soft
                URL https://github.com/kcat/openal-soft/releases/download/${AIWHA_OPENAL_SOFT_VERSION}/openal-soft-${AIWHA_OPENAL_SOFT_VERSION}.tar.bz2
                URL_HASH SHA256=cb5e6197a1c0da0edcf2a81024953cc8fa8545c3b9474e48c852af709d587892)
            FetchContent_MakeAvailable(openal-soft)
        endif()
        if(NOT AIWHA_RELEASE)
            find_package(Vorbis CONFIG QUIET)
        endif()
        if(TARGET Vorbis::vorbisfile)
            set(AIWHA_VORBISFILE Vorbis::vorbisfile)
        else()
            find_package(PkgConfig QUIET)
            if(PKG_CONFIG_FOUND AND NOT AIWHA_RELEASE)
                pkg_check_modules(VORBISFILE QUIET IMPORTED_TARGET vorbisfile)
            endif()
            if(TARGET PkgConfig::VORBISFILE)
                set(AIWHA_VORBISFILE PkgConfig::VORBISFILE)
            elseif(AIWHA_FETCH_DEPS)
                # vorbis asks for ogg with find_package, which the fetched ogg answers. both are linked into the program.
                set(CMAKE_POLICY_VERSION_MINIMUM 3.5)
                set(INSTALL_DOCS OFF CACHE BOOL "" FORCE)
                set(INSTALL_PKG_CONFIG_MODULE OFF CACHE BOOL "" FORCE)
                set(INSTALL_CMAKE_PACKAGE_MODULE OFF CACHE BOOL "" FORCE)
                FetchContent_Declare(Ogg
                    URL https://github.com/xiph/ogg/releases/download/v${AIWHA_OGG_VERSION}/libogg-${AIWHA_OGG_VERSION}.tar.xz
                    URL_HASH SHA256=5c8253428e181840cd20d41f3ca16557a9cc04bad4a3d04cce84808677fa1061
                    OVERRIDE_FIND_PACKAGE)
                FetchContent_Declare(Vorbis
                    URL https://github.com/xiph/vorbis/releases/download/v${AIWHA_VORBIS_VERSION}/libvorbis-${AIWHA_VORBIS_VERSION}.tar.xz
                    URL_HASH SHA256=b33cc4934322bcbf6efcbacf49e3ca01aadbea4114ec9589d1b1e9d20f72954b)
                FetchContent_MakeAvailable(Ogg Vorbis)
                unset(CMAKE_POLICY_VERSION_MINIMUM)
                set(AIWHA_VORBISFILE vorbisfile)
            endif()
        endif()
        if(TARGET OpenAL::OpenAL AND AIWHA_VORBISFILE)
            set(AIWHA_OPENAL ON)
        else()
            message(WARNING "OpenAL Soft or libvorbis was not found, so the PC release builds without sound. Install them, or configure with -DAIWHA_FETCH_DEPS=ON.")
        endif()
        # the pc release's movies, when ffmpeg is installed
        find_package(PkgConfig QUIET)
        set(AIWHA_FFMPEG_DIR "" CACHE PATH "On Windows, the FFmpeg tools/release/build_ffmpeg.sh --windows built, used in place of the downloaded one")
        if(PKG_CONFIG_FOUND AND NOT (WIN32 AND AIWHA_FFMPEG_DIR))
            pkg_check_modules(FFMPEG QUIET IMPORTED_TARGET libavformat libavcodec libswscale libswresample libavutil)
        endif()
        if(AIWHA_RELEASE AND NOT WIN32)
            # only the ffmpeg built for the release: a distribution's links to libraries a release cannot bring
            set(AIWHA_OWN_FFMPEG OFF)
            if(TARGET PkgConfig::FFMPEG)
                file(REAL_PATH "${FFMPEG_libavformat_PREFIX}" Found)
                foreach(Prefix IN LISTS CMAKE_PREFIX_PATH)
                    file(REAL_PATH "${Prefix}" Prefix)
                    if(Found STREQUAL Prefix)
                        set(AIWHA_OWN_FFMPEG ON)
                    endif()
                endforeach()
            endif()
            if(NOT AIWHA_OWN_FFMPEG)
                message(FATAL_ERROR "A Linux release needs the FFmpeg that tools/release/build_ffmpeg.sh builds. Build it, "
                    "and name its folder with -DCMAKE_PREFIX_PATH=<folder>.")
            endif()
            set(AIWHA_FFMPEG_TARGET PkgConfig::FFMPEG)
        elseif(TARGET PkgConfig::FFMPEG)
            set(AIWHA_FFMPEG_TARGET PkgConfig::FFMPEG)
        elseif(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8 AND (AIWHA_FETCH_DEPS OR AIWHA_FFMPEG_DIR))
            # windows has no ffmpeg to find, so the lgpl build of ffmpeg 8.1 that BtbN's FFmpeg-Builds made on
            # 2026-11-30 is downloaded, and its dlls go beside the game. the project keeps each month's last build. the
            # archive holds no cmake project, so it is only unpacked. it holds every codec ffmpeg has, 131 MB of dlls, so
            # a release takes AIWHA_FFMPEG_DIR instead.
            if(AIWHA_FFMPEG_DIR)
                file(REAL_PATH "${AIWHA_FFMPEG_DIR}" Folder BASE_DIRECTORY ${CMAKE_SOURCE_DIR})
            else()
                FetchContent_Declare(ffmpeg
                    URL https://github.com/BtbN/FFmpeg-Builds/releases/download/autobuild-2026-11-30-12-45/ffmpeg-n8.1.3-1018-g945159fc5b-win64-lgpl-shared-8.1.zip
                    URL_HASH SHA256=ee25bbe9f737686b2184ff119cada3f3db3371e73d9a5839c63feaee84537d4e
                    SOURCE_SUBDIR no-cmake-project)
                FetchContent_MakeAvailable(ffmpeg)
                set(Folder ${ffmpeg_SOURCE_DIR})
            endif()
            add_library(aiwha_ffmpeg INTERFACE)
            foreach(Library avformat-62 avcodec-62 swscale-9 swresample-6 avutil-60)
                string(REGEX REPLACE "-[0-9]+$" "" Name ${Library})
                add_library(aiwha_ffmpeg_${Name} SHARED IMPORTED)
                set_target_properties(aiwha_ffmpeg_${Name} PROPERTIES
                    IMPORTED_LOCATION ${Folder}/bin/${Library}.dll
                    IMPORTED_IMPLIB ${Folder}/lib/${Name}.lib
                    INTERFACE_INCLUDE_DIRECTORIES ${Folder}/include)
                target_link_libraries(aiwha_ffmpeg INTERFACE aiwha_ffmpeg_${Name})
            endforeach()
            set(AIWHA_FFMPEG_TARGET aiwha_ffmpeg)
        else()
            message(STATUS "FFmpeg was not found, so the PC release's movies are not played")
        endif()
    endif()
    if(SDL3_FOUND AND NOT AIWHA_HEADLESS)
        target_sources(PortDrv PRIVATE
            SDL/SdlApp.cpp
            OpenGL/OpenGLGfx.cpp
            OpenGL/HardwareShaderGlsl.cpp
        )
        target_include_directories(PortDrv PRIVATE SDL OpenGL)
        # the gl functions come from the context through sdl, so nothing links an opengl library
        target_link_libraries(PortDrv PUBLIC SDL3::SDL3)
        if(AIWHA_OPENAL)
            target_sources(PortDrv PRIVATE OpenAL/ALAudio.cpp)
            target_compile_definitions(PortDrv PRIVATE AIWHA_OPENAL=1)
            target_link_libraries(PortDrv PUBLIC OpenAL::OpenAL ${AIWHA_VORBISFILE})
        endif()
        if(AIWHA_FFMPEG_TARGET)
            target_sources(PortDrv PRIVATE Movie/FFmpegMovie.cpp)
            target_compile_definitions(PortDrv PRIVATE AIWHA_FFMPEG=1)
            target_link_libraries(PortDrv PUBLIC ${AIWHA_FFMPEG_TARGET})
        endif()
    else()
        target_sources(PortDrv PRIVATE
            Null/NullApp.cpp
            Null/NullGfx.cpp
        )
    endif()
endif()
