# Núcleo portátil: protocolo, sessão, filas, relógios, adaptação e métricas.
# Não depende de sistema operacional nem de biblioteca de mídia.
add_library(md_core STATIC
  src/arrangement.cpp
  src/clock.cpp
  src/clock_sync.cpp
  src/executor.cpp
  src/features.cpp
  src/log.cpp
  src/messages.cpp
  src/metrics.cpp
  src/mux.cpp
  src/quality.cpp
  src/session.cpp
  src/touch.cpp
  src/types.cpp
  src/viewport.cpp)
add_library(md::core ALIAS md_core)

target_compile_definitions(md_core PUBLIC MD_VERSION="${PROJECT_VERSION}")
target_include_directories(md_core PUBLIC include)
target_link_libraries(md_core
  PUBLIC Threads::Threads
  PRIVATE nlohmann_json::nlohmann_json md_warnings)
if(WIN32)
  target_link_libraries(md_core PRIVATE winmm)
endif()
