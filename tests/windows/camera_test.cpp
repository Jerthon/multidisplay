// A imagem da câmera, do agente até um programa que a usa.
#include <chrono>
#include <condition_variable>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <string>

#include <gtest/gtest.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfreadwrite.h>

#include "camera_feed.hpp"
#include "md/windows/camera_pipe.hpp"
#include "md/windows/camera_source.hpp"
#include "md/windows/media_foundation.hpp"
#include "source.hpp"
#include "wine.hpp"

namespace md::win {
namespace {

using namespace std::chrono_literals;

constexpr std::uint8_t kNeutral = 36;

std::wstring pipeOfThisTest() {
    return cameraPipe(currentAccount(), static_cast<std::int32_t>(::GetCurrentProcessId()));
}

void paint(CameraFeed& feed, std::uint8_t luma) {
    feed.show([luma](const pixels::Nv12& image) { std::fill_n(image.luma, kCameraFrame, luma); });
}

bool eventually(const std::function<bool()>& condition) {
    for (int i = 0; i < 500; ++i) {
        if (condition()) return true;
        std::this_thread::sleep_for(10ms);
    }
    return false;
}

// Guarda o brilho da última imagem recebida.
class Watcher {
  public:
    explicit Watcher(const std::wstring& pipe)
        : reader_(pipe, [this](Bytes& frame) {
              const std::lock_guard lock(mutex_);
              EXPECT_EQ(frame.size(), kCameraFrame);
              EXPECT_EQ(frame.front(), frame[frame.size() / 2]) << "a imagem chegou misturada";
              luma_ = frame.front();
          }) {}
    bool sees(std::uint8_t luma) {
        return eventually([&] {
            const std::lock_guard lock(mutex_);
            return luma_ == luma;
        });
    }

  private:
    std::mutex mutex_;
    int luma_ = -1;
    CameraReader reader_;
};

TEST(CameraPipe, SoAceitaOsDaCamera) {
    EXPECT_TRUE(isCameraPipe(cameraPipe(L"S-1-5-21-1-2-3-1001", 2)));
    for (const wchar_t* const name :
         {L"", LR"(C:\Windows\win.ini)", LR"(\\.\pipe\Outro.S-1-5-21.camera.1)",
          LR"(\\.\pipe\MultiDisplay.)", LR"(\\servidor\pipe\MultiDisplay.S-1-5-21.camera.1)",
          LR"(\\.\pipe\MultiDisplay.a\..\..\C:\segredo)", LR"(\\.\pipe\MultiDisplay.a/b)"}) {
        EXPECT_FALSE(isCameraPipe(name)) << narrow(name);
    }
}

TEST(CameraPipe, LevaAImagemAQuemAMostra) {
    const std::wstring name = pipeOfThisTest();
    const auto feed = CameraFeed::open(name);
    ASSERT_TRUE(feed);
    EXPECT_FALSE(feed->watched());
    {
        Watcher one(name);
        EXPECT_TRUE(one.sees(kNeutral)) << "antes da câmera abrir, a imagem é a neutra";
        EXPECT_TRUE(feed->watched());
        paint(*feed, 200);
        EXPECT_TRUE(one.sees(200));
        Watcher other(name);
        EXPECT_TRUE(other.sees(200)) << "quem chega depois recebe a última";
        paint(*feed, 90);
        EXPECT_TRUE(one.sees(90) && other.sees(90));
    }
    EXPECT_TRUE(eventually([&] { return !feed->watched(); }));
}

TEST(CameraPipe, VoltaAProcurarPeloAgente) {
    const std::wstring name = pipeOfThisTest();
    Watcher watcher(name);
    for (const std::uint8_t luma : {std::uint8_t{120}, std::uint8_t{60}}) {
        const auto feed = CameraFeed::open(name);
        ASSERT_TRUE(feed);
        paint(*feed, luma);
        EXPECT_TRUE(watcher.sees(luma));
    }
}

TEST(CameraPipe, NaoDivideONomeComOutroPrograma) {
    if (runningOnWine()) {
        GTEST_SKIP() << "o Wine deixa dois programas usarem o mesmo nome";
    }
    const std::wstring name = pipeOfThisTest();
    const auto feed = CameraFeed::open(name);
    ASSERT_TRUE(feed);
    EXPECT_FALSE(CameraFeed::open(name));
}

// A câmera como o Windows a carrega, usada como um programa a usaria.
class CameraSourceTest : public testing::Test {
  protected:
    void SetUp() override {
        if (MediaFoundation::get() == nullptr) GTEST_SKIP() << "sem Media Foundation";
    }
    // Objeto esquecido impediria o Windows de soltar a biblioteca.
    void TearDown() override {
        EXPECT_TRUE(eventually([] { return liveObjects == 0; })) << liveObjects << " objetos vivos";
    }

    static HRESULT open(const wchar_t* pipe, Com<CameraSource>& source) {
        Com<IMFAttributes> given;
        ::MFCreateAttributes(given.GetAddressOf(), 1);
        if (pipe != nullptr) given->SetString(kCameraPipe, pipe);
        return CameraSource::create(given.Get(), source);
    }

