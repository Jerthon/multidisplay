# Conexões: TLS sobre bytes, pareamento, cabo e WebRTC.
add_library(md_transport STATIC
  src/cable_transport.cpp
  src/endpoint.cpp
  src/identity.cpp
  src/link.cpp
  src/pairing.cpp
  src/$<IF:$<BOOL:${WIN32}>,windows,posix>/socket.cpp
  src/secure_link.cpp
  src/trust_store.cpp
  src/video_pacer.cpp
  src/webrtc_transport.cpp)
add_library(md::transport ALIAS md_transport)

target_include_directories(md_transport PUBLIC include)
target_link_libraries(md_transport
  PUBLIC md::core md::media OpenSSL::SSL OpenSSL::Crypto
  PRIVATE LibDataChannel::LibDataChannelStatic nlohmann_json::nlohmann_json md_warnings)
if(WIN32)
  target_link_libraries(md_transport PUBLIC ws2_32)
endif()
