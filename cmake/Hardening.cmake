# Avisos, sanitizadores e proteções de binário aplicados a todo o código próprio.

add_library(md_warnings INTERFACE)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(md_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wno-sign-conversion
    -Wnon-virtual-dtor -Woverloaded-virtual -Wcast-align -Wformat=2 -Wimplicit-fallthrough
    $<$<BOOL:${MD_WARNINGS_AS_ERRORS}>:-Werror>)
endif()
# As funções do Windows 10 em diante, com texto em Unicode e sem os apelidos que ocupam min, max e outros
# nomes comuns.
if(WIN32)
  target_compile_definitions(md_warnings INTERFACE
    UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A00000B)
endif()

# No Windows, um programa leva dentro dele as bibliotecas do compilador, para não depender de arquivos ao
# lado. A janela é a exceção: divide com o Qt as que já vêm com ele.
add_library(md_standalone INTERFACE)
if(WIN32)
  target_link_options(md_standalone INTERFACE -static)
endif()

if(MD_SANITIZE)
  # Global de propósito: misturar objetos com e sem sanitizador gera falsos resultados.
  add_compile_options(-fsanitize=${MD_SANITIZE} -fno-omit-frame-pointer -g)
  add_link_options(-fsanitize=${MD_SANITIZE})
  if(MD_SANITIZE MATCHES "undefined")
    add_compile_options(-fno-sanitize-recover=undefined)
  endif()
elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang" AND CMAKE_BUILD_TYPE MATCHES "Release|RelWithDebInfo|MinSizeRel")
  add_compile_options(-fstack-protector-strong -U_FORTIFY_SOURCE -D_FORTIFY_SOURCE=3)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_compile_options(-fstack-clash-protection -D_GLIBCXX_ASSERTIONS)
    add_link_options(-Wl,-z,relro,-z,now -Wl,--as-needed)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64")
      add_compile_options(-fcf-protection)
    endif()
  elseif(WIN32)
    add_compile_options(-D_GLIBCXX_ASSERTIONS)
    add_link_options(-Wl,--dynamicbase,--nxcompat,--high-entropy-va)
  elseif(APPLE)
    add_compile_options(-D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST)
    add_link_options(-Wl,-dead_strip)
  elseif(ANDROID)
    add_compile_options(-D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_FAST
      -ffunction-sections -fdata-sections)
    add_link_options(-Wl,--gc-sections -Wl,--exclude-libs,ALL)
    if(ANDROID_ABI STREQUAL "arm64-v8a")
      add_compile_options(-mbranch-protection=standard)
    endif()
  endif()
endif()

include(CheckPIESupported)
check_pie_supported()
