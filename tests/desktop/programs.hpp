// Programas comuns do computador em um ensaio longo: um tocador, um gravador e um de vídeo, cada um
// em um dispositivo virtual do aparelho.
#pragma once

#include <array>
#include <cstdio>
#include <format>
#include <string>
#include <thread>

#include "measures.hpp"

namespace md::test {

class Programs {
  public:
    // `suffix` diz de qual aparelho são os dispositivos: vazio no primeiro, ".2" no segundo.
    Programs(const std::string& suffix, int seconds, GapMeter& voice)
        : recorder_([&voice, suffix, seconds] {
              const std::string command =
                  std::format("timeout {} pw-record --target multidisplay.microphone{} "
                              "--rate 48000 --channels 1 --format f32 --raw -",
                              seconds, suffix);
              FILE* const output = ::popen(command.c_str(), "r");
              std::array<float, 4'800> block{};
              while (const auto count =
                         std::fread(block.data(), sizeof(float), block.size(), output)) {
                  voice.add({block.data(), count});
              }
              ::pclose(output);
          }) {
        run(std::format("gst-launch-1.0 -q audiotestsrc freq=440 volume=0.5 "
                        "! audio/x-raw,format=S16LE,rate=48000,channels=2 ! fdsink "
                        "| timeout {} pw-play --target multidisplay.speakers{} --rate 48000 "
                        "--channels 2 --format s16 --raw - &",
                        seconds, suffix));
        run(std::format(
            "timeout {} gst-launch-1.0 -q pipewiresrc target-object=multidisplay.camera{} "
            "! video/x-raw,format=YUY2,width=1280,height=720 ! fakesink sync=false &",
            seconds, suffix));
    }
    // Eles encerram sozinhos, no fim do prazo.
    ~Programs() { recorder_.join(); }
    Programs(const Programs&) = delete;
    Programs& operator=(const Programs&) = delete;
    Programs(Programs&&) = delete;
    Programs& operator=(Programs&&) = delete;

  private:
    std::thread recorder_;
};

} // namespace md::test
