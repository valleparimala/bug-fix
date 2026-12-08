cmake_minimum_required(VERSION 3.22)
project(sentinel_edge VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(SENTINEL_WERROR "Treat warnings as errors" ON)
option(SENTINEL_SANITIZE "Build with AddressSanitizer + UndefinedBehaviorSanitizer" OFF)
option(SENTINEL_TSAN "Build with ThreadSanitizer (mutually exclusive with SENTINEL_SANITIZE)" OFF)
option(SENTINEL_COVERAGE "Instrument for gcov line + branch coverage (GCC, use with a Debug build)" OFF)
# The Windows CI job: only the platform-independent core library and its logic tests (no OpenCV,
# libav, OpenVINO, RabbitMQ or MQTT; the edge service itself only ships for Linux).
option(SENTINEL_CORE_ONLY "Build only sentinel_core and its logic tests" OFF)
option(SENTINEL_BUILD_TESTS "Build the unit / parity tests (needs GoogleTest)" ON)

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
if(SENTINEL_COVERAGE)
  # atomic counters: the worker / pipeline tests are multi-threaded (racy counters give negative hits).
  target_compile_options(sentinel_options INTERFACE --coverage -fprofile-update=atomic -O0 -g)
  target_link_options(sentinel_options INTERFACE --coverage)
endif()

find_package(nlohmann_json 3.2.0 REQUIRED)

# Every module keeps its headers in <module>/include and its sources in <module>/src; code includes a
# header by its name ("Log.h", "sinks/AmqpEventSink.h"), so all module include folders are on the path.
set(SENTINEL_MODULES alpr core edge events infer ingest interfaces pipeline vision worker)
set(SENTINEL_INCLUDE_DIRS)
foreach(module IN LISTS SENTINEL_MODULES)
  list(APPEND SENTINEL_INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/src/${module}/include)
endforeach()

add_library(sentinel_core STATIC
  src/core/src/Base64.cpp
  src/core/src/Log.cpp
  src/core/src/Uuid.cpp
  src/core/src/Shutdown.cpp
  src/events/src/EventJson.cpp
  src/core/src/Config.cpp
  src/vision/src/Geometry.cpp
  src/vision/src/Nms.cpp
  src/vision/src/MulticlassNms.cpp
  src/vision/src/Assignment.cpp
  src/vision/src/KalmanFilter.cpp
  src/vision/src/ByteTrack.cpp
  src/alpr/src/PlateText.cpp
  src/alpr/src/PlateSelector.cpp
  src/alpr/src/PlateVoter.cpp
  src/alpr/src/VehicleRegistry.cpp
  src/alpr/src/OcrBudget.cpp
  src/alpr/src/PlateStatus.cpp
  src/alpr/src/ParkedDetector.cpp
  src/alpr/src/PlateConsensus.cpp
  src/pipeline/src/PipelineStats.cpp
  src/pipeline/src/FrameBudget.cpp
  src/pipeline/src/VehicleLog.cpp
  src/events/src/EventGate.cpp)
target_include_directories(sentinel_core PUBLIC ${SENTINEL_INCLUDE_DIRS})
target_link_libraries(sentinel_core PUBLIC sentinel_options nlohmann_json::nlohmann_json)
if(WIN32)
  # Windows (MinGW-w64, CI only): Shutdown.cpp installs POSIX sigaction handlers and is only used by
  # the Linux service, so it is left out; gmtime_r comes from MinGW-w64's POSIX layer.
  get_target_property(sentinel_core_sources sentinel_core SOURCES)
  list(REMOVE_ITEM sentinel_core_sources src/core/src/Shutdown.cpp)
  set_property(TARGET sentinel_core PROPERTY SOURCES ${sentinel_core_sources})
  target_compile_definitions(sentinel_core PRIVATE _POSIX_C_SOURCE=200809L)
endif()

if(SENTINEL_CORE_ONLY)
  if(SENTINEL_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
  endif()
  return()
endif()

# Phase 4: model inference (OpenCV for image handling, OpenVINO as the first backend).
find_package(OpenCV REQUIRED COMPONENTS core imgproc imgcodecs)
option(SENTINEL_WITH_OPENVINO "Build the OpenVINO backend (Intel CPU/iGPU)" ON)
option(SENTINEL_WITH_RKNN "Build the RKNN backend (Rockchip NPU; needs third_party/rknn, see scripts/fetch_rknn_sdk.sh)" OFF)
option(SENTINEL_RKNN_FAKE "Link the test double tests/fake_rknnrt.cpp instead of librknnrt (for host-side tests)" OFF)
add_library(sentinel_infer STATIC
  src/infer/src/BackendRegistry.cpp
  src/infer/src/ModelSet.cpp
  src/infer/src/DetectorEngine.cpp
  src/infer/src/OcrEngine.cpp
  src/pipeline/src/AlprPipeline.cpp
  src/pipeline/src/VehicleTracker.cpp
  src/pipeline/src/PlateReader.cpp
  src/ingest/src/MotionGate.cpp
  src/worker/src/Worker.cpp)
target_include_directories(sentinel_infer PUBLIC ${SENTINEL_INCLUDE_DIRS})
# SYSTEM: third-party headers are not held to our warning level.
target_include_directories(sentinel_infer SYSTEM PUBLIC ${OpenCV_INCLUDE_DIRS})
target_link_libraries(sentinel_infer PUBLIC sentinel_core ${OpenCV_LIBS})

if(SENTINEL_WITH_OPENVINO)
  find_package(OpenVINO REQUIRED COMPONENTS Runtime)
  target_sources(sentinel_infer PRIVATE src/infer/src/backends/OpenVinoModel.cpp)
  target_compile_definitions(sentinel_infer PUBLIC SENTINEL_HAVE_OPENVINO=1)
  target_link_libraries(sentinel_infer PUBLIC openvino::runtime)
endif()

if(SENTINEL_WITH_RKNN)
  set(SENTINEL_RKNN_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/third_party/rknn" CACHE PATH "RKNN SDK (include/, lib/aarch64/)")
  target_sources(sentinel_infer PRIVATE src/infer/src/backends/RknnModel.cpp)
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


# Phase 5b: RabbitMQ transport (rabbitmq-c).
find_package(PkgConfig REQUIRED)
pkg_check_modules(RABBITMQ REQUIRED IMPORTED_TARGET librabbitmq)
add_library(sentinel_amqp STATIC src/worker/src/AmqpTransport.cpp)
target_include_directories(sentinel_amqp PUBLIC ${SENTINEL_INCLUDE_DIRS})
target_link_libraries(sentinel_amqp PUBLIC sentinel_core PkgConfig::RABBITMQ)

# Phase 6: the edge service (libav ingestion + motion gate + inference + RabbitMQ / MQTT output).
pkg_check_modules(FFMPEG REQUIRED IMPORTED_TARGET libavformat libavcodec libswscale libavutil)
find_package(CURL REQUIRED)
find_package(PahoMqttCpp REQUIRED)
add_library(sentinel_edge_lib STATIC
  src/ingest/src/FfmpegSource.cpp
  src/edge/src/CameraDirectory.cpp
  src/edge/src/CameraSelection.cpp
  src/edge/src/directory/ApiDirectory.cpp
  src/edge/src/directory/StaticDirectory.cpp
  src/edge/src/EdgeConfig.cpp
  src/edge/src/EdgeService.cpp
  src/edge/src/CameraReader.cpp
  src/edge/src/EventPublisher.cpp
  src/edge/src/sinks/EventSinks.cpp
  src/edge/src/sinks/AmqpEventSink.cpp
  src/edge/src/sinks/MqttEventSink.cpp
  src/edge/src/sinks/CompositeSink.cpp
  src/edge/src/FramePreview.cpp)
target_include_directories(sentinel_edge_lib PUBLIC ${SENTINEL_INCLUDE_DIRS})
target_link_libraries(sentinel_edge_lib PUBLIC sentinel_infer sentinel_amqp PkgConfig::FFMPEG CURL::libcurl
                      PahoMqttCpp::paho-mqttpp3)

add_executable(sentinel_edge apps/sentinel_edge/main.cpp)
target_link_libraries(sentinel_edge PRIVATE sentinel_edge_lib)

if(SENTINEL_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
