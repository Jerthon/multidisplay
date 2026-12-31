// Reconhece o Windows simulado, onde alguns testes não fazem sentido.
#pragma once

#include <windows.h>

namespace md::win {

inline bool runningOnWine() {
    return ::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
}

} // namespace md::win
