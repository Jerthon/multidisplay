// O vídeo da câmera: a cada pedido, a imagem mais nova que o agente mandou.
#pragma once

#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "md/core/bytes.hpp"
#include "md/windows/camera_pipe.hpp"
#include "media_api.hpp"
#include "objects.hpp"

namespace md::win {

class CameraStream final : public CameraObject<IMFMediaStream2> {
  public:
    static constexpr DWORD kId = 0;

    [[nodiscard]] static HRESULT create(IMFMediaSource* source, std::wstring pipe,
                                        Com<CameraStream>& stream);

    // ---- Para a câmera ----
    HRESULT start(IMFMediaType* type);
    HRESULT stop();
    void shutdown();
    [[nodiscard]] bool started();
    HRESULT useAllocator(IUnknown* allocator);
    [[nodiscard]] IMFAttributes* attributes() const { return attributes_.Get(); }

    STDMETHODIMP QueryInterface(REFIID id, void** object) override {
        return answer<IMFMediaStream2, IMFMediaStream, IMFMediaEventGenerator, IKsControl>(this, id,
                                                                                           object);
    }

    // ---- IMFMediaStream2 ----
    STDMETHODIMP GetMediaSource(IMFMediaSource** source) override;
    STDMETHODIMP GetStreamDescriptor(IMFStreamDescriptor** descriptor) override;
    STDMETHODIMP RequestSample(IUnknown* token) override;
    STDMETHODIMP SetStreamState(MF_STREAM_STATE state) override;
    STDMETHODIMP GetStreamState(MF_STREAM_STATE* state) override;

  private:
    CameraStream(IMFMediaSource* source, std::wstring pipe)
        : pipe_(std::move(pipe)), source_(source) {}
    ~CameraStream() override { halt(); }

    [[nodiscard]] HRESULT describe();
    // Encerra as threads, sem avisar ninguém.
    void halt();
    void run();
    // Responde ao pedido mais antigo. Com a trava.
    void deliver();

    const std::wstring pipe_;
    std::mutex control_; // uma mudança de estado por vez; nunca é tomada com a outra trava na mão

    std::mutex mutex_;
    std::condition_variable wake_;
    Com<IMFMediaSource> source_; // solta no encerramento: uma aponta para a outra
    Com<IMFStreamDescriptor> descriptor_;
    Com<IMFMediaType> type_;
    Com<IMFVideoSampleAllocator> allocator_;
    MF_STREAM_STATE state_ = MF_STREAM_STATE_STOPPED;
    std::deque<Com<IUnknown>> requests_; // o que devolver com cada imagem pedida
    Bytes image_;
    bool fresh_ = false; // a imagem ainda não foi entregue

    std::unique_ptr<CameraReader> reader_;
    std::thread thread_;
};

} // namespace md::win
