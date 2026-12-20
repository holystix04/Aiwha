cmake_minimum_required(VERSION 3.20)
project(deltasquad C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options(-Wall -Wextra -Wno-unused-parameter)
    # decomp code puns between types, so optimised builds must not assume strict aliasing
    add_compile_options(-fno-strict-aliasing)
endif()
if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # gcc rejects members named after their own type (UMovie::FMovie), which the decomp keeps
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wno-changes-meaning>)
    # the engine fills an object's memory before its constructor runs and keeps those values, so gcc must not drop
    # stores made before an object's lifetime starts
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fno-lifetime-dse>)
endif()
# char is signed on the xbox, as the decomp assumes, but unsigned on arm32
if(VITA)
    add_compile_options(-fsigned-char)
    # the engine never reads errno after maths, and without this every sqrtf is a library call instead of one vsqrt
    add_compile_options(-fno-math-errno)
    # small engine functions inline across files (matrix maths, IsA and the like); about 8% less game thread time
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
    # -O3 over the build type's -O2, at compile and at the lto link where the code is generated
    add_compile_options(-O3)
    add_link_options(-O3)
endif()

add_subdirectory(src/Core)
add_subdirectory(src/Karma)
add_subdirectory(src/Engine)
add_subdirectory(src/XboxDrv)
add_subdirectory(src/Port)
add_subdirectory(src/Gameplay)
add_subdirectory(src/CTGame)
add_subdirectory(src/CTMarkers)
add_subdirectory(src/IpDrv)
add_subdirectory(src/XGame)
add_subdirectory(src/XInterface)
add_subdirectory(src/XInterfaceLive)
add_subdirectory(src/Launch)

# host tools and the unlinked ghidra text are not built for the vita
if(NOT VITA)
    add_subdirectory(src/TextRows)
    add_subdirectory(src/Ucc)
    enable_testing()
    add_subdirectory(src/Tests)
endif()
