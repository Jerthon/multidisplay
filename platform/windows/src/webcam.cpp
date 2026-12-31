#include "webcam.hpp"

#include <future>
#include <utility>

namespace md::win {

Webcam::Webcam(std::unique_ptr<CameraFeed> feed, std::string label, std::wstring pipe,
               VideoCodec codec, Events events)
    : label_(std::move(label)), pipe_(std::move(pipe)), codec_(std::move(codec)),
      events_(std::move(events)), feed_(std::move(feed)) {
    system_.post([this] { enlist(); });
}

Webcam::~Webcam() {
    leaving_ = true;
    setOpen(false);
    // Encerrar o executor descarta o que não começou, e a câmera precisa sair da lista.
    std::promise<void> removed;
    system_.post([&] {
        camera_.reset();
        removed.set_value();
    });
    removed.get_future().wait();
}

void Webcam::setOpen(bool open) {
    open_ = false;
    // Parar o decodificador espera a thread dele. Sob a trava, isso seguraria também a da rede.
    std::unique_ptr<H264Decoder> old;
    {
        const std::lock_guard lock(mutex_);
        old = std::move(decoder_);
    }
    old.reset();
    // A última imagem da pessoa nunca fica congelada.
    feed_->show(pixels::blank);
    if (!open) return;
    broken_ = false;
    open_ = true;
    auto decoder = H264Decoder::open(
        codec_,
        [this](const pixels::Nv12& image) {
            feed_->show([&](const pixels::Nv12& frame) { pixels::fit(image, rotation_, frame); });
        },
        [this] { fail(); });
    if (!decoder) return fail();
    // A pessoa pode ter liberado o uso de câmeras nos ajustes do Windows depois de uma recusa.
    system_.post([this] { enlist(); });
    const std::lock_guard lock(mutex_);
    decoder_ = std::move(decoder);
}

void Webcam::push(BytesView annexB) {
    bool dropped = false;
    {
        const std::lock_guard lock(mutex_);
        dropped = decoder_ && !decoder_->push(annexB);
    }
    if (dropped && !broken_) events_.keyframeNeeded();
}

void Webcam::enlist() {
    if (leaving_) return;
    if (!camera_) camera_ = VirtualCamera::open(label_, pipe_);
    if (!camera_ && open_) fail();
}

void Webcam::fail() {
    if (!broken_.exchange(true)) events_.failed();
}

} // namespace md::win
