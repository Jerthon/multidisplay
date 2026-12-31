# Motor do aparelho contra um computador simulado.
md_add_test(device_tests
  SOURCES engine_test.cpp ../support/webrtc_main.cpp
  LIBS md::device nlohmann_json::nlohmann_json)
target_compile_definitions(device_tests PRIVATE MD_FIXTURES="${PROJECT_SOURCE_DIR}/tests/fixtures")
