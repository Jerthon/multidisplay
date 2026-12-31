#include "md/transport/trust_store.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

#include <nlohmann/json.hpp>

#include "md/core/messages.hpp"

namespace md {
namespace {

// Muito além do uso real. Evita que um arquivo adulterado consuma memória sem limite.
constexpr std::size_t kMaxPeers = 64;

using Choices = std::array<Choice, kFeatureCount>;

// O que não dá para entender fica como se ninguém tivesse escolhido.
Choices readChoices(const nlohmann::json& peer) {
    Choices choices{};
    const auto saved = peer.find("choices");
    if (saved == peer.end() || !saved->is_object()) return choices;
    for (const Feature feature : kAllFeatures) {
        const auto item = saved->find(toString(feature));
        if (item == saved->end() || !item->is_object()) continue;
        const auto wanted = item->find("wanted");
        const auto allowed = item->find("allowed");
        Choice& choice = choices[index(feature)];
        if (wanted != item->end() && wanted->is_boolean()) choice.wanted = wanted->get<bool>();
        choice.allowed = allowed != item->end() && *allowed == true;
    }
    return choices;
}

nlohmann::json writeChoices(const Choices& choices) {
    auto saved = nlohmann::json::object();
    for (const Feature feature : kAllFeatures) {
        const Choice& choice = choices[index(feature)];
        if (choice.wanted) saved[toString(feature)]["wanted"] = *choice.wanted;
        if (choice.allowed) saved[toString(feature)]["allowed"] = true;
    }
    return saved;
}

} // namespace

// Um arquivo danificado não impede o uso: o que não dá para ler fica de fora, e pareia-se de novo.
TrustStore::TrustStore(std::string_view json, Save save) : save_(std::move(save)) {
    const auto list = nlohmann::json::parse(json, nullptr, false);
    if (!list.is_array()) return;
    for (const auto& item : list) {
        if (peers_.size() >= kMaxPeers || !item.is_object()) break;
        const auto id = item.find("id");
        const auto name = item.find("name");
        const auto pairedAt = item.find("paired_at");
        if (id == item.end() || !id->is_string() || name == item.end() || !name->is_string()) {
            continue;
        }
        const auto fingerprint = fingerprintFromHex(id->get_ref<const std::string&>());
        if (!fingerprint) continue;
        peers_.push_back({*fingerprint, msg::sanitizeLabel(name->get_ref<const std::string&>()),
                          pairedAt != item.end() && pairedAt->is_number_integer()
                              ? pairedAt->get<std::int64_t>()
                              : 0,
                          readChoices(item)});
    }
}

bool TrustStore::contains(const Fingerprint& id) const {
    const std::lock_guard lock(mutex_);
    return std::ranges::any_of(peers_, [&](const TrustedPeer& peer) { return peer.id == id; });
}

bool TrustStore::add(const Fingerprint& id, const std::string& name) {
    const std::lock_guard lock(mutex_);
    auto next = peers_;
    std::erase_if(next, [&](const TrustedPeer& peer) { return peer.id == id; });
    if (next.size() >= kMaxPeers) return false;
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    next.push_back({id, name, std::chrono::duration_cast<std::chrono::seconds>(now).count(), {}});
    return commit(std::move(next));
}

bool TrustStore::remove(const Fingerprint& id) {
    const std::lock_guard lock(mutex_);
    auto next = peers_;
    if (std::erase_if(next, [&](const TrustedPeer& peer) { return peer.id == id; }) == 0) {
        return false;
    }
    // Revogar vale mesmo se a gravação falhar: manter o acesso seria pior.
    peers_ = next;
    return commit(std::move(next));
}

Choice TrustStore::choice(const Fingerprint& id, Feature feature) const {
    const std::lock_guard lock(mutex_);
    const auto peer = std::ranges::find(peers_, id, &TrustedPeer::id);
    return peer != peers_.end() ? peer->choices[index(feature)] : Choice{};
}

void TrustStore::decide(const Fingerprint& id, Feature feature,
                        const std::function<void(Choice&)>& change) {
    const std::lock_guard lock(mutex_);
    const auto peer = std::ranges::find(peers_, id, &TrustedPeer::id);
    if (peer == peers_.end()) return;
    Choice& choice = peer->choices[index(feature)];
    const Choice before = choice;
    change(choice);
    if (choice != before) (void)commit(peers_);
}

std::vector<TrustedPeer> TrustStore::list() const {
    const std::lock_guard lock(mutex_);
    return peers_;
}

bool TrustStore::commit(std::vector<TrustedPeer> next) {
    auto list = nlohmann::json::array();
    for (const TrustedPeer& peer : next) {
        list.push_back({{"id", toHex(peer.id)},
                        {"name", peer.name},
                        {"paired_at", peer.pairedAt},
                        {"choices", writeChoices(peer.choices)}});
    }
    if (!save_(list.dump(1))) return false;
    peers_ = std::move(next);
    return true;
}

} // namespace md
