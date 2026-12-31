# Chamado pelo CPack depois de reunir os arquivos em CPACK_TEMPORARY_DIRECTORY.
set(output "${CPACK_PACKAGE_DIRECTORY}/${CPACK_PACKAGE_FILE_NAME}.dmg")
execute_process(
  COMMAND "${CMAKE_CURRENT_LIST_DIR}/bundle.sh" "${CPACK_TEMPORARY_DIRECTORY}" "${CPACK_MD_MACDEPLOYQT}"
    "${output}"
  COMMAND_ERROR_IS_FATAL ANY)
set(CPACK_EXTERNAL_BUILT_PACKAGES "${output}")
