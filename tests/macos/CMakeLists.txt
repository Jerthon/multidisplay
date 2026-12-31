# Partes do macOS que dispensam permissões e tela.
md_add_test(macos_tests
  SOURCES
    encoder_test.cpp
    mouse_touch_test.cpp
    system_test.cpp
  LIBS md::macos "-framework ApplicationServices" "-framework CoreMedia")
target_include_directories(macos_tests PRIVATE
  ${PROJECT_SOURCE_DIR}/tests/support/macos ${PROJECT_SOURCE_DIR}/platform/macos/src)

# Janela que cobre a tela virtual, pinta quatro cores e relata os toques recebidos.
add_executable(touch_window touch_window.mm)
set_source_files_properties(touch_window.mm PROPERTIES COMPILE_OPTIONS -fobjc-arc)
target_link_libraries(touch_window PRIVATE "-framework AppKit" md_warnings)

# O computador completo contra um aparelho simulado. Por alguns segundos, cria telas e mexe no mouse.
add_executable(macos_desktop_tests desktop_test.cpp ../support/webrtc_main.cpp)
target_include_directories(macos_desktop_tests PRIVATE
  ${PROJECT_SOURCE_DIR}/tests/support ${PROJECT_SOURCE_DIR}/tests/support/macos
  ${PROJECT_SOURCE_DIR}/platform/macos/src)
target_compile_definitions(macos_desktop_tests PRIVATE
  MD_TOUCH_WINDOW="$<TARGET_FILE:touch_window>")
target_link_libraries(macos_desktop_tests PRIVATE
  md::macos md::device "-framework CoreAudio" "-framework CoreMedia" md_warnings GTest::gmock_main)
add_dependencies(macos_desktop_tests touch_window)
# O processo que segura a tela virtual é procurado ao lado de quem o chama.
set_target_properties(macos_desktop_tests PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY ${PROJECT_BINARY_DIR}/host/agent)
# Um por vez e sem nada ao lado: dividem a mesma área de trabalho e medem o que acontece nela.
gtest_discover_tests(macos_desktop_tests
  PROPERTIES TIMEOUT 120 RUN_SERIAL ON DISCOVERY_TIMEOUT 60)
