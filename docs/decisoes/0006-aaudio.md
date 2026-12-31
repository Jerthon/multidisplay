# 0006 — AAudio no Android

**Contexto.** O PRD sugere `AudioTrack` e `AudioRecord`. O Opus e a espera adaptável já ficam no código nativo, então as amostras teriam de atravessar a máquina virtual duas vezes.

**Decisão.** Abrir os dois dispositivos com AAudio, direto no código nativo. O microfone usa a origem `VOICE_COMMUNICATION` e liga o cancelador de eco do aparelho na mesma sessão. A saída continua sendo de mídia, com o volume que a pessoa espera para vídeos.

**Consequências.**

- Não há cópia nem pausa de coleta de lixo no caminho do som.
- O dispositivo é reaberto quando a rota muda, por exemplo ao ligar um fone.
- A saída começa com dois ciclos do hardware de folga e aumenta só se houver falhas.
- A AAudio só é confiável a partir do Android 9. Na [versão para aparelhos antigos](0011-aparelhos-antigos.md) entra a OpenSL ES, com um atraso um pouco maior e sem ligar o cancelador de eco, porque o sistema não informa a sessão de captura. Nela, prefira fone nas reuniões.
- O cancelamento de eco é o do aparelho. A qualidade varia entre fabricantes e precisa ser medida em aparelho real.
