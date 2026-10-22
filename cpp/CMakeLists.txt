cmake_minimum_required(VERSION 3.22)
project(sentinel_edge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(SENTINEL_WERROR "Treat warnings as errors" ON)
option(SENTINEL_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)

# One interface target carries the project-wide quality flags (standards: warnings as
# errors, sanitizers available for every module).
add_library(sentinel_options INTERFACE)
target_compile_options(sentinel_options INTERFACE
  -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
  -Wnon-virtual-dtor -Woverloaded-virtual -Wold-style-cast -Wcast-align
  -Wnull-dereference -Wdouble-promotion -Wformat=2)
if(SENTINEL_WERROR)
  target_compile_options(sentinel_options INTERFACE -Werror)
endif()
if(SENTINEL_SANITIZE)
  target_compile_options(sentinel_options INTERFACE -fsanitize=address,undefined -fno-omit-frame-pointer -fno-sanitize-recover=undefined)
  target_link_options(sentinel_options INTERFACE -fsanitize=address,undefined)
endif()

add_library(sentinel_core STATIC
  src/core/Config.cpp
  src/vision/Geometry.cpp
  src/vision/Nms.cpp
  src/vision/Assignment.cpp
  src/vision/KalmanFilter.cpp
  src/vision/ByteTrack.cpp
  src/alpr/PlateText.cpp
  src/alpr/PlateSelector.cpp
  src/alpr/PlateVoter.cpp
  src/alpr/VehicleRegistry.cpp
  src/events/EventGate.cpp)
target_include_directories(sentinel_core PUBLIC src)
target_link_libraries(sentinel_core PUBLIC sentinel_options)

enable_testing()
add_subdirectory(tests)
