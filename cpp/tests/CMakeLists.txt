find_package(GTest REQUIRED)
find_package(nlohmann_json 3.2.0 REQUIRED)

include(GoogleTest)

# Logic tests (phases 1-3): no model files, no inference runtime needed at run time.
add_executable(sentinel_tests
  GoldenData.cpp
  test_config.cpp
  test_geometry.cpp
  test_nms.cpp
  test_multiclass_nms.cpp
  test_assignment.cpp
  test_bytetrack.cpp
  test_plate_text.cpp
  test_plate_selector.cpp
  test_plate_voter.cpp
  test_vehicle_registry.cpp
  test_event_gate.cpp
  test_frame_budget.cpp
  test_log.cpp
  test_bounded_queue.cpp
  test_parked_detector.cpp
  test_plate_consensus.cpp)
target_link_libraries(sentinel_tests PRIVATE sentinel_core GTest::gtest_main
                      nlohmann_json::nlohmann_json)
target_compile_definitions(sentinel_tests PRIVATE
  SENTINEL_GOLDEN_PATH="${CMAKE_CURRENT_SOURCE_DIR}/golden/golden.json")
gtest_discover_tests(sentinel_tests)

if(SENTINEL_CORE_ONLY)
  return()
endif()

# Inference tests (phase 4). Model-dependent cases skip themselves when cpp/models/*.onnx is
# absent (models come from the private weights: run dev.ps1 export).
add_executable(sentinel_infer_tests test_pipeline_parts.cpp test_infer.cpp test_engines_fake.cpp test_pipeline_fake.cpp
               test_e2e.cpp test_worker.cpp test_motion_gate.cpp)
target_link_libraries(sentinel_infer_tests PRIVATE sentinel_infer sentinel_amqp GTest::gtest_main
                      nlohmann_json::nlohmann_json)
target_compile_definitions(sentinel_infer_tests PRIVATE
  SENTINEL_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  SENTINEL_MODELS_DIR="${CMAKE_SOURCE_DIR}/models")
gtest_discover_tests(sentinel_infer_tests)

# Phase 6: ingestion + edge service (fake cameras / fake models; real libav on a generated video).
# videoio is only used by the tests (VideoWriter makes a small test video); not a runtime dependency.
find_package(OpenCV REQUIRED COMPONENTS videoio)
add_executable(sentinel_edge_tests test_event_publisher.cpp test_edge.cpp test_frame_source.cpp test_edge_config.cpp test_frame_preview.cpp)
target_include_directories(sentinel_edge_tests SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(sentinel_edge_tests PRIVATE sentinel_edge_lib opencv_videoio GTest::gtest_main
                      nlohmann_json::nlohmann_json)
gtest_discover_tests(sentinel_edge_tests)

# Backend selection + RKNN backend (the latter against the runtime test double).
add_executable(sentinel_backend_tests test_model_loader.cpp)
target_link_libraries(sentinel_backend_tests PRIVATE sentinel_infer GTest::gtest_main)
if(SENTINEL_WITH_RKNN AND SENTINEL_RKNN_FAKE)
  target_sources(sentinel_backend_tests PRIVATE test_rknn_backend.cpp)
  target_include_directories(sentinel_backend_tests SYSTEM PRIVATE "${SENTINEL_RKNN_ROOT}/include")
  target_include_directories(sentinel_backend_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
endif()
gtest_discover_tests(sentinel_backend_tests)
