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
  src/core/Shutdown.cpp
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
  src/alpr/OcrBudget.cpp
  src/pipeline/PipelineStats.cpp
  src/pipeline/FrameBudget.cpp
  src/events/EventGate.cpp)
target_include_directories(sentinel_core PUBLIC src)
target_link_libraries(sentinel_core PUBLIC sentinel_options nlohmann_json::nlohmann_json)

# Phase 4: model inference (OpenCV for image handling, OpenVINO as the first backend).
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs)
option(SENTINEL_WITH_OPENVINO "Build the OpenVINO backend (Intel CPU/iGPU)" ON)
option(SENTINEL_WITH_RKNN "Build the RKNN backend (Rockchip NPU; needs third_party/rknn, see scripts/fetch_rknn_sdk.sh)" OFF)
option(SENTINEL_RKNN_FAKE "Link the test double tests/fake_rknnrt.cpp instead of librknnrt (for host-side tests)" OFF)
add_library(sentinel_infer STATIC
  src/infer/BackendRegistry.cpp
  src/infer/ModelSet.cpp
  src/infer/DetectorEngine.cpp
  src/infer/OcrEngine.cpp
  src/pipeline/AlprPipeline.cpp
  src/pipeline/VehicleTracker.cpp
  src/pipeline/PlateReader.cpp
  src/ingest/MotionGate.cpp
  src/worker/Worker.cpp)
target_include_directories(sentinel_infer PUBLIC src)
# SYSTEM: third-party headers are not held to our warning level.
target_include_directories(sentinel_infer SYSTEM PUBLIC ${OpenCV_INCLUDE_DIRS})
target_link_libraries(sentinel_infer PUBLIC sentinel_core ${OpenCV_LIBS})

if(SENTINEL_WITH_OPENVINO)
  find_package(OpenVINO REQUIRED COMPONENTS Runtime)
  target_sources(sentinel_infer PRIVATE src/infer/backends/OpenVinoModel.cpp)
  target_compile_definitions(sentinel_infer PUBLIC SENTINEL_HAVE_OPENVINO=1)
  target_link_libraries(sentinel_infer PUBLIC openvino::runtime)
endif()

if(SENTINEL_WITH_RKNN)
  set(SENTINEL_RKNN_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rknn" CACHE PATH "RKNN SDK (include/, lib/aarch64/)")
  target_sources(sentinel_infer PRIVATE src/infer/backends/RknnModel.cpp)
  target_compile_definitions(sentinel_infer PUBLIC SENTINEL_HAVE_RKNN=1)
  target_include_directories(sentinel_infer SYSTEM PRIVATE "${SENTINEL_RKNN_ROOT}/include")
  if(SENTINEL_RKNN_FAKE)
    add_library(sentinel_rknnrt STATIC tests/fake_rknnrt.cpp)
    target_include_directories(sentinel_rknnrt SYSTEM PRIVATE "${SENTINEL_RKNN_ROOT}/include")
    target_link_libraries(sentinel_infer PUBLIC sentinel_rknnrt)
  else()
    find_library(RKNNRT rknnrt PATHS "${SENTINEL_RKNN_ROOT}/lib/aarch64" NO_DEFAULT_PATH REQUIRED)
    target_link_libraries(sentinel_infer PUBLIC ${RKNNRT})
  endif()
endif()


# Phase 5b: RabbitMQ transport (rabbitmq-c) and the worker executable that replaces
# cpp/tests/golden/reference/demo_paddle.py (the former Python worker).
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
  src/ingest/FfmpegSource.cpp
  src/edge/CameraDirectory.cpp
  src/edge/directory/ApiDirectory.cpp
  src/edge/directory/StaticDirectory.cpp
  src/edge/EdgeConfig.cpp
  src/edge/EdgeService.cpp
  src/edge/CameraReader.cpp
  src/edge/EventPublisher.cpp
  src/edge/sinks/EventSinks.cpp
  src/edge/sinks/AmqpEventSink.cpp
  src/edge/sinks/MqttEventSink.cpp
  src/edge/sinks/CompositeSink.cpp
  src/edge/FramePreview.cpp)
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
