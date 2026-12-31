# Integração com o macOS: tela virtual, captura, toque, som, cofre e rede.

# As telas ligadas ao computador, que o agente, a janela e o programa de cada tela virtual precisam chamar
# pelos mesmos nomes.
add_library(md_macos_base STATIC src/displays.cpp src/process.cpp)
add_library(md::macos_base ALIAS md_macos_base)
target_include_directories(md_macos_base PUBLIC include)
target_link_libraries(md_macos_base
  PUBLIC md::core "-framework CoreFoundation" "-framework CoreGraphics"
  PRIVATE "-framework ColorSync" md_warnings)

# Uma tela virtual só some quando termina o processo que a criou, e por isso cada uma tem o seu. O mesmo
# programa faz as mudanças nas telas, também em processos à parte.
add_executable(multidisplay-display display/main.mm)
target_include_directories(multidisplay-display PRIVATE src)
target_link_libraries(multidisplay-display PRIVATE
  md::macos_base "-framework Foundation" md_warnings)
# O agente procura por ele ao lado de si mesmo.
set_target_properties(multidisplay-display PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/host/agent)

add_library(md_macos STATIC
  src/capture.mm
  src/diagnostics.cpp
  src/h264_encoder.cpp
  src/layout.cpp
  src/microphone.cpp
  src/mouse_touch.cpp
  src/network.cpp
  src/platform.cpp
  src/screen.cpp
  src/session_watch.cpp
  src/speakers.mm
  src/test_tone.cpp
  src/vault.cpp
  src/video.mm
  src/virtual_display.cpp)
add_library(md::macos ALIAS md_macos)
add_library(md::system ALIAS md_macos)
add_dependencies(md_macos multidisplay-display)
target_link_libraries(md_macos
  PUBLIC md::host md::macos_base "-framework CoreVideo" "-framework VideoToolbox"
  PRIVATE md_warnings
          "-framework ApplicationServices"
          "-framework AudioToolbox"
          "-framework CoreAudio"
          "-framework CoreMedia"
          "-framework Foundation"
          "-framework IOKit"
          "-framework ScreenCaptureKit"
          "-framework Security"
          "-framework SystemConfiguration")

# O que é em Objective-C++ passa pelo mesmo compilador, que solta sozinho os objetos dele.
set_source_files_properties(display/main.mm src/capture.mm src/speakers.mm src/video.mm
  PROPERTIES COMPILE_OPTIONS -fobjc-arc)
