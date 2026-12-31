# Mídia portátil: RTP, H.264 e áudio. A codificação de vídeo fica nas plataformas.
add_library(md_media STATIC
  src/audio_receiver.cpp
  src/audio_sender.cpp
  src/beeps.cpp
  src/drift_resampler.cpp
  src/h264.cpp
  src/h264_parameters.cpp
  src/opus_codec.cpp
  src/pixels.cpp
  src/rtp.cpp)
add_library(md::media ALIAS md_media)

target_include_directories(md_media PUBLIC include)
target_link_libraries(md_media PUBLIC md::core PRIVATE md_opus md_warnings)
# As conversões tratam cada ponto da tela sessenta vezes por segundo: só neste nível o compilador faz as
# contas de vários de uma vez, e elas ficam cinco vezes mais rápidas.
if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
  set_source_files_properties(src/pixels.cpp PROPERTIES COMPILE_OPTIONS -O3)
endif()
