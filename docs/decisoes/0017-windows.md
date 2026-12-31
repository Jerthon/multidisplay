# 0017 — Windows com as peças que ele já aceita

**Contexto.** O PRD pede, no Windows 11, drivers próprios de monitor e de som. O Windows só carrega um driver de tela ou de som assinado por uma empresa registrada na Microsoft, o que pede certificado, contrato e ensaios de compatibilidade. Este projeto não tem nada disso, e quem usa Windows ficaria sem o programa.

**Decisão.** Juntar o que o Windows já aceita:

| Função | Peça |
| --- | --- |
| Segunda tela | [Virtual Display Driver](https://github.com/VirtualDrivers/Virtual-Display-Driver), livre, já assinado pela SignPath Foundation, que vai dentro do instalador |
| Toque | dispositivo de toque sintético do próprio Windows |
| Som | cópia do que toca na saída padrão |
| Microfone | um cabo de áudio virtual que a pessoa instala, como o VB-CABLE |
| Câmera | câmera virtual do Windows 11, com uma biblioteca nossa |
| Cabo | a rede que o aparelho cria ao dividir a internet por USB |

Quem comanda o driver é um serviço pequeno, `MultiDisplayTela`, a única parte com privilégios.

**Por quê.**

- O driver de tela é do mesmo tipo que o PRD descreve (IddCx). Muda quem o escreveu e assinou, e não o que ele faz.
- Criar um monitor exige privilégios, e o agente não deve tê-los: ele fala com a rede. O serviço só entende "crie uma tela deste tamanho", só atende quem está diante do computador, e não vê imagem, som nem rede.
- Uma tela vale pela conexão entre o agente e o serviço. Se o agente cair, ela some, sem nada a limpar.
- O modo acessório do Android precisaria trocar o driver do celular no Windows, o que atrapalharia a cópia de fotos e o depurador. A rede por USB não mexe em nada, e o resto do caminho é o mesmo do Wi-Fi.
- O MinGW compila tudo no Linux, no mesmo container dos outros pacotes, e o Wine roda quase todos os testes.

**Consequências.**

- Funciona no Windows 10 a partir da versão 2004, e não só no 11. A câmera é a exceção: só o 11 aceita uma vinda de um programa.
- O aparelho não é uma saída de som a escolher, como no Linux: ele repete o som do computador. O RF09 fica atendido em parte.
- O microfone depende de um programa que a pessoa instala. O MultiDisplay o reconhece e diz quando ele falta.
- O instalador e os programas não têm assinatura digital. O SmartScreen avisa, e o Controle Inteligente de Aplicativos recusa.
- O driver é o arquivo publicado pelo projeto dele, com a soma conferida na compilação. Uma versão nova pede novo ensaio em um Windows de verdade, que a esteira faz (`tests/packaging/lifecycle.ps1`).
- Um driver próprio, se um dia houver quem o assine, entra no lugar deste sem mudar o agente: a conversa com o serviço é a mesma.
