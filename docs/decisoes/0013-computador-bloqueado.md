# 0013 — Computador bloqueado: a imagem fica, os sensores fazem uma pausa

**Contexto.** O PRD (seção 9) manda invalidar a sessão quando o computador se bloqueia. Assim foi até a 0.1.3: cada pausa desfazia a segunda tela, espalhava as janelas e exigia conectar de novo. Quem usa o produto pediu que o tablet continue ligado e mostre a tela de bloqueio, como qualquer monitor.

**Decisão.** O ambiente diz em qual de três situações o computador está (`Presence`):

| Situação | O que acontece |
| --- | --- |
| Alguém na frente | tudo funciona |
| Bloqueado | a sessão aberta continua, com imagem e som. Toque, microfone e câmera fazem uma pausa e voltam no desbloqueio, se ainda estiverem [marcados](0012-escolhas-lembradas.md). Nenhuma sessão, segunda tela ou pareamento começa |
| Ausente: outro usuário na frente ou computador dormindo | a sessão se encerra e a segunda tela se desfaz. Pela rede, o aparelho sabe o motivo e tenta voltar enquanto o aplicativo estiver à vista, sem o limite de tentativas de uma queda. No cabo, é o computador quem o chama, no desbloqueio |

**Por quê.**

- Quem decide o que aparece com o computador bloqueado é o próprio ambiente, em todos os monitores, e a segunda tela é um deles. O MultiDisplay não desenha nem esconde nada.
- O toque alcançaria a tela de bloqueio, e quem estivesse com o aparelho poderia mexer nela. Microfone e câmera captariam sem ninguém ver o indicador no computador.
- Um aparelho pareado que chegasse nessa hora abriria uma tela em um computador sem ninguém na frente.
- Ao dormir, a rede cai. Ao trocar de usuário, a área de trabalho passa a ser de outra pessoa.

**Consequências.**

- No KDE, o aparelho mostra a tela de bloqueio. As janelas somem dele em cerca de 40 ms, e nenhuma imagem delas chega depois.
- O GNOME fecha todas as telas compartilhadas quando a cortina dele desce, mesmo que só apague os monitores sem bloquear. O aparelho mostra um aviso, o som continua, e a segunda tela se abre de novo na volta. A captura às vezes falha pouco antes de o portal avisar que a tela foi fechada. Por isso o agente espera meio segundo pelo aviso antes de acusar uma falha, e a tela que falhou também volta no desbloqueio.
- Quem estiver perto do aparelho vê a tela de bloqueio e ouve o som do computador, como ao lado de um monitor com alto-falantes. Está entre os [riscos que permanecem](../seguranca-e-privacidade.md#8-riscos-que-permanecem).
- O aparelho fica aceso enquanto o computador está bloqueado. Se ele se apagasse, o Android tiraria o aplicativo da frente e a sessão cairia ([decisão 0007](0007-superficie-minima-no-android.md)). Esperando um computador que dorme, sem sessão a perder, ele pode se apagar.
- O aparelho na 0.1.3 ou anterior também continua ligado durante o bloqueio, porque a mudança é do computador. Pela rede, a espera depois de dormir precisa da 0.1.4 nele.
- Se isso não for aceitável, a alternativa é encerrar a sessão no bloqueio: basta tratá-lo como ausência em `SessionWatch::State::report()`.
