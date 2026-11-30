cmake_minimum_required(VERSION 3.21)
project(MonsterAnimatorG VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_library(mag_format STATIC src/animation.cpp)
target_include_directories(mag_format PUBLIC include)

if(WIN32)
    add_executable(MonsterAnimatorG WIN32 src/main.cpp)
    target_compile_definitions(MonsterAnimatorG PRIVATE UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(MonsterAnimatorG PRIVATE mag_format user32 gdi32)
    install(TARGETS MonsterAnimatorG RUNTIME DESTINATION .)
endif()

include(CTest)
if(BUILD_TESTING)
    add_executable(mag_tests tests/animation_test.cpp)
    target_link_libraries(mag_tests PRIVATE mag_format)
    add_test(NAME animation_format COMMAND mag_tests)
endif()
