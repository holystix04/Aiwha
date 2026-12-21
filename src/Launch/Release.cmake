# what a release brings besides the port: the libraries' licences, and with AIWHA_RELEASE the libraries themselves, a
# README.txt for players and, on windows, a python to run the installer with. included from src/Launch/CMakeLists.txt.
include(FetchContent)
FetchContent_GetProperties(SDL3)
FetchContent_GetProperties(openal-soft)
FetchContent_GetProperties(ogg)
FetchContent_GetProperties(vorbis)
FetchContent_GetProperties(ffmpeg)

# the libraries and their licences, with where their source is, for licenses/README.txt
set(AIWHA_THIRD_PARTY "")
macro(aiwha_third_party Name Licence File Where Source)
    string(APPEND AIWHA_THIRD_PARTY "${Name}\n    Licence: ${Licence}, in ${File}\n    In the release: ${Where}\n    Source: ${Source}\n\n")
endmacro()

if(sdl3_POPULATED)
    install(FILES ${sdl3_SOURCE_DIR}/LICENSE.txt DESTINATION licenses RENAME SDL3.txt COMPONENT aiwha)
    if(TARGET SDL3::SDL3-shared)
        set(Where "game/aiwha-lib/libSDL3.so.0")
    else()
        set(Where "linked into the program")
    endif()
    aiwha_third_party("SDL ${AIWHA_SDL3_VERSION}" "zlib licence" "SDL3.txt" "${Where}"
        "https://github.com/libsdl-org/SDL/releases/tag/release-${AIWHA_SDL3_VERSION}")
endif()
if(openal-soft_POPULATED)
    install(FILES ${openal-soft_SOURCE_DIR}/COPYING DESTINATION licenses RENAME OpenAL-Soft.txt COMPONENT aiwha)
    if(WIN32)
        set(Where "game/OpenAL32.dll")
    else()
        set(Where "game/aiwha-lib/libopenal.so.1")
    endif()
    aiwha_third_party("OpenAL Soft ${AIWHA_OPENAL_SOFT_VERSION}" "GNU LGPL 2 or later" "OpenAL-Soft.txt" "${Where}"
        "https://github.com/kcat/openal-soft/releases/tag/${AIWHA_OPENAL_SOFT_VERSION} (https://openal-soft.org)")
endif()
if(ogg_POPULATED)
    install(FILES ${ogg_SOURCE_DIR}/COPYING DESTINATION licenses RENAME Ogg.txt COMPONENT aiwha)
    aiwha_third_party("libogg ${AIWHA_OGG_VERSION}" "BSD licence" "Ogg.txt" "linked into the program"
        "https://github.com/xiph/ogg/releases/tag/v${AIWHA_OGG_VERSION}")
endif()
if(vorbis_POPULATED)
    install(FILES ${vorbis_SOURCE_DIR}/COPYING DESTINATION licenses RENAME Vorbis.txt COMPONENT aiwha)
    aiwha_third_party("libvorbis ${AIWHA_VORBIS_VERSION}" "BSD licence" "Vorbis.txt" "linked into the program"
        "https://github.com/xiph/vorbis/releases/tag/v${AIWHA_VORBIS_VERSION}")
endif()
if(ffmpeg_POPULATED)
    # the windows build that BtbN's FFmpeg-Builds made
    install(FILES ${ffmpeg_SOURCE_DIR}/LICENSE.txt DESTINATION licenses RENAME FFmpeg.txt COMPONENT aiwha)
    aiwha_third_party("FFmpeg ${AIWHA_FFMPEG_WINDOWS_VERSION}, the LGPL shared build of BtbN's FFmpeg-Builds"
        "GNU LGPL 2.1 or later" "FFmpeg.txt" "game/avcodec-62.dll, avformat-62.dll, avutil-60.dll, swresample-6.dll, swscale-9.dll"
        "https://ffmpeg.org; the build names its commit, and how it was built is at https://github.com/BtbN/FFmpeg-Builds")
elseif((WIN32 AND AIWHA_FFMPEG_DIR) OR (AIWHA_RELEASE AND NOT WIN32))
    # the one tools/release/build_ffmpeg.sh built
    if(WIN32)
        file(REAL_PATH "${AIWHA_FFMPEG_DIR}" Folder BASE_DIRECTORY ${CMAKE_SOURCE_DIR})
        set(Where "game/avcodec-62.dll, avformat-62.dll, avutil-60.dll, swresample-6.dll, swscale-9.dll")
    else()
        set(Folder ${FFMPEG_libavformat_PREFIX})
        set(Where "game/aiwha-lib/libavcodec, libavformat, libavutil, libswresample, libswscale")
    endif()
    set(Licences ${Folder}/share/licenses/ffmpeg)
    install(FILES ${Licences}/COPYING.LGPLv2.1 DESTINATION licenses RENAME FFmpeg.txt COMPONENT aiwha)
    file(READ ${Licences}/VERSION Version)
    file(READ ${Licences}/CONFIGURATION Configuration)
    string(STRIP "${Version}" Version)
    string(STRIP "${Configuration}" Configuration)
    aiwha_third_party("FFmpeg ${Version}, built by tools/release/build_ffmpeg.sh with only the codecs the game's movies use"
        "GNU LGPL 2.1 or later" "FFmpeg.txt"
        "${Where}\n    Configured with: ${Configuration}"
        "https://ffmpeg.org/releases/ffmpeg-${Version}.tar.xz")
