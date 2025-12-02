cmake_minimum_required(VERSION 4.0)
project(VaapiOpenGLSample VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type" FORCE)
endif()

# 设置可执行文件输出目录
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/bin/${CMAKE_BUILD_TYPE})
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_DEBUG ${CMAKE_SOURCE_DIR}/bin/Debug)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY_RELEASE ${CMAKE_SOURCE_DIR}/bin/Release)

if (CMAKE_BUILD_TYPE STREQUAL "Debug")
    add_compile_definitions(DEBUG)
    add_compile_definitions(SOURCE_DIR="${CMAKE_SOURCE_DIR}")
endif ()

add_subdirectory(logger)

set(EXE_NAME ${PROJECT_NAME})

find_package(Qt6 REQUIRED COMPONENTS Core Widgets Gui OpenGL OpenGLWidgets)
find_package(PkgConfig REQUIRED)

# VAAPI 和 EGL/DRM 依赖用于零拷贝渲染
pkg_check_modules(LIBVA REQUIRED libva libva-drm)
pkg_check_modules(LIBDRM REQUIRED libdrm)
pkg_check_modules(EGL REQUIRED egl)

qt_standard_project_setup()

qt_add_executable(
        ${EXE_NAME}
        main.cpp
        Renderer.cpp
        Renderer.h
        Decoder.cpp
        Decoder.h
)

qt_add_resources(${EXE_NAME} "resources"
        BASE "shaders"
        PREFIX "/shaders"
        FILES
        "shaders/video_vert.glsl"
        "shaders/nv12_frag.glsl"
)

target_include_directories(${EXE_NAME} PRIVATE 
    ${LIBVA_INCLUDE_DIRS} 
    ${LIBDRM_INCLUDE_DIRS} 
    ${EGL_INCLUDE_DIRS}
)

target_link_libraries(${EXE_NAME} PRIVATE 
    Qt6::Core Qt6::Widgets Qt6::Gui Qt6::OpenGL Qt6::OpenGLWidgets 
    logger
    ${LIBVA_LIBRARIES}
    ${LIBDRM_LIBRARIES}
    ${EGL_LIBRARIES}
)

if (FFMPEG_DIR)
    message(STATUS "FFMPEG_DIR is set to: ${FFMPEG_DIR}")
else ()
    message(FATAL_ERROR "FFMPEG_DIR is not set. Please set FFMPEG_DIR to the path of your FFMPEG installation.")
endif()

set(FFMPEG_INCLUDE_DIR ${FFMPEG_DIR}/include)
set(FFMPEG_LIB_DIR ${FFMPEG_DIR}/lib)
find_library(AVFORMAT_LIBRARY NAMES avformat PATHS ${FFMPEG_LIB_DIR})
message(STATUS "AVFORMAT_LIBRARY: ${AVFORMAT_LIBRARY}")
find_library(AVCODEC_LIBRARY NAMES avcodec PATHS ${FFMPEG_LIB_DIR})
message(STATUS "AVCODEC_LIBRARY: ${AVCODEC_LIBRARY}")
find_library(AVUTIL_LIBRARY NAMES avutil PATHS ${FFMPEG_LIB_DIR})
message(STATUS "AVUTIL_LIBRARY: ${AVUTIL_LIBRARY}")
find_library(SWSCALE_LIBRARY NAMES swscale PATHS ${FFMPEG_LIB_DIR})
message(STATUS "SWSCALE_LIBRARY: ${SWSCALE_LIBRARY}")
find_library(SWRESAMPLE_LIBRARY NAMES swresample PATHS ${FFMPEG_LIB_DIR})
message(STATUS "SWRESAMPLE_LIBRARY: ${SWRESAMPLE_LIBRARY}")

target_include_directories(${EXE_NAME} PRIVATE ${FFMPEG_INCLUDE_DIR})
target_link_libraries(${EXE_NAME} PRIVATE ${AVFORMAT_LIBRARY} ${AVCODEC_LIBRARY} ${AVUTIL_LIBRARY} ${SWSCALE_LIBRARY} ${SWRESAMPLE_LIBRARY})