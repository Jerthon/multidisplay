# Partes do Windows que dispensam o driver, o serviço e a câmera instalados.
# Um por vez: os nomes do serviço e da câmera valem para o computador todo, e um teste atenderia o outro.
md_add_test(windows_tests ONE_BY_ONE
  SOURCES
    camera_test.cpp
    media_test.cpp
    service_test.cpp
    system_test.cpp
    # O serviço é um programa à parte, e esta é a porta de entrada dele.
    ${PROJECT_SOURCE_DIR}/platform/windows/service/server.cpp
  LIBS md::system md::windows_base md_windows_camera mf mfplat mfreadwrite wtsapi32)
target_include_directories(windows_tests PRIVATE
  ${PROJECT_SOURCE_DIR}/platform/windows/src ${PROJECT_SOURCE_DIR}/platform/windows/service)

# Sessão completa em um Windows de verdade, com o MultiDisplay instalado. Usado por lifecycle.ps1.
add_executable(session_probe session_probe.cpp)
target_include_directories(session_probe PRIVATE
  ${PROJECT_SOURCE_DIR}/tests/support ${PROJECT_SOURCE_DIR}/tests/support/windows
  ${PROJECT_SOURCE_DIR}/platform/windows/src)
target_link_libraries(session_probe PRIVATE
  md::system md::device md_windows_media mf mfplat mfreadwrite md_standalone md_warnings)
md_install_test(session_probe)

# A janela que cobre a tela do aparelho, a mesma dos ensaios do Linux.
if(TARGET md_ui)
  find_package(Qt6 REQUIRED COMPONENTS Gui)
  add_executable(touch_window ${PROJECT_SOURCE_DIR}/tests/desktop/touch_window.cpp)
  target_link_libraries(touch_window PRIVATE Qt6::Gui)
  md_install_test(touch_window)
endif()
