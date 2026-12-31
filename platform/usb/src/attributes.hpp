// O que o sistema já sabe de um aparelho no cabo, porque leu quando ele chegou. Perguntar de novo ao
// aparelho seria mexer em quem ninguém escolheu.
#pragma once

#include <string>

struct libusb_device;

namespace md {

struct UsbAttributes {
    std::string address; // o que ocupa a porta agora; vazio quando o sistema não diz
    std::string product; // como o fabricante o chama
    std::string serial;
};

// `connector` é a porta em que ele está, com o nome que o Linux lhe dá.
[[nodiscard]] UsbAttributes attributesOf(libusb_device* device, const std::string& connector);

} // namespace md
