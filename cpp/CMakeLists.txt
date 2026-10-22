cmake_minimum_required(VERSION 3.22)
project(sentinel_edge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(SENTINEL_WERROR "Treat warnings as errors" ON)
option(SENTINEL_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(SENTINEL_TSAN "Build with ThreadSanitizer (mutually exclusive with SENTINEL_SANITIZE)" OFF)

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
if(SENTINEL_TSAN)
  target_compile_options(sentinel_options INTERFACE -fsanitize=thread -fno-omit-frame-pointer)
  target_link_options(sentinel_options INTERFACE -fsanitize=thread)
endif()

find_package(nlohmann_json 3.2.0 REQUIRED)

add_library(sentinel_core STATIC
  src/core/Base64.cpp
  src/core/Log.cpp
  src/core/Uuid.cpp
  src/events/EventJson.cpp
  src/core/Config.cpp
  src/vision/Geometry.cpp
  src/vision/Nms.cpp
  src/vision/MulticlassNms.cpp
  src/vision/Assignment.cpp
  src/vision/KalmanFilter.cpp
  src/vision/ByteTrack.cpp
  src/alpr/PlateText.cpp
  src/alpr/PlateSelector.cpp
  src/alpr/PlateVoter.cpp
  src/alpr/VehicleRegistry.cpp
  src/events/EventGate.cpp)
target_include_directories(sentinel_core PUBLIC src)
target_link_libraries(sentinel_core PUBLIC sentinel_options nlohmann_json::nlohmann_json)

# Phase 4: model inference (OpenCV for image handling, OpenVINO as the first backend).
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs)
find_package(OpenVINO REQUIRED COMPONENTS Runtime)
add_library(sentinel_infer STATIC
  src/infer/OpenVinoModel.cpp
  src/infer/DetectorEngine.cpp
  src/infer/OcrEngine.cpp
  src/pipeline/AlprPipeline.cpp
  src/ingest/MotionGate.cpp
  src/worker/Worker.cpp)
target_include_directories(sentinel_infer PUBLIC src)
# SYSTEM: third-party headers are not held to our warning level.
target_include_directories(sentinel_infer SYSTEM PUBLIC ${OpenCV_INCLUDE_DIRS})
target_link_libraries(sentinel_infer PUBLIC sentinel_core ${OpenCV_LIBS} openvino::runtime)

# Phase 5b: RabbitMQ transport (rabbitmq-c) and the worker executable that replaces
# internal/inference/demo_paddle.py.
find_package(PkgConfig REQUIRED)
pkg_check_modules(RABBITMQ REQUIRED IMPORTED_TARGET librabbitmq)
add_library(sentinel_amqp STATIC src/worker/AmqpTransport.cpp)
target_include_directories(sentinel_amqp PUBLIC src)
target_link_libraries(sentinel_amqp PUBLIC sentinel_core PkgConfig::RABBITMQ)

add_executable(sentinel_worker apps/sentinel_worker/main.cpp)
target_link_libraries(sentinel_worker PRIVATE sentinel_infer sentinel_amqp)

# Phase 6: the edge service (libav ingestion + motion gate + inference + RabbitMQ / MQTT output).
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libswscale libavutil)
find_package(CURL REQUIRED)
find_package(PahoMqttCpp REQUIRED)
add_library(sentinel_edge_lib STATIC
  src/ingest/FrameSource.cpp
  src/edge/CameraDirectory.cpp
  src/edge/EdgeConfig.cpp
  src/edge/EdgeService.cpp
  src/edge/EventSink.cpp)
target_include_directories(sentinel_edge_lib PUBLIC src)
target_link_libraries(sentinel_edge_lib PUBLIC sentinel_infer sentinel_amqp PkgConfig::FFMPEG CURL::libcurl
                      PahoMqttCpp::paho-mqttpp3)

add_executable(sentinel_edge apps/sentinel_edge/main.cpp)
target_link_libraries(sentinel_edge PRIVATE sentinel_edge_lib)

option(SENTINEL_BUILD_TESTS "Build the unit / parity tests (needs GoogleTest)" ON)
if(SENTINEL_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
