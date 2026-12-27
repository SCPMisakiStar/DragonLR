cmake_minimum_required(VERSION 3.22)
project(tttrecomp_android_core LANGUAGES C CXX)

if(NOT ANDROID)
    message(FATAL_ERROR "This target is intended for the Android NDK toolchain.")
endif()
if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "TTTRecomp Android currently supports arm64-v8a only.")
endif()

# SDL3 supplies Android activity/window lifecycle, event dispatch and controller input.
# Pin the upstream release and digest so CI and local builds use identical sources.
include(FetchContent)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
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

add_library(tttrecomp_android_core STATIC
    ../runtime/cpu/interp.cpp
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
)
target_include_directories(tttrecomp_android_core PUBLIC ../runtime)
target_compile_features(tttrecomp_android_core PUBLIC cxx_std_17)
target_link_libraries(tttrecomp_android_core PUBLIC GLESv3 SDL3::SDL3)
target_compile_options(tttrecomp_android_core PRIVATE
    -fPIC
    -fvisibility=hidden
    -Wall
    -Wextra
)
set_target_properties(tttrecomp_android_core PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    OUTPUT_NAME tttrecomp_android_core
)

# SDL3 loads SDL_main from this downloaded shared runtime. The Java SDLActivity
# remains in the APK; the TTT engine itself stays outside the APK.
add_library(tttrecomp_android_runtime SHARED android_runtime_entry.cpp)
target_compile_features(tttrecomp_android_runtime PRIVATE cxx_std_17)
target_link_libraries(tttrecomp_android_runtime PRIVATE tttrecomp_android_core android log)
target_link_options(tttrecomp_android_runtime PRIVATE -Wl,--no-undefined)
set_target_properties(tttrecomp_android_runtime PROPERTIES
    OUTPUT_NAME tttrecomp
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN YES
)

install(TARGETS tttrecomp_android_runtime LIBRARY DESTINATION lib)
install(TARGETS tttrecomp_android_core ARCHIVE DESTINATION lib)
if(TARGET SDL3-static)
    install(TARGETS SDL3-static ARCHIVE DESTINATION lib)
endif()
install(FILES android_manifest.json DESTINATION . RENAME manifest.json)
install(FILES
    ../runtime/psp.h
    ../runtime/cpu/interp.h
    ../runtime/cpu/vfpu_exec.h
    gles_presenter.h
    DESTINATION include/tttrecomp
)
install(FILES
    ../games/ttt/recomp.txt
    ../recompiler/psp_nids.json
    DESTINATION share/tttrecomp
)
