cmake_minimum_required(VERSION 3.22.1)
project(varmintz_native LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(native_app_glue STATIC
    ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c
)
target_include_directories(native_app_glue PUBLIC
    ${ANDROID_NDK}/sources/android/native_app_glue
)

add_library(varmintz_native SHARED
    android_main.cpp
    lingo_vm.cpp
    generated/varmintz_aot.cpp
    gles3_renderer.cpp
    touch_controls.cpp
    audio_player.cpp
)

target_include_directories(varmintz_native PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
)

# Force export of ANativeActivity_onCreate
set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -u ANativeActivity_onCreate")

target_compile_options(varmintz_native PRIVATE -O2 -Wall -Wextra -fno-rtti)

target_link_libraries(varmintz_native
    native_app_glue
    android
    EGL
    GLESv3
    OpenSLES
    log
)
