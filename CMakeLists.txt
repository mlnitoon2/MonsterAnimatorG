cmake_minimum_required(VERSION 3.21)
project(MonsterAnimatorG VERSION 1.2.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(MSVC)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:/MP>)
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT WIN32)
    find_package(ZLIB QUIET)
endif()
if(NOT ZLIB_FOUND)
    include(FetchContent)
    set(ZLIB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(zlib GIT_REPOSITORY https://github.com/madler/zlib.git
        GIT_TAG 51b7f2abdade71cd9bb0e7a373ef2610ec6f9daf) # zlib v1.3.1
    FetchContent_MakeAvailable(zlib)
    set(MAG_ZLIB zlibstatic)
    target_include_directories(zlibstatic PUBLIC "$<BUILD_INTERFACE:${zlib_SOURCE_DIR}>" "$<BUILD_INTERFACE:${zlib_BINARY_DIR}>")
else()
    set(MAG_ZLIB ZLIB::ZLIB)
endif()

add_library(mag_format STATIC src/animation.cpp src/editor.cpp src/project.cpp src/gif.cpp src/ma_export.cpp src/moho_import.cpp src/msm_import.cpp)
target_include_directories(mag_format PUBLIC include)
target_link_libraries(mag_format PRIVATE ${MAG_ZLIB})
if(WIN32)
    include(FetchContent)
    # Native AVIF decoding for MSM atlases, including transparent alpha.
    # Static decode-only AOM; no Windows Store codec, NASM, or runtime DLL required.
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(AVIF_CODEC_AOM LOCAL CACHE STRING "" FORCE)
    set(AVIF_CODEC_AOM_DECODE ON CACHE BOOL "" FORCE)
    set(AVIF_CODEC_AOM_ENCODE OFF CACHE BOOL "" FORCE)
    set(AVIF_LIBYUV OFF CACHE STRING "" FORCE)
    set(AVIF_BUILD_APPS OFF CACHE BOOL "" FORCE)
    set(AVIF_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(AOM_TARGET_CPU generic CACHE STRING "" FORCE)
    FetchContent_Declare(libavif GIT_REPOSITORY https://github.com/AOMediaCodec/libavif.git
        GIT_TAG 1aadfad932c98c069a1204261b1856f81f3bc199) # v1.3.0
    FetchContent_MakeAvailable(libavif)
    FetchContent_Declare(stb GIT_REPOSITORY https://github.com/nothings/stb.git
        GIT_TAG f0569113c93ad095470c54bf34a17b36646bbbb5)
    FetchContent_MakeAvailable(stb)
    add_library(mag_vorbis STATIC "${stb_SOURCE_DIR}/stb_vorbis.c")
    target_include_directories(mag_vorbis PUBLIC "${stb_SOURCE_DIR}")
    add_executable(MonsterAnimatorG WIN32
        src/main.cpp
        src/version.rc
        src/win/assets.cpp
        src/win/controls.cpp
        src/win/curves.cpp
        src/win/ik_tools.cpp
        src/win/inspector.cpp
        src/win/keyframes.cpp
        src/win/layout.cpp
        src/win/mesh_tools.cpp
        src/win/playback.cpp
        src/win/pose_tools.cpp
        src/win/project_io.cpp
        src/win/rendering.cpp
        src/win/rig_tools.cpp
        src/win/state.cpp
        src/win/smart_tools.cpp
        src/win/timeline.cpp
        src/win/update_client.cpp
        src/win/window.cpp
        src/win/workspace.cpp
        tests/editor_smoke.cpp
    )
    target_compile_definitions(MonsterAnimatorG PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    # Every editor translation unit includes this large Windows/standard-library header.
    # Compile it once per configuration instead of parsing it for each source file.
    if(MSVC)
        target_precompile_headers(MonsterAnimatorG PRIVATE
            "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/src/win/editor_internal.hpp>")
    endif()
    target_link_libraries(MonsterAnimatorG PRIVATE mag_format mag_vorbis avif user32 gdi32 comdlg32 comctl32 gdiplus ole32 shell32 advapi32 winmm uxtheme dwmapi mfplat mfreadwrite mfuuid)
    add_executable(MonsterAnimatorGUpdater WIN32 src/updater.cpp)
    target_compile_definitions(MonsterAnimatorGUpdater PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(MonsterAnimatorGUpdater PRIVATE winhttp bcrypt user32 shell32)
    install(TARGETS MonsterAnimatorG MonsterAnimatorGUpdater RUNTIME DESTINATION . COMPONENT editor)
    install(FILES MonsterAnimatorG.gd DESTINATION . COMPONENT editor)
endif()
include(CTest)
if(BUILD_TESTING)
    add_executable(mag_tests tests/animation_test.cpp tests/ma_export_test.cpp tests/moho_import_test.cpp tests/msm_import_test.cpp)
    target_link_libraries(mag_tests PRIVATE mag_format)
    add_test(NAME animation_format COMMAND mag_tests "${CMAKE_BINARY_DIR}/interop.bin")
endif()
