// Os bipes do teste de som. Quem os toca é um programa do macOS, porque a captura deixa de fora o som do
// próprio MultiDisplay.
#include "md/system/test_tone.hpp"

#include <array>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <system_error>
#include <utility>

#include <unistd.h>

#include "md/core/bytes.hpp"
#include "md/core/clock.hpp"
#include "md/media/beeps.hpp"
#include "md/media/opus_codec.hpp"
#include "process.hpp"

namespace md {
namespace {

// Um segundo: o último bipe termina antes.
constexpr std::size_t kSamples = kSampleRate;
constexpr std::uint32_t kSize = kSamples * sizeof(std::int16_t);
constexpr Micros kPatience{1'000'000};

// O começo de um arquivo WAV em mono, com 16 bits por amostra. Todo Mac guarda números na ordem que ele
// usa.
struct WaveHeader {
    std::array<char, 4> riff{'R', 'I', 'F', 'F'};
    std::uint32_t rest = kSize + 36;
    std::array<char, 8> wave{'W', 'A', 'V', 'E', 'f', 'm', 't', ' '};
    std::uint32_t formatSize = 16;
    std::uint16_t format = 1;
    std::uint16_t channels = 1;
    std::uint32_t rate = kSampleRate;
    std::uint32_t bytesPerSecond = kSize;
    std::uint16_t bytesPerSample = sizeof(std::int16_t);
    std::uint16_t bitsPerSample = 16;
    std::array<char, 4> data{'d', 'a', 't', 'a'};
    std::uint32_t size = kSize;
};
static_assert(sizeof(WaveHeader) == 44);

Bytes sound() {
    Bytes file(sizeof(WaveHeader) + kSize);
    const WaveHeader header;
    std::memcpy(file.data(), &header, sizeof header);
    for (std::size_t i = 0; i < kSamples; ++i) {
        const auto sample = static_cast<std::int16_t>(beepAt(i) * 32'767.0F);
        std::memcpy(file.data() + sizeof header + i * sizeof sample, &sample, sizeof sample);
    }
    return file;
}

// Vazio quando não deu para gravar. A pasta temporária é só desta conta.
std::string save(const Bytes& contents) {
    std::error_code error;
    const std::filesystem::path folder = std::filesystem::temp_directory_path(error);
    if (error) return {};
    std::string path = (folder / "multidisplay-XXXXXX.wav").string();
    const int file = ::mkstemps(path.data(), 4);
    if (file < 0) return {};
    const bool whole =
        ::write(file, contents.data(), contents.size()) == static_cast<ssize_t>(contents.size());
    ::close(file);
    if (whole) return path;
    ::unlink(path.c_str());
    return {};
}

} // namespace

struct TestTone::Impl {
    Impl(pid_t program, std::string path) : player(program), file(std::move(path)) {}
    ~Impl() {
        ::kill(player, SIGTERM);
        endProgram(player, kPatience);
        ::unlink(file.c_str());
    }
    Impl(const Impl&) = delete;
    Impl& operator=(const Impl&) = delete;

    const pid_t player;
    const std::string file;
};

TestTone::TestTone(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
TestTone::~TestTone() = default;

// O aparelho repete tudo o que toca aqui, e por isso basta tocar na saída padrão.
std::unique_ptr<TestTone> TestTone::play(const std::string& /*speakers*/) {
    std::string file = save(sound());
    if (file.empty()) return nullptr;
    const pid_t player = startProgram({"/usr/bin/afplay", file});
    if (player < 0) {
        ::unlink(file.c_str());
        return nullptr;
    }
    return std::unique_ptr<TestTone>(new TestTone(std::make_unique<Impl>(player, std::move(file))));
}

} // namespace md
