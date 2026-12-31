# Aplicativo do macOS e o .dmg que o entrega. O CPack reúne os programas em um MultiDisplay.app, e o
# bundle.sh põe nele o Qt e a assinatura.
if(NOT MD_BUILD_UI)
  return()
endif()
include(Notices)
set(MD_PACKAGING "${CMAKE_CURRENT_LIST_DIR}")
add_subdirectory(packaging/macos)

set(contents MultiDisplay.app/Contents)
install(TARGETS multidisplay multidisplay-agent multidisplayctl multidisplay-display
  RUNTIME DESTINATION ${contents}/MacOS)
# As duas bibliotecas que vão em arquivos separados.
install(TARGETS usb-1.0 qrencode LIBRARY DESTINATION ${contents}/Frameworks)
set_target_properties(multidisplay multidisplay-agent PROPERTIES
  INSTALL_RPATH "@executable_path/../Frameworks")
configure_file("${MD_PACKAGING}/Info.plist.in" "${PROJECT_BINARY_DIR}/Info.plist" @ONLY)
install(FILES "${PROJECT_BINARY_DIR}/Info.plist" DESTINATION ${contents})
install(FILES "${MD_NOTICE}" DESTINATION ${contents}/Resources RENAME licencas.txt)

set(CPACK_GENERATOR External)
set(CPACK_EXTERNAL_ENABLE_STAGING ON)
set(CPACK_EXTERNAL_PACKAGE_SCRIPT "${MD_PACKAGING}/imagem.cmake")
set(CPACK_PACKAGE_NAME MultiDisplay)
set(CPACK_PACKAGE_FILE_NAME "MultiDisplay-${PROJECT_VERSION}-macos")
set(CPACK_STRIP_FILES ON)
set(CPACK_VERBATIM_VARIABLES ON)
include(CPack)
