cmake_minimum_required(VERSION 3.22)
project(tttrecomp_android LANGUAGES C CXX)

if(NOT ANDROID)
    message(FATAL_ERROR "This target is intended for the Android NDK toolchain.")
endif()
if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "TTTRecomp Android currently supports arm64-v8a only.")
endif()

# SDL3: by default the pinned release is fetched and built here (stand-alone engine package). The DragonLR APK instead builds
# the engine inside its own build (port/android/build.sh) and passes -DTTT_SDL3_PREFIX=<install prefix of the APK's SDL3>, so
# libtttrecomp.so links against the very libSDL3.so that ships in the APK and no second SDL is built.
if(TTT_SDL3_PREFIX)
    if(NOT EXISTS "${TTT_SDL3_PREFIX}/lib/libSDL3.so" OR NOT EXISTS "${TTT_SDL3_PREFIX}/include/SDL3/SDL.h")
        message(FATAL_ERROR "TTT_SDL3_PREFIX=${TTT_SDL3_PREFIX} has no lib/libSDL3.so or include/SDL3/SDL.h")
    endif()
    add_library(SDL3::SDL3-shared SHARED IMPORTED)
    set_target_properties(SDL3::SDL3-shared PROPERTIES
        IMPORTED_LOCATION "${TTT_SDL3_PREFIX}/lib/libSDL3.so"
        INTERFACE_INCLUDE_DIRECTORIES "${TTT_SDL3_PREFIX}/include")
    message(STATUS "TTT: usando el SDL3 del APK en ${TTT_SDL3_PREFIX}")
else()
include(FetchContent)
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
set(SDL_GPU OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES ON CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
FetchContent_Declare(SDL3
    URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.12/SDL3-3.4.12.tar.gz
    URL_HASH SHA256=f07b958a9ac5020fb7a44cadb957f658b2149c3c8abb4f63145fac9303249db7
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
)
FetchContent_MakeAvailable(SDL3)
endif()

# Android loads a shared object; a static archive cannot be opened by System.loadLibrary.
add_library(tttrecomp_android SHARED
    ../runtime/cpu/interp.cpp
    ../runtime/cpu/jit_a64.cpp
    ../runtime/cpu/vfpu.cpp
    ../runtime/core/interp_glue.cpp
    ../runtime/core/boot.cpp
    ../runtime/core/threads.cpp
    ../runtime/core/hooks.cpp
    ../runtime/gpu/ge.cpp
    ../runtime/gpu/gpu.cpp
    ../runtime/net/online.cpp
    ../runtime/net/udp.cpp
    ../runtime/ui/window.cpp
    gles_presenter.cpp
    touch_controls.cpp
    touch_overlay_gl.cpp
    vulkan_probe.cpp
    android_runtime.cpp
    android_input.cpp
    android_compat.cpp
    android_stb_image.cpp
)
target_include_directories(tttrecomp_android PUBLIC ../runtime .)

# Optional Vulkan presenter (TTT_GFX_API=vulkan at run time; GLES stays the default and the fallback).
# SPIR-V is built with the NDK's glslc; without it the Vulkan code is simply not compiled in.
set(_TTT_NDK_HINTS)
foreach(_r ${CMAKE_ANDROID_NDK} $ENV{ANDROID_NDK} $ENV{ANDROID_NDK_HOME} ${ANDROID_NDK})
    if(_r)
        list(APPEND _TTT_NDK_HINTS ${_r}/shader-tools/linux-x86_64 ${_r}/shader-tools/darwin-x86_64 ${_r}/shader-tools/windows-x86_64)
    endif()
endforeach()
find_program(TTT_GLSLC glslc HINTS ${_TTT_NDK_HINTS})
if(TTT_GLSLC)
    set(_TTT_SHADER_OUT ${CMAKE_CURRENT_BINARY_DIR}/shaders)
    file(MAKE_DIRECTORY ${_TTT_SHADER_OUT})
    set(_TTT_SPV_INC)
    foreach(_s blit.vert blit.frag touch.vert touch.frag)
        add_custom_command(
            OUTPUT ${_TTT_SHADER_OUT}/${_s}.inc
            COMMAND ${TTT_GLSLC} -mfmt=c -o ${_TTT_SHADER_OUT}/${_s}.inc ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_s}
            DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/${_s}
            COMMENT "glslc ${_s}")
        list(APPEND _TTT_SPV_INC ${_TTT_SHADER_OUT}/${_s}.inc)
    endforeach()
    target_sources(tttrecomp_android PRIVATE vk_present.cpp ${_TTT_SPV_INC})
    set_source_files_properties(vk_present.cpp PROPERTIES OBJECT_DEPENDS "${_TTT_SPV_INC}")
    target_include_directories(tttrecomp_android PRIVATE ${_TTT_SHADER_OUT})
    target_compile_definitions(tttrecomp_android PRIVATE TTT_VK_PRESENT=1)
    message(STATUS "TTT: presentador Vulkan activado (glslc: ${TTT_GLSLC})")
else()
    message(WARNING "TTT: glslc no encontrado, el presentador Vulkan no se compila (se usa GLES)")
endif()
target_compile_features(tttrecomp_android PUBLIC cxx_std_17)
target_link_libraries(tttrecomp_android PRIVATE GLESv3 SDL3::SDL3-shared android log)
target_compile_options(tttrecomp_android PRIVATE -fPIC -fvisibility=hidden -ffp-contract=off -Wall -Wextra)
target_link_options(tttrecomp_android PRIVATE -Wl,--no-undefined -Wl,-z,max-page-size=16384)
set_target_properties(tttrecomp_android PROPERTIES POSITION_INDEPENDENT_CODE ON OUTPUT_NAME tttrecomp)

install(TARGETS tttrecomp_android LIBRARY DESTINATION lib RUNTIME DESTINATION bin)
install(FILES ../runtime/psp.h ../runtime/cpu/interp.h ../runtime/cpu/vfpu_exec.h gles_presenter.h android_runtime.h DESTINATION include/tttrecomp)
install(FILES ../games/ttt/recomp.txt ../recompiler/psp_nids.json DESTINATION share/tttrecomp)
