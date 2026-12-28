cmake_minimum_required(VERSION 3.21)
project(mgrrfix C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# libmem is distributed as -static-md, so the whole thing must be /MD.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")

# MGRR is a 32-bit game
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
    message(FATAL_ERROR "METAL GEAR RISING REVENGEANCE.exe is x86 - configure with -A Win32")
endif()

set(LIBMEM_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/libmem-i686)

# SDL3, statically linked, gamepads only
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
set(SDL_UNINSTALL OFF CACHE BOOL "" FORCE)
set(SDL_AUDIO OFF CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_CAMERA OFF CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN OFF CACHE BOOL "" FORCE)
add_subdirectory(external/SDL EXCLUDE_FROM_ALL)

add_library(mgrrfix SHARED
    src/config.cpp
    src/crashfix.cpp
    src/dllmain.cpp
    src/display.cpp
    src/framerate.cpp
    src/game.cpp
    src/iat.cpp
    src/input.cpp
    src/log.cpp
    src/patch.cpp
    src/mcd.cpp
    src/mouselook.cpp
    src/resmenu.cpp
    src/trace.cpp
)

target_include_directories(mgrrfix PRIVATE
    src
    ${LIBMEM_DIR}/include
)

target_compile_definitions(mgrrfix PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)

target_link_libraries(mgrrfix PRIVATE
    SDL3::SDL3-static
    $<$<CONFIG:Debug>:${LIBMEM_DIR}/lib/debug/libmem.lib>
    $<$<NOT:$<CONFIG:Debug>>:${LIBMEM_DIR}/lib/release/libmem.lib>
    d3d9
    dxguid
    winmm
    user32
    shell32
    ntdll
    ws2_32
    userenv
    bcrypt
    advapi32
)

set_target_properties(mgrrfix PROPERTIES OUTPUT_NAME "MGRRFix" SUFFIX ".asi")

# offline check of the code sites against the game exe
add_executable(sigcheck tests/sigcheck.cpp src/game.cpp)
target_include_directories(sigcheck PRIVATE src)
target_compile_definitions(sigcheck PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)

# offline check of the .mcd label builder against the game's menu text
add_executable(mcdtest tests/mcdtest.cpp src/mcd.cpp)
target_include_directories(mcdtest PRIVATE src)
target_compile_definitions(mcdtest PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _CRT_SECURE_NO_WARNINGS)
