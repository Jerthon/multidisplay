# Entrada hostil gerada pelo libFuzzer contra tudo o que vem de fora do processo. Compilar com Clang
# e -DMD_SANITIZE=address,undefined; tools/fuzz.sh faz isso e guarda o que foi aprendido.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "Os testes de entrada hostil exigem Clang.")
endif()

function(md_add_fuzzer name)
  add_executable(${name} ${name}.cpp)
  target_link_libraries(${name} PRIVATE ${ARGN} md_warnings)
  target_compile_options(${name} PRIVATE -fsanitize=fuzzer)
  target_link_options(${name} PRIVATE -fsanitize=fuzzer)
endfunction()

md_add_fuzzer(fuzz_mux md::core)
md_add_fuzzer(fuzz_messages md::core)
md_add_fuzzer(fuzz_touch md::core)
md_add_fuzzer(fuzz_rtp md::media)
md_add_fuzzer(fuzz_audio md::media)
md_add_fuzzer(fuzz_text md::host md::ipc)

add_executable(make_seeds make_seeds.cpp)
target_link_libraries(make_seeds PRIVATE md::host md::ipc md::media md_warnings)
