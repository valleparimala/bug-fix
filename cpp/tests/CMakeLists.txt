find_package(GTest REQUIRED)
find_package(nlohmann_json 3.2.0 REQUIRED)

add_executable(sentinel_tests
  GoldenData.cpp
  test_config.cpp
  test_geometry.cpp
  test_nms.cpp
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

include(GoogleTest)
gtest_discover_tests(sentinel_tests)
