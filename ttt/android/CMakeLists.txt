cmake_minimum_required(VERSION 3.22)
project(tttrecomp_android_core LANGUAGES C CXX)

if(NOT ANDROID)
    message(FATAL_ERROR "This target is intended for the Android NDK toolchain.")
endif()
if(NOT ANDROID_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "TTTRecomp Android currently supports arm64-v8a only.")
endif()

add_library(tttrecomp_android_core STATIC
    ../runtime/cpu/interp.cpp
    ../runtime/cpu/vfpu.cpp
    ../runtime/core/interp_glue.cpp
    gles_presenter.cpp
)
target_include_directories(tttrecomp_android_core PUBLIC ../runtime)
target_compile_features(tttrecomp_android_core PUBLIC cxx_std_17)
target_link_libraries(tttrecomp_android_core PUBLIC GLESv3)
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

install(TARGETS tttrecomp_android_core ARCHIVE DESTINATION lib)
install(FILES
    ../runtime/psp.h
    ../runtime/cpu/interp.h
    ../runtime/cpu/vfpu_exec.h
    DESTINATION include/tttrecomp
)
install(FILES
    ../games/ttt/recomp.txt
    ../recompiler/psp_nids.json
    DESTINATION share/tttrecomp
)
