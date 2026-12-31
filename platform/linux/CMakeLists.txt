# Integração com o Linux: portal, EIS, PipeWire, GStreamer, cofre, rede e cabo USB.
find_package(PkgConfig REQUIRED)
pkg_check_modules(SYSTEMD REQUIRED IMPORTED_TARGET libsystemd)
pkg_check_modules(EI REQUIRED IMPORTED_TARGET libei-1.0>=1.4)
pkg_check_modules(PIPEWIRE REQUIRED IMPORTED_TARGET libpipewire-0.3>=1.2)
pkg_check_modules(GSTREAMER REQUIRED IMPORTED_TARGET
  gstreamer-1.0>=1.22 gstreamer-app-1.0 gstreamer-video-1.0)

pkg_check_modules(SECRET REQUIRED IMPORTED_TARGET libsecret-1)

add_library(md_linux STATIC
  src/dbus.cpp
  src/diagnostics.cpp
  src/ei_channel.cpp
  src/eis_touch.cpp
  src/kwin_touch.cpp
  src/layout_gnome.cpp
  src/layout_kde.cpp
  src/loopback.cpp
  src/network.cpp
  src/pipewire_nodes.cpp
  src/platform.cpp
  src/portal.cpp
  src/process.cpp
  src/screen.cpp
  src/screen_touch.cpp
  src/session_watch.cpp
  src/vault.cpp
  src/video.cpp)
add_library(md::linux ALIAS md_linux)
add_library(md::system ALIAS md_linux)

target_include_directories(md_linux PUBLIC include)
target_link_libraries(md_linux
  PUBLIC md::host
  PRIVATE nlohmann_json::nlohmann_json PkgConfig::SYSTEMD PkgConfig::EI
          PkgConfig::PIPEWIRE PkgConfig::GSTREAMER PkgConfig::SECRET md_warnings)
# As macros do SPA usam extensões do C que o -Wpedantic e o -Wconversion rejeitam.
set_source_files_properties(src/pipewire_nodes.cpp PROPERTIES COMPILE_OPTIONS
  "-Wno-pedantic;-Wno-conversion;-Wno-missing-field-initializers;-Wno-shadow")
if(MD_TEST_HOOKS)
  target_compile_definitions(md_linux PRIVATE MD_TEST_HOOKS)
endif()
