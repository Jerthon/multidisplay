# 0015 — No KDE, um canal de toque próprio no lugar da libei

**Contexto.** Quando um dedo encosta na barra de título de uma janela, o KWin passa a esperar que ele saia, e até lá não entrega nenhum outro toque a programa nenhum, em tela nenhuma. Se o dedo for cancelado, porque o Android tomou o gesto, a tela mudou ou a conexão caiu, o KWin não percebe e continua à espera. Só um dedo com o mesmo número encerra a espera, e a libei dá a cada um um número inédito. Com ela, o toque só voltava ao sair da sessão gráfica. Aconteceu no uso diário da versão 0.2.0.

**Decisão.** No KDE, um cliente pequeno do protocolo EI (`EiChannel`) fala direto com o KWin, pelo mesmo canal que o portal concede. `KwinTouch` dá a quem encosta o menor número livre, em uma contagem única para todos os aparelhos, e acompanha cada dedo até o KWin confirmar que leu a saída dele. Se ele pode não ter visto o fim de um, o mesmo número encosta e sai de novo, longe de qualquer tela. O GNOME continua com a libei.

**Por quê.**

- Uma tela de toque de verdade também repete os números. Com eles, o próximo toque solta o que tiver ficado preso, mesmo que o agente tenha morrido com o dedo encostado.
- Soltar o dedo em vez de cancelar dispensaria tudo isto, mas valeria como um clique onde ele estava: no botão de fechar, por exemplo.
- O pedido de toque do próprio portal aceita qualquer número, mas o portal do KDE ignora de qual tela é o ponto.
- Uma libei alterada teria de acompanhar para sempre as correções da original. O cliente tem cerca de 400 linhas, só sabe tocar e nunca pede ponteiro nem teclado.
- O GNOME não tem o defeito: os mesmos dedos perdidos foram ensaiados nele com a libei, e todos os toques seguintes chegaram.

**Consequências.**

- Depois de um cancelamento, o próximo toque pode esperar até 0,6 s, em todos os aparelhos. Meio segundo depois de tocada na barra, a janela começa a se mover, e o KWin não desiste nem com o cancelamento. Só um dedo que sai depois disso a detém. Sem a espera, ela seguiria o toque seguinte, ou o mouse.
- O tempo conta de quando o KWin confirma ter visto o dedo encostar, e uma pergunta vai antes do dedo que encerra a espera. Um KWin que esteve parado trata primeiro o que chegou e só depois olha o relógio da janela.
- O KWin cancela de uma vez os dedos de todos os aparelhos, porque um foi cancelado ou porque um canal acabou com um dedo encostado. Os outros aparelhos são avisados, e cada um cuida dos seus.
- Cada aparelho tem o próprio canal, e o KWin os lê em qualquer ordem. Por isso um número só volta a ficar livre depois da confirmação.
- O dedo que encerra a espera encosta longe de qualquer tela, onde não há o que clicar. Se houver um menu aberto, ele se fecha, e o KWin anota no registro do sistema toques que não caíram em janela nenhuma. Ele encosta e sai duas vezes: com uma janela em movimento, a primeira saída pode ficar com ela e não chegar à barra de título.
- Um agente que morre com o dedo na barra não avisa ninguém. O seguinte começa encerrando a espera pelos números de 10 a 13. Se ele foi instalado com a sessão gráfica já aberta, encerra de 1 a 2.000, porque a versão 0.2.0 pode ter deixado o KWin preso a um número qualquer. Isso ocupa o KWin por uns 150 ms, uma vez, e ninguém precisa sair da sessão depois de atualizar.
- O KWin troca o dispositivo de toque a cada mudança nas telas e joga fora o que ainda não leu do antigo. O que não tinha sido confirmado é mostrado no dispositivo seguinte. No GNOME, um pedido de confirmação [derrubaria o ambiente](../arquitetura.md#toque) se a tela se fechasse antes da resposta. O KWin responde assim que lê, e nada fica para depois: em 576 telas fechadas nesse instante, metade delas com ele parado, continuou de pé.
- Encerrar uma tela espera as confirmações por até 3 s. Se o KWin não responder a tempo, os números passam a outro aparelho, ou à próxima tela.
- Tudo aqui vem do comportamento do KWin 6.8. Se uma versão futura corrigir a espera, o mecanismo fica inofensivo e pode sair junto com `KwinTouch` e `EiChannel`. Um tempo de arraste maior que o padrão, mudado à mão nos arquivos do KDE, ainda pode custar um toque.
- `kwin_touch_test.cpp` prova as regras contra um servidor EI de verdade, com as manias do KWin, e `title_probe` contra o próprio KWin.
