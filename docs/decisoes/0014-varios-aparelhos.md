# 0014 — Vários aparelhos ao mesmo tempo

**Contexto.** O PRD (seção 1) prevê um aparelho por sessão e deixa "vários aparelhos simultâneos" fora do escopo inicial. Até a 0.1.4, um segundo aparelho era recusado. Quem usa o produto pediu que a janela liste todos os aparelhos encontrados, cada um com a opção de conectar, e que vários funcionem juntos.

**Decisão.**

- **Uma sessão por aparelho, até quatro.** `HostEngine` cuida do que é do computador: identidade, vínculos, pareamento e vagas. O que é de um aparelho fica em `HostSession`, com transporte, tela, som e escolhas próprios. O que acontece com um não alcança os outros.
- **Uma linha por aparelho.** O agente junta quem está no cabo, quem está por perto e quem já pareou, e a mesma lista serve à janela e à linha de comando.
- **Cada aparelho tem um número**, dado no primeiro pareamento e guardado enquanto o vínculo existir. O número está no nome dos dispositivos virtuais (`MultiDisplay Camera 2`), na referência que uma tela faz à outra e na autorização de tela lembrada. O número 1 não aparece nos nomes, que assim continuam os de quem já usava um aparelho só.
- **Na rede, o aparelho pareado avisa que está por perto.** Com o aplicativo à vista e sem sessão, ele abre uma conexão autenticada com cada PC conhecido e a mantém. O PC o lista e, quando alguém escolhe **Conectar**, responde com um convite; quem abre a sessão continua sendo o aparelho.
- **As telas são arrumadas em conjunto.** Uma pode encostar na outra, e o lugar de todas é refeito quando uma abre, gira ou fecha.

**Por quê.**

- Quatro telas já ocupam a placa de vídeo, a rede e a área de trabalho de um computador comum. Acima disso, todas piorariam, e a recusa com aviso é mais honesta.
- O número não pode mudar: quem escolheu a câmera de um aparelho no programa de reunião não pode encontrar nela a imagem de outro.
- O aparelho continua sem atender chamadas ([decisão 0007](0007-superficie-minima-no-android.md)). Se o PC o procurasse, ele teria de abrir uma porta ou se anunciar para a rede inteira. Do jeito escolhido, só os PCs pareados ficam sabendo dele.
- Uma tela que fecha ou muda de tamanho deixaria um vão, ou ficaria por cima de quem estava encostada nela. O GNOME ainda refaz a posição de **todos** os monitores a cada saída que nasce, muda de tamanho ou some. Cuidar de uma tela por vez não resolveria nenhum dos dois casos.

**Consequências.**

- As perguntas esperam a vez. As janelas de autorização do sistema são iguais entre si e não dizem de qual aparelho são; duas abertas juntas levariam a pessoa a responder à errada. Entre um pedido de pareamento e o seguinte passa um segundo, para um clique repetido não aceitar quem ainda nem foi lido. Na janela, um botão que acabou de mudar de sentido ignora cliques por meio segundo.
- As telas já autorizadas também nascem uma de cada vez. O portal do KDE dá o mesmo nome a duas saídas criadas no mesmo instante, e nenhuma seria posta no lugar. Resta uma janela de cerca de dois décimos de segundo: responder à pergunta de um aparelho no momento exato em que a tela lembrada de outro nasce. Se acontecer, desligar e ligar a tela resolve.
- Bloquear, dormir e **Parar compartilhamento** valem para todos os aparelhos. **Desconectar** vale para um.
- No cabo, o aparelho só diz quem é depois de autenticado. Para mostrar o nome certo antes disso, o agente guarda o número de série misturado a um valor próprio deste computador, que não serve para identificá-lo em outro lugar ([segurança](../seguranca-e-privacidade.md#6-dados-pessoais)).
- O canal local mudou: o estado traz `sessions` e `devices` no lugar de uma sessão só. A janela da 0.1 não entende o agente da 0.2. A nova reconhece o agente antigo e oferece reiniciá-lo.
- O protocolo ganhou uma intenção (`standby`). Um aparelho na 0.1.4 conecta como antes, mas só aparece como disponível no cabo. Um aparelho novo diante de um PC antigo tenta avisar, é recusado e conecta pelo botão de sempre.
