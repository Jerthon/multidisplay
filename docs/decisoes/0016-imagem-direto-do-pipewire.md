# 0016 — Imagem da segunda tela direto do PipeWire

**Contexto.** O portal cria a saída virtual, pergunta à pessoa e devolve o número do fluxo de vídeo. Ele também oferece, em `OpenPipeWireRemote`, uma conexão com o PipeWire que só enxergaria aquele fluxo. No Ubuntu 26.04, esse pedido trava o portal por mais de um minuto quando outro programa, qualquer um, sai do barramento da sessão no mesmo instante. A segunda tela fica sem imagem, e os outros programas ficam sem as janelas de abrir arquivo.

**Decisão.** A autorização continua sendo só do portal. Concedida a saída, o agente lê no PipeWire o número de série dela (`serialOf`), e cada captura abre a própria conexão (`openPipeWire`), presa a esse número e com a ordem de não aceitar outra fonte.

**Por quê.**

- A conexão do portal existe para programas isolados, que não alcançam o PipeWire sozinhos. O agente já fala direto com ele para o som, o microfone e a webcam.
- Esperar pouco pelo portal e só então seguir sem ele funcionaria, mas ainda o travaria para os outros programas.
- O número comum de um fluxo volta a ser usado depois que ele acaba. O de série, nunca. A própria especificação do portal recomenda o de série, que ela só informa a partir da versão 6; o Ubuntu 26.04 tem a 5.
- Sem o alvo, o PipeWire liga a captura à fonte de vídeo padrão, e o aparelho mostraria a webcam da pessoa. No Fedora 44, isso acontecia até pela conexão do portal.

**Consequências.**

- Um portal travado por outro motivo ainda atrasa a autorização, mas não a imagem de uma saída já concedida.
- Se a saída some, a captura falha e a sessão se refaz, em vez de mostrar outra coisa.
- Um pacote isolado, como Flatpak ou Snap, precisaria voltar à conexão do portal.
- `desktop_probe` abre a captura com o portal parado e, com uma webcam por perto, pede uma saída que não existe.
