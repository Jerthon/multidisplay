# Motor do computador contra o motor real do aparelho.
md_add_test(host_tests
  SOURCES desk_test.cpp engine_test.cpp settings_test.cpp ../support/webrtc_main.cpp
  LIBS md::host md::device nlohmann_json::nlohmann_json)
