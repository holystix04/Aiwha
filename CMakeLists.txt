cmake_minimum_required(VERSION 3.24)
# the port's version, the one place it is set. aiwha --version, the log, the installer and the release archives' names
# take it from here. a release is tagged v<version>.
project(aiwha VERSION 0.1.1 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "" FORCE)
endif()

if(MSVC)
    # cl and clang-cl. the decomp keeps the original's narrowing and unused parameters, its objects have no
    # placement delete, and the pragmas for clang are not for cl.
    add_compile_options(/W3 /utf-8 /Zc:__cplusplus /wd4068 /wd4244 /wd4267 /wd4291 /wd4305)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_WARNINGS _WINSOCK_DEPRECATED_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
    if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
        # signed sums wrap as the 32-bit original's did; see the note at the gcc and clang options below
        add_compile_options(-fno-strict-aliasing /clang:-fwrapv)
    else()
        # two phase lookup and the other standard rules gcc and clang apply
        add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/permissive-> /MP)
    endif()
    # the engine recurses deeply; the servers run it on the main thread
    add_link_options(/STACK:67108864)
    # port: the c and c++ runtimes are linked into the program and the fetched libraries, so a release needs no visual
    # c++ redistributable. the policy default carries it into fetched projects that ask for an older cmake.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    set(CMAKE_POLICY_DEFAULT_CMP0091 NEW)
else()
    add_compile_options(-Wall -Wextra -Wno-unused-parameter)
    # decomp code puns between types, so optimised builds must not assume strict aliasing
    add_compile_options(-fno-strict-aliasing)
    # the original was built by a compiler whose signed sums wrap, and its code counts on it: rotators added past
    # a full turn, sort keys, the login challenge. without this an optimised build may assume no sum overflows.
    add_compile_options(-fwrapv)
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # gcc rejects members named after their own type (UMovie::FMovie), which the decomp keeps
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wno-changes-meaning>)
endif()
# the engine fills an object's memory before its constructor runs and keeps those values, and reuses an array's memory
# after its destructor has cleared it, so stores outside an object's lifetime must stay. TestLifetimes checks it.
include(CheckCXXCompilerFlag)
if(MSVC AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    set(NO_LIFETIME_DSE /clang:-fno-lifetime-dse)
else()
    set(NO_LIFETIME_DSE -fno-lifetime-dse)
endif()
check_cxx_compiler_flag(${NO_LIFETIME_DSE} AIWHA_HAS_NO_LIFETIME_DSE)
if(AIWHA_HAS_NO_LIFETIME_DSE)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:${NO_LIFETIME_DSE}>)
endif()

# development builds that check the program as it runs: AddressSanitizer for memory used outside its bounds or its
# lifetime, UndefinedBehaviorSanitizer for the rest. undefined behaviour is logged and the program goes on. gcc and
# clang only; see the README.
option(AIWHA_ASAN "Build with AddressSanitizer" OFF)
option(AIWHA_UBSAN "Build with UndefinedBehaviorSanitizer, which logs each fault and goes on" OFF)
if(AIWHA_ASAN OR AIWHA_UBSAN)
    if(MSVC)
        message(FATAL_ERROR "AIWHA_ASAN and AIWHA_UBSAN are for gcc and clang")
    endif()
    set(AIWHA_SANITIZERS "")
    if(AIWHA_ASAN)
        list(APPEND AIWHA_SANITIZERS address)
    endif()
    if(AIWHA_UBSAN)
        list(APPEND AIWHA_SANITIZERS undefined)
    endif()
    list(JOIN AIWHA_SANITIZERS "," AIWHA_SANITIZERS)
    add_compile_options(-fsanitize=${AIWHA_SANITIZERS} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${AIWHA_SANITIZERS})
    # so that ASAN_OPTIONS=halt_on_error=0 can go on past a fault, and undefined behaviour is only logged
    if(AIWHA_ASAN)
        add_compile_options(-fsanitize-recover=address)
    endif()
    if(AIWHA_UBSAN)
        add_compile_options(-fsanitize-recover=undefined)
        # not the vptr check: objects are made in raw memory and get their virtual table after other code has used
        # them (StaticAllocateObject, the class registration), so it reports every class and then crashes in its own
        # dynamic_cast
        add_compile_options(-fno-sanitize=vptr)
        add_link_options(-fno-sanitize=vptr)
    endif()
endif()

add_subdirectory(src/Core)
add_subdirectory(src/Karma)
add_subdirectory(src/Engine)
add_subdirectory(src/Port)
add_subdirectory(src/Gameplay)
add_subdirectory(src/CTGame)
add_subdirectory(src/CTMarkers)
add_subdirectory(src/IpDrv)
add_subdirectory(src/XGame)
add_subdirectory(src/XInterface)
add_subdirectory(src/XInterfaceLive)
add_subdirectory(src/Launch)
add_subdirectory(src/Ucc)
# ghidra's output, kept as a reference. nothing links it, and only gcc and clang take it. a release leaves it out.
if(NOT MSVC AND NOT AIWHA_RELEASE)
    add_subdirectory(src/TextRows)
endif()

enable_testing()
add_subdirectory(src/Tests)
