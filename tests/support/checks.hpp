// Conferências dos ensaios que rodam como um programa só.
#pragma once

#include <chrono>
#include <cstdio>
#include <string_view>
#include <thread>

namespace md::test {

inline int failures = 0;

// Mostra o resultado e conta as falhas.
inline bool check(bool ok, std::string_view what) {
    std::printf("%s %.*s\n", ok ? "[ok]   " : "[FALHA]", static_cast<int>(what.size()),
                what.data());
    std::fflush(stdout);
    failures += ok ? 0 : 1;
    return ok;
}

template <class F>
bool eventually(F&& ready, int milliseconds = 3'000) {
    for (int i = 0; i < milliseconds / 20; ++i) {
        if (ready()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds{20});
    }
    return ready();
}

} // namespace md::test
