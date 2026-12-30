# A small project that uses cmake/Features.cmake with test features, so tests/check_features.cmake can check the
# registration and the light selection without Housewerk's real features. It stands in for house_core,
# house_options, taktwerk's Status and the Registries with minimal versions.
cmake_minimum_required(VERSION 3.21)
project(features_fixture LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(house_options INTERFACE)
add_library(house_core INTERFACE)
target_include_directories(house_core INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/src")

include("${HOUSE_SOURCE_DIR}/cmake/Features.cmake")
house_add_features()

add_executable(full main.cpp)
target_link_libraries(full PRIVATE house_core)
house_link_features(full cli ALL)
house_link_features(full engine ALL)
add_executable(light main.cpp)
target_link_libraries(light PRIVATE house_core)
house_link_features(light cli LIGHT)
house_link_features(light engine LIGHT)
