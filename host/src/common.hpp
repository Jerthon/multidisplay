// O que é do computador inteiro. O motor e as sessões usam, cada um em sua thread.
#pragma once

#include <functional>
#include <mutex>
#include <string_view>
#include <utility>

#include "admission.hpp"
#include "md/host/session.hpp"
#include "md/host/settings.hpp"
#include "md/transport/trust_store.hpp"

namespace md {

struct HostCommon {
    HostCommon(std::string_view trusted, TrustStore::Save save, HostSettings initial)
        : trust(trusted, std::move(save)), settings_(std::move(initial)) {}

    [[nodiscard]] HostSettings settings() const {
        const std::lock_guard lock(mutex_);
        return settings_;
    }
    void updateSettings(const std::function<void(HostSettings&)>& change) {
        {
            const std::lock_guard lock(mutex_);
            HostSettings updated = settings_;
            change(updated);
            if (updated == settings_) return;
            settings_ = std::move(updated);
        }
        settingsChanged();
    }

    TrustStore trust;
    Admission admission;

    // Avisos ao motor, que os define antes de existir a primeira sessão.
    std::function<void()> settingsChanged;
    std::function<void(const Fingerprint&, const SessionSnapshot&)> sessionChanged;
    std::function<void(const Fingerprint&)> sessionRevoked; // o aparelho desfez o vínculo

  private:
    mutable std::mutex mutex_;
    HostSettings settings_;
};

} // namespace md
