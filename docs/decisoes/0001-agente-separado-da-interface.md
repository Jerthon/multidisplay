# 0001 — Agente separado da interface

**Contexto.** A sessão precisa continuar com a janela fechada, e uma falha na interface não pode derrubar a tela nem deixar um sensor ligado. O PRD exige que nenhum quadro passe pela interface.

**Decisão.** `multidisplay-agent` faz todo o trabalho. `multidisplay` (Qt/QML) e `multidisplayctl` falam com ele por um soquete local, em JSON, e recebem sempre o estado completo.

**Consequências.**

- A interface pode ser trocada, fechada ou reiniciada sem efeito na sessão.
- O agente não depende de Qt e pode rodar como serviço do usuário.
- O soquete vira uma fronteira de segurança: só aceita processos do mesmo usuário, com mensagens limitadas a 64 KiB e no máximo oito clientes.
- Como os indicadores de câmera e microfone ficam na interface, o agente põe toque, câmera e microfone em pausa se ela desaparecer por mais de 5 s, e não os religa sozinho sem ela. Sem bandeja no ambiente, fechar a janela encerra o agente.
