# TLS, pareamento, cabo e WebRTC entre dois lados reais no mesmo processo.
md_add_test(transport_tests
  SOURCES
    adaptation_test.cpp
    identity_test.cpp
    link_test.cpp
    pacer_test.cpp
    pairing_test.cpp
    secure_link_test.cpp
    session_transport_test.cpp
    ../support/webrtc_main.cpp
  LIBS md::transport)
