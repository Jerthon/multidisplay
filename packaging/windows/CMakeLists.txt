# As partes do Qt que a janela usa. O Qt traz uma ferramenta para isso, mas ela só roda no Windows. Fica em
# uma pasta do CMake só sua: o que o Qt define ao ser procurado atrapalharia o resto da compilação.
find_package(Qt6 REQUIRED COMPONENTS Core Qml)
set(MD_QT "${QT6_INSTALL_PREFIX}")

# O que o Qt carrega em execução, sem aparecer entre as dependências do programa.
foreach(plugin platforms/qwindows styles/qmodernwindowsstyle imageformats/qsvg iconengines/qsvgicon)
  get_filename_component(folder ${plugin} DIRECTORY)
  install(FILES "${MD_QT}/${QT6_INSTALL_PLUGINS}/${plugin}.dll" DESTINATION plugins/${folder})
endforeach()

# Os módulos citados nos arquivos QML, e os que estes citam.
get_target_property(scanner Qt6::qmlimportscanner LOCATION)
execute_process(
  COMMAND "${scanner}" -rootPath "${PROJECT_SOURCE_DIR}/host/ui/qml"
    -importPath "${MD_QT}/${QT6_INSTALL_QML}"
  OUTPUT_VARIABLE imports COMMAND_ERROR_IS_FATAL ANY)
string(JSON last LENGTH "${imports}")
math(EXPR last "${last} - 1")
foreach(index RANGE ${last})
  string(JSON folder ERROR_VARIABLE absent GET "${imports}" ${index} relativePath)
  if(absent)
    continue()
  endif()
  # Só o módulo: os que moram dentro da pasta dele entram pela própria vez, se forem usados.
  file(GLOB files "${MD_QT}/${QT6_INSTALL_QML}/${folder}/*")
  foreach(file IN LISTS files)
    if(NOT IS_DIRECTORY "${file}" AND NOT file MATCHES "\\.(qmltypes|a|prl)$")
      install(FILES "${file}" DESTINATION qml/${folder})
    endif()
  endforeach()
endforeach()
install(FILES qt.conf DESTINATION .)

# As bibliotecas de tudo o que foi reunido.
configure_file(bibliotecas.cmake.in bibliotecas.cmake @ONLY)
install(SCRIPT "${CMAKE_CURRENT_BINARY_DIR}/bibliotecas.cmake")
