# OpenSSL estática para os sistemas que não trazem uma, compilada uma única vez por alvo.
set(MD_OPENSSL_SCRIPT "${CMAKE_CURRENT_LIST_DIR}/../tools/build-openssl.sh")

# `folder` guarda o que é baixado e compilado. tools/build-openssl.sh explica os demais argumentos. Com
# mais de um alvo, as metades são unidas, como pede um programa feito para os dois processadores do Mac.
function(md_build_openssl folder targets version)
  set(roots "")
  foreach(target IN LISTS targets)
    execute_process(
      COMMAND "${MD_OPENSSL_SCRIPT}" "${folder}" "${target}" "${version}" ${ARGN}
      OUTPUT_VARIABLE root OUTPUT_STRIP_TRAILING_WHITESPACE
      RESULT_VARIABLE result)
    if(NOT result EQUAL 0)
      message(FATAL_ERROR "A OpenSSL para ${target} não pôde ser preparada.")
    endif()
    list(APPEND roots "${root}")
  endforeach()
  list(GET roots 0 root)
  set(OPENSSL_INCLUDE_DIR "${root}/include" CACHE PATH "" FORCE)
  list(LENGTH roots count)
  if(count GREATER 1)
    set(root "${CMAKE_BINARY_DIR}/openssl")
    file(MAKE_DIRECTORY "${root}/lib")
    foreach(library libssl.a libcrypto.a)
      list(TRANSFORM roots APPEND "/lib/${library}" OUTPUT_VARIABLE halves)
      execute_process(COMMAND lipo -create ${halves} -output "${root}/lib/${library}"
        COMMAND_ERROR_IS_FATAL ANY)
    endforeach()
  endif()
  set(OPENSSL_USE_STATIC_LIBS TRUE PARENT_SCOPE)
  # No MinGW, o CMake procura as mesmas bibliotecas por outro nome.
  foreach(variable OPENSSL_SSL_LIBRARY SSL_EAY)
    set(${variable} "${root}/lib/libssl.a" CACHE FILEPATH "" FORCE)
  endforeach()
  foreach(variable OPENSSL_CRYPTO_LIBRARY LIB_EAY)
    set(${variable} "${root}/lib/libcrypto.a" CACHE FILEPATH "" FORCE)
  endforeach()
endfunction()
