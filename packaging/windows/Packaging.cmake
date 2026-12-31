# Instalador do Windows: reúne os programas, o driver das telas e as partes do Qt que a janela usa, e o
# NSIS faz deles um arquivo só.
include(Notices)
set(MD_PACKAGING "${CMAKE_CURRENT_LIST_DIR}")

install(TARGETS multidisplay-agent multidisplayctl multidisplay-service multidisplay-camera
  RUNTIME DESTINATION . LIBRARY DESTINATION .)

# O Windows só aceita o driver com os três arquivos exatamente como foram assinados.
md_fetch_sources(driver ${MD_DRIVER_URL} ${MD_DRIVER_SHA256})
install(FILES "${driver_SOURCE_DIR}/MttVDD.inf" "${driver_SOURCE_DIR}/MttVDD.cat"
  "${driver_SOURCE_DIR}/MttVDD.dll" DESTINATION driver)
md_notice("Virtual Display Driver" "${MD_DRIVER_URL}"
  "${PROJECT_SOURCE_DIR}/packaging/licencas/virtual-display-driver.txt")

if(MD_BUILD_UI)
  install(TARGETS multidisplay qrencode RUNTIME DESTINATION .)
  add_subdirectory(packaging/windows)
endif()
install(FILES "${MD_NOTICE}" DESTINATION licencas RENAME multidisplay.txt)

set(CPACK_GENERATOR External)
set(CPACK_EXTERNAL_ENABLE_STAGING ON)
set(CPACK_MONOLITHIC_INSTALL ON)
set(CPACK_EXTERNAL_PACKAGE_SCRIPT "${MD_PACKAGING}/instalador.cmake")
set(CPACK_PACKAGE_NAME MultiDisplay)
set(CPACK_PACKAGE_FILE_NAME "MultiDisplay-${PROJECT_VERSION}-windows-x64")
set(CPACK_STRIP_FILES ON)
set(CPACK_VERBATIM_VARIABLES ON)
include(CPack)
