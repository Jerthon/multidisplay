# Telas do computador contra um agente simulado, sem servidor gráfico.
# Os componentes da interface também: o CMake só os enxerga na pasta que os procura.
find_package(Qt6 REQUIRED COMPONENTS Test Network Quick QuickControls2)
qt_add_executable(ui_tests ui_test.cpp)
set_target_properties(ui_tests PROPERTIES AUTOMOC ON)
target_link_libraries(ui_tests PRIVATE md_ui md_uiplugin Qt6::Test nlohmann_json::nlohmann_json md_warnings)
target_compile_definitions(ui_tests PRIVATE MD_VERSION="${PROJECT_VERSION}")
# Em uma pasta própria: ao lado dos ensaios, a janela o encontraria antes da hora.
add_executable(fake_agent fake_agent.cpp)
target_link_libraries(fake_agent PRIVATE md_standalone md_warnings)
set_target_properties(fake_agent PROPERTIES
  OUTPUT_NAME multidisplay-agent RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/agente)
add_dependencies(ui_tests fake_agent)
md_install_test(ui_tests)
if(WIN32)
  # O Qt do programa instalado não traz estas duas partes.
  install(FILES $<TARGET_FILE:Qt6::Test> DESTINATION . COMPONENT ensaio EXCLUDE_FROM_ALL)
  install(FILES "${QT6_INSTALL_PREFIX}/${QT6_INSTALL_PLUGINS}/platforms/qoffscreen.dll"
    DESTINATION platforms COMPONENT ensaio EXCLUDE_FROM_ALL)
  install(TARGETS fake_agent RUNTIME DESTINATION agente COMPONENT ensaio EXCLUDE_FROM_ALL)
endif()
add_test(NAME ui_tests COMMAND ui_tests)
set_tests_properties(ui_tests PROPERTIES TIMEOUT 120 ENVIRONMENT
  "QT_QPA_PLATFORM=offscreen;QT_QUICK_BACKEND=software;LC_ALL=C.UTF-8;LSAN_OPTIONS=suppressions=${CMAKE_CURRENT_SOURCE_DIR}/lsan.supp")
