# Instalação no Linux e pacotes RPM e DEB. Nenhum script roda na instalação: só se entregam arquivos.
include(GNUInstallDirs)
set(MD_PACKAGING "${CMAKE_CURRENT_LIST_DIR}")
set(MD_BRAND "${PROJECT_SOURCE_DIR}/assets")

install(TARGETS multidisplay-agent multidisplayctl RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES "${MD_PACKAGING}/multidisplay-agent.service"
  DESTINATION lib/systemd/user)
install(FILES "${MD_PACKAGING}/70-multidisplay.rules" DESTINATION lib/udev/rules.d)
install(FILES "${MD_PACKAGING}/multidisplay.firewalld.xml"
  DESTINATION lib/firewalld/services RENAME multidisplay.xml)

if(MD_BUILD_UI)
  install(TARGETS multidisplay RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
  install(FILES "${MD_PACKAGING}/br.multidisplay.Host.desktop"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
  foreach(size IN ITEMS 16 24 32 48 64 128 192 256 512)
    install(FILES "${MD_BRAND}/icones/${size}.png"
      DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/${size}x${size}/apps
      RENAME br.multidisplay.Host.png)
  endforeach()
  install(FILES "${MD_BRAND}/icone-fundo-claro.svg"
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps
    RENAME br.multidisplay.Host.svg)
endif()

# O pacote usa as bibliotecas do sistema em que foi compilado, então cada um só gera o próprio formato.
if(EXISTS "/etc/debian_version")
  set(CPACK_GENERATOR DEB)
  set(MD_NOTICE_FILE ${CMAKE_INSTALL_DATADIR}/doc/multidisplay-host/copyright)
else()
  set(CPACK_GENERATOR RPM)
  set(MD_NOTICE_FILE ${CMAKE_INSTALL_DATADIR}/licenses/multidisplay-host/LICENSE)
endif()

include(Notices)
get_filename_component(MD_NOTICE_FOLDER ${MD_NOTICE_FILE} DIRECTORY)
get_filename_component(MD_NOTICE_NAME ${MD_NOTICE_FILE} NAME)
install(FILES "${MD_NOTICE}" DESTINATION ${MD_NOTICE_FOLDER} RENAME ${MD_NOTICE_NAME})

set(CPACK_PACKAGE_NAME multidisplay-host)
set(CPACK_PACKAGE_VENDOR MultiDisplay)
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Celular ou tablet como segunda tela, som, microfone e câmera")
set(CPACK_PACKAGE_DESCRIPTION
"Transforma um celular ou tablet em um segundo monitor independente do computador, com
toque, alto-falante, microfone e webcam, pelo cabo USB ou pela rede local. Sem conta e sem nuvem.")
set(CPACK_PACKAGING_INSTALL_PREFIX /usr)
set(CPACK_STRIP_FILES ON)
set(CPACK_VERBATIM_VARIABLES ON)

set(CPACK_RPM_FILE_NAME RPM-DEFAULT)
set(CPACK_RPM_PACKAGE_RELEASE 1)
set(CPACK_RPM_PACKAGE_RELEASE_DIST ON)
# A do MultiDisplay e as do que vai dentro dos programas.
set(CPACK_RPM_PACKAGE_LICENSE "Apache-2.0 AND MPL-2.0 AND BSD-3-Clause AND MIT")
set(CPACK_RPM_USER_FILELIST "%license /usr/${MD_NOTICE_FILE}")
# Sem isto, o RPM sai com uma descrição padrão da ferramenta.
set(CPACK_RPM_PACKAGE_DESCRIPTION "${CPACK_PACKAGE_DESCRIPTION}")
# As bibliotecas ligadas ao binário são descobertas pelo rpm; aqui ficam as carregadas em execução.
set(CPACK_RPM_PACKAGE_REQUIRES
  "gstreamer1-plugins-base, gstreamer1-plugins-good, gstreamer1-plugins-bad-free, pipewire-gstreamer, qt6-qtdeclarative, qt6-qtsvg, xdg-desktop-portal")
# O kscreen-doctor posiciona a tela no KDE; em um computador com outro ambiente ele não faz falta.
set(CPACK_RPM_PACKAGE_RECOMMENDS
  "avahi, gstreamer1-plugin-openh264, (libkscreen if plasma-workspace)")
# Pastas que já pertencem a outros pacotes do sistema.
set(CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
  /usr/lib/systemd /usr/lib/systemd/user /usr/lib/udev /usr/lib/udev/rules.d
  /usr/lib/firewalld /usr/lib/firewalld/services /usr/share/applications /usr/share/licenses
  /usr/share/icons /usr/share/icons/hicolor /usr/share/icons/hicolor/scalable
  /usr/share/icons/hicolor/scalable/apps)
foreach(size IN ITEMS 16 24 32 48 64 128 192 256 512)
  list(APPEND CPACK_RPM_EXCLUDE_FROM_AUTO_FILELIST_ADDITION
    /usr/share/icons/hicolor/${size}x${size} /usr/share/icons/hicolor/${size}x${size}/apps)
endforeach()

set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION utils)
# O Debian exige um endereço, mas este não recebe mensagens: o contato é pela página do projeto.
set(CPACK_DEBIAN_PACKAGE_MAINTAINER "Jerthon <Jerthon@users.noreply.github.com>")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS
  "gstreamer1.0-plugins-base, gstreamer1.0-plugins-good, gstreamer1.0-plugins-bad, gstreamer1.0-pipewire, qml6-module-qtquick, qml6-module-qtquick-controls, qml6-module-qtquick-layouts, qml6-module-qtquick-window, qml6-module-qtquick-templates, qt6-svg-plugins, xdg-desktop-portal")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "avahi-daemon")
include(CPack)
