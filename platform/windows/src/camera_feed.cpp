#include "camera_feed.hpp"

#include <algorithm>
#include <format>

#include "md/core/clock.hpp"
#include "md/windows/camera_pipe.hpp"

namespace md::win {
namespace {

// A câmera virtual, a prévia e, na troca de um programa por outro, quem ainda está saindo.
constexpr DWORD kMaxWatchers = 6;
// Parado, o quadro é repetido: só ao escrever se descobre que o outro lado foi embora.
constexpr Millis kRepeat{1'000};
constexpr DWORD kWriteLimitMs = 5'000;

// Além da própria conta, só o Windows lê: é ele que entrega a câmera aos programas.
std::wstring permissions() {
    return std::format(L"D:P(A;;GA;;;{})(A;;GR;;;LS)(A;;GR;;;SY)", currentAccount());
}

} // namespace

std::unique_ptr<CameraFeed> CameraFeed::open(const std::wstring& name) {
    std::unique_ptr<CameraFeed> feed(new CameraFeed(name));
    if (!feed->pipe_.open()) return nullptr;
    feed->thread_ = std::thread([own = feed.get()] { own->pipe_.run(INFINITE); });
    return feed;
}

CameraFeed::CameraFeed(const std::wstring& name)
    : pipe_({name, permissions(), PIPE_ACCESS_OUTBOUND, PIPE_TYPE_BYTE, kMaxWatchers,
             static_cast<DWORD>(kCameraFrame)},
            stop_.get(), [this](HANDLE pipe) { attend(pipe); }) {
    show(pixels::blank);
}

CameraFeed::~CameraFeed() {
    {
        const std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    wake_.notify_all();
    ::SetEvent(stop_.get());
    if (thread_.joinable()) thread_.join();
}

void CameraFeed::show(const std::function<void(const pixels::Nv12& image)>& draw) {
    const std::lock_guard order(drawing_);
    std::shared_ptr<Bytes> next;
    {
        const std::lock_guard lock(mutex_);
        const auto free =
            std::ranges::find_if(frames_, [](const auto& frame) { return frame.use_count() == 1; });
        next = free != frames_.end() ? *free
                                     : frames_.emplace_back(std::make_shared<Bytes>(kCameraFrame));
    }
    draw(pixels::Nv12::over(*next, kCameraSize));
    {
        const std::lock_guard lock(mutex_);
        latest_ = std::move(next);
        ++version_;
    }
    wake_.notify_all();
}

void CameraFeed::attend(HANDLE pipe) {
    ++watchers_;
    std::shared_ptr<const Bytes>
        frame; // só muda com a trava, que é como show() sabe que ele está livre
    std::uint64_t seen = 0;
    while (true) {
        {
            std::unique_lock lock(mutex_);
            wake_.wait_for(lock, kRepeat, [&] { return stopping_ || version_ != seen; });
            if (stopping_) break;
            frame = latest_;
            seen = version_;
        }
        DWORD size = 0;
        const bool sent =
            complete(pipe, stop_.get(), kWriteLimitMs, size, [&](OVERLAPPED& operation) {
                return ::WriteFile(pipe, frame->data(), static_cast<DWORD>(frame->size()), nullptr,
                                   &operation);
            });
        if (!sent) break;
    }
    const std::lock_guard lock(mutex_);
    frame.reset();
    --watchers_;
}

} // namespace md::win
