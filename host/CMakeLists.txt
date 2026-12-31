# Motor do Host, comum aos sistemas operacionais do computador.
add_library(md_host STATIC
  src/desk.cpp
  src/engine.cpp
  src/session.cpp
  src/settings.cpp
  src/snapshot.cpp)
add_library(md::host ALIAS md_host)

target_include_directories(md_host PUBLIC include)
target_link_libraries(md_host
  PUBLIC md::transport
  PRIVATE nlohmann_json::nlohmann_json md_warnings)
