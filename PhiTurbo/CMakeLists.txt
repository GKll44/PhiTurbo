cmake_minimum_required(VERSION 3.20)

project(PhiTurbo LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_C_STANDARD 11)

if (NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

set(PHI_DIR ${CMAKE_CURRENT_SOURCE_DIR})

set(PHI_GAME_SOURCES
    ${PHI_DIR}/PhiTurbo.cpp
    ${PHI_DIR}/block_area_render.cpp
    ${PHI_DIR}/chart_parser.cpp
    ${PHI_DIR}/chart_select.cpp
    ${PHI_DIR}/easing.cpp
    ${PHI_DIR}/file_dialog.cpp
    ${PHI_DIR}/game.cpp
    ${PHI_DIR}/loading_screen.cpp
    ${PHI_DIR}/manual_judgment.cpp
    ${PHI_DIR}/pointer_input.cpp
    ${PHI_DIR}/miniaudio_impl.cpp
    ${PHI_DIR}/official_parser.cpp
    ${PHI_DIR}/pec_parser.cpp
    ${PHI_DIR}/player_data.cpp
    ${PHI_DIR}/render.cpp
    ${PHI_DIR}/resource_pack.cpp
    ${PHI_DIR}/result_screen.cpp
    ${PHI_DIR}/start_screen.cpp
    ${PHI_DIR}/gfx/gl_ff.cpp
    ${PHI_DIR}/gfx/debug_capture.cpp
    ${PHI_DIR}/platform/platform_zip.cpp
    ${PHI_DIR}/platform/platform_common.cpp
    ${PHI_DIR}/third_party/miniz/miniz.c
)

if (ANDROID OR IOS)
    add_library(PhiTurbo SHARED ${PHI_GAME_SOURCES})
else()
    add_executable(PhiTurbo ${PHI_GAME_SOURCES})
endif()

target_include_directories(PhiTurbo PRIVATE
    ${PHI_DIR}
    ${PHI_DIR}/include
    ${PHI_DIR}/third_party/miniz
    ${PHI_DIR}/third_party/glad/include
)

target_compile_definitions(PhiTurbo PRIVATE
    _CRT_SECURE_NO_WARNINGS NOMINMAX _USE_MATH_DEFINES)

# 桌面端
if (WIN32)
    target_sources(PhiTurbo PRIVATE
        ${PHI_DIR}/third_party/glad/src/glad.c
        ${PHI_DIR}/platform/platform_desktop.cpp
    )

    set(GLFW_NUGET_DIR "${PHI_DIR}/../packages/glfw.3.5.1/build/native")
    if (EXISTS "${GLFW_NUGET_DIR}/include/GLFW/glfw3.h")
        target_include_directories(PhiTurbo PRIVATE "${GLFW_NUGET_DIR}/include")
        # x64 与 ARM64 都是 64 位，不能用 CMAKE_SIZEOF_VOID_P 区分，按目标处理器选库
        string(TOLOWER "${CMAKE_SYSTEM_PROCESSOR}" PHI_PROC)
        if (PHI_PROC MATCHES "arm64|aarch64")
            set(PHI_GLFW_LIB "${GLFW_NUGET_DIR}/lib/static/v145/ARM64/glfw3.lib")
        elseif (CMAKE_SIZEOF_VOID_P EQUAL 8)
            set(PHI_GLFW_LIB "${GLFW_NUGET_DIR}/lib/static/v145/x64/glfw3.lib")
        else()
            set(PHI_GLFW_LIB "${GLFW_NUGET_DIR}/lib/static/v145/win32/glfw3.lib")
        endif()
        if (NOT EXISTS "${PHI_GLFW_LIB}")
            message(FATAL_ERROR "GLFW 库缺失: ${PHI_GLFW_LIB}\n"
                                "ARM64 平台请先运行 build_glfw_arm64.ps1 生成 arm64 版 glfw3.lib")
        endif()
        target_link_libraries(PhiTurbo PRIVATE "${PHI_GLFW_LIB}")
    else()
        find_package(glfw3 3.3 REQUIRED)
        target_link_libraries(PhiTurbo PRIVATE glfw)
    endif()

    target_compile_definitions(PhiTurbo PRIVATE PHI_DESKTOP)
    target_link_libraries(PhiTurbo PRIVATE opengl32)
    if (MSVC)
        target_compile_options(PhiTurbo PRIVATE /utf-8 /MP)
    endif()

    add_custom_command(TARGET PhiTurbo POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${PHI_DIR}/res/phi.ico" "$<TARGET_FILE_DIR:PhiTurbo>/res/phi.ico"
        COMMENT "Copy window icon")

# Android 端
elseif (ANDROID)
    target_sources(PhiTurbo PRIVATE
        ${PHI_DIR}/platform/platform_android.cpp
        ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c
    )
    target_include_directories(PhiTurbo PRIVATE
        ${ANDROID_NDK}/sources/android/native_app_glue)
    target_compile_definitions(PhiTurbo PRIVATE PHI_MOBILE)
    target_link_libraries(PhiTurbo PRIVATE GLESv3 EGL android log m)
    target_link_options(PhiTurbo PRIVATE "-u ANativeActivity_onCreate")
    target_compile_options(PhiTurbo PRIVATE -O2 -fPIC)
    set_target_properties(PhiTurbo PROPERTIES OUTPUT_NAME "phiturbo")


# iOS 端
elseif (IOS)
    enable_language(OBJCXX)
    target_sources(PhiTurbo PRIVATE
        ${PHI_DIR}/platform/platform_ios.mm
    )
    target_compile_definitions(PhiTurbo PRIVATE PHI_MOBILE)
    target_link_libraries(PhiTurbo PRIVATE
        "-framework OpenGLES"
        "-framework UIKit"
        "-framework Foundation"
        "-framework CoreGraphics"
        "-framework QuartzCore"
        "-framework AVFoundation")
    set_target_properties(PhiTurbo PROPERTIES
        MACOSX_BUNDLE TRUE
        OUTPUT_NAME "phiturbo")
    set_target_properties(PhiTurbo PROPERTIES XCODE_ATTRIBUTE_MACH_O_TYPE "mh_dylib")
endif()