    static std::uint8_t lumaOf(IMFSample* sample) {
        const MappedImage image(sample, kCameraSize, kCameraSize.height);
        return image.valid() ? *image.image().luma : 0;
    }
};

TEST_F(CameraSourceTest, EntregaAImagemMaisNovaATodoPedido) {
    const std::wstring name = pipeOfThisTest();
    const auto feed = CameraFeed::open(name);
    ASSERT_TRUE(feed);
    Com<CameraSource> source;
    ASSERT_EQ(open(name.c_str(), source), S_OK);
    EXPECT_FALSE(feed->watched()) << "parada, a câmera não recebe imagem nenhuma";

    Com<IMFSourceReader> reader;
    ASSERT_EQ(::MFCreateSourceReaderFromMediaSource(source.Get(), nullptr, reader.GetAddressOf()),
              S_OK);
    ASSERT_EQ(reader->SetStreamSelection(MF_SOURCE_READER_FIRST_VIDEO_STREAM, TRUE), S_OK);
    Com<IMFMediaType> type;
    ASSERT_EQ(reader->GetCurrentMediaType(MF_SOURCE_READER_FIRST_VIDEO_STREAM, type.GetAddressOf()),
              S_OK);
    UINT32 width = 0;
    UINT32 height = 0;
    MFGetAttributeSize(type.Get(), MF_MT_FRAME_SIZE, &width, &height);
    EXPECT_EQ(width, 1280U);
    EXPECT_EQ(height, 720U);

    // O relógio do Wine fica negativo em um computador ligado há dias. O que importa é ele avançar.
    LONGLONG previous = std::numeric_limits<LONGLONG>::min();
    const auto next = [&]() -> int {
        DWORD stream = 0;
        DWORD flags = 0;
        LONGLONG time = 0;
        Com<IMFSample> sample;
        EXPECT_EQ(reader->ReadSample(MF_SOURCE_READER_FIRST_VIDEO_STREAM, 0, &stream, &flags, &time,
                                     sample.GetAddressOf()),
                  S_OK);
        if (!sample) return -1;
        EXPECT_GT(time, previous);
        previous = time;
        return lumaOf(sample.Get());
    };
    ASSERT_EQ(next(), kNeutral);
    paint(*feed, 200);
    EXPECT_TRUE(eventually([&] { return next() == 200; }));
    EXPECT_TRUE(feed->watched());
    // Sem imagem nova, a câmera não para.
    for (int i = 0; i < 5; ++i) EXPECT_EQ(next(), 200);

    reader.Reset();
    source->Shutdown();
    EXPECT_TRUE(eventually([&] { return !feed->watched(); }));
}

TEST_F(CameraSourceTest, AvisaQuandoComecaETermina) {
    Com<CameraSource> source;
    ASSERT_EQ(open(pipeOfThisTest().c_str(), source), S_OK);
    Com<IMFPresentationDescriptor> chosen;
    ASSERT_EQ(source->CreatePresentationDescriptor(chosen.GetAddressOf()), S_OK);
    ASSERT_EQ(chosen->SelectStream(0), S_OK);
    PROPVARIANT fromNow{};
    ASSERT_EQ(source->Start(chosen.Get(), nullptr, &fromNow), S_OK);

    const auto event = [](IMFMediaEventGenerator* from) {
        Com<IMFMediaEvent> next;
        MediaEventType type = MEUnknown;
        EXPECT_EQ(from->GetEvent(0, next.GetAddressOf()), S_OK);
        next->GetType(&type);
        return std::pair{type, next};
    };
    const auto [created, announcement] = event(source.Get());
    ASSERT_EQ(created, MENewStream);
    PROPVARIANT value{};
    ASSERT_EQ(announcement->GetValue(&value), S_OK);
    ASSERT_EQ(value.vt, VT_UNKNOWN);
    Com<IMFMediaStream2> stream;
    ASSERT_EQ(value.punkVal->QueryInterface(IID_PPV_ARGS(stream.GetAddressOf())), S_OK);
    ::PropVariantClear(&value);
    EXPECT_EQ(event(source.Get()).first, MESourceStarted);
    EXPECT_EQ(event(stream.Get()).first, MEStreamStarted);

    // Em pausa os pedidos ficam guardados e são atendidos na volta.
    MF_STREAM_STATE state = MF_STREAM_STATE_STOPPED;
    EXPECT_EQ(stream->GetStreamState(&state), S_OK);
    EXPECT_EQ(state, MF_STREAM_STATE_RUNNING);
    EXPECT_EQ(stream->SetStreamState(MF_STREAM_STATE_PAUSED), S_OK);
    EXPECT_EQ(stream->RequestSample(nullptr), S_OK);
    std::this_thread::sleep_for(200ms);
    Com<IMFMediaEvent> none;
    EXPECT_EQ(stream->GetEvent(MF_EVENT_FLAG_NO_WAIT, none.GetAddressOf()),
              MF_E_NO_EVENTS_AVAILABLE);
    EXPECT_EQ(stream->SetStreamState(MF_STREAM_STATE_RUNNING), S_OK);
    EXPECT_EQ(event(stream.Get()).first, MEMediaSample);

    EXPECT_EQ(source->Stop(), S_OK);
    EXPECT_EQ(event(stream.Get()).first, MEStreamStopped);
    EXPECT_EQ(event(source.Get()).first, MESourceStopped);
    EXPECT_EQ(stream->RequestSample(nullptr), MF_E_INVALIDREQUEST);

    EXPECT_EQ(source->Shutdown(), S_OK);
    EXPECT_EQ(source->Shutdown(), MF_E_SHUTDOWN);
    EXPECT_EQ(stream->RequestSample(nullptr), MF_E_SHUTDOWN);
    EXPECT_EQ(source->CreatePresentationDescriptor(chosen.ReleaseAndGetAddressOf()), MF_E_SHUTDOWN);
}

TEST_F(CameraSourceTest, RecusaOQueNaoVeioDoAgente) {
    Com<CameraSource> source;
    EXPECT_EQ(open(nullptr, source), MF_E_ATTRIBUTENOTFOUND);
    source.Reset();
    EXPECT_EQ(open(LR"(\\servidor\pipe\MultiDisplay.a)", source), E_INVALIDARG);
    source.Reset();
}

} // namespace
} // namespace md::win