endif()

if(AIWHA_RELEASE AND NOT WIN32)
    # the libraries beside the program, in aiwha-lib. DT_RPATH, not DT_RUNPATH, so that ffmpeg's libraries find each
    # other there as well, and the steam runtime's LD_LIBRARY_PATH cannot put older ones in their place.
    set_target_properties(aiwha PROPERTIES INSTALL_RPATH "$ORIGIN/aiwha-lib")
    target_link_options(aiwha PRIVATE "LINKER:--disable-new-dtags")
    # everything else comes from the system: libc, libm, libstdc++, and what sdl3 and openal soft load as they need
    # it (x11, wayland, opengl and egl with the graphics driver, pipewire, pulseaudio and alsa)
    install(CODE "set(AIWHA_PROGRAM \"$<TARGET_FILE:aiwha>\")\nset(AIWHA_STRIP \"${CMAKE_STRIP}\")" COMPONENT aiwha)
    install(CODE [[
        file(GET_RUNTIME_DEPENDENCIES EXECUTABLES "${AIWHA_PROGRAM}"
            RESOLVED_DEPENDENCIES_VAR Found UNRESOLVED_DEPENDENCIES_VAR Missing
            PRE_INCLUDE_REGEXES "^lib(SDL3|openal|avformat|avcodec|avutil|swscale|swresample)\\.so"
            PRE_EXCLUDE_REGEXES ".*")
        if(Missing)
            message(FATAL_ERROR "The release's libraries were not found: ${Missing}")
        endif()
        set(Folder "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/game/aiwha-lib")
        file(MAKE_DIRECTORY "${Folder}")
        foreach(Library IN LISTS Found)
            # one file under the name the program asks for, with no links
            get_filename_component(Name "${Library}" NAME)
            file(REAL_PATH "${Library}" Real)
            message(STATUS "Installing: ${Folder}/${Name}")
            file(COPY_FILE "${Real}" "${Folder}/${Name}")
            execute_process(COMMAND "${AIWHA_STRIP}" --strip-unneeded "${Folder}/${Name}" COMMAND_ERROR_IS_FATAL ANY)
        endforeach()
        list(LENGTH Found Count)
        if(Count LESS 7)
            message(FATAL_ERROR "A release brings 7 libraries, and only these were found: ${Found}")
        endif()
    ]] COMPONENT aiwha)
endif()

if(AIWHA_RELEASE AND WIN32)
    # windows has no python, so the release brings the one python.org makes to be put beside a program. install.cmd
    # and uninstall.cmd run the installer with it.
    set(AIWHA_PYTHON_VERSION 3.14.11)
    FetchContent_Declare(python-embed
        URL https://www.python.org/ftp/python/${AIWHA_PYTHON_VERSION}/python-${AIWHA_PYTHON_VERSION}-embed-amd64.zip
        URL_HASH SHA256=52b9775fe08eb7344068fb2ea161482cd78fdccbbe921603271cd60aaaec5964
        SOURCE_SUBDIR no-cmake-project)
    FetchContent_MakeAvailable(python-embed)
    install(DIRECTORY ${python-embed_SOURCE_DIR}/ DESTINATION python COMPONENT aiwha)
    install(FILES ${PROJECT_SOURCE_DIR}/tools/release/install.cmd ${PROJECT_SOURCE_DIR}/tools/release/uninstall.cmd
        DESTINATION . COMPONENT aiwha)
    aiwha_third_party("Python ${AIWHA_PYTHON_VERSION}, the embeddable package for Windows, which runs the installer"
        "Python Software Foundation licence and the licences of what it includes" "python/LICENSE.txt" "python"
        "https://www.python.org/downloads/release/python-${AIWHA_PYTHON_VERSION}/")
endif()

if(AIWHA_RELEASE)
    if(WIN32)
        install(FILES ${PROJECT_SOURCE_DIR}/tools/release/README-windows.txt DESTINATION . RENAME README.txt COMPONENT aiwha)
    else()
        install(FILES ${PROJECT_SOURCE_DIR}/tools/release/README-linux.txt DESTINATION . RENAME README.txt COMPONENT aiwha)
    endif()
endif()

if(AIWHA_THIRD_PARTY)
    file(WRITE ${CMAKE_CURRENT_BINARY_DIR}/licenses-README.txt
        "Aiwha ${PROJECT_VERSION} is under the MIT licence, in LICENSE beside this folder. It brings these libraries, each "
        "under its own licence, whose text is in this folder. Where a library is a separate file (a .dll or .so), it may "
        "be replaced with another build of the same version, made from its source.\n\n${AIWHA_THIRD_PARTY}")
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/licenses-README.txt DESTINATION licenses RENAME README.txt COMPONENT aiwha)
endif()
