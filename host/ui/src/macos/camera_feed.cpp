#include "../camera_feed.hpp"

#include <utility>

// No macOS o aparelho não vira uma câmera do computador, e não há prévia a mostrar.
struct CameraFeed::Impl {};

std::unique_ptr<CameraFeed> CameraFeed::open(const QString& /*node*/, Show /*show*/) {
    return nullptr;
}

CameraFeed::CameraFeed(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
CameraFeed::~CameraFeed() = default;
