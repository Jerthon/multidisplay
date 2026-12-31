#include "../process.hpp"

#include <cstdio>
#include <thread>

#include <windows.h>
#include <io.h>
#include <knownfolders.h>
#include <shlobj.h>

#include "md/core/log.hpp"
#include "md/windows/win32.hpp"

namespace md::process {
namespace {

// Bem mais do que a despedida e a remoção da tela costumam levar.
constexpr DWORD kExitLimitMs = 8'000;

HANDLE exitEvent() {
    static const win::Handle event = win::newEvent();
    return event.get();
}

// Sem janela nem terminal, o agente nasce sem ter onde escrever. Chamado de um terminal, escreve nele; no
// uso normal, o registro vai para um arquivo, refeito a cada execução.
void openOutput() {
    if (::_fileno(stderr) >= 0) return; // já veio com uma saída, como em "agente > arquivo"
    if (::AttachConsole(ATTACH_PARENT_PROCESS) != 0) {
        ::SetConsoleOutputCP(CP_UTF8);
        (void)::_wfreopen(L"CONOUT$", L"w", stdout);
        (void)::_wfreopen(L"CONOUT$", L"w", stderr);
    } else {
        (void)::_wfreopen((configDirectory() / L"agente.log").c_str(), L"w", stderr);
    }
    // O Windows não oferece a escrita por linha, e uma falha levaria embora as últimas.
    (void)std::setvbuf(stderr, nullptr, _IONBF, 0);
}

} // namespace

void prepare() {
    // Sem isto, uma falha mandaria a memória do processo ao relatório de erros do Windows.
    ::SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
    // Uma biblioteca plantada na pasta de onde o agente foi chamado nunca é carregada.
    ::SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    openOutput();
    (void)exitEvent();
    ::SetConsoleCtrlHandler(
        [](DWORD) -> BOOL {
            requestExit();
            return TRUE;
        },
        TRUE);
}

void waitForExit() {
    ::WaitForSingleObject(exitEvent(), INFINITE);
}

void requestExit() {
    ::SetEvent(exitEvent());
}

void limitExit() {
    std::thread([] {
        ::Sleep(kExitLimitMs);
        log::warn("agente", "um serviço do sistema não respondeu; encerrando sem esperar por ele");
        ::TerminateProcess(::GetCurrentProcess(), 0);
    }).detach();
}

// A saída normal do Windows derruba as outras threads onde estiverem, inclusive a de limitExit(), e uma
// trava que elas deixem fechada prenderia o processo para sempre.
void leave() {
    std::fflush(nullptr);
    ::TerminateProcess(::GetCurrentProcess(), 0);
}

// A pasta de dados locais da conta já nasce fechada às outras.
std::filesystem::path configDirectory() {
    wchar_t* folder = nullptr;
    std::filesystem::path path;
    if (SUCCEEDED(
            ::SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &folder))) {
        path = std::filesystem::path(folder) / L"MultiDisplay";
    }
    ::CoTaskMemFree(folder);
    std::error_code error;
    std::filesystem::create_directories(path, error);
    return path;
}

// Grava ao lado e troca o nome: se a energia cair, fica o arquivo antigo ou o novo, nunca metade.
bool replaceFile(const std::filesystem::path& path, const std::string& content) {
    std::filesystem::path temporary = path;
    temporary += L".novo";
    {
        const win::Handle file(::CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr,
                                             CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
        DWORD written = 0;
        if (!file ||
            ::WriteFile(file.get(), content.data(), static_cast<DWORD>(content.size()), &written,
                        nullptr) == 0 ||
            written != content.size() || ::FlushFileBuffers(file.get()) == 0) {
            return false;
        }
    }
    if (::MoveFileExW(temporary.c_str(), path.c_str(),
                      MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) {
        return true;
    }
    ::DeleteFileW(temporary.c_str());
    return false;
}

} // namespace md::process
