# Reúne as licenças do que vai dentro dos programas, que pedem que o texto delas os acompanhe. Ele vem dos
# próprios fontes, e por isso é sempre o da versão fixada em Versions.cmake.
set(MD_NOTICE "${PROJECT_BINARY_DIR}/licencas.txt")
# A Apache 2.0 pede que o NOTICE, com o nome de quem tem os direitos, acompanhe o texto dela.
file(READ "${PROJECT_SOURCE_DIR}/NOTICE" notice)
file(READ "${PROJECT_SOURCE_DIR}/LICENSE" text)
file(WRITE "${MD_NOTICE}" "${notice}${PROJECT_HOMEPAGE_URL}\n${text}
Os programas levam com eles os componentes abaixo, usados sem modificações. O código-fonte de cada um está no
endereço indicado.\n")
function(md_notice name url file)
  file(READ "${file}" text)
  file(APPEND "${MD_NOTICE}" "\n----------------------------------------\n\n${name}\n${url}\n\n${text}")
endfunction()

set(folder "${libdatachannel_SOURCE_DIR}")
md_notice("libdatachannel" "${MD_LIBDATACHANNEL_REPOSITORY} ${MD_LIBDATACHANNEL_COMMIT}" "${folder}/LICENSE")
md_notice("libjuice" https://github.com/paullouisageneau/libjuice "${folder}/deps/libjuice/LICENSE")
md_notice("libsrtp" https://github.com/cisco/libsrtp "${folder}/deps/libsrtp/LICENSE")
md_notice("usrsctp" https://github.com/sctplab/usrsctp "${folder}/deps/usrsctp/LICENSE.md")
md_notice("plog" https://github.com/SergiusTheBest/plog "${folder}/deps/plog/LICENSE")
md_notice("JSON for Modern C++" https://github.com/nlohmann/json "${folder}/deps/json/LICENSE.MIT")
if(NOT MD_SYSTEM_LIBRARIES)
  # A da OpenSSL não acompanha a biblioteca compilada, e por isso o texto fica junto daqui.
  md_notice("OpenSSL" https://www.openssl.org/source/ "${PROJECT_SOURCE_DIR}/packaging/licencas/openssl.txt")
  md_notice("Opus" ${MD_OPUS_URL} "${opus_SOURCE_DIR}/COPYING")
  if(TARGET qrencode)
    md_notice("libqrencode" ${MD_QRENCODE_URL} "${libqrencode_SOURCE_DIR}/COPYING")
  endif()
  if(TARGET usb-1.0)
    md_notice("libusb" ${MD_LIBUSB_URL} "${libusb_SOURCE_DIR}/COPYING")
  endif()
endif()
