# Codecs, RTP e espera do áudio.
md_add_test(media_tests
  SOURCES
    audio_receiver_test.cpp
    h264_test.cpp
    opus_test.cpp
    pixels_test.cpp
    resampler_test.cpp
    rtp_test.cpp
  LIBS md::media md_opus)
