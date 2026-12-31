# Homologação

Escrito para quem decide se uma combinação pode ser liberada. Separa o que foi provado, o que foi escrito mas não pôde ser provado aqui, e o que não existe.

## 1. Situação em uma frase

**A experiência completa do PRD ainda não pode ser liberada.** Ela exige evidência no Windows 11 e no Linux, por cabo e por rede, com aparelhos reais. No Linux, o cabo já levou tela, toque, som e câmera a um tablet de verdade. O Wi-Fi e o microfone só foram provados com um Android virtual, e o uso de vários aparelhos ao mesmo tempo, com aparelhos simulados. O Windows, o macOS, o iPhone e o iPad estreiam na 1.0.0 e só passaram por testes automáticos: ninguém os usou ainda com um aparelho de verdade. A página do projeto avisa.

| Símbolo | Significado |
| --- | --- |
| ✅ | provado por ensaio automático que se repete com um comando |
| 🔶 | escrito e testado em parte; falta equipamento ou ambiente para provar |
| ❌ | não implementado |

## 2. Matriz de compatibilidade

As quatro linhas obrigatórias do PRD, seção 10.1.

| Computador | Rota | Situação | O que falta |
| --- | --- | --- | --- |
| Linux com Wayland, KDE Plasma 6.8 | Wi-Fi local | 🔶 | repetir com aparelho e rede sem fio reais, e medir as metas |
| Linux com Wayland, KDE Plasma 6.8 | USB direto | 🔶 | [ensaiado com um tablet](#pelo-cabo-com-um-tablet-de-verdade), na versão para aparelhos antigos. Faltam o microfone e um aparelho com Android 11 ou mais novo |
| Windows 11 x64 | Wi-Fi local | 🔶 | usar em um computador comum, com um aparelho de verdade, e medir as metas ([o que já foi provado](#nos-outros-sistemas)) |
| Windows 11 x64 | USB direto | 🔶 | idem. O cabo leva a rede que o aparelho cria ao dividir a internet, e não o modo acessório ([decisão 0017](decisoes/0017-windows.md)) |

O PRD (seção 1) pede que os ensaios no Linux comecem por três ambientes:

| Ambiente | Situação | Diferenças para a pessoa |
| --- | --- | --- |
| Fedora com KDE Plasma 6.8 | 🔶 | — |
| Fedora com GNOME 50 | 🔶 | a permissão do toque é uma chave à parte na janela do sistema; só alguns tamanhos de texto por resolução; com o computador bloqueado, a segunda tela se fecha até a volta |
| Ubuntu 26.04 LTS com GNOME 50 | 🔶 | as mesmas do GNOME no Fedora |

O aplicativo tem duas versões: a principal, para Android 11 ou mais novo, e a de aparelhos antigos, do 5.1 ao 10 ([decisão 0011](decisoes/0011-aparelhos-antigos.md)). Cada uma precisa da própria evidência.

Fora das linhas obrigatórias, a 1.0.0 leva o MultiDisplay a mais três sistemas:

| Sistema | Situação | O que falta |
| --- | --- | --- |
| Windows 10, da versão 2004 em diante | 🔶 | o mesmo que no Windows 11. A câmera não existe nele: só o 11 aceita uma vinda de um programa |
| macOS 13.3 ou mais novo | 🔶 | usar em um Mac comum, com um aparelho de verdade. A câmera do aparelho não é oferecida ([decisão 0018](decisoes/0018-macos.md)) |
| iPhone e iPad com o sistema 16.4 ou mais novo | 🔶 | usar em um aparelho de verdade: câmera, microfone, eco, temperatura e bateria. Só pelo Wi-Fi ([decisão 0019](decisoes/0019-iphone-e-ipad.md)) |

## 3. Requisitos

A tabela vale para o Linux com Android; o que muda nos outros está [logo depois](#nos-outros-sistemas). As provas são nomes de ensaios da [seção 7](#7-ambiente-dos-ensaios-e-como-repetir). "Android virtual" é o aplicativo de verdade, operado pela tela, contra o agente de verdade.

| ID | Situação | Prova | Ressalva |
| --- | --- | --- | --- |
| RF01 Preparar o computador | ✅ | `system_probe`, `ui_tests`, `package-test.sh`: RPM e DEB instalados, atualizados e removidos em um sistema limpo | — |
| RF02 Conectar o cabo | 🔶 | `UsbHostTest`: a libusb de verdade contra celulares simulados no barramento, do cabo ligado à queda e à volta, com um e com dois ao mesmo tempo. `AccessoryTest`, `AccessoryChannel`, `UsbChannelTest`, `LinkTest`. No Android 5.1 virtual, o aparelho deixado no cabo é chamado de volta depois do bloqueio e da suspensão. Um tablet de verdade trocou de modo, pareou, abriu a tela, voltou a conectar e retornou ao modo comum | a troca de modo varia entre fabricantes: repetir com aparelhos atuais |
| RF03 Usar a rede local | ✅ | Android virtual: QR Code lido pela câmera, busca na rede e conferência do número, em uma rede sem internet | — |
| RF04 Estender a área | ✅ | `desktop_probe`, `session_probe`. O portal só recebe pedido de saída virtual, nunca de monitor existente | — |
| RF05 Posicionar | ✅ | `session_probe`: esquerda, direita, acima e abaixo, no KDE e no GNOME. `desk_probe`: o mouse arrasta a tela na janela do programa, e a posição é lida no sistema; desfazer e as setas do teclado também a movem. `several_probe`: a tela de um aparelho encostada na do outro | em outros ambientes, abre os ajustes do sistema |
| RF06 Ajustar a imagem | ✅ | `session_probe`, Android virtual, `QualityProfiles` | — |
| RF07 Controlar a sessão | ✅ | Android virtual: painel, e tocar fora dele não chega ao PC | — |
| RF08 Desconectar | ✅ | `session_probe`, `endurance_probe`: janela volta, nenhuma tela sobra | — |
| RF09 Ouvir o PC | ✅ | `devices_probe`, Android virtual | — |
| RF10 Falar pelo aparelho | ✅ | `devices_probe`, Android virtual, com o som tocando junto | eco só se mede com aparelho real |
| RF11 Tocar a segunda tela | ✅ | `session_probe`: cem toques por disposição, dois dedos e giro no meio do gesto. `title_probe`: no KDE, dedos perdidos na barra de título de uma janela | pressionamento longo e zoom dependem do programa; conferir no piloto |
| RF12 Usar a webcam | ✅ | `devices_probe`, Android 16 e Android 5.1 virtuais com as duas lentes. No tablet, as duas também ([seção 5](#pelo-cabo-com-um-tablet-de-verdade)). Em programas de verdade, com imagens de teste ([seção 5](#a-câmera-em-programas-de-verdade)) | V4L2 não foi ensaiado: exige o v4l2loopback instalado |
| RF13 Combinar funções | ✅ | `SessionOverTransport.TodosOsFluxosAoMesmoTempo`, `endurance_probe` | — |
| RF14 Manter o controle local | ✅ | `FeaturesTest`, `HostTest`, `EngineTest`, Android virtual | difere do PRD a pedido de quem usa: a permissão é dada uma vez, e a escolha fica guardada ([decisão 0012](decisoes/0012-escolhas-lembradas.md)) |
| RF15 Recuperar uma sessão | ✅ | `HostTest`, `EngineTest`, Android virtual com quedas curta e longa, computador bloqueado e dormindo, pela rede no 16 e pelo cabo no 5.1, e ligação telefônica atendida pelo fone, nos dois, e na tela. `lock_e2e.py`: as telas de bloqueio do KDE e do GNOME | repetir a ligação em aparelho real: a tela de telefone varia entre fabricantes |
| RF16 Diagnosticar | ✅ | `system_probe`, `Metrics.ExportacaoSoContemCamposTecnicos`, `agent_e2e.py` | — |

### Nos outros sistemas

O motor, o protocolo, a segurança e a janela são os mesmos em todos, com os mesmos testes. O que se prova à parte é a integração com cada sistema:

| Parte | Windows | macOS | iPhone e iPad |
| --- | --- | --- | --- |
| Onde | [Wine](https://www.winehq.org), aqui; Windows Server 2022 e 2025, na esteira do GitHub | macOS 26, na esteira | simuladores do iPhone 17 e do iPad (A16), na esteira |
| Instalar, atualizar e remover | `lifecycle-windows.sh` e `lifecycle.ps1` | `package.sh`: o disco, a proteção dos programas, as licenças e a janela | o `.ipa` é montado e conferido, sem ser instalado |
| Tela e lugar dela | `session_probe` do Windows: quatro lados e várias escalas, em pé e deitada, com um e com dois aparelhos simulados | `MacosVirtualDisplay`, `MacosSession` | `ScreensTests`: o aplicativo operado pela tela, contra um computador de ensaio |
| Toque | `session_probe`: cem toques por disposição e dois dedos | `MouseTouchTest`, `MacosSession` | `ScreensTests`: um e dois dedos, contados pelo computador |
| Som e microfone | `session_probe`, com o VB-CABLE | `MacosSession`: só o som | `ScreensTests`: só o som |
| Câmera | `session_probe`, só no Windows de 2025, que é da geração do 11 | não é oferecida | falta: o simulador não tem câmera |

Em 31 de dezembro de 2026, a 1.0.0 foi usada pela primeira vez em um notebook com Windows, com placas Intel e NVIDIA. A câmera, o som e o microfone passaram, e a tela não: o Windows a duplicou, e o MultiDisplay só aceitava a estendida. Estendida à mão, a imagem chegou. A esteira não mostrou isso porque o Windows trata os servidores dela como computadores de mesa, em que ele estende. A 1.0.1 aceita os dois modos, e funcionou no mesmo notebook. O `session_probe` passou a trocar de um para o outro durante o uso, se o Windows da esteira permitir.

O Windows Server serve de prova porque tem o mesmo núcleo do Windows comum. Não é a mesma coisa que um computador de casa: sem placa de vídeo, sem painel e sem o Controle Inteligente de Aplicativos.

## 4. Casos de teste do PRD

| ID | Situação | O que foi feito | O que falta |
| --- | --- | --- | --- |
| T01 Trinta conexões | 🔶 | `endurance_probe`: 30 de 30 com imagem, mediana de 0,18 s e máximo de 0,20 s; nenhuma tela órfã. No tablet, meia dúzia de conexões pelo cabo | repetir as trinta por combinação, com aparelho real |
| T02 Posição e escala | ✅ | `session_probe`: quatro lados e quatro escalas, conferidos no sistema. `Arrangement`: os alinhamentos, o ímã e as quinas, com vários monitores | — |
| T03 Precisão do toque | ✅ | `session_probe`: cem toques em cada uma de cinco disposições. No tablet, dois toques comandados pelo adb chegaram ao ponto exato | dedo em vidro real |
| T04 Som e voz por dez minutos | 🔶 | `endurance_probe`: som e voz ao mesmo tempo por duas horas, com falhas de até 11 ms em cada um. Android virtual: microfone desligado e religado com o som tocando | eco com duas pessoas, fone e alto-falante |
| T05 Câmera em outro programa | 🔶 | troca de lente, recusa, sensor ocupado e quadro neutro em ensaio; Chrome, motor do Teams for Linux, Câmera do GNOME e OBS com imagens de teste ([seção 5](#a-câmera-em-programas-de-verdade)) | os quatro com aparelho real |
| T06 Latência com LED e câmera rápida | 🔶 | medida só por software, seção 5 | instrumentação óptica e acústica |
| T07 Fluidez e texto | 🔶 | fluidez em `endurance_probe`, dentro das metas nas três vezes; nitidez de letras de 12 e 14 pontos em `text_probe` ([seção 5](#nitidez-do-texto)); em `stall_probe`, a última mudança de uma tela parada chega mesmo com o computador engasgando. No tablet, o ritmo do painel se manteve por oito minutos | aparelho atual e leitura por duas pessoas |
| T08 Rede ruim | 🔶 | `network_probe`: a rede cai para 8 Mb/s com 2% de perda e volta, com as cinco funções ligadas (seção 5). `QualityTest`, `LinkMeter`, `SessionTest` | roteador real em 2,4 GHz e com isolamento de clientes. No Android virtual, um computador fora do alcance já leva ao aviso que sugere o cabo |
| T09 Segurança e interrupções | ✅ | `LinkTest`, `HostTest`, Android virtual: código vencido e reutilizado, par revogado, aparelho além do limite, bloqueio, queda, duas ligações telefônicas. O "nenhum sensor deve reativar sozinho" deu lugar a "só volta o que a pessoa deixou marcado, com o aplicativo à vista e com aviso" ([decisão 0012](decisoes/0012-escolhas-lembradas.md)), e o que ela desmarcou nunca voltou. O bloqueio, que pelo PRD encerraria a sessão, agora só põe os sensores em pausa ([decisão 0013](decisoes/0013-computador-bloqueado.md)): `lock_e2e.py` o prova com as telas de bloqueio do KDE e do GNOME | a ligação em aparelho real; o bloqueio e a suspensão em um computador comum |
| T10 Duas horas | 🔶 | `endurance_probe` por duas horas, com as cinco funções: nenhuma queda, nenhuma função perdida, nenhuma tela sobrando e memória estável. `package-test.sh`: atualização e remoção. Os números estão na [seção 5](#5-medições) | duas horas em aparelho real: no tablet foram oito minutos |
| T11 Dez pessoas | ❌ | — | depende de pessoas; fazer no piloto |

## 5. Medições

Medidas por programa com `endurance_probe`, no Fedora 44 com GNOME 50 e seis núcleos: trinta conexões e depois uma cena de vídeo em Full HD (22 Mb/s), toque, som, voz e câmera ao mesmo tempo. Em todos os ensaios, nenhuma queda, nenhuma função perdida e nenhuma tela sobrando.

- **Dez minutos**, três vezes, como pede o T07. Na segunda, outros programas ocuparam cinco núcleos no primeiro minuto.
- **Duas horas** (T10), com outros programas trabalhando em parte do tempo.

| Medida | Meta do PRD | Dez minutos, três vezes | Duas horas | |
| --- | --- | --- | --- | --- |
| Conectar até a primeira imagem, 30 vezes | até 8 s | mediana de 0,18 a 0,22 s, máximo 0,25 s | mediana 0,18 s, máximo 0,20 s | ✅ |
| Imagens diferentes por segundo | 58 | 59,3 a 60,0 | 59,2 | ✅ |
| Intervalo entre imagens, p95 | 25 ms | 22,5 a 24,7 ms | 24,0 ms | ✅ |
| Maior pausa da imagem | 100 ms em dez minutos | 43 a 65 ms | 132 ms no início, com a máquina disputada; depois, até 72 ms | ✅ |
| Tempo na qualidade de referência | — | 100%, 93% e 100% | 93% | — |
| Do desenho no PC à imagem decodificada, p95 | 80 ms na rede, 50 ms no cabo | 52 a 58 ms na rede | 60 ms na rede | 🔶 |
| Do toque à reação na imagem, p95 | 110 ms na rede, 75 ms no cabo | 74 e 76 ms na rede; 138 ms na segunda vez, com a máquina disputada | 76 ms na rede | 🔶 |
| Imagens da webcam por segundo | 28 | 30 | 30 | ✅ |
| Maior falha no som e na voz | 40 ms | 11 ms | 11 ms | ✅ |
| Memória | sem crescer | estável depois dos primeiros minutos | estável depois dos dez primeiros minutos | ✅ |

**O que estes números não dizem.** O computador e o aparelho simulado dividiram a mesma máquina e uma rede simulada, com 3 a 5 ms de atraso, 0,1% de perda e 50 Mb/s. Falta somar o Wi-Fi ou o cabo de verdade, o decodificador do aparelho e o tempo de a tela dele acender; por isso as duas latências estão em 🔶. As do cabo estão no bloco abaixo. Latência do som, da voz e da webcam e a sincronia entre elas exigem instrumentos ópticos e acústicos (T06).

### Pelo cabo, com um tablet de verdade

Um tablet com Android 5.1, processador MediaTek MT6592, 1 GB de memória e painel de 1280×800 a 53,5 Hz, com a versão para aparelhos antigos. Cabo USB 2.0, sem o adb no caminho. No computador, o KDE isolado, com a imagem codificada pelo processador e outros programas em uso. Foram oito minutos com texturas em movimento, toque e som ligados.

| Medida | Meta do PRD | Obtido | |
| --- | --- | --- | --- |
| Ida e volta no cabo | — | 0,45 a 0,57 ms | — |
| Imagens por segundo | 58 | 51 a 53, o máximo deste painel | 🔶 |
| Da captura no PC à entrega ao painel, média dos últimos quadros lida a cada segundo | até 50 ms (p95), desde o desenho | mediana de 27 a 30 ms em cada minuto; pior leitura de 37 a 47 ms, e uma de 139 ms no segundo minuto | 🔶 |
| Quedas | nenhuma | nenhuma | ✅ |
| Imagem parada, em 17 conferências | nenhuma | nenhuma | ✅ |
| Memória do aplicativo | sem crescer | 62,9 MB no início, 63,2 MB no fim | ✅ |
| Bateria | — | o nível não caiu com a tela acesa | — |
| Falta de processador, provocada | reduzir e manter o uso | de 800p a 53 quadros até 532p a 30, em três degraus; maior pausa de 0,28 s | ✅ |
| Segunda conexão | sem parear | sem parear, no mesmo aplicativo aberto | ✅ |

O ensaio mostrou três defeitos que os anteriores não alcançavam. Foram corrigidos e ganharam teste:

- **O cabo só servia uma vez.** Encerrada a sessão, os dois programas continuavam segurando o cabo, e a conexão seguinte exigia abri-los de novo. Acontecia com qualquer aparelho. Testes `CaboFicaLivreParaAProximaConexao` e `CaboFicaLivreNasDuasPontasQuandoASessaoTermina`.
- **A imagem congelava na primeira mudança de taxa.** O codificador trocava o nível do vídeo sem necessidade, e o decodificador antigo travava ([decisão 0009](decisoes/0009-h264-bt709.md)). Testes `TaxaDoNivelAcompanhaAImagem` e `NenhumaTaxaDaEscadaPassaDoNivel`, e uma conferência em `desktop_probe`.
- **Uma conexão abandonada no começo prendia o cabo.** Se o aplicativo desistia antes de o computador responder, este se dava por conectado para sempre, e só tirar o cabo resolvia. Agora ele desiste em 8 segundos, e a conexão seguinte entra. A situação foi provocada no tablet. Teste `EscritaDesisteQuandoNinguemLe`.

**A câmera** foi medida depois, em 28/12/2026, com a versão 0.1.3 e o adb no papel do cabo, por um programa comum do computador:

| Medida | Meta do PRD | Obtido | |
| --- | --- | --- | --- |
| Imagens novas por segundo, lente frontal em 720p | 28 | 20 | 🔶 |
| Imagens novas por segundo, lente traseira em 720p e em 1080p | 28 | 17 | 🔶 |
| Atraso da segunda tela sem e com a câmera ligada, mediana | até 50 ms (p95) | 28 e 34 ms; pior segundo com ela, 48 ms | 🔶 |
| A câmera continua ligada | — | sim, até ser desligada | ✅ |

As imagens foram só contadas, e nenhuma foi mostrada nem guardada. Por isso a orientação delas ainda precisa ser conferida por uma pessoa, em **Ver prévia**. O programa que contava também não olhava a hora delas, e a medida não mostrou o congelamento descrito [adiante](#no-uso-diário). Agora ele descarta as que chegam fora da hora, como faz uma janela de vídeo.

Faltam o tempo até a reação de um toque, o microfone e o Wi-Fi neste aparelho. A temperatura informada foi sempre de 25 °C e pode ser um valor fixo do modelo.

### No uso diário

Em 27 e 28/12/2026, o mesmo tablet foi usado como segunda tela, pelo cabo, em um computador de trabalho com KDE Plasma e as versões 0.1.1 e 0.1.3. Apareceram três defeitos que os ensaios não mostravam, porque o ambiente deles era diferente do real:

- **A posição e o tamanho do texto não mudavam no KDE.** O `kscreen-doctor` ignora, sem acusar erro, uma saída com pontos no nome, e a do programa instalado tem. No KDE isolado o programa não estava registrado, e a saída recebia outro nome. Agora ele se apresenta ali como o instalado, a saída é citada pelo número e toda mudança é lida de volta no sistema. Com a versão anterior, `session_probe` passou a reprovar 20 das suas 69 verificações.
- **A câmera desligava assim que era ligada.** O codificador do Android 5.1 recusa o perfil do H.264 sem o nível ([decisão 0011](decisoes/0011-aparelhos-antigos.md)). O defeito foi reproduzido em um Android 5.1 virtual, que agora faz parte dos ensaios. O conserto foi confirmado no próprio tablet, nas medidas acima.
- **A imagem da câmera congelava na primeira, como uma foto.** Os quadros saíam do computador sem a hora, e os programas de vídeo descartavam os seguintes por atraso. Com o defeito, uma saída de vídeo mostrava 3 de 60 imagens; agora mostra as 60 (`devices_probe`).

Em 29/12/2026, com a 0.2.0 no mesmo computador, apareceram mais dois, que só existem no KDE:

- **O toque parava de funcionar em todas as janelas, até sair da sessão gráfica.** Um dedo cancelado na barra de título de uma janela deixa o KWin à espera dele, e enquanto espera ele não entrega nenhum outro. Os ensaios só tocavam em janelas sem barra. Reproduzido no KDE isolado, com 0 de 5 toques depois do cancelamento, e corrigido com um canal de toque próprio ([decisão 0015](decisoes/0015-toque-no-kde.md)): agora chegam 5 de 5, logo em seguida e meio segundo depois, em cada situação de `title_probe`, inclusive com o KWin parado por 0,9 s antes ou depois do dedo cancelado. O conserto também solta o KWin que a 0.2.0 tiver deixado preso. O GNOME não tem o defeito: cinco dessas situações foram repetidas nele em um ensaio avulso, e todos os toques chegaram.
- **Os aparelhos não apareciam no ícone de som da bandeja, só nas configurações do sistema.** O ícone esconde os dispositivos que se declaram virtuais, como os do MultiDisplay faziam. Agora aparecem, o que foi conferido com o próprio filtro do Plasma 6.8.4. `devices_probe`.

A repetição dos testes dessa versão mostrou mais três, raros, que já existiam na 0.2.0:

- **Pelo cabo, o aparelho podia não ser chamado de volta quando o computador acordava.** Se o acessório da sessão anterior ainda saía do barramento, o pedido se gastava com ele, e era preciso escolher **Conectar**. Apareceu uma vez em milhares de repetições. Provocado de propósito, falhava sempre; agora o pedido espera o aparelho ([decisão 0004](decisoes/0004-cabo-em-modo-acessorio.md)). Testes `AcessorioDeSaidaNaoGastaOPedidoDeVolta` e `PedidoFeitoLogoDepoisDoFimNaoSePerde`.
- **Pelo cabo, um pedido podia esperar até meio minuto.** Feito bem no instante em que o computador tratava de outra novidade no cabo, ele era anotado, e nada acontecia até a novidade seguinte. Aparecia em 4 de 3.000 repetições com o processador disputado; agora, em nenhuma de 12.000. Teste `PedidoFeitoDuranteOutraConexaoEAtendidoNaHora`, que antes falhava sempre.
- **Com o serviço de som fora do ar, um aparelho podia ficar sem conexão até o MultiDisplay ser reaberto.** Enquanto o PipeWire não volta, o computador tenta se conectar a ele a cada segundo, e uma dessas tentativas podia prender para sempre a parte do programa que cuida daquele aparelho. A falha é do PipeWire anterior ao 1.6.12, como o do Ubuntu 26.04, e o MultiDisplay agora a evita. Apareceu uma vez, com dois aparelhos, ao reiniciar o serviço no Ubuntu. Repetida sem parar, prendia depois de umas 1.200 tentativas sem o serviço, ou de 48 com ele caindo ao acaso; agora, em nenhuma de 94 mil e de 118 mil. Teste `SoSegueComAThreadDePe`.

Com esses consertos, quem usa o tablet aprovou a 0.2.1 para virar a 1.0.0. Não há medida nova feita nele.

### Na preparação da 1.0.0

As versões 0.x foram de teste e não chegaram a público. O pacote que chega tem outro identificador, é reduzido e otimizado e não traz as facilidades de ensaio, por isso passou inteiro pelos Androids virtuais. Apareceram três defeitos, que já existiam:

- **Na versão para aparelhos antigos, em uma ligação atendida pelo fone, o microfone continuava ligado ao computador**, e antes do Android 10 o som do computador tocava por cima da conversa. Atendida na tela, a ligação já interrompia tudo. Agora, nos dois casos, o microfone é cedido, o computador fica sabendo do motivo e o som espera ([decisão 0011](decisoes/0011-aparelhos-antigos.md)). O ensaio reprovava em 5 verificações no Android 16 e em 3 no 5.1; agora passa em todas.
- **No Ubuntu, a segunda tela podia ficar quase dois minutos sem imagem**, no desbloqueio ou ao ser ligada. O pedido da imagem travava o portal do sistema quando outro programa saía do barramento no mesmo instante, e com ele as janelas de abrir arquivo dos outros programas. Provocado de propósito, acontecia em toda abertura, por 101 a 112 s. A imagem agora vem direto do PipeWire ([decisão 0016](decisoes/0016-imagem-direto-do-pipewire.md)): nas mesmas condições, 10 de 10 aberturas, a mais lenta em 3,7 s, e o portal não travou.
- **O aparelho podia mostrar a webcam do computador no lugar da segunda tela.** Se a saída virtual sumia no instante em que a captura abria, o PipeWire oferecia a fonte de vídeo padrão, e ela servia quando tinha o tamanho da tela do aparelho. Ninguém viu isso acontecer em uso; foi achado na leitura do código e provocado em um ensaio, no KDE e no GNOME. Agora a captura só aceita a saída autorizada. `desktop_probe`.

O Windows entrou nessa preparação. No Wine, os 514 testes passaram, menos um, que só vale em um Windows de verdade; os 35 da janela e as 24 conferências do instalador também. O Wine mostrou um defeito que o Linux não tem: **duas threads que usavam uma trava pela primeira vez no mesmo instante derrubavam o programa**, em qualquer parte dele e de vez em quando. O erro é da biblioteca de threads do compilador, e o MultiDisplay agora usa outra trava. Teste `DuasEstreiamAMesmaTravaJuntas`.

Em 30/12/2026, o Windows Server 2022 e o 2025 da esteira mostraram o que o Wine não mostrava. Já corrigidos, os dois passam em todas as conferências do instalador e da sessão, com 100 de 100 toques no ponto certo em cada disposição:

- **Com a segunda tela à esquerda, acima ou abaixo do monitor, os toques caíam longe do dedo.** O Windows conta o toque virtual a partir do canto da área de trabalho inteira, e não do monitor principal. À direita, os dois cantos são o mesmo, e por isso nada aparecia.
- **No 2025, ao chegar o segundo aparelho, a tela dele virava a principal**, e a barra de tarefas iria para lá. O Windows faz essa troca por conta própria, cerca de 0,3 s depois de a tela nascer. Agora o monitor volta a ser o principal assim que as telas são arrumadas, menos de 1 s depois.
- **O vídeo saía aos trancos em uma máquina lenta.** O relógio do Windows acorda os programas a cada 15,6 ms, e as rajadas do vídeo precisam de um a dois. O envio agora pede o relógio fino.
- **De vez em quando, o agente não terminava ao ser encerrado.** Com a sessão já fechada e tudo guardado, a saída normal do Windows às vezes ficava presa em uma biblioteca. Agora ele termina direto nesse ponto.

No macOS 26 da esteira, a sessão passa com a tela dos quatro lados, em 100% e 200%, girando ida e volta, com toque, rolagem e som, e o pacote é conferido depois de montado. Ele mostrou dois defeitos, já corrigidos:

- **Girar o aparelho às vezes não girava a tela, e a de uma segunda conexão podia ficar fora do lugar.** Um programa que muda uma tela deixa de ver o que acontece com elas depois, e o MultiDisplay decidia com base em uma leitura velha. As mudanças passaram para um processo à parte ([decisão 0018](decisoes/0018-macos.md)). Testes `GiraEMudaDeEscalaSemSerRefeita` e `OutraSessaoNoMesmoProcessoAchaATela`.
- **O pacote levava módulos de banco de dados que o programa não usa**, e eles apontavam para bibliotecas que não existem em outro Mac. Saíram.

Nos simuladores do iPhone e do iPad, uma sessão inteira passa: parear, tocar, girar, sair do aplicativo, voltar, ouvir o som e conectar de novo. As fotos da primeira vez mostraram um defeito que as conferências não viam: **a tela ficava preta no começo da sessão, até o aparelho ser girado.** O iOS limpa a imagem anterior depois de dizer que vai limpá-la, e levava junto o primeiro quadro, de que os seguintes dependem. Agora os quadros esperam a limpeza, e o ensaio confere a cor que está na tela, e não só a entrega.

Na esteira, esse ensaio falhava em cerca de metade das vezes, cada vez em um ponto. O Mac do GitHub tem três núcleos, e um simulador recém-criado os ocupa por uns dez minutos: um toque chegou a levar 11 s, e a conexão vencia o prazo de 8 s. Com o simulador já arrumado e a busca do Mac parada, passaram 16 repetições em 16, sem nenhuma queda.

As esteiras do GitHub foram repetidas aqui antes do primeiro envio, em uma cópia só com o que vai para o repositório. As do Android teriam falhado por dois motivos:

- **O aplicativo só compilava onde já tivesse sido compilado antes.** Faltavam no projeto as somas de três arquivos que o Gradle só lê com o cache vazio, e ele se recusava a seguir. O arquivo foi refeito a partir do zero ([compilação](compilacao.md#8-dependências-de-terceiros)).
- **O lint reprovava um trecho correto da versão antiga.** Ele não enxergava a conferência de versão em volta do pedido de vez do som. O trecho foi reescrito de um jeito que ele consegue provar.

### A câmera em programas de verdade

Em 28/12/2026, quatro programas instalados no computador leram a câmera virtual da versão 0.1.4 em uma área de trabalho isolada, sem rede, com 20 imagens de teste por segundo e uma segunda câmera ao lado, para comparar:

| Programa | Antes | Agora |
| --- | --- | --- |
| Câmera do GNOME (Snapshot 50) | congelado: 8 fotos iguais da janela | 8 fotos diferentes |
| Chrome 159, com a opção da câmera do PipeWire | a câmera não aparecia na lista | 20 a 23 imagens novas por segundo |
| Electron 45.7, o motor do Teams for Linux, com a mesma opção | a câmera não aparecia na lista | 19 a 22 imagens novas por segundo |
| OBS Studio 32.1.1, com a fonte do PipeWire | já funcionava: 40 fotos diferentes em 40 | 40 fotos diferentes em 40 |

A câmera não aparecia porque oferecia vários formatos de uma vez, e os navegadores só aceitam um por oferta. Sem a opção ligada, o Chrome e o Electron só enxergam câmeras V4L2; o [guia](guia-do-usuario.md#o-programa-não-encontra-a-câmera-no-linux) mostra como ligá-la. O Teams com uma conta de verdade não foi ensaiado.

### Outros defeitos encontrados

A procura mostrou mais três, também corrigidos. Na versão antiga, a prévia do leitor de código apagava o texto da tela, e a lista do painel passava por baixo dos botões. No computador, a conexão automática pelo cabo chamava um aparelho nunca pareado só para recusá-lo (`agent_e2e.py`). Depois apareceu um quarto: em um arraste rápido, a tela desenhada na mesa ficava para trás do mouse, e um movimento em um salto só era ignorado (`ui_tests`).

O mesmo uso mostrou que duas regras do PRD atrapalhavam. As duas mudaram na versão 0.1.4:

- **Tudo desmarcado a cada reconexão.** O toque precisava ser marcado e autorizado de novo. Agora a escolha é lembrada em cada aparelho ([decisão 0012](decisoes/0012-escolhas-lembradas.md)).
- **Sessão encerrada a cada bloqueio do computador.** Era preciso conectar de novo na volta. Agora ela continua, só com os sensores em pausa, e se refaz sozinha depois de o computador dormir ([decisão 0013](decisoes/0013-computador-bloqueado.md)). No KDE, as janelas somem do aparelho em cerca de 40 ms e dão lugar à tela de bloqueio. No GNOME, a segunda tela se fecha em cerca de 0,15 s e se abre de novo na volta. Em nenhum dos dois chegou ao aparelho uma imagem das janelas depois disso (`lock_e2e.py`).

Nenhuma das duas foi ensaiada no tablet, só com o aparelho simulado e nos Androids virtuais.

O ensaio do bloqueio no GNOME, repetido dezenas de vezes, mostrou ainda dois defeitos da versão em preparo, corrigidos antes de ela sair:

- **O GNOME Shell podia cair com um toque no instante em que a tela apagava**, e levar junto a sessão gráfica. Um pedido nosso ficava sem resposta quando a tela se fechava, e o GNOME usava memória já liberada. O pedido não existe mais ([arquitetura](arquitetura.md#toque)). `lock_e2e.py`.
- **Às vezes a segunda tela não voltava no desbloqueio.** A captura falhava instantes antes de o portal avisar do fechamento, e o agente o tomava por defeito. Teste `TelaFechadaPeloBloqueioVoltaNoDesbloqueio`.

### Vários aparelhos ao mesmo tempo

O PRD deixa o assunto fora do escopo inicial. A versão 0.2.0 aceita até quatro, a pedido de quem usa ([decisão 0014](decisoes/0014-varios-aparelhos.md)). Nada disto foi feito ainda com dois aparelhos de verdade.

| Situação | Prova |
| --- | --- |
| Dois aparelhos, cada um com a sua tela, toque, som, voz e câmera, usados ao mesmo tempo e sem que um chegue ao outro | `several_probe`: cem toques em cada tela ao mesmo tempo, um tom diferente em cada som e em cada voz, e as duas câmeras lidas por dois programas |
| Uma tela encostada na outra, também depois de mover, girar, fechar e abrir | `several_probe`; `desk_probe`, pelo mouse, na janela do programa |
| Pedidos a um só, pela janela e pela linha de comando | `several_e2e.py`, `ui_tests` |
| Bloqueio, suspensão, reinício do som e do próprio agente: os dois voltam, cada um no seu lugar e com os seus dispositivos | `several_e2e.py` |
| O computador chama um aparelho que está por perto | `several_e2e.py`; no Android 16 virtual, com o aplicativo de verdade |
| Dois celulares no cabo, com o segundo entrando enquanto o primeiro está em uso | `UsbHostTest`, em um barramento simulado |
| Quatro sessões abertas, e o quinto aparelho recusado com o motivo dos dois lados | `HostTest`, sem área de trabalho |

Cada imagem é desenhada, codificada e enviada à parte, e o trabalho cresce com o número de aparelhos. Medido com `several_probe 60` no GNOME, sem placa de vídeo, com um vídeo diferente em cada tela Full HD, o som, a voz e a câmera dos dois em uso contínuo, e o computador e os aparelhos simulados na mesma máquina, em doze threads:

| Medida, em um minuto | Meta do PRD para um aparelho | Primeiro | Segundo | |
| --- | --- | --- | --- | --- |
| Imagens diferentes por segundo | 58 | 59,4 | 59,5 | ✅ |
| Intervalo entre imagens, p95 | 25 ms | 21,4 ms | 20,5 ms | ✅ |
| Maior pausa da imagem | 100 ms | 68 ms | 43 ms | ✅ |
| Maior falha no som e na voz | 40 ms | nenhuma | nenhuma | ✅ |
| Imagens da webcam por segundo | 28 | 30 | 30 | ✅ |
| Resolução entregue | 1080p | 1440×810, um degrau abaixo | 1440×810, um degrau abaixo | 🔶 |

O programa desceu esse degrau sozinho, por falta de processador. O computador e os dois aparelhos simulados usaram, juntos, três núcleos e meio. Em `several_e2e.py`, o agente com dois aparelhos ficou em cerca de 210 MB, sem crescer.

O preparo mostrou quatro defeitos, corrigidos antes de a versão sair:

- **A janela do programa não abria no Ubuntu.** O Qt 6.10 recusa dois componentes que se citam pelo tipo, e o 6.11, do Fedora, aceita. `ui_e2e.py` e `ui_tests`, nos dois.
- **Dois pedidos de lugar em seguida, um para cada aparelho, podiam trocar de ordem.** A segunda tela então se encostava em um lugar de onde a primeira já tinha saído. Teste `PedidosDeLugarADoisAparelhosChegamNaOrdemFeita`.
- **No Ubuntu, um aparelho retirado podia continuar na lista ao lado do que ocupou a porta dele.** O defeito é da libudev 259.9 e aparecia em cerca de um ensaio em cada mil. Agora o programa confere quem está mesmo na porta ([decisão 0004](decisoes/0004-cabo-em-modo-acessorio.md)). Teste `QuemJaSaiuDaPortaNaoApareceAoLadoDoNovo`.
- **Um mau contato no instante do pedido fazia o aparelho aparecer como sem suporte**, até alguém tentar de novo. Agora o pedido se repete sozinho. Teste `PedidoPerdidoNoCaminhoSeRepeteSozinho`.

**Versões misturadas.** Dois ensaios avulsos, no GNOME isolado, com os programas que foram entregues antes:

- os agentes da 0.1.3 e da 0.1.4 deram lugar ao da 0.2.0. A janela nova esperou a sessão em uso terminar, e o pareamento, os ajustes, o lugar da tela e a autorização continuaram valendo;
- um aparelho ainda na 0.1.4 usou as cinco funções ao lado de um na 0.2.0. Ele só não aparece como disponível na rede.

Falta repetir com aparelhos reais e medir o que duas ou mais imagens pedem da placa de vídeo, do Wi-Fi e de um hub USB.

### Nitidez do texto

`text_probe`: duas páginas cheias de letras de 12 e 14 pontos em Full HD, com o OpenH264 no processador a 20 Mb/s. A tela rola de uma para a outra e volta de uma vez. As faixas são de dois ensaios, com 17 mudanças ao todo. Cada imagem decodificada é comparada com o que foi desenhado (T07).

| Depois da mudança | Rolagem até a outra página | Troca de uma vez |
| --- | --- | --- |
| Chega a primeira imagem | 10 a 61 ms | 43 a 54 ms |
| Semelhança em 250 ms | 34,5 a 38,1 dB | 35,4 a 38,1 dB |
| Semelhança em 500 ms, o prazo do PRD | 35,6 a 38,1 dB | 36,1 a 38,1 dB |

A partir de 34 dB, a página não se distingue da original nem ampliada três vezes; o chiado em volta das letras só aparece perto de 30 dB. Com a página parada, o envio cai para 12 imagens por segundo. Falta o que o número não mede: a leitura por duas pessoas, em um aparelho real.

### Quando a rede piora

`network_probe`, com as cinco funções ligadas: a rede simulada cai de 50 para 8 Mb/s com 2% de perda, fica assim por 50 segundos e volta (T08). As faixas são de quatro ensaios.

| Medida | Meta do PRD | Obtido | |
| --- | --- | --- | --- |
| Aviso do motivo, nos dois lados | mostrar | 2 s depois da queda, e fica até a volta | ✅ |
| Maior pausa da imagem na hora da queda | — | de 0,30 a 0,40 s | — |
| Perfil de contingência | 720p a 30 quadros por segundo, 4 a 8 Mb/s | 720p a 30, 4 Mb/s, em 6 s | ✅ |
| Do desenho no PC à imagem decodificada, p95 | 120 ms | 82 a 98 ms | 🔶 |
| Maior falha no som | 40 ms | 11 ms | ✅ |
| Volta à qualidade de referência | 60 s | 45 a 46 s | ✅ |

Em um quinto ensaio, os outros programas do computador ocupavam o processador inteiro. A imagem já partiu de um degrau abaixo, com o motivo "desempenho", passou pelo mesmo ciclo e voltou no mesmo tempo.

`adaptation_test.cpp` repete o ciclo em tempo simulado, com outras velocidades, soluços do sinal, pausas em sequência e um conteúdo que o codificador não consegue reduzir. Um roteador de verdade ainda precisa confirmar os limiares.

### Com o computador ocupado

O ensaio roda com prioridade mínima e sem placa de vídeo, então a imagem acompanha a folga do processador. As duas primeiras linhas vêm das duas horas acima. A última vem de um ensaio igual, em uma hora em que o computador fazia outros trabalhos pesados.

| Outros programas ocupavam | Trechos de cinco minutos | Imagens por segundo | Intervalo entre imagens, p95 | Do desenho à imagem decodificada, p95 | Tempo na qualidade de referência |
| --- | --- | --- | --- | --- | --- |
| até 0,7 núcleo | 16 | 59,8 a 60 | 21 a 24 ms | 52 a 56 ms | 95 a 100% |
| de 1,1 a 3,7 núcleos | 8 | 56 a 59 | 24 a 28 ms | 59 a 70 ms | 59 a 95% |
| de 8,5 a 12,8 núcleos | 7 | 30 a 44 | 40 a 53 ms | 88 a 114 ms | até 16% |

A disputa pela máquina também reprovou uma verificação do ensaio, que exige a qualidade de referência em 99% do tempo: ela ficou em 93% nas duas horas e na segunda rodada de dez minutos. Sem processador para manter as 60 imagens, o programa desce um degrau de propósito e volta depois de 15 segundos. Com o computador livre, isso aconteceu duas vezes em 80 minutos.

Com o computador ocupado, cinco pausas passaram de 250 ms, e a maior foi de 733 ms. O sistema buscava no disco a memória que tinha trocado, e várias paradas da máquina em seguida ainda podem segurar a imagem por até 0,7 s. A parte que era defeito nosso foi corrigida ([decisão 0010](decisoes/0010-adaptacao-a-rede.md)), e o teste `AdaptationTest.PausasEmCachoNaoEstrangulamOEnvioDepois` a cobre.

Em um computador com placa de vídeo, o desenho e a codificação saem do processador, e essa dependência deve diminuir. Isso não pôde ser medido aqui.

### Com a memória no limite

Em 27/12/2026, os ensaios de área de trabalho rodaram enquanto outros programas tomavam quase toda a memória. Apareceram quatro defeitos que um computador folgado escondia. Foram corrigidos, e cada um ganhou a própria conferência:

- **A tela podia levar meio minuto para voltar.** Acontecia quando o ambiente gráfico desfazia a saída no instante em que a captura abria, como na queda do portal: 2 de 14 quedas provocadas. Depois do conserto, a imagem voltou nas 36 provocadas, em até 1,5 s. `desktop_probe` e `agent_e2e.py`.
- **O agente podia cair ao desligar um dispositivo de som.** O fechamento soltava o que a thread do som ainda usava. `devices_probe`.
- **No GNOME, cerca de uma volta ao aplicativo em cada cem ficava sem imagem** até algo mudar na tela. Depois do conserto, 360 de 360 voltas trouxeram a imagem, a mais lenta em 1,3 s. `session_probe`.
- **No GNOME, um programa podia ficar com um dedo preso e não aceitar mais toques.** O ambiente ocupado entregava "encostou" e "saiu" de uma vez, ou trocava o dispositivo de toque antes de entregar a saída. Com vinte tarefas disputando dois núcleos, foram 17 dedos presos em 180 toques. Agora cada mudança espera o ambiente provar que entregou a anterior: em 840 toques nos dois GNOMEs, com a área de trabalho congelada de propósito ou disputando o processador, nenhum ficou preso nem se perdeu. Sem essa espera, congelá-la no instante certo prendia 9 em cada 90. O KDE entrega cada mudança em separado e não depende dessa espera. `stall_probe`.

## 6. Segurança

| Verificação | Resultado |
| --- | --- |
| Testes de unidade e integração com AddressSanitizer e UBSan | 597 de 597 passam com o GCC, no Fedora e no Ubuntu, e 596 de 596 com o Clang, sem a interface. Os ensaios de área de trabalho também rodam com eles, sem achado: 379 verificações em cada GNOME, o do Fedora e o do Ubuntu, e 478 no KDE |
| Os mesmos testes com ThreadSanitizer | 573 de 573 passam, sem aviso no código do projeto. Ficam de fora a interface e os três de codec, que passam quase todo o tempo em bibliotecas do sistema |
| Entrada hostil com libFuzzer em seis formatos | nenhuma falha em 23,7 milhões de entradas, 75 segundos por formato, com AddressSanitizer e UBSan |
| Análise estática do C++ com clang-tidy | nenhum achado no produto nem nos testes (`tools/tidy.sh`) |
| Análise dos roteiros em Python com as regras de segurança do ruff | nada crítico nem alto. 64 avisos, todos falsos positivos: são roteiros de ensaio que chamam programas fixos, sem passar por um shell |
| Senhas e chaves esquecidas no código | nenhum achado do gitleaks em tudo o que foi para o repositório, antes do primeiro envio |
| Página do projeto com a análise passiva do OWASP ZAP | nada alto nem crítico. Dos cinco avisos, dois são cabeçalhos que o GitHub Pages não deixa escolher, em uma página sem login, cookies nem formulários. Os outros são o servidor usado no ensaio, a faixa de rede de exemplo do guia e o estilo embutido, aceito só nas páginas com diagramas |
| Falhas conhecidas nas bibliotecas que vão junto | conferidas à mão em 29/12/2026, nos avisos públicos de cada projeto. A OpenSSL do aplicativo subiu para a 3.5.10, a mais nova que existe; a 3.5.11, com mais seis correções de severidade baixa, ainda não saiu. O [aviso da libsrtp 2.8.0](https://github.com/cisco/libsrtp/security/advisories/GHSA-6m4c-fvfp-623v) não se aplica: ele exige duas funções que o MultiDisplay não liga. Para as outras, nenhum aviso. **Falta uma verificação automática e periódica** |
| Auditoria externa | não feita; recomendada antes de adotar o programa em uma organização |

Os controles e a prova de cada um estão em [segurança e privacidade](seguranca-e-privacidade.md).

## 7. Ambiente dos ensaios e como repetir

Tudo rodou em um computador comum, dentro de containers com teto de processador e memória e **sem placa de vídeo**: o ambiente gráfico desenhou e o OpenH264 codificou pelo processador. Nenhum ensaio tocou na área de trabalho de verdade.

O KDE isolado depende de `/dev/udmabuf`, que o sistema só libera com a sessão gráfica desbloqueada. O GNOME roda também com a tela bloqueada.

**O KDE e os dois GNOMEs foram ensaiados com o código final da 1.0.0,** em 30/12/2026, com tudo o que `tools/desktop-suite.sh` roda sem argumentos: nada falhou nas 478 verificações do KDE nem nas 379 de cada GNOME. A diferença é quase toda de `title_probe`, que só existe no KDE. O aplicativo que chega às pessoas também passou, nos Androids virtuais: 112 verificações em cada uma das duas versões no Android 16. No 5.1, a versão antiga passou nas 53 do pacote de ensaio. O cabo simulado não se encaixa no de distribuição, que é reduzido, e as 9 verificações dele vão até o computador pedir a confirmação do pareamento.

| Peça | Versão |
| --- | --- |
| Base dos containers | Fedora 44 e Ubuntu 26.04 LTS, com o kernel 7.3 do Fedora |
| KDE | KWin 6.8.4, portal do KDE 6.8.4 |
| GNOME | GNOME Shell e Mutter 50.7, portal do GNOME 50.0; no Ubuntu, 50.1 e 50.0 |
| Som e imagem | PipeWire 1.6.12, WirePlumber 0.5.19, GStreamer 1.28.10, OpenH264 2.6.0; no Ubuntu, 1.6.2, 0.5.13, 1.28.2 e 2.6.0 |
| Integração | xdg-desktop-portal 1.22.2, libei 1.6.0, Qt 6.11.3, OpenSSL 3.5.9; no Ubuntu, 1.21.1, 1.5.0, 6.10.2 e 3.5.5 |
| Compiladores | GCC 16.2.1 e Clang 22.1.8; no Ubuntu, GCC 15.2.0; para o Windows, o GCC 16.2.1 do MinGW-w64 |
| Windows | Wine 11.23 com Qt 6.11.3, aqui; Windows Server 2022 e 2025, na esteira |
| macOS, iPhone e iPad | macOS 26 com Xcode 26.6 e Qt 6.11.3, na esteira |
| Android virtual | emulador 37.3.10 com Android 16 (API 36) e com Android 5.1.1 (API 22), sem serviços do Google |
| Tablet | Android 5.1 (API 22) com as correções de novembro de 2015, embora os ajustes dele mostrem Android 10; MediaTek MT6592 de 32 bits, 1 GB de memória, painel de 1280×800 |

| Grupo de ensaios | O que é | Comando |
| --- | --- | --- |
| `*Test` e nomes com ponto, como `Metrics.*` | unidade e integração, com rede e USB simulados | `tools/dev.sh ctest --preset dev` |
| `*_probe`, `agent_e2e.py`, `several_e2e.py`, `ui_e2e.py` | o programa de verdade em uma área de trabalho isolada, contra um aparelho simulado que decodifica a imagem e mede; nos `several_*`, contra dois | `tools/desktop-suite.sh`; no GNOME, `MD_DESKTOP=gnome tools/desktop-suite.sh`; no Ubuntu, [compilação](compilacao.md#5-ensaios) |
| Pacote | RPM e DEB em um sistema recém-criado: instalar, abrir, atualizar e remover | `tools/package-test.sh` |
| `lock_e2e.py` | as telas de bloqueio do KDE e do GNOME, que conversam com um logind e um GDM simulados | `tools/desktop-suite.sh lock_e2e.py`; no GNOME, com `MD_DESKTOP=gnome` antes |
| `endurance_probe` | trinta conexões e dez minutos da sessão completa, na rede de referência simulada | `MD_CPUS=6 MD_BUILD=release MD_TIMEOUT=1200 tools/desktop-suite.sh "endurance_probe 600 video"`; para as duas horas, `7200` e `MD_TIMEOUT=7800` |
| `several_probe` com um tempo | dois aparelhos em Full HD, com um vídeo diferente em cada tela e o som, a voz e a câmera dos dois em uso | `MD_DESKTOP=gnome MD_CPUS=12 MD_BUILD=release tools/desktop-suite.sh "several_probe 60"` |
| `network_probe` | a rede cai para 8 Mb/s com 2% de perda e depois volta | `MD_CPUS=6 MD_BUILD=release MD_TIMEOUT=400 tools/desktop-suite.sh "network_probe"` |
| `text_probe` | páginas inteiras de letras miúdas, comparadas ponto a ponto com o que foi desenhado | `MD_BUILD=release tools/desktop-suite.sh "text_probe"` |
| Android virtual | o aplicativo de verdade, operado pela tela, contra o agente de verdade, em uma rede sem saída | `tools/emulator-test.sh`; a versão antiga, com `MD_ANTIGO=1` antes |
| Aparelho de verdade | o aplicativo em um aparelho ligado pelo adb, que faz o papel do cabo, contra o agente de verdade | `tools/device-test.sh <número de série>`; nos aparelhos antigos, com `MD_ANTIGO=1` antes |
| Windows simulado | os testes de unidade e integração, a janela e o instalador, no Wine | `MD_DESKTOP=windows tools/dev.sh tests/windows/wine.sh ctest --preset windows`; `MD_DESKTOP=windows tools/package-test.sh` |
| Windows de verdade | instalar, usar com dois aparelhos simulados, atualizar e remover | `tests/packaging/lifecycle.ps1`, em um Windows descartável |
| macOS | testes, telas virtuais, toque, som e o pacote | `tools/macos.sh`, em um Mac |
| iPhone e iPad | o aplicativo nos simuladores, contra um computador de ensaio | `tools/ios.sh`, em um Mac |
| Entrada hostil | seis formatos atacados com bytes aleatórios guiados pela cobertura | `MD_FUZZ_SECONDS=300 tools/fuzz.sh` |

Como preparar cada um está em [compilação](compilacao.md#5-ensaios).

## 8. Limitações conhecidas

### Windows

| Limitação | Efeito |
| --- | --- |
| Tela de um driver de terceiros | O Virtual Display Driver já vem assinado e dentro do instalador. Uma versão nova dele, ou do Windows, pede novo ensaio |
| Programas sem assinatura digital | O SmartScreen avisa na instalação. Com o Controle Inteligente de Aplicativos ligado, o Windows 11 recusa o programa, e não há como abrir exceção para um só |
| O aparelho não é uma saída de som a escolher | Ele repete o que o computador toca na saída padrão (RF09 em parte) |
| Microfone por um cabo de áudio virtual | A pessoa instala o VB-CABLE uma vez. Dois aparelhos com microfone ao mesmo tempo pedem dois cabos |
| Câmera só no Windows 11 | O 10 não aceita uma câmera vinda de um programa |
| Pelo cabo, uma rede | O aparelho precisa dividir a internet por USB, e a conexão usa os mesmos passos do Wi-Fi. O computador passa a sair também pela internet do aparelho |
| Computador bloqueado | O Windows não entrega a tela de bloqueio a programas comuns. O aparelho fica com a imagem preta até o desbloqueio |
| Codificador da placa de vídeo sem ensaio | As máquinas da esteira não têm placa. O Windows escolhe o codificador, e o do processador é a reserva |

### macOS

| Limitação | Efeito |
| --- | --- |
| Tela virtual não documentada pela Apple | Um macOS novo pode tirá-la até sair outra versão do MultiDisplay ([decisão 0018](decisoes/0018-macos.md)) |
| Programa sem assinatura digital | O macOS bloqueia a primeira abertura e esquece as permissões a cada versão instalada |
| Toque convertido em mouse | Um dedo clica e arrasta, dois rolam. O macOS não tem telas de toque |
| Som e microfone | O aparelho repete o som do computador. O microfone passa pelo BlackHole, que a pessoa instala, e todos os aparelhos dividem o mesmo |
| Câmera do aparelho | Não é oferecida: a extensão que ela pede só funciona assinada por uma conta paga da Apple |

### iPhone e iPad

| Limitação | Efeito |
| --- | --- |
| Só pelo Wi-Fi | O cabo exigiria um acessório licenciado pela Apple |
| Assinado por quem instala | Com uma conta gratuita da Apple, a assinatura vale sete dias e precisa ser renovada ([decisão 0019](decisoes/0019-iphone-e-ipad.md)) |
| Fora da frente | O sistema suspende o aplicativo em segundos, e a sessão se refaz quando ele volta |

### Linux e Android

| Limitação | Efeito |
| --- | --- |
| Cabo ensaiado com um só aparelho | A troca para o modo acessório varia entre fabricantes. Além do celular simulado no barramento, só um tablet antigo passou por ela. Aparelhos atuais são o primeiro item do piloto |
| Sistemas anteriores ao Android 11 | Não recebem mais correções de segurança ([riscos](seguranca-e-privacidade.md#8-riscos-que-permanecem)). Antes do Android 7, as cores saem levemente deslocadas, porque o sistema ignora o padrão de cor informado. Antes do 9, o eco não é cancelado |
| Sessão de menos de dez segundos pelo cabo | O Android mantém o modo acessório até alguém reconectar o cabo ou abrir outra sessão. Nesse tempo, a transferência de arquivos fica indisponível |
| Placas de vídeo sem ensaio | NVENC, NVDEC e VA-API só são escolhidos depois de codificar ou decodificar uma amostra com o formato, o perfil e os ajustes da sessão; se falharem, vale o próximo da lista. Tudo foi conferido no código do GStreamer 1.28, e não em uma placa |
| Mudança de taxa no VA-API | O elemento do GStreamer recomeça a sequência a cada mudança, com um quadro inteiro. Por isso, nele, a taxa só muda em passos de 20% |
| Página inteira de letras miúdas sem codificador de placa | O OpenH264 não limita o tamanho de um quadro: uma tela Full HD cheia de texto pesa cerca de 740 KB. Em uma rede de 50 Mb/s, só a travessia leva uns 120 ms, acima da meta de 80 ms. Mudanças parciais e rolagem ficam dentro dela |
| Programas que só leem V4L2 | Precisam do v4l2loopback instalado por quem administra o computador |
| Posição da tela fora do KDE e do GNOME | O MultiDisplay abre os ajustes do sistema, onde a pessoa posiciona |
| Bloqueio de tela fora do KDE e do GNOME | O aviso vem do logind. Com um programa de bloqueio que não o atualiza, o toque continuaria ligado, e caberia ao próprio programa cobrir a segunda tela. Se ele avisar só do bloqueio, o MultiDisplay recusa conexões até ser reaberto |
| Aparelho aceso com o computador bloqueado | Deixá-lo se apagar encerraria a sessão ([decisão 0013](decisoes/0013-computador-bloqueado.md)). Quem quiser apagá-lo o bloqueia também, e a conexão volta com ele |
| Escalas no GNOME | O sistema só aceita uma lista por resolução; o MultiDisplay aplica a mais próxima da escolhida |
| Janelas em tela cheia no GNOME | Podem voltar para a tela principal quando a segunda gira, muda de lugar ou de tamanho do texto. É o comportamento do GNOME com qualquer monitor; basta levá-las de volta |
| Mudar as telas nos ajustes do GNOME com um dedo no aparelho | O programa tocado pode continuar achando que o dedo está lá, até ser reaberto. Pelo próprio MultiDisplay isso não acontece: ele solta os dedos antes |
| Bloquear o GNOME com um dedo no aparelho | Se o computador engasgar bem nesse instante, a janela tocada pode ignorar o toque até o bloqueio seguinte. O GNOME não esquece o dedo que estava nela. Sem o engasgo, não aconteceu em mais de 60 bloqueios |
| Fechar a segunda tela enquanto o GNOME ainda a arruma | O GNOME Shell pode cair. O defeito é dele: refaz as telas com uma que já não existe. Aconteceu uma vez, no Ubuntu, com o GNOME congelado de propósito e um bloqueio logo depois de a tela abrir |
| Memória do GNOME Shell | Ele não devolve toda a memória de uma tela virtual que muda ou se fecha. O defeito é dele: sem nenhum código do MultiDisplay e sem placa de vídeo, 40 aberturas de uma tela de 1920×1200 o levaram de 250 a 980 MB. Com o MultiDisplay o ritmo é o mesmo, cerca de 20 MB a cada vez que a segunda tela abre ou volta de um bloqueio. A memória só é liberada ao sair da sessão |
| Reiniciar o PipeWire no GNOME com a tela virtual aberta | O GNOME Shell 50.6 cai e leva junto a sessão gráfica. O defeito é dele: acontece com qualquer tela virtual, sem nenhum código do MultiDisplay (3 de 3 tentativas), e não acontece com a tela fechada. Encerre a sessão antes de reiniciar o serviço |
| Reiniciar o PipeWire no Ubuntu 26.04 | O portal do sistema costuma travar por cerca de 75 s: um módulo do PipeWire 1.6.2 dentro dele espera uma resposta do próprio portal. O MultiDisplay não para junto: o som volta em 1 s, e a tela, quando o portal responde (73 s nos ensaios) |
| "Modo compatível" com ponteiro emulado | Previsto no PRD como alternativa ao toque; não foi feito. Sem toque absoluto confiável, a função fica desligada |
| Rede por USB | No Linux e no macOS, não é tratada como rota própria. Se o sistema criar a placa, ela aparece como rede local |
| Alvo do aplicativo na API 36 | No Android 17, um aplicativo com alvo na API 37 fica sem rede local até a pessoa permitir. Antes de subir o alvo, é preciso declarar e pedir `ACCESS_LOCAL_NETWORK`. Com o alvo atual, o acesso é automático |
| Conteúdo protegido | O compositor entrega preto; o MultiDisplay não contorna |
| Instalação no Android a partir de 2027 | Hoje basta permitir a instalação pelo navegador. Em 2027, o Google passa a pedir um passo a mais, com um dia de espera, para o aplicativo de quem não se registrou com ele ([compilação](compilacao.md#android)) |
| Quatro aparelhos ao mesmo tempo | O quinto é recusado com aviso ([decisão 0014](decisoes/0014-varios-aparelhos.md)) |
| Endereço do computador que muda | O aparelho avisa que está por perto no último endereço em que encontrou o computador. Se ele mudar, o aparelho some da lista até se conectar de novo pelo código |
| Duas autorizações de tela no mesmo instante, no KDE | O sistema dá o mesmo nome às duas saídas, e elas não vão para o lugar escolhido. O MultiDisplay abre uma por vez; ainda pode acontecer se a pessoa responder à janela de um aparelho no décimo de segundo em que a tela já autorizada de outro nasce. Desligar e ligar a tela resolve |
| Ausência longa com o cabo | Se uma ligação ou outro aplicativo ocupar a tela por mais de alguns segundos, a sessão cai. Na rede, ela volta sozinha com o aplicativo; no cabo, a pessoa a pede de novo no computador |

## 9. Roteiro para aprovar uma combinação

Faça na ordem. Cada etapa só vale se a anterior passou.

1. **Registrar o ambiente.** Computador, placa de vídeo e driver, versões do sistema, kernel, compositor, portal e PipeWire (`multidisplayctl diagnostico`), modelo do aparelho, versão do Android, cabo, porta e velocidade negociada (`lsusb -t`).
2. **Preparar a rede.** Aparelho em 5 ou 6 GHz e PC por cabo. Exija 50 Mb/s para o aparelho, 10 Mb/s de volta, p95 de ida e volta de até 10 ms e perda de até 0,1%.
3. **Tela isolada.** T01, T02, T03 e T07 só com a tela.
4. **Sessão completa.** Repita com toque, som, microfone e câmera em 720p30.
5. **Vários aparelhos.** Repita a etapa anterior com dois, um no cabo e outro na rede, e depois os dois no cabo. Confira se a câmera e o microfone de cada um aparecem com o nome certo.
6. **Programas.** Webcam e microfone em um navegador, no OBS Studio e no Teams da Web. Confira imagem, som e nomes dos dispositivos.
7. **Som.** T04 com duas pessoas, alto-falante e fone. Anote volume e eco.
8. **Interrupções.** T09 inteiro, com uma chamada telefônica recebida durante a sessão.
9. **Medidas ópticas.** T06, com LED e câmera de 240 quadros por segundo.
10. **Resistência.** T10 por duas horas, anotando temperatura e bateria.
11. **Pessoas.** T11 com dez participantes.

Comece por um aparelho atual no cabo e pelo Wi-Fi real, e no Windows por qualquer aparelho: são os pontos com menos evidência.

### Registro de cada ensaio

| Campo | Conteúdo |
| --- | --- |
| Identificação | data, versão do MultiDisplay, ID do caso |
| Equipamento | aparelho, PC, placa de vídeo e driver |
| Sistema | distribuição, ambiente gráfico, portal, Android |
| Condição | rota, funções ligadas, programa que usou os dispositivos, resolução e taxa reais, duração |
| Resultado | mediana e p95, falhas, aprovado ou reprovado |
| Evidência | métricas de **Copiar relatório técnico**; nenhuma imagem ou gravação com conteúdo pessoal |

Uma combinação só passa a ✅ na seção 2 quando todos os casos passarem nela. A média entre combinações não compensa uma reprovação.
