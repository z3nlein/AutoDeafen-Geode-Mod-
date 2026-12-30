cmake_minimum_required(VERSION 3.25)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
project(AutoMute VERSION 1.2.2 LANGUAGES CXX)

add_library(${PROJECT_NAME} SHARED src/main.cpp src/AudioMuter.cpp src/Hotkey.cpp)
target_link_libraries(${PROJECT_NAME} ole32)

if (NOT DEFINED ENV{GEODE_SDK})
    message(FATAL_ERROR "GEODE_SDK is not set")
endif()
add_subdirectory($ENV{GEODE_SDK} ${CMAKE_CURRENT_BINARY_DIR}/geode)
setup_geode_mod(${PROJECT_NAME})
