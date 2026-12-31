# O que o pacote precisa saber do Qt. Fica em uma pasta do CMake só sua, porque o que o Qt define ao ser
# procurado atrapalharia o resto da compilação.
find_package(Qt6 REQUIRED COMPONENTS Core)

# O Qt chega já compilado e sem os textos das licenças dele. A LGPL é um complemento da GPL, e as duas
# precisam acompanhar o programa.
md_notice("Qt ${Qt6_VERSION}"
  "https://download.qt.io/archive/qt/\nO que vai dentro dele: https://doc.qt.io/qt-6/licenses-used-in-qt.html"
  "${PROJECT_SOURCE_DIR}/packaging/licencas/lgpl-3.0.txt")
md_notice("GPL 3, que a LGPL complementa" https://www.gnu.org/licenses/
  "${PROJECT_SOURCE_DIR}/packaging/licencas/gpl-3.0.txt")

get_target_property(tool Qt6::macdeployqt LOCATION)
set(CPACK_MD_MACDEPLOYQT "${tool}" PARENT_SCOPE)
