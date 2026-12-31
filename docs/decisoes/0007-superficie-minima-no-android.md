# 0007 — Superfície mínima no Android

**Contexto.** O QR Code usa um endereço `multidisplay://`. Seria simples registrar esse endereço para que a câmera do sistema abrisse o aplicativo. Também seria possível manter a sessão em segundo plano com um serviço.

**Decisão.** Nenhum dos dois. O código só é lido pelo leitor do próprio aplicativo, e sair da frente encerra câmera, microfone, som e imagem.

**Consequências.**

- Uma página ou mensagem não consegue iniciar uma conexão com um computador escolhido por outra pessoa.
- A pessoa abre o aplicativo antes de ler o código. É um passo a mais, uma única vez por computador.
- O microfone e a câmera nunca funcionam sem o aplicativo à vista, o que atende à seção 9 do PRD sem depender de aviso.
- Atender uma ligação na tela do telefone interrompe a segunda tela. Ela volta sozinha com o aplicativo e, desde a [decisão 0012](0012-escolhas-lembradas.md), com os sensores que estavam marcados.
- Em poucos segundos fora da frente, o Android corta a rede do aplicativo ou o congela, e a sessão cai. O aparelho não insiste enquanto está fora, porque nenhuma tentativa daria certo: guarda que a pessoa não encerrou nada e se reconecta quando ela volta.
- Pelo cabo, quem oferece a conexão é o computador. Se a sessão cair nesse intervalo, a pessoa a pede de novo nele. O computador não insiste sozinho, porque isso abriria uma pergunta do Android por cima da ligação.
