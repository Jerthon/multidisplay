// O que o agente pede ao sistema a respeito do próprio processo. Cada sistema tem a sua implementação.
#pragma once

#include <filesystem>
#include <string>

namespace md::process {

// Antes de criar qualquer thread. Um despejo de falha guardaria em disco a chave e trechos de mídia, e
// por isso é desligado. Os pedidos de encerramento passam a esperar por waitForExit().
void prepare();

// Volta quando o sistema ou requestExit() pede para encerrar.
void waitForExit();
void requestExit(); // qualquer thread
// Um serviço do sistema travado não pode prender o agente: passado o prazo, ele sai à força. O próprio
// sistema remove então a tela e os dispositivos.
void limitExit();
// O último passo, com tudo já encerrado e guardado.
void leave();

// Pasta das preferências desta conta, fechada às outras. Nasce no primeiro uso.
[[nodiscard]] std::filesystem::path configDirectory();
// Substitui de uma vez: uma queda de energia nunca deixa um arquivo pela metade.
[[nodiscard]] bool replaceFile(const std::filesystem::path& path, const std::string& content);

} // namespace md::process
