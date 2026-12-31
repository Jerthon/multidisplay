# Motor do aparelho, comum ao Android e ao aparelho simulado dos testes.
add_library(md_device STATIC
  src/engine.cpp
  src/snapshot.cpp)
add_library(md::device ALIAS md_device)

target_include_directories(md_device PUBLIC include)
target_link_libraries(md_device
  PUBLIC md::transport
  PRIVATE nlohmann_json::nlohmann_json md_warnings)
