# Integração com o Windows: monitor virtual, captura, codecs, som, câmera, cofre e rede.

# O mínimo do Win32 que o agente, a janela, o serviço das telas e a câmera dividem.
add_library(md_windows_base STATIC
  src/camera_pipe.cpp
  src/pipe_server.cpp
  src/win32.cpp)
add_library(md::windows_base ALIAS md_windows_base)
target_include_directories(md_windows_base PUBLIC
  include ${PROJECT_SOURCE_DIR}/core/include ${PROJECT_SOURCE_DIR}/media/include)
target_link_libraries(md_windows_base PUBLIC advapi32 PRIVATE md_warnings)

# O que o agente e a câmera usam do Media Foundation.
add_library(md_windows_media STATIC src/media_foundation.cpp)
target_link_libraries(md_windows_media
  PUBLIC md::media md::windows_base mfuuid ole32 strmiids uuid
  PRIVATE md_warnings)

add_library(md_windows STATIC
  src/camera_feed.cpp
  src/diagnostics.cpp
  src/displays.cpp
  src/duplication.cpp
  src/endpoints.cpp
  src/h264_decoder.cpp
  src/h264_encoder.cpp
  src/monitor.cpp
  src/network.cpp
  src/platform.cpp
  src/screen.cpp
  src/screen_encoder.cpp
  src/screen_touch.cpp
  src/session_watch.cpp
  src/sound.cpp
  src/vault.cpp
  src/virtual_camera.cpp
  src/webcam.cpp)
add_library(md::system ALIAS md_windows)
target_link_libraries(md_windows
  PUBLIC md::host
  PRIVATE
    md_windows_media md::windows_base
    avrt cfgmgr32 d3d11 dnsapi dxgi dxguid iphlpapi ksuser shell32 winmm ws2_32 wtsapi32
    md_warnings)

# O serviço que cria as telas é a única parte com privilégios, e leva só o indispensável.
add_executable(multidisplay-service
  service/driver.cpp
  service/main.cpp
  service/monitors.cpp
  service/server.cpp)
target_link_libraries(multidisplay-service PRIVATE
  md::windows_base cfgmgr32 setupapi md_standalone md_warnings)
target_link_options(multidisplay-service PRIVATE -municode)
md_describe(multidisplay-service "MultiDisplay: telas dos aparelhos")

# A câmera que os programas enxergam, carregada pelo próprio Windows. A parte separada é a que os testes
# conseguem usar fora dele.
add_library(md_windows_camera STATIC
  camera/source.cpp
  camera/stream.cpp)
target_include_directories(md_windows_camera PUBLIC camera)
target_link_libraries(md_windows_camera PUBLIC md_windows_media mfplat PRIVATE md_warnings)

add_library(multidisplay-camera MODULE
  camera/activator.cpp
  camera/library.cpp
  camera/library.def)
set_target_properties(multidisplay-camera PROPERTIES PREFIX "")
target_link_libraries(multidisplay-camera PRIVATE
  md_windows_camera mfsensorgroup md_standalone md_warnings)
md_describe(multidisplay-camera "MultiDisplay: câmera do aparelho")
