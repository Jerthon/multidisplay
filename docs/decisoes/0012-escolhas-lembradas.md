# 0012 — Escolhas lembradas e permissão dada uma vez

**Contexto.** O PRD manda toda sessão começar sem câmera, microfone e toque, e pedir uma confirmação antes de eles voltarem de uma interrupção. No uso diário com um tablet, isso significou marcar o toque e autorizá-lo de novo a cada reconexão. Quem usa o produto pediu o contrário: a permissão se dá uma vez, e o que estava ligado continua assim, em cada aparelho, até a própria pessoa desligar.

**Decisão.**

- Cada função ganhou uma **marca**, que diz o que a pessoa quer, ao lado da situação, que diz o que acontece agora. Só uma pessoa desmarca: ao desligar, ao recusar ou em **Parar compartilhamento**. Queda, calor, tela fechada ou outro aplicativo com o sensor só fazem uma pausa.
- O que está marcado volta sozinho quando o motivo da pausa acaba, e também na conexão seguinte.
- O dono da função ([protocolo](../protocolo.md#61-consentimento)) guarda a marca e a permissão no registro do par. Desfazer o pareamento, parear de novo ou escolher **Voltar a perguntar** apaga as duas.

**Difere do PRD** em três pontos: a sessão nova sem sensores (seção 2, "Uso recorrente"), a confirmação antes de reativá-los (seções 7.3 e 9) e o critério "nenhum sensor deve reativar sozinho" do T09.

**O que continua valendo.**

- Na primeira vez, cada função exige a resposta de quem é exposto por ela, no lado dela. Parear não autoriza nenhuma.
- Câmera e microfone só funcionam com o aplicativo à vista. Quando ligam sem ninguém pedir ali, o aparelho avisa e oferece **Desligar**.
- Toque, câmera e microfone só voltam sozinhos com uma janela ou o ícone da bandeja mostrando, no PC, o que está ligado.
- Com o PC bloqueado, os três ficam em pausa e nenhuma sessão começa ([decisão 0013](0013-computador-bloqueado.md)). Abrir a webcam em um programa não liga a câmera.

**Consequências.**

- Reconectar não pergunta nada, nem com os dois programas reiniciados.
- **Câmera e microfone podem voltar a captar sem um toque naquele momento**, e quem tem na mão um aparelho já autorizado controla a segunda tela sem pergunta no PC. É o preço do pedido, e está entre os [riscos que permanecem](../seguranca-e-privacidade.md#8-riscos-que-permanecem).
- Se isso não for aceitável, a alternativa é lembrar só a tela, o som e o toque, e pedir câmera e microfone a cada conexão. A mudança cabe em `DeviceEngine::restore()` e `onApprovalNeeded()`.
- Uma falha não se resolve sozinha: o sensor ocupado espera a pessoa tentar de novo, reabrir o aplicativo ou se conectar outra vez. Insistir disputaria o microfone com a ligação em andamento.
- O protocolo só ganhou um campo opcional, e versões diferentes continuam conversando. Cada lado guarda o que é dele: com o PC na 0.1.3 ou anterior, tela, toque e som não são lembrados entre conexões.
