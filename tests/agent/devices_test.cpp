// A lista que a pessoa vê: quem o cabo, a rede e os vínculos conhecem, cada um uma vez só.
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "devices.hpp"

using namespace md;

namespace {

TrustedPeer peer(std::uint8_t id, std::string name) {
    TrustedPeer result;
    result.id.fill(id);
    result.name = std::move(name);
    result.pairedAt = 1'000 + id;
    return result;
}
std::string keyOf(std::uint8_t id) {
    return toHex(peer(id, "").id);
}

class DevicesTest : public testing::Test {
  protected:
    DevicesTest() {
        settings.devices[keyOf(1)].number = 1;
        settings.devices[keyOf(1)].cable = "marca-1";
        settings.devices[keyOf(2)].number = 2;
    }
    void session(std::uint8_t id, HostPhase phase, std::string origin = {},
                 Reason reason = Reason::None) {
        SessionSnapshot& added = snapshot.sessions.emplace_back();
        added.deviceId = keyOf(id);
        added.phase = phase;
        added.origin = std::move(origin);
        added.reason = reason;
    }
    [[nodiscard]] std::vector<DeviceRow> list() const {
        return listDevices(trusted, settings, snapshot, cable);
    }

    // De propósito fora da ordem dos números.
    std::vector<TrustedPeer> trusted{peer(2, "Celular"), peer(1, "Tablet")};
    HostSettings settings;
    HostSnapshot snapshot;
    std::vector<CableDevice> cable;
};

} // namespace

TEST_F(DevicesTest, PareadosVemPelaOrdemDosNumerosMesmoLonge) {
    trusted.push_back(peer(3, "Nunca se conectou"));
    trusted[1].choices[index(Feature::Touch)].allowed = true;
    const auto rows = list();
    ASSERT_EQ(rows.size(), 3U);
    EXPECT_EQ(rows[0].name, "Tablet");
    EXPECT_EQ(rows[0].number, 1);
    EXPECT_EQ(rows[0].status, DeviceStatus::Absent);
    EXPECT_TRUE(rows[0].paired && rows[0].touchAllowed);
    EXPECT_EQ(rows[1].name, "Celular");
    EXPECT_FALSE(rows[1].touchAllowed);
    EXPECT_EQ(rows[2].number, 0);
}

TEST_F(DevicesTest, OMesmoAparelhoNaoApareceDuasVezes) {
    cable = {{"7", "SM-X200", "marca-1", CableState::Found},
             {"8", "Pixel", "outra", CableState::Found}};
    snapshot.nearby = {{keyOf(1), "Tablet", false}, {keyOf(2), "Celular", false}};
    const auto rows = list();
    ASSERT_EQ(rows.size(), 3U);
    // Reconhecido pela marca, mesmo antes de se apresentar.
    EXPECT_EQ(rows[0].key, keyOf(1));
    EXPECT_EQ(rows[0].port, "usb:7");
    EXPECT_EQ(rows[0].name, "Tablet");
    EXPECT_TRUE(rows[0].nearby);
    EXPECT_EQ(rows[0].status, DeviceStatus::Available);
    EXPECT_EQ(rows[1].port, "");
    EXPECT_EQ(rows[1].status, DeviceStatus::Available);
    // O desconhecido fica por último, com o nome que o fabricante lhe deu.
    EXPECT_EQ(rows[2].key, "usb:8");
    EXPECT_EQ(rows[2].name, "Pixel");
    EXPECT_FALSE(rows[2].paired);
}

TEST_F(DevicesTest, ASessaoDizDeQuemEAPorta) {
    // A marca ainda não foi guardada, ou é de quem perdeu a identidade e voltou como outro.
    cable = {{"3", "SM-X200", "marca-1", CableState::Connected}};
    session(2, HostPhase::Connected, "usb:3");
    const auto rows = list();
    ASSERT_EQ(rows.size(), 2U);
    EXPECT_EQ(rows[0].port, "");
    EXPECT_EQ(rows[0].status, DeviceStatus::Absent);
    EXPECT_EQ(rows[1].port, "usb:3");
    EXPECT_EQ(rows[1].status, DeviceStatus::Connected);
}

TEST_F(DevicesTest, CadaEtapaTemASuaSituacao) {
    const auto wired = [&](CableState state) {
        cable = {{"5", "", "marca-1", state}};
        return list()[0].status;
    };
    EXPECT_EQ(wired(CableState::Switching), DeviceStatus::Switching);
    EXPECT_EQ(wired(CableState::WaitingApp), DeviceStatus::WaitingApp);
    EXPECT_EQ(wired(CableState::Connected), DeviceStatus::Opening);
    EXPECT_EQ(wired(CableState::NoAccess), DeviceStatus::NoAccess);
    EXPECT_EQ(wired(CableState::Unsupported), DeviceStatus::Unsupported);
    cable.clear();
    snapshot.nearby = {{keyOf(1), "Tablet", true}};
    EXPECT_EQ(list()[0].status, DeviceStatus::Opening); // já foi chamado
    // Na sessão, é ela que conta, e não o que o cabo diz.
    snapshot.nearby.clear();
    cable = {{"5", "", "marca-1", CableState::Found}};
    session(1, HostPhase::Waiting);
    EXPECT_EQ(list()[0].status, DeviceStatus::Waiting);
    EXPECT_TRUE(inSession(list()[0].status));
    snapshot.sessions[0].phase = HostPhase::Connecting;
    EXPECT_EQ(list()[0].status, DeviceStatus::Opening);
}

TEST_F(DevicesTest, OMotivoSomeQuandoAPessoaTentaDeNovo) {
    cable = {{"5", "Tablet", "nova", CableState::Found}};
    snapshot.failures["usb:5"] = Reason::NotPaired;
    session(1, HostPhase::Idle, "", Reason::LinkLost);
    EXPECT_EQ(list()[0].reason, Reason::LinkLost);
    EXPECT_EQ(list()[2].reason, Reason::NotPaired);
    cable[0].state = CableState::Switching;
    snapshot.sessions[0].phase = HostPhase::Connecting;
    EXPECT_EQ(list()[0].reason, Reason::None);
    EXPECT_EQ(list()[2].reason, Reason::None);
}

// O USB nem sempre traz um número de série, e sem marca dois aparelhos não podem virar um.
TEST_F(DevicesTest, SemMarcaNinguemEConfundido) {
    settings.devices[keyOf(1)].cable.clear();
    cable = {{"1", "A", "", CableState::Found}, {"2", "B", "", CableState::Found}};
    const auto rows = list();
    ASSERT_EQ(rows.size(), 4U);
    EXPECT_EQ(rows[2].key, "usb:1");
    EXPECT_EQ(rows[3].key, "usb:2");
}
