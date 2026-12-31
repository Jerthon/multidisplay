# Interface do computador em Qt 6 e QML.
find_package(Qt6 6.5 REQUIRED COMPONENTS Network Quick QuickControls2 Widgets)
qt_standard_project_setup(REQUIRES 6.5)

file(GLOB MD_QML_FILES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} CONFIGURE_DEPENDS qml/*.qml)
foreach(file IN LISTS MD_QML_FILES)
  # Na raiz do módulo, cada tela enxerga as demais e os tipos em C++ sem importação explícita.
  get_filename_component(name ${file} NAME)
  set_source_files_properties(${file} PROPERTIES QT_RESOURCE_ALIAS ${name})
endforeach()
set_source_files_properties(qml/Theme.qml qml/Texts.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

# Biblioteca separada do executável para que os ensaios carreguem as mesmas telas.
qt_add_library(md_ui STATIC)
# Em pasta própria: o disco do Mac não distingue maiúsculas, e ela colidiria com o programa.
qt_add_qml_module(md_ui
  URI MultiDisplay
  VERSION 1.0
  OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/modulo/MultiDisplay
  SOURCES
    src/agent_client.cpp src/agent_client.hpp
    src/camera_preview.cpp src/camera_preview.hpp
    src/desk_geometry.cpp src/desk_geometry.hpp
    src/displays.cpp src/displays.hpp
    src/qr_code.cpp src/qr_code.hpp
  QML_FILES ${MD_QML_FILES})
target_include_directories(md_ui PUBLIC src)
target_compile_definitions(md_ui PRIVATE
  MD_VERSION="${PROJECT_VERSION}" MD_PROGRAM_SUFFIX="${CMAKE_EXECUTABLE_SUFFIX}")
target_link_libraries(md_ui
  PUBLIC Qt6::Network Qt6::Quick Qt6::QuickControls2 md::ipc
  PRIVATE md::core md_qrencode)
# O que muda de um sistema para outro.
target_sources(md_ui PRIVATE
  src/camera_feed.hpp src/${MD_SYSTEM}/camera_feed.cpp src/${MD_SYSTEM}/native_display.cpp)
if(MD_SYSTEM STREQUAL "linux")
  pkg_check_modules(UI_GSTREAMER REQUIRED IMPORTED_TARGET gstreamer-1.0 gstreamer-app-1.0)
  target_link_libraries(md_ui PRIVATE PkgConfig::UI_GSTREAMER)
else()
  target_link_libraries(md_ui PRIVATE md::${MD_SYSTEM}_base)
endif()

# Marca do produto, usada como está na pasta assets.
set(MD_BRAND "${PROJECT_SOURCE_DIR}/assets")
set_source_files_properties(${MD_BRAND}/icones/128.png PROPERTIES QT_RESOURCE_ALIAS icone.png)
qt_add_resources(md_ui marca PREFIX /marca BASE ${MD_BRAND}
  FILES
    ${MD_BRAND}/icones/128.png
    ${MD_BRAND}/logo-fundo-claro.svg
    ${MD_BRAND}/logo-fundo-escuro.svg)

qt_add_executable(multidisplay src/main.cpp src/tray.cpp src/tray.hpp)
target_compile_definitions(multidisplay PRIVATE MD_VERSION="${PROJECT_VERSION}")
target_link_libraries(multidisplay PRIVATE md_ui md_uiplugin Qt6::Widgets md_warnings)
if(APPLE)
  # A janela mostra imagens SVG, e é por esta ligação que o macdeployqt sabe levar o leitor delas.
  find_package(Qt6 6.5 REQUIRED COMPONENTS Svg)
  target_link_libraries(multidisplay PRIVATE Qt6::Svg)
endif()
set_target_properties(multidisplay PROPERTIES WIN32_EXECUTABLE ON)
md_describe(multidisplay "MultiDisplay")
