# Chamado pelo CPack depois de reunir os arquivos em CPACK_TEMPORARY_DIRECTORY.
set(output "${CPACK_PACKAGE_DIRECTORY}/${CPACK_PACKAGE_FILE_NAME}.exe")
set(side "${CPACK_TOPLEVEL_DIRECTORY}/lateral.bmp")

# A imagem ao lado do texto. Tem o dobro do tamanho padrão, para telas de alta definição.
execute_process(
  COMMAND magick -size 328x628 "xc:#F1F6FC" "${CMAKE_CURRENT_LIST_DIR}/../../assets/icones/192.png"
    -gravity center -composite -type TrueColor "BMP3:${side}"
  COMMAND_ERROR_IS_FATAL ANY)
execute_process(
  COMMAND makensis -V2 -WX -INPUTCHARSET UTF8 "-DVERSAO=${CPACK_PACKAGE_VERSION}"
    "-DARQUIVOS=${CPACK_TEMPORARY_DIRECTORY}" "-DLATERAL=${side}" "-DSAIDA=${output}"
    "${CMAKE_CURRENT_LIST_DIR}/instalador.nsi"
  COMMAND_ERROR_IS_FATAL ANY)
set(CPACK_EXTERNAL_BUILT_PACKAGES "${output}")
