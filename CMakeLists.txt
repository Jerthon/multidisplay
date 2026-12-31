# Raiz da compilação do computador. Os aplicativos do aparelho aproveitam só as quatro primeiras pastas, a
# partir de apps/android/app/src/main/cpp/CMakeLists.txt e de apps/ios/CMakeLists.txt.
cmake_minimum_required(VERSION 3.25)

# A versão dos aplicativos também sai daqui.
project(MultiDisplay
  VERSION 1.0.1
  DESCRIPTION "Segundo monitor e periféricos por USB e Wi-Fi"
  HOMEPAGE_URL "https://jerthon.github.io/multidisplay/"
  LANGUAGES C CXX)

# Os conjuntos usados no dia a dia estão em CMakePresets.json.
option(MD_BUILD_HOST "Compila o agente e a linha de comando do computador" ON)
option(MD_BUILD_UI "Compila a interface Qt do computador" ON)
option(MD_BUILD_TESTS "Compila os testes automatizados" ON)
option(MD_BUILD_FUZZERS "Compila os testes de entrada hostil (exige Clang)" OFF)
option(MD_TEST_HOOKS "Oferece a rede de loopback nos ensaios; nunca usar em pacotes" OFF)
option(MD_WARNINGS_AS_ERRORS "Trata avisos do compilador como erros" ON)
set(MD_SANITIZE "" CACHE STRING "Sanitizadores separados por vírgula, por exemplo address,undefined")

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# Os programas são carregados em endereço imprevisível (PIE), e tudo que entra neles precisa aceitar.
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# O sistema do computador, que dá nome às pastas com o que é só dele. Vazio no aplicativo do aparelho.
if(MD_BUILD_HOST)
  if(WIN32)
    set(MD_SYSTEM windows)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    set(MD_SYSTEM macos)
  else()
    set(MD_SYSTEM linux)
  endif()
endif()

find_package(Threads REQUIRED)
include(Hardening)
include(Dependencies)
include(Describe)

# Não dependem do sistema operacional: rodam no computador, no aparelho e nos testes.
add_subdirectory(core)
add_subdirectory(media)
add_subdirectory(transport)
add_subdirectory(device)

if(MD_BUILD_HOST)
  add_subdirectory(host)
  add_subdirectory(platform/usb)
  add_subdirectory(platform/${MD_SYSTEM})
  add_subdirectory(host/agent)
  if(MD_BUILD_UI)
    add_subdirectory(host/ui)
  endif()
  include(packaging/${MD_SYSTEM}/Packaging.cmake)
endif()

if(MD_BUILD_TESTS)
  enable_testing()
  add_subdirectory(tests)
endif()
