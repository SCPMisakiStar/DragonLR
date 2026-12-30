cmake_minimum_required(VERSION 3.22)
project(tttrecomp_android LANGUAGES C CXX)

if(NOT ANDROID)
    message(FATAL_ERROR "This target is intended for the Android NDK toolchain.")
endif()
if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "TTTRecomp Android currently supports arm64-v8a only.")
endif()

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
    vulkan_presenter.cpp
    android_runtime.cpp
    android_input.cpp
    android_compat.cpp
    android_stb_image.cpp
)
target_include_directories(tttrecomp_android PUBLIC ../runtime .)
target_compile_features(tttrecomp_android PUBLIC cxx_std_17)
target_link_libraries(tttrecomp_android PRIVATE GLESv3 SDL3::SDL3-shared android log)
target_compile_options(tttrecomp_android PRIVATE -fPIC -fvisibility=hidden -ffp-contract=off -Wall -Wextra)
target_link_options(tttrecomp_android PRIVATE -Wl,--no-undefined -Wl,-z,max-page-size=16384)
set_target_properties(tttrecomp_android PROPERTIES POSITION_INDEPENDENT_CODE ON OUTPUT_NAME tttrecomp)

install(TARGETS tttrecomp_android LIBRARY DESTINATION lib RUNTIME DESTINATION bin)
install(FILES ../runtime/psp.h ../runtime/cpu/interp.h ../runtime/cpu/vfpu_exec.h gles_presenter.h android_runtime.h DESTINATION include/tttrecomp)
install(FILES ../games/ttt/recomp.txt ../recompiler/psp_nids.json DESTINATION share/tttrecomp)
