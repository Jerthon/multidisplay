// Faz as vezes do agente quando a janela tenta iniciar um: deixa um sinal de que foi chamado e sai.
#include <cstdlib>
#include <fstream>

int main() {
    const char* marker = std::getenv("MD_ENSAIO_AGENTE");
    return marker != nullptr && std::ofstream(marker) ? 0 : 1;
}
