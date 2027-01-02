# SPDX-License-Identifier: BSD-2-Clause
# Minimal Android arm64-v8a subset of libadrenotools used by DragonLR.
# The GPU-mapping and Qualcomm-specific features are deliberately not enabled.
cmake_minimum_required(VERSION 3.14)
project(dragonlr_adrenotools LANGUAGES C CXX)

if(NOT ANDROID OR NOT CMAKE_ANDROID_ARCH_ABI STREQUAL "arm64-v8a")
    message(FATAL_ERROR "DragonLR adrenotools runtime requires Android arm64-v8a")
endif()

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

add_library(linkernsbypass STATIC
    lib/linkernsbypass/android_linker_ns.cpp
    lib/linkernsbypass/elf_soname_patcher.cpp)
target_include_directories(linkernsbypass PUBLIC lib/linkernsbypass)
target_compile_options(linkernsbypass PRIVATE -Wall -Wextra)
target_link_libraries(linkernsbypass PUBLIC android dl)

add_library(adrenotools STATIC src/driver.cpp)
target_include_directories(adrenotools PUBLIC include PRIVATE src src/hook lib/linkernsbypass)
target_compile_options(adrenotools PRIVATE -Wall -Wextra)
target_link_libraries(adrenotools PUBLIC linkernsbypass android dl log)

add_library(hook_impl SHARED src/hook/hook_impl.cpp)
target_include_directories(hook_impl PRIVATE include src/hook lib/linkernsbypass)
target_compile_options(hook_impl PRIVATE -Wall -Wextra)
target_link_libraries(hook_impl PRIVATE linkernsbypass android dl log)
set_target_properties(hook_impl PROPERTIES CXX_VISIBILITY_PRESET hidden)

add_library(main_hook SHARED src/hook/main_hook.c)
target_include_directories(main_hook PRIVATE include src/hook)
target_link_options(main_hook PRIVATE "-Wl,-z,global")
target_link_libraries(main_hook PRIVATE hook_impl)

add_library(file_redirect_hook SHARED src/hook/file_redirect_hook.c)
target_include_directories(file_redirect_hook PRIVATE include src/hook)
target_link_options(file_redirect_hook PRIVATE "-Wl,-z,global")
target_link_libraries(file_redirect_hook PRIVATE hook_impl)
