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
  test_event_gate.cpp)
target_link_libraries(sentinel_tests PRIVATE sentinel_core GTest::gtest_main
                      nlohmann_json::nlohmann_json)
target_compile_definitions(sentinel_tests PRIVATE
  SENTINEL_GOLDEN_PATH="${CMAKE_CURRENT_SOURCE_DIR}/golden/golden.json")
gtest_discover_tests(sentinel_tests)

# Inference tests (phase 4). Model-dependent cases skip themselves when cpp/models/*.onnx is
# absent (models come from the private weights: run dev.ps1 export).
add_executable(sentinel_infer_tests test_infer.cpp test_engines_fake.cpp test_pipeline_fake.cpp
               test_e2e.cpp test_worker.cpp)
target_link_libraries(sentinel_infer_tests PRIVATE sentinel_infer sentinel_amqp GTest::gtest_main
                      nlohmann_json::nlohmann_json)
target_compile_definitions(sentinel_infer_tests PRIVATE
  SENTINEL_TESTS_DIR="${CMAKE_CURRENT_SOURCE_DIR}"
  SENTINEL_MODELS_DIR="${CMAKE_SOURCE_DIR}/models")
gtest_discover_tests(sentinel_infer_tests)
