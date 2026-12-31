# 0004 — Cabo em modo acessório do Android

**Contexto.** O cabo precisa funcionar com a rede desligada, sem depuração USB e sem programa instalado no computador além do MultiDisplay. As opções eram ADB, rede por USB (*tethering*) e o Android Open Accessory (AOA).

**Decisão.** AOA pela libusb. O TLS 1.3 roda por cima do cabo como em qualquer outro canal, e um multiplexador próprio divide tela, toque, sons e câmera por prioridade.

**Consequências.**

- ADB foi descartado porque exige ativar a depuração, que dá controle total sobre o aparelho a qualquer computador autorizado.
- A rede por USB ficou de fora. Ela depende do plano e do fabricante, e muda a rota de internet do computador. Está registrada como limitação na [homologação](../homologacao.md).
- O cabo recebe a mesma autenticação da rede. Um computador desconhecido não abre sessão só por estar ligado ao aparelho.
- Só recebe o pedido quem oferece transferência de arquivos ou depuração, ou quem é de um fabricante de celulares e não está em uso por um driver. Um adaptador de rede da mesma marca não é incomodado.
- A troca para o modo acessório interrompe por instantes a transferência de arquivos. Por isso ela só acontece quando a pessoa pede ou quando ligou a opção de conectar sozinho.
- A opção de conectar sozinho espera o primeiro pareamento. Sem nenhum aparelho conhecido, o pedido só levaria a uma recusa: parear pelo cabo exige que a pessoa esteja na frente do computador e tenha escolhido **Conectar** na linha dele.
- O Android só entrega o cabo a um dono por vez, e só o solta quando o último a segurá-lo o fecha. Por isso, nos dois lados, só a sessão é dona do canal. Quem pode precisar cancelar a tentativa guarda uma referência que não o prende.
- Encerrada a sessão, o computador devolve o aparelho ao modo comum. Se ela durou menos de dez segundos, o Android ainda conta o prazo dele e continua como acessório. A conexão seguinte aproveita esse modo.
- O cabo não avisa que o aplicativo fechou: ele só para de aceitar dados. Se o aparelho não lê nada por oito segundos, o computador dá a conexão por perdida, solta o cabo e procura de novo por quinze segundos. Sem esse prazo, um aplicativo que desistisse no meio da apresentação prenderia o cabo até alguém o retirar.
- Só a recusa do próprio aparelho conta como falta de suporte. Um pedido que se perde no caminho, como em um mau contato, é repetido, até três vezes.
- Se o cabo se solta antes de o aplicativo responder, o pedido espera o aparelho voltar, também por até três vezes. Isso cobre o computador que acorda com o acessório da sessão anterior ainda de saída: aberto por engano, ele se perde em seguida, e o aparelho de verdade ainda não chegou.
- A lista da libusb não basta para saber quem está no cabo. Com a libudev 258 a 259.9, que é a do Ubuntu 26.04, um aparelho retirado continua nela se outro ocupar a mesma porta depressa. Por isso o endereço de cada um é conferido com o que o sistema dá à porta.
- Um quadro de vídeo grande não segura um toque, porque o envio é dividido em fragmentos de até 16 KiB.
