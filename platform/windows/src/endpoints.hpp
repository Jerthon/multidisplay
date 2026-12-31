// As saídas e entradas de som do Windows.
#pragma once

#include <optional>
#include <string>

#include <audioclient.h>
#include <mmdeviceapi.h>

#include "md/windows/com.hpp"

namespace md::win {

// Cabo de áudio virtual: o que um programa toca nele, outro grava. É ele que faz a voz do aparelho virar um
// microfone, já que o Windows só aceita um microfone novo vindo de um driver.
struct VirtualCable {
    std::wstring input;    // saída de som em que a voz é tocada
    std::wstring output;   // microfone em que ela chega aos programas
    std::wstring recorder; // o nome dele, como a pessoa o vê
};

// O cabo de um aparelho, contado a partir de 1. Vazio quando não há um para ele.
[[nodiscard]] std::optional<VirtualCable> virtualCable(std::int32_t number);

// A saída com este identificador ou, sem nenhum, a que a pessoa escolheu como padrão.
[[nodiscard]] Com<IMMDevice> endpoint(const std::wstring& id);
[[nodiscard]] std::wstring idOf(IMMDevice* device);
// Verdadeiro quando algum programa está usando este dispositivo agora.
[[nodiscard]] bool busy(const std::wstring& id);

} // namespace md::win
