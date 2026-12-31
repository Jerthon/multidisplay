# 0010 — Adaptação à rede com medida própria

**Contexto.** A libdatachannel (0002) não traz o controle de congestionamento da biblioteca do Google. O ensaio com a rede limitada a 8 Mb/s e 2% de perda (teste T08 do PRD) derrubou as duas primeiras versões do nosso:

- *Tudo pelo canal confiável.* Relatórios e sinais de vida ficavam presos à espera de retransmissões e a sessão era suspensa. Os reenvios sem limite enchiam ainda mais a fila, até 52% de perda. Um único pacote perdido parecia passar do limite de 1%, então a qualidade nunca voltava.
- *Só a taxa do codificador.* Quando a rede caía de 50 para 8 Mb/s, a imagem congelava por até 2,7 s. Um codificador não obedece a qualquer taxa: com um conteúdo cheio de detalhes, o OpenH264 manda quase o dobro do pedido. A fila do roteador transbordava, o quadro de referência que consertaria a imagem se perdia nela e o ciclo recomeçava.

A terceira versão resolveu as quedas de verdade, mas aprendia demais com um soluço. Quando o sinal, ou um dos aparelhos, parava por alguns décimos de segundo, o pouco que passava virava um limite de 1 a 2 Mb/s, que crescia 2% por segundo. A pausa terminava e a imagem continuava presa por até mais um segundo. O ensaio de resistência flagrou isso em um computador que ficou sem memória livre.

**Decisão.**

- Provas de vida e relatórios viajam em pacotes RTCP próprios, sem garantia. Cada relatório leva totais, e não diferenças.
- A fila é medida como no CoDel (RFC 8289): o menor trânsito de uma janela curta contra o menor dos últimos segundos.
- A capacidade medida limita **o que sai**, e não apenas a taxa pedida ao codificador. O excesso espera em quem envia: ali ele não atrasa toque nem voz, não se perde e faz a captura pular quadros.
- Com a fila grave, o vídeo espera chegar o que já está no caminho. A conta usa os pacotes enviados menos os relatados. O atraso medido não serve para isso, porque continua crescendo enquanto a fila já se desfaz.
- Cada pacote informa quanto esperou antes de sair. Sem isso, o vídeo segurado de propósito parecia fila da rede, e a taxa descia em espiral até o mínimo.
- **Só vale medida que representa a rede.** Se quase nada saiu, se quase nada chegou por menos de 250 ms, ou se faltaram relatórios no período, o vídeo espera a fila andar e nada se aprende. A fila que volta logo depois de esvaziada continua a mesma contagem; sem isso, um conteúdo leve em uma rede lenta nunca revelaria o limite.
- **O limite é posto à prova.** Assim que a fila some, ele dobra a cada 100 ms, e a taxa pedida ao codificador o acompanha. Se era um soluço, em menos de meio segundo o limite deixa de existir e a taxa volta inteira. Se a rede enche de novo, a prova fracassou. Depois de duas, a rede é mesmo assim: a taxa cai para 90% do que cabe e volta a crescer devagar. Uma recaída em menos de dez segundos conta como fracasso, para uma rede que oscila ficar com a taxa do pior momento.
- **A pausa termina com o silêncio.** O que o roteador descartou nunca chega, então a conta do que está no caminho não fecharia. Se o outro lado diz que nada mais chega, a fila acabou. A perda que aparece logo depois é antiga e não conta como a rede de agora.
- Um buraco de mais de cem pacotes não é pedido de volta. Um quadro de referência novo custa menos à rede e chega antes.
- Com fila no caminho, quem recebe espera mais por um reenvio antes de desistir e pedir um quadro de referência, que é bem maior.
- Perda sem fila não reduz a taxa, só o degrau, como pede a seção 8.3 do PRD.
- Um degrau que caiu por falta de processador só é tentado de novo com ele mais livre, ou depois de cinco minutos. Sem isso, em um computador ocupado, a imagem trocava de tamanho a cada meio minuto.
- Reenvios têm cota.
- O motivo mostrado às pessoas segue a média de um segundo da taxa. A taxa muda em décimos de segundo; se o aviso a acompanhasse, piscaria a cada soluço e a cada prova do limite.

**Consequências.**

- A imagem se adapta em décimos de segundo, sem derrubar as outras funções. Os números estão no [relatório de homologação](../homologacao.md).
- `tests/transport/adaptation_test.cpp` roda o ciclo inteiro em tempo simulado: quedas, soluços do sinal, pausas em cacho e um codificador que não obedece. Qualquer ajuste nos limiares precisa passar por ele.
- As regras foram escolhidas com varreduras de cenários, comparando com a versão anterior. Em 640 soluços de 80 a 700 ms, os que ainda atrasavam a imagem em mais de 200 ms depois de acabar caíram de 86 para nenhum. Em 128 sequências de dois a seis soluços, de 58 para 7. Nas quedas para 5 a 16 Mb/s o atraso não aumentou.
- As provas têm um preço: em uma queda para 3 Mb/s, abaixo do que o PRD exige, a transição leva 3,4 s em vez de 1,5 s.
- Vários soluços em poucos segundos ainda podem reduzir a imagem, e cada degrau leva 15 s para voltar.
- O controle foi feito para uma rede local e um único aparelho. Ele cede a outro tráfego, mas não busca uma divisão justa da banda, como o do WebRTC do Google faz na internet.
- A rede é simulada dentro do programa de ensaio, sem privilégio e sem alterar o computador. Um roteador de verdade ainda precisa confirmar os limiares.
