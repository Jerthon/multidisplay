# Dependências de terceiros, nas versões fixadas em Versions.cmake, para que toda compilação, em
# qualquer plataforma, use exatamente o código que foi testado.
include(FetchContent)
include(OpenSSL)
include(Versions)

# As distribuições do Linux trazem a OpenSSL e as bibliotecas pequenas, e as atualizam. Nos outros
# sistemas elas são compiladas a partir dos pacotes oficiais e vão com o programa. O aplicativo do
# aparelho prepara a própria OpenSSL.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(MD_SYSTEM_LIBRARIES ON)
  find_package(PkgConfig REQUIRED)
else()
  set(MD_SYSTEM_LIBRARIES OFF)
endif()
set(MD_THIRD_PARTY "${PROJECT_SOURCE_DIR}/build/terceiros" CACHE PATH
  "Onde a OpenSSL compilada fica, para todas as compilações deste computador")
if(MD_SYSTEM STREQUAL "windows")
  md_build_openssl("${MD_THIRD_PARTY}" windows-x86_64 10)
elseif(MD_SYSTEM STREQUAL "macos")
  list(TRANSFORM CMAKE_OSX_ARCHITECTURES PREPEND macos- OUTPUT_VARIABLE targets)
  md_build_openssl("${MD_THIRD_PARTY}" "${targets}" "${CMAKE_OSX_DEPLOYMENT_TARGET}")
endif()

# Só baixa os fontes: quem chama diz o que compilar deles.
function(md_fetch_sources name url sha256)
  FetchContent_Declare(${name} URL ${url} URL_HASH SHA256=${sha256} SOURCE_SUBDIR nenhum)
  FetchContent_MakeAvailable(${name})
  set(${name}_SOURCE_DIR "${${name}_SOURCE_DIR}" PARENT_SCOPE)
endfunction()

# libdatachannel implementa ICE, DTLS-SRTP e canais de dados do WebRTC. Ver docs/decisoes.
set(NO_EXAMPLES ON CACHE INTERNAL "")
set(NO_TESTS ON CACHE INTERNAL "")
set(NO_WEBSOCKET ON CACHE INTERNAL "")
set(BUILD_SHARED_LIBS OFF CACHE INTERNAL "")
set(ENABLE_WARNINGS_AS_ERRORS OFF CACHE INTERNAL "")
FetchContent_Declare(libdatachannel
  GIT_REPOSITORY ${MD_LIBDATACHANNEL_REPOSITORY}
  GIT_TAG ${MD_LIBDATACHANNEL_COMMIT}
  EXCLUDE_FROM_ALL
  SYSTEM)

find_package(OpenSSL 3.2 REQUIRED)
FetchContent_MakeAvailable(libdatachannel)

# O hash da libjuice chama funções por ponteiros de tipo compatível, mas não idêntico. Só o verificador do
# Clang se importa com isso, e pararia os testes por um detalhe que não é nosso.
if(MD_SANITIZE MATCHES "undefined" AND CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(juice-static PRIVATE -fno-sanitize=function)
endif()

# A usrsctp conta com os `min` e `max` do cabeçalho do Windows, que a libdatachannel desliga para todos.
if(MINGW)
  target_compile_options(usrsctp PRIVATE -UNOMINMAX)
endif()

# O JSON vem do mesmo pacote, para não haver duas versões no binário.
if(NOT TARGET nlohmann_json::nlohmann_json)
  add_library(md_json INTERFACE)
  target_include_directories(md_json SYSTEM INTERFACE
    "${libdatachannel_SOURCE_DIR}/deps/json/single_include")
  add_library(nlohmann_json::nlohmann_json ALIAS md_json)
endif()

add_library(md_opus INTERFACE)
if(MD_SYSTEM_LIBRARIES)
  pkg_check_modules(OPUS REQUIRED IMPORTED_TARGET opus>=1.4)
  target_link_libraries(md_opus INTERFACE PkgConfig::OPUS)
else()
  set(OPUS_BUILD_TESTING OFF CACHE INTERNAL "")
  set(OPUS_BUILD_PROGRAMS OFF CACHE INTERNAL "")
  set(OPUS_INSTALL_PKG_CONFIG_MODULE OFF CACHE INTERNAL "")
  set(OPUS_INSTALL_CMAKE_CONFIG_MODULE OFF CACHE INTERNAL "")
  # As instruções próprias de um processador não compilam na metade feita para o outro.
  list(LENGTH CMAKE_OSX_ARCHITECTURES MD_ARCHITECTURES)
  if(MD_ARCHITECTURES GREATER 1)
    set(OPUS_DISABLE_INTRINSICS ON CACHE INTERNAL "")
  endif()
  FetchContent_Declare(opus
    URL ${MD_OPUS_URL}
    URL_HASH SHA256=${MD_OPUS_SHA256}
    EXCLUDE_FROM_ALL
    SYSTEM)
  FetchContent_MakeAvailable(opus)
  target_link_libraries(md_opus INTERFACE Opus::opus)
endif()

# As duas próximas são LGPL: fora do Linux, vão em arquivos separados, que podem ser trocados.
if(MD_BUILD_HOST AND NOT MD_SYSTEM STREQUAL "windows")
  add_library(md_libusb INTERFACE)
  if(MD_SYSTEM_LIBRARIES)
    pkg_check_modules(LIBUSB REQUIRED IMPORTED_TARGET libusb-1.0>=1.0.26)
    target_link_libraries(md_libusb INTERFACE PkgConfig::LIBUSB)
  else()
    md_fetch_sources(libusb ${MD_LIBUSB_URL} ${MD_LIBUSB_SHA256})
    set(folder "${libusb_SOURCE_DIR}/libusb")
    add_library(usb-1.0 SHARED
      ${folder}/core.c ${folder}/descriptor.c ${folder}/hotplug.c ${folder}/io.c
      ${folder}/strerror.c ${folder}/sync.c ${folder}/os/darwin_usb.c ${folder}/os/events_posix.c
      ${folder}/os/threads_posix.c)
    # O pacote já traz a configuração do Mac, feita para o Xcode.
    target_include_directories(usb-1.0 SYSTEM PUBLIC ${folder} PRIVATE ${libusb_SOURCE_DIR}/Xcode)
    target_link_libraries(usb-1.0 PRIVATE
      "-framework CoreFoundation" "-framework IOKit" "-framework Security")
    target_link_libraries(md_libusb INTERFACE usb-1.0)
  endif()
endif()
if(MD_BUILD_HOST AND MD_BUILD_UI)
  add_library(md_qrencode INTERFACE)
  if(MD_SYSTEM_LIBRARIES)
    pkg_check_modules(QRENCODE REQUIRED IMPORTED_TARGET libqrencode)
    target_link_libraries(md_qrencode INTERFACE PkgConfig::QRENCODE)
  else()
    md_fetch_sources(libqrencode ${MD_QRENCODE_URL} ${MD_QRENCODE_SHA256})
    set(sources qrencode.c qrinput.c bitstream.c qrspec.c rsecc.c split.c mask.c mqrspec.c mmask.c)
    list(TRANSFORM sources PREPEND "${libqrencode_SOURCE_DIR}/")
    add_library(qrencode SHARED ${sources})
    target_compile_definitions(qrencode PRIVATE
      STATIC_IN_RELEASE=static MAJOR_VERSION=4 MINOR_VERSION=1 MICRO_VERSION=1 VERSION="4.1.1")
    target_include_directories(qrencode SYSTEM PUBLIC ${libqrencode_SOURCE_DIR})
    target_link_libraries(md_qrencode INTERFACE qrencode)
  endif()
endif()
