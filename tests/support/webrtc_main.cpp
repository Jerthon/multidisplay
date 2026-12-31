// Entrada dos testes que abrem conexões WebRTC. Cada caso do CTest é um processo, que acabaria com a
// biblioteca ainda desfazendo as conexões.
#include <gmock/gmock.h>

#include "md/transport/webrtc_transport.hpp"

#ifdef _WIN32
#include <cstdio>

#include <windows.h>
#endif

int main(int argc, char** argv) {
    testing::InitGoogleMock(&argc, argv);
    const int result = RUN_ALL_TESTS();
    md::WebRtcTransport::finish();
#ifdef _WIN32
    // Como o agente: a saída normal pode travar se a biblioteca ainda tiver threads.
    std::fflush(nullptr);
    ::TerminateProcess(::GetCurrentProcess(), static_cast<UINT>(result));
#endif
    return result;
}
