# Arquitetura do MultiDisplay

Escrito para quem vai manter ou estender o código. Os requisitos estão no [PRD](MultiDisplay_PRD_v2.0.md), os dados que trafegam no [protocolo](protocolo.md) e os motivos de cada escolha em [decisões](decisoes/README.md).

## 1. Visão geral

Três programas no computador e um aplicativo no aparelho:

```mermaid
flowchart LR
    subgraph PC["Computador"]
        UI["multidisplay<br/>janela e bandeja (Qt/QML)"]
        CTL["multidisplayctl<br/>linha de comando"]
        AG["multidisplay-agent<br/>motor, rede, cabo e dispositivos"]
        SO["Sistema: tela virtual, captura,<br/>toque, som, câmera e cofre"]
        UI -- "canal local" --> AG
        CTL -- "canal local" --> AG
        AG --> SO
    end
    subgraph AP["Aparelho"]
        KT["Interface e sensores<br/>(Kotlin/Compose ou SwiftUI)"]
        NAT["Motor do aparelho<br/>(C++)"]
        KT --> NAT
    end
    AG <== "cabo USB ou rede local" ==> NAT
```

O **agente** é quem faz o trabalho. A janela e a linha de comando só mostram o estado e enviam intenções, então fechar a janela não derruba a segunda tela, e um defeito na interface não alcança a mídia ([decisão 0001](decisoes/0001-agente-separado-da-interface.md)). A exceção é o ambiente sem bandeja, como o GNOME do Fedora: fechar a janela encerra também o agente, para nada continuar compartilhado sem um indicador visível.

A lógica dos dois lados é C++ portátil. Só as bordas conhecem o sistema: Linux, Windows ou macOS no computador; Android, iPhone ou iPad no aparelho. Os exemplos deste documento são do Linux e do Android, os primeiros a existir. O que muda nos outros está na [seção 7](#7-integração-com-cada-sistema) e na [seção 9](#9-aplicativos).

## 2. Módulos

| Pasta | Alvo | Responsabilidade | Depende de |
| --- | --- | --- | --- |
| `core/` | `md::core` | mensagens, sessão, consentimento, multiplexação, toque, qualidade, relógios, métricas | nada do sistema |
| `media/` | `md::media` | RTP, H.264, Opus, espera adaptável e correção de relógio do áudio | `core` |
| `transport/` | `md::transport` | TLS, identidade, pareamento, transporte pelo cabo e por WebRTC | `core`, `media` |
| `device/` | `md::device` | motor do aparelho | `transport` |
| `host/` | `md::host` | motor do computador | `transport` |
| `platform/linux/`, `platform/windows/`, `platform/macos/` | `md::system` | a integração com cada sistema. O CMake compila só a do sistema em `MD_SYSTEM` | `host` |
| `platform/usb/` | `md::usb` | modo acessório do Android pela libusb, no Linux e no macOS | `transport` |
| `host/agent/`, `host/ctl/` | executáveis | processo do agente, canal local e linha de comando | `host`, `system`, `usb` |
| `host/ui/` | executável | interface Qt 6/QML | só o canal local |
| `apps/android/` | `libmultidisplay.so` e APK | interface, câmera, som e decodificação | `device` |
| `apps/ios/` | aplicativo de iPhone e iPad | o mesmo, em Swift, com uma ponte em Objective-C++ | `device` |

As setas apontam sempre para o núcleo. `core` não inclui cabeçalho de sistema, e os dois motores nunca se incluem. Por isso os testes ligam o motor do PC ao do aparelho **no mesmo processo**, com TLS e WebRTC verdadeiros e sem nenhum aparelho.

O que muda entre sistemas passa por poucas interfaces:

- `HostPlatform` (`host/include/md/host/platform.hpp`): o que é de um aparelho no computador, isto é, tela, alto-falante, microfone e webcam;
- os cabeçalhos de `host/include/md/system/`: o que é do computador inteiro, isto é, área de trabalho, cofre, rede, bloqueio e diagnóstico. Não há classe base: cada pasta de `platform/` traz a sua implementação das mesmas funções;
- `DevicePlatform` (`device/include/md/device/engine.hpp`): decodificador, câmera e dispositivos de som do aparelho.

### Vários aparelhos

O que é do computador fica separado do que é de cada aparelho ([decisão 0014](decisoes/0014-varios-aparelhos.md)):

| Do computador | De cada aparelho |
| --- | --- |
| `HostEngine`: identidade, vínculos, pareamento, vagas e a fila de perguntas | `HostSession`: transporte, tela, som, câmera, qualidade e escolhas |
| `Computer`: codecs, a fila de autorizações do sistema e a `Desk`, que arruma todas as telas | `HostPlatform`: a tela e os dispositivos virtuais, com o número do aparelho no nome |
| `UsbHost`: a busca nas portas | uma vaga em `UsbHost`, com a situação daquele cabo |

As sessões rodam todas na thread `host` e não se conhecem. O que precisam dividir passa por `HostCommon`.

As interfaces não juntam nada por conta própria. `listDevices()` (`host/agent/src/devices.cpp`) reúne os pareados, os que estão no cabo e os que avisaram estar [por perto](protocolo.md#34-aparelho-por-perto), cada um em uma linha, com a situação e o motivo da última falha. Antes de conectar, um aparelho no cabo só é reconhecido pela marca guardada na vez anterior; quem prova quem ele é continua sendo o TLS.

## 3. Threads

Todo estado de sessão pertence a um **executor**: uma thread que roda tarefas em fila (`core/include/md/core/executor.hpp`). A regra evita travas na lógica e permite testá-la com relógio manual.

| Thread | Lado | O que faz | O que não pode fazer |
| --- | --- | --- | --- |
| `host` | PC | motor do Host | esperar pela rede, ou pelo sistema além de um prazo curto |
| `agente` | PC | comandos da interface, rede, cabo, anúncio | esperar pelo motor |
| `consultas` | PC | diagnóstico e relatórios, que podem demorar | alterar estado |
| `desktop` | PC | portal, captura e posição da tela | esperar pelo GStreamer além de um prazo curto |
| captura | PC | uma por ordem à captura: abrir, retomar ou fechar | avisar alguém depois que ela foi dispensada |
| `motor` | aparelho | motor do Device | esperar por codec, rede ou permissão |
| conexão | os dois | uma por tentativa, com TLS e pareamento, e uma para cada aparelho por perto | tocar no estado do motor sem `post` |
| transporte | os dois | recebe e envia; entrega eventos | chamar `close()` de dentro de um evento |
| áudio | os dois | retornos do PipeWire, da AAudio e da OpenSL ES | alocar, travar ou registrar |
| GStreamer | PC, no Linux | captura, codifica e decodifica | demorar em retorno |
| imagem de cada tela | PC, no Windows | captura e codifica, uma por aparelho; no macOS, quem chama é o próprio sistema | esperar pela rede |
| imagem | aparelho | alimenta o `MediaCodec` e mostra na `Surface`. Antes do Android 9 há uma segunda, que só pergunta ao decodificador o que está pronto | — |

Quem destrói um motor encerra primeiro o executor. Tarefas atrasadas carregam o número da sessão e são ignoradas se ela já mudou.

O canal de bytes tem um dono só, que é a sessão. Quem pode ter de cancelar uma tentativa guarda dele um `weak_ptr`: o Android entrega o cabo a um dono por vez, e uma referência esquecida impediria a conexão seguinte ([decisão 0004](decisoes/0004-cabo-em-modo-acessorio.md)).

Os transportes têm threads próprias, e a biblioteca WebRTC pode chamar de volta até depois do fim. Por isso cada lado só alcança o outro por uma `Gate` (`transport/include/md/transport/event_gate.hpp`): fechá-la espera os avisos em andamento, e só então o objeto é destruído, sempre na thread do motor. A biblioteca guarda a porta, e não o transporte. Se guardasse, o último aviso poderia destruí-lo dentro dela, com as travas dela na mão.

## 4. Caminho de cada fluxo

A regra geral é **a novidade vence**: fila curta, limite explícito e descarte do mais antigo. Uma fila cheia nunca vira atraso.

### Tela

```mermaid
flowchart LR
    A["Compositor<br/>saída virtual"] --> B["PipeWire<br/>1 quadro na fila"] --> C["Conversão<br/>e escala"] --> D["H.264<br/>placa ou CPU"] --> E["Transporte<br/>prioridade e prazo"] --> F["MediaCodec<br/>baixa latência"] --> G["Surface"]
```

- Antes de converter, `admit()` descarta o quadro se a rede estiver atrasada mais de 33 ms. Não se gasta CPU com imagem que não vai sair.
- O ritmo é limitado pela média (`FrameLimiter`), e não pelo intervalo entre dois quadros: um compositor ocupado entrega um atrasado e o seguinte no horário, e os dois cabem.
- O computador nunca manda mais quadros do que o painel do aparelho mostra (`screenLevels`). O excesso formaria uma fila no próprio painel, e cada segundo de vídeo acrescentaria atraso.
- Um quadro de referência só é produzido quando alguém perdeu algo, e nunca mais de um a cada 250 ms.
- O nível do H.264 acompanha o tamanho da imagem, e não a taxa (`ScreenEncoder::setCeiling()`). O decodificador reserva memória por ele, e um salto no meio do vídeo pode travá-lo ([decisão 0009](decisoes/0009-h264-bt709.md)).
- No aparelho, `ScreenPlayer` mostra só o quadro mais novo e marca a hora de cada um, para o Android trocar o que ainda não foi à tela em vez de enfileirar. Antes do Android 9 a troca não acontece, e o `FrameLimiter` entrega no máximo um quadro por atualização do painel. Nesses sistemas, o decodificador é refeito quando os parâmetros do vídeo mudam.
- Um decodificador que passe dois segundos com todas as entradas, sem devolver nada, travou: ele é refeito, e a imagem volta com um quadro de referência.
- Com a tela parada, a última imagem volta ao codificador, e `StillImage` decide em que ritmo. Depois de uma mudança que pesou na taxa, como uma rolagem ou uma página nova, as repetições seguem em ritmo cheio por até meio segundo e devolvem a nitidez que o movimento tirou. Depois disso, ou quando a mudança foi pequena, como um cursor piscando, basta uma a cada 100 ms para o fluxo continuar vivo.
- O pipeline de captura roda sem relógio, e quem carimba o quadro é o próprio `admit()`. O relógio que o PipeWire empresta ao GStreamer para quando o ambiente refaz as telas, e a captura passaria a segurar cada quadro por segundos à espera dele.
- No GNOME, a última mudança de uma tela parada pode se perder. A cada atualização da tela principal, o Mutter manda um quadro vazio também pela segunda, e a ligação do PipeWire só guarda o mais recente. Se o computador engasga, o vazio cobre uma imagem ainda não lida, e nenhuma outra viria. `MissedImage` percebe o atraso, espera o computador se recuperar e a tela se aquietar, e então `ScreenEncoder::refresh()` pausa e retoma só a captura, o que faz o Mutter entregar a imagem inteira. Se ela não voltar a andar, é aberta de novo, e o pedido não se repete naquela tela. Isso não pode ser rotina: a cada retomada ele também troca o dispositivo de toque, e por isso o pedido espera os dedos saírem e os toques seguintes esperam por ele. O KDE não manda quadros vazios e dispensa o remédio. O vazio também pode cobrir a primeira imagem, e aí nem repetição existe para dar o alarme: se nada chega em meio segundo depois de a captura abrir, o pedido parte da fila `desktop` (`expectFirstImage`).
- Girar o aparelho aumenta `generation` e `layout`. Quadro ou toque da geometria anterior é ignorado dos dois lados.

### Toque

`ScreenArea` normaliza a posição dentro da imagem, sem as margens. `TouchEncoder` monta o quadro e `TouchReceiver` valida tudo de novo no PC antes de entregá-lo ao ambiente, por um `ScreenTouch`: `EisTouch`, com a libei, no GNOME, e `KwinTouch`, com um canal próprio, no KDE ([decisão 0015](decisoes/0015-toque-no-kde.md)). Início e fim são confiáveis; movimentos podem se perder e, na interface, já chegam agrupados por quadro. Perda de conexão, troca de geometria ou desligamento soltam todos os contatos.

O GNOME não separa para as janelas o que chega no mesmo quadro da tela. Se "encostou" e "soltou" chegam juntos, como depois de uma pausa da rede, programas em Qt guardam um dedo preso e deixam de aceitar toques. Um intervalo fixo não resolve, porque o GNOME ocupado pode parar entre ler um toque e entregá-lo. Por isso, a cada dedo que encosta ou sai, `EisTouch` espera passar o quadro da entrega e faz ao GNOME uma pergunta qualquer pelo D-Bus. Quem responde é o mesmo laço que entrega os toques, e a mudança contrária só segue um quadro depois da resposta. `TouchReceiver` pergunta por `TouchInjector::ready()` e segura os eventos em uma fila curta, sem mudar a ordem e sem parar a thread do motor. Um dedo de verdade demora mais que isso, então ninguém sente a espera. O KDE separa cada mudança e não precisa de nada disso.

A libei tem um pedido próprio para confirmar a leitura, o `ei_ping`, e ele não pode ser usado no GNOME. Se a tela se fecha antes da resposta, como no bloqueio do computador, o GNOME Shell usa memória que já liberou e cai, levando junto a sessão gráfica. `lock_e2e.py` repete essa situação.

No KDE, a armadilha é outra. Um dedo cancelado sobre a barra de título de uma janela deixa o KWin à espera da saída dele, e nenhum outro toque chega a lugar nenhum. `KwinFingers` numera os dedos de todos os aparelhos juntos, sempre pelo menor número livre, para que um dedo novo possa encerrar a espera por um antigo. `EiChannel` pede ao KWin que confirme a leitura de cada começo e de cada fim, e só depois disso o número volta a ficar livre. Quando o fim de um dedo pode ter se perdido, a thread de `KwinTouch` o mostra de novo, longe de qualquer tela, 0,6 s depois de o KWin ter visto o dedo encostar. Até lá, `ready()` segura os próximos de todos os aparelhos.

Os dois ambientes trocam o dispositivo de toque quando a tela muda de lugar, tamanho ou escala. Um dedo encostado durante a troca ficaria preso para sempre no programa tocado, porque o "soltou" iria para o dispositivo antigo. Por isso `ScreenTouch::hold()` solta os dedos antes da mudança e só aceita outros depois que ela termina: no reposicionamento, quando o ambiente confirma; no giro, quando a imagem chega. No GNOME, a mudança espera ainda a saída deles ser entregue. Encerrar a tela segue a mesma ordem.

Quando só a imagem é pedida de novo, a tela não sai do lugar e nenhum toque precisa se perder. `EisTouch::suspend()` só começa sem dedo encostado e com a saída do último já entregue, e os toques seguintes ficam na fila de `TouchReceiver` até o dispositivo novo aparecer. A imagem nova prova que o ambiente já passou pela troca: se em mais 200 ms não houver outro dispositivo, os toques seguem com o antigo. Se ela não vier, eles esperam até 5 segundos, e o pedido se repete, três vezes ao todo.

### Som e voz

O retorno de tempo real só copia para uma fila sem travas (`SpscRing`). Outra thread codifica em blocos de 10 ms. Quem recebe guarda entre 20 e 120 ms conforme a oscilação da chegada, esconde perdas com o próprio Opus e corrige a diferença entre os relógios com `DriftResampler`. A oscilação é medida contra o ritmo do áudio, em que cada pacote vale 10 ms, e não contra a marca de captura: um computador ocupado captura atrasado e também carimba atrasado, o que esconderia as rajadas.

### Câmera

Camera2 grava direto na superfície do codificador, sem passar pela memória do aplicativo. No PC, o quadro decodificado é escalado para 1280×720 com margens e publicado no PipeWire. Havendo um dispositivo v4l2loopback chamado `MultiDisplay Camera`, vai também para ele. Desligada, a webcam mostra um quadro neutro: a última imagem da pessoa não fica congelada.

O nó se comporta como uma webcam de verdade, e os programas dependem disso. Cada quadro leva a hora e o número: sem a hora, uma saída de vídeo toma todos por atrasados e para no primeiro. Cada formato tem a própria oferta, porque os navegadores ignoram a câmera que oferece vários de uma vez.

A hora vai só no quadro. O nó conduz o grafo, mas não escreve no relógio dele: com outra cadência ali, o PipeWire suspende e refaz a ligação no meio de cada abertura, e cerca de uma em cada cem falhava porque o programa perdia a memória que estava lendo.

Se a decodificação quebrar, o agente a abre de novo uma vez. Quebrando outra vez em dez segundos, a câmera se desliga e os dois lados dizem que algo falhou.

## 5. Estados

Cada aparelho tem o seu:

```mermaid
stateDiagram-v2
    [*] --> Idle
    Idle --> Connecting: aparelho autenticado
    Connecting --> Connected: capacidades trocadas
    Connected --> Suspended: 800 ms sem resposta
    Suspended --> Connected: voltou
    Suspended --> Waiting: a conexão caiu
    Connected --> Waiting: a conexão caiu
    Waiting --> Connecting: o mesmo aparelho voltou
    Suspended --> Idle: 5 s desde a perda
    Waiting --> Idle: 5 s desde a perda
    Connected --> Idle: encerrada por uma pessoa
    Connected --> Idle: o computador dormiu ou trocou de usuário
```

- **Suspended**: imagem coberta, som mudo e contatos soltos. Microfone, câmera e toque fazem uma pausa.
- **Waiting**: a saída virtual fica reservada com as janelas. Outro aparelho não a recebe.
- Ao voltar, retorna tudo o que está [marcado](#marcas-e-pausas), e o que a pessoa desligou continua desligado.
- **Tela desligada por escolha**, em qualquer um dos lados: a saída virtual sai da área de trabalho, e as janelas voltam para a principal. Se o aplicativo apenas saiu da frente, ela fica reservada com as janelas, e o lugar, a escala e a orientação escolhidos nesse tempo valem quando a imagem volta.
- **Aplicativo fora da frente**: o Android corta a rede dele em segundos, ou o congela. A sessão cai, e o aparelho só tenta retomá-la quando a pessoa reabre o aplicativo ([decisão 0007](decisoes/0007-superficie-minima-no-android.md)).
- **Computador bloqueado**: a sessão aberta continua, com imagem e som, e nenhuma outra começa. Toque, microfone e câmera fazem uma pausa. O KDE mostra a tela de bloqueio também na segunda tela; o GNOME a fecha, e o Host a abre de novo no desbloqueio ([decisão 0013](decisoes/0013-computador-bloqueado.md)).
- **Computador que dorme ou troca de usuário**: a sessão se encerra com o motivo `locked`. Pela rede, o aparelho tenta voltar até conseguir. No cabo, é o Host quem o chama, no desbloqueio.
- **Um dos lados parado**: quem acorda depois de mais de 5,8 s sem rodar sabe que o outro já desistiu, e encerra a sessão na hora em vez de esperar por ele. Uma parada menor não conta como silêncio do outro lado.
- **PipeWire reiniciado**: ele leva a tela e os dispositivos virtuais. O Host percebe em até 1 s, encerra a sessão como uma queda e recria tudo; o aparelho volta sozinho, com o que estava ligado. Se o serviço demorar, a retomada espera por ele, com uma tentativa por segundo. A thread de controle só nasce depois de a conexão dar certo, e o Host espera que ela comece: antes do PipeWire 1.6.12, desligar uma que ainda está começando pode prender quem a desliga (`PipeWireHost::connect`). No KDE, a tela costuma cair um pouco antes de o Host notar a queda do serviço; por isso, a que se perdeu nos últimos 2 s também volta.
- **Portal travado**: o serviço de telas do sistema pode ficar mais de um minuto sem responder, como no Ubuntu 26.04 quando perde o PipeWire. Só a autorização da tela espera por ele; a imagem vem direto do PipeWire, porque pedi-la ao portal também pode travá-lo ([decisão 0016](decisoes/0016-imagem-direto-do-pipewire.md)). A consulta de capacidades desiste em 1,5 s e fica com a última resposta; o pedido da tela aguarda até dois minutos e se completa sozinho quando o portal volta; e a prioridade de tempo real do som é pedida direto ao RTKit. Dispensar a tela não espera resposta nenhuma. O agente encerra em até 8 s mesmo com um serviço do sistema parado.
- **Captura presa**: o elemento do PipeWire no GStreamer não fecha enquanto um portal travado não responde, e espera meio minuto por uma saída que o ambiente desfez no instante em que ela abria. Por isso as ordens a ele correm em uma thread à parte. A abertura desiste no primeiro erro ou quando a tela é dispensada. O fechamento espera 1 s nesses dois casos e até 10 s nos outros, porque uma captura nova da mesma saída não recebe imagem enquanto a antiga vive. O que ficou para trás termina sozinho, já sem poder avisar ninguém (`ScreenEncoder::Close`).
- **Portal reiniciado**: a tela aberta continua, mas o portal novo não a conhece e recusaria fechá-la. O pedido então vai direto a quem a criou para ele (`org.freedesktop.impl.portal.desktop.*`); sem isso, ela sobraria na área de trabalho até a pessoa sair da conta.

O consentimento fica em `core/src/features.cpp`, igual nos dois lados: um dono por função, épocas para invalidar mídia atrasada e a porta que fecha antes de qualquer aviso. A lógica de quem pode entrar fica em `host/src/admission.hpp`.

### Marcas e pausas

A situação de uma função (`FeatureStatus`) diz o que acontece agora. A marca (`wanted`) diz o que a pessoa quer, e só ela a muda ([decisão 0012](decisoes/0012-escolhas-lembradas.md)). Marcada e desligada quer dizer **em pausa**, e o motivo diz quando ela volta:

| Motivo da pausa | O que a traz de volta | Quem religa |
| --- | --- | --- |
| `link_lost`, ou uma sessão nova | a conexão se completa | o dono |
| `background` | o aplicativo volta para a frente | o aparelho, que pede também o que é do PC |
| `thermal` | o aparelho sai do nível crítico | o aparelho |
| `locked` | o computador é desbloqueado | o PC |
| `none`, no toque sem tela | a segunda tela abre | o PC |
| `none`, em toque, microfone e câmera | uma janela com indicadores abre no PC | o PC |
| `sensor_busy`, `internal` | a pessoa tenta de novo, reabre o aplicativo ou se conecta outra vez | — |

A marca e a permissão ficam em `TrustStore`, no registro do par, e só no lado do dono. O outro lado recebe a marca em cada `feature_update`. As duas funções que religam têm o mesmo nome: `HostEngine::restore()` e `DeviceEngine::restore()`. A segunda tela que abriu sozinha, pelo ajuste geral, não conta como escolha da pessoa.

## 6. Qualidade adaptável

Quem recebe o vídeo conta o que chegou e relata os totais a cada 50 ms. Quem envia tira deles a perda, a vazão, a fila e o que ainda está no caminho (`LinkMeter`) e decide (`VideoQualityController`, as duas em `core/src/quality.cpp`). São três decisões, da mais rápida à mais lenta.

**Limite de envio**, a cada relatório, para a fila não se formar no roteador. Quando chega bem menos do que saiu, o que chega é a capacidade da rede, e o `VideoPacer` não passa dela:

- o excesso espera em quem envia, onde não atrasa toque nem voz. Acima de 33 ms de espera, a captura pula quadros em vez de acumular atraso;
- em situação grave (fila acima de 100 ms ou rajada com mais de 10% de perda), o vídeo para de sair até chegar o que está no caminho, no máximo por um segundo. Se nada mais chega, a fila acabou e ele volta na hora;
- um limite novo fica **em dúvida**, porque pode ter sido só um soluço do sinal ou de um dos aparelhos. Assim que a fila some, ele dobra a cada 100 ms. Acima de quatro vezes a taxa de referência, deixa de existir;
- se a rede encher de novo em duas dessas provas, o limite é da rede. Ele passa a subir 2% por segundo nos primeiros 10 s e 15% por segundo depois;
- o que a rede provar que leva vale na hora. Medidas com quase nada saindo ou chegando por menos de 250 ms, ou com relatórios faltando, não ensinam nada.

**Taxa** pedida ao codificador, em décimos de segundo:

- com o limite em dúvida há mais de 250 ms, o codificador recebe 90% dele, mas a taxa desejada não se perde: ela volta inteira quando o limite some;
- com o limite confirmado, a própria taxa vai para 90% dele;
- se há fila mas a capacidade basta, como quando outro aparelho ocupa a rede, a taxa cai 10%, ou 25% em situação grave. O corte parte do que o conteúdo realmente usa, e não acontece se a fila já está se desfazendo;
- ela volta a subir 15% por segundo, e 2% por segundo perto do ponto em que a rede se encheu nos últimos 10 s;
- perda sem fila não derruba a taxa, só impede que ela suba. É o caso do Wi-Fi com interferência, em que mandar menos não perderia menos.

**Degrau** (resolução e quadros por segundo), em segundos, para a imagem não oscilar:

| Perfil | Degraus, a partir de Full HD |
| --- | --- |
| Equilibrar | 1080p a 60, 810p a 60, 810p a 30, 720p a 30 |
| Manter nitidez | 1080p a 60, 1080p a 30, 1080p a 30 com metade da taxa |
| Manter fluidez | 1080p a 60, 810p a 60, 540p a 60, 540p a 30 |

- desce depois de 2 s de perda acima de 1%, fila acima de 33 ms na rede ou em quem envia, taxa abaixo do mínimo do degrau ou codificador ocupando mais de 90% do intervalo entre quadros;
- sobe um por vez depois de 15 s estável, e só se a taxa já comporta o degrau de cima. Da contingência à referência cabem 60 s. Um aperto de menos de 700 ms não recomeça a contagem;
- a subida que fracassa em menos de 10 s faz a próxima esperar 30 s. Se o que faltou foi processador, ela espera também que ele fique 15% mais livre do que naquela hora, ou cinco minutos;
- aparelho quente impõe um degrau mínimo; no nível de emergência a câmera é desligada e não volta até ele esfriar;
- o motivo da redução aparece nas duas interfaces, inclusive quando só a taxa ficou abaixo da metade. Para isso vale a média de um segundo: a taxa muda em décimos, e o aviso piscaria a cada soluço do sinal e a cada prova do limite.

A fila da rede é medida em cada pacote novo, comparando o trânsito com o menor dos últimos 10 s e descontando quanto o próprio pacote diz que esperou antes de sair. Assim ela não inclui o espaçamento proposital nem os reenvios, e dispensa relógios alinhados. A câmera usa o mesmo controle, com degraus próprios. No cabo compartilhado, a tela tem prioridade sobre ela. Os motivos dessas escolhas estão na [decisão 0010](decisoes/0010-adaptacao-a-rede.md).

## 7. Integração com cada sistema

### Linux

| Necessidade | Como é atendida | Código |
| --- | --- | --- |
| Segunda tela | portal ScreenCast com origem **virtual**; se o ambiente devolver um monitor real, a sessão é recusada | `portal.cpp`, `screen.cpp` |
| Toque só naquela tela | portal RemoteDesktop e protocolo EI, com a região escolhida pelo `mapping_id`: pela libei e, no KDE, por um canal próprio | `screen_touch.cpp`, `eis_touch.cpp`, `kwin_touch.cpp`, `ei_channel.cpp` |
| Autorização lembrada, se a pessoa quiser | `restore_token` do portal, um para cada aparelho, usado uma vez e trocado pelo que volta, guardado no cofre | `portal.cpp`, `vault.cpp` |
| Captura e codificação | PipeWire e GStreamer: NVENC, VA-API, OpenH264 ou x264, o primeiro que codificar de verdade uma imagem de teste | `video.cpp` |
| Alto-falantes, microfone e webcam | nós do PipeWire criados pelo próprio agente, um conjunto para cada aparelho, sem módulo do núcleo | `pipewire_nodes.cpp` |
| Webcam em programas que só leem V4L2 | v4l2loopback, opcional, achado pelo nome no registro do sistema; as webcams da pessoa nunca são abertas | `loopback.cpp` |
| Posição das telas | `kscreen-doctor` no KDE, `org.gnome.Mutter.DisplayConfig` no GNOME; nos demais, os ajustes do sistema | `desk.cpp`, `layout_kde.cpp`, `layout_gnome.cpp` |
| Identificação do programa | registro no portal como `br.multidisplay.Host`, antes de qualquer outro pedido, para que a autorização e o lugar lembrados valham também para quem não abriu pelo menu | `portal.cpp` |
| Bloqueio, troca de usuário e suspensão | logind, com um adiamento curto da suspensão para fechar os sensores; no GNOME, também a cortina que ele desce antes de bloquear | `session_watch.cpp` |
| Chave privada | Secret Service (KWallet, GNOME Keyring) | `vault.cpp` |
| Anúncio na rede | Avahi, só enquanto o pareamento está aberto | `network.cpp` |

O teste usa o mesmo formato de imagem, o mesmo perfil e os mesmos ajustes da sessão. Uma placa que recuse algum deles é descartada, com o motivo no registro, e a tela funciona pelo processador. A câmera segue a mesma regra na volta: NVDEC, VA-API, FFmpeg ou OpenH264, o primeiro que decodificar essas imagens.

Sem codificador de placa, o OpenH264 vem antes do x264, embora gaste mais processador, porque reconhece rolagem e troca de página. Em uma página de letras miúdas que acabou de rolar, a 20 Mb/s, ele chega a 37 dB em 250 ms; o x264 está em 23 dB depois de 500 ms, ainda ilegível.

Nenhum dispositivo virtual vira o padrão do sistema por ação do MultiDisplay: eles declaram prioridade menor que a de qualquer placa. Só em um computador sem placa de som o sistema os adota, por não haver outro.

### Posição da tela

O lugar é guardado como um encaixe (`Spot`, em `core/include/md/core/arrangement.hpp`), e não como coordenadas: o monitor vizinho, a borda em que a tela encosta, o alinhamento e a distância até ele. Assim ele continua valendo quando o aparelho gira ou a escala muda. O vizinho também pode ser a tela de outro aparelho, citada como `multidisplay:2`, porque o nome da saída muda a cada conexão. A mesma conta posiciona a saída e desenha a mesa da interface, inclusive o ímã e as setas do teclado. Por isso o que se vê ao arrastar é o que se obtém.

Todas as telas são arrumadas juntas, pela `Desk`. Quando uma saída nasce, muda de tamanho ou some, o GNOME refaz a fila de todos os monitores, inclusive os da pessoa; nos dois ambientes, a que se fecha deixaria um vão. Por isso a `Desk` guarda o retrato de antes, faz a mudança e devolve cada uma ao lugar. Nesse meio-tempo os dedos esperam em todas, e ninguém toma por escolha da pessoa o que foi obra do ambiente. Se a vizinha de uma tela ainda não abriu, ela espera encostada em outra, e o pedido continua valendo. Como o lugar de uma pode depender do da outra, os pedidos chegam à `Desk` na ordem em que foram feitos, mesmo para aparelhos diferentes: `HostSession::arrange()` só volta com o seu já na fila.

As janelas de autorização do sistema passam pela `PortalLine`, uma por vez. As telas já autorizadas têm a própria fila, e não esperam pela resposta de outra: só não nascem juntas, porque o portal do KDE daria o mesmo nome às duas.

Pedir não basta. O `kscreen-doctor` separa o pedido pelos pontos, não acha uma saída com pontos no nome e mesmo assim responde que deu certo. A do MultiDisplay sempre tem pontos, porque leva o identificador do programa. Por isso ela é citada pelo número, e toda mudança é lida de volta no sistema. Se ele não obedeceu, o estado traz `misplaced`, e a interface oferece os ajustes do sistema.

A posição vale assim que a pessoa solta a tela, com a opção de desfazer. A confirmação que o PRD pede (RF06) ficou para a escala e a orientação, que mudam o tamanho das janelas abertas.

Antes de fechar a saída ou de mudar o tamanho dela, o agente lê onde ela está. Se a pessoa a moveu nos ajustes do sistema, esse passa a ser o lugar escolhido.

### Diferenças entre os ambientes do Linux

Os dois ambientes diferem em poucos pontos, todos marcados com `runningOn()` (`desktop.hpp`):

| | KDE Plasma | GNOME |
| --- | --- | --- |
| Quando a saída virtual nasce | ao autorizar | quando a captura começa |
| Como ela se chama | pelo identificador do programa, mais `-1`, `-2`… | `Meta-N`, sem o portal dizer qual: é a que não existia antes |
| O que acontece com as outras telas | nada | todas são postas em fila de novo |
| Capacidades pedidas ao portal | toque | toque e ponteiro: sem o ponteiro, o GNOME não entrega o toque. O ponteiro nunca é usado |
| Escalas | qualquer uma | uma lista por resolução; aplica-se a mais próxima |
| Espera entre um toque e o seguinte | nenhuma; depois de um cancelamento, até 0,6 s | a confirmação do ambiente e mais 16 ms entre soltar e encostar, ou 32 ms entre encostar e soltar |
| Janelas quando a tela muda de lugar, tamanho ou escala | ficam nela | as que estão em tela cheia podem voltar para a principal, como com qualquer monitor |

### Windows

| Necessidade | Como é atendida | Código, em `platform/windows/` |
| --- | --- | --- |
| Segunda tela | o Virtual Display Driver, assinado por terceiros, comandado por um serviço ([decisão 0017](decisoes/0017-windows.md)) | `service/`, `src/monitor.cpp` |
| Captura e codificação | Desktop Duplication e Media Foundation: o codificador da placa ou o da Microsoft, o primeiro que codificar de verdade uma imagem de teste e entregar um quadro de referência quando pedido | `src/duplication.cpp`, `src/screen_encoder.cpp`, `src/h264_encoder.cpp` |
| Toque só naquela tela | um dispositivo de toque sintético, com as posições convertidas para a área dela | `src/screen_touch.cpp` |
| Som no aparelho | cópia do que toca na saída padrão (WASAPI) | `src/sound.cpp` |
| Microfone | um cabo de áudio virtual que a pessoa instala | `src/endpoints.cpp`, `src/sound.cpp` |
| Webcam | uma câmera virtual do Windows 11, servida por uma biblioteca nossa que o próprio Windows carrega | `camera/`, `src/virtual_camera.cpp` |
| Posição das telas | `SetDisplayConfig`, pela mesma `Desk` do Linux | `src/displays.cpp` |
| Bloqueio, troca de conta e suspensão | avisos do Windows a uma janela que ninguém vê | `src/session_watch.cpp` |
| Chave privada | Gerenciador de Credenciais | `src/vault.cpp` |
| Anúncio na rede | DNS-SD do próprio Windows | `src/network.cpp` |
| Cabo | a rede que o aparelho cria ao dividir a internet; não há modo acessório | `src/network.cpp` |

Sem uma disposição guardada, o Windows duplica a tela nova em notebooks e a estende em computadores de mesa. O MultiDisplay a estende, salvo se a pessoa já a tinha duplicado com **Windows + P**. Sem essa escolha, a tela dela nunca vai ao aparelho: se o Windows não estender, a função falha. Uma troca durante o uso só conta como escolha se os monitores ligados são os mesmos de antes, inclusive a tela virtual. Duas telas no mesmo lugar são uma repetindo a outra (`findTwins`): a do aparelho sai da `Desk`, a captura aceita o tamanho que ela tiver, e a imagem e o toque ganham margens. Uma troca durante o uso encerra a captura com `Replaced`, e ela recomeça onde a tela estiver.

Só o serviço tem privilégios. Ele não vê imagem, som nem rede, começa quando o agente pede uma tela e termina quando a última se fecha. Cada conexão do agente vale uma tela: se o agente cair, a tela some com ela.

A câmera é uma biblioteca dentro de um processo do Windows, que não alcança o agente por memória. Os dois se falam por um pipe com nome, só de leitura para ela, com imagens inteiras.

Com o computador bloqueado, o Windows não deixa ninguém ver a tela de senha. O aparelho recebe uma imagem preta, e a cópia recomeça no desbloqueio.

O compilador é o MinGW, no Linux. A biblioteca de threads dele tem um defeito: quando duas threads estreiam juntas a mesma `std::shared_mutex`, uma delas recebe um erro, e o programa termina. `cmake/windows-mingw.hpp`, incluído em tudo o que se compila, troca essa trava pela da própria biblioteca padrão. `WindowsThreads.DuasEstreiamAMesmaTravaJuntas` repete a situação.

### macOS

| Necessidade | Como é atendida | Código, em `platform/macos/` |
| --- | --- | --- |
| Segunda tela | `CGVirtualDisplay`, que a Apple não documenta, em um processo para cada tela ([decisão 0018](decisoes/0018-macos.md)) | `display/`, `src/virtual_display.cpp` |
| Captura e codificação | ScreenCaptureKit e VideoToolbox | `src/video.mm`, `src/h264_encoder.cpp` |
| Toque | eventos de mouse: um dedo clica e arrasta, dois rolam a página | `src/mouse_touch.cpp` |
| Som no aparelho | a cópia do ScreenCaptureKit, com a mesma permissão da tela | `src/speakers.mm` |
| Microfone | o BlackHole, que a pessoa instala | `src/microphone.cpp` |
| Webcam | não há: exigiria uma extensão assinada por uma conta paga da Apple | — |
| Posição das telas | CoreGraphics, pela mesma `Desk` do Linux | `src/layout.cpp` |
| Bloqueio, troca de usuário e suspensão | consulta à sessão a cada meio segundo e avisos do IOKit | `src/session_watch.cpp` |
| Chave privada | chaves do macOS | `src/vault.cpp` |
| Anúncio na rede | Bonjour | `src/network.cpp` |
| Cabo | modo acessório, como no Linux e sem driver | `platform/usb/` |

## 8. Agente e canal local

O canal só aceita processos da mesma conta: no Linux, o soquete `$XDG_RUNTIME_DIR/multidisplay/agent.sock`; no macOS, um igual na pasta temporária da conta; no Windows, um pipe com nome fechado às outras contas. Cada mensagem é o tamanho em 32 bits, *little-endian*, seguido de um objeto JSON de até 64 KiB:

```json
{"id": 7, "command": "set_feature", "device": 2, "feature": "touch", "on": true}
{"id": 7, "ok": true, "result": {}}
{"event": "state", "state": {"version": "1.0.0", "sessions": [], "devices": []}}
```

`device` diz de que aparelho se trata: o número dele, a chave que a lista mostra ou, para quem ainda não foi pareado, a porta do cabo. Pode faltar quando só um aparelho serve ao pedido. Com mais de um, o agente recusa e não escolhe por ninguém.

`multidisplayctl` sem argumentos lista os comandos. O da posição exige o lado e a escala. O alinhamento (`align`), a distância até ele (`shift`) e o monitor vizinho (`neighbor`) são opcionais. Sem alinhamento, uma tela que já está daquele lado não sai do lugar; as outras vão para o começo dele, em cima ou à esquerda:

```json
{"id": 8, "command": "arrange", "side": "below", "align": "center", "scale": 1.25}
```

O estado chega inteiro a cada mudança, então uma interface pode entrar e sair quando quiser. Quem mostra os indicadores se declara; se ele sumir por mais de 5 s, o agente põe toque, câmera e microfone em pausa, porque ninguém estaria vendo o aviso, e só os religa sozinho quando houver outra vez quem mostre. Isso vale também para o agente iniciado pelo systemd, antes de qualquer janela. Quem só acompanha o estado, como `multidisplayctl acompanhar`, não conta. Já um pedido feito pela linha de comando sem janela aberta vale: quem o fez sabe que não há aviso.

Depois de uma atualização do pacote, um agente da versão antiga pode continuar no ar. Ao encontrar um, a interface o encerra e inicia o novo. Se houver uma sessão em andamento, ela pergunta antes.

Arquivos: `settings.json`, com os ajustes, e `trusted.json`, com os pares e o que cada um tem marcado e permitido. Ficam em `~/.config/multidisplay`, `%LOCALAPPDATA%\MultiDisplay` ou `~/Library/Application Support/MultiDisplay`. São só do usuário e trocados de forma atômica. A chave privada nunca vai para disco fora do cofre.

## 9. Aplicativos

### Android

| Pacote | Papel |
| --- | --- |
| `core` | `DeviceController` une o motor ao Android; `DeviceState` é o retrato recebido em JSON; `IdentityVault` guarda a chave protegida pelo Android Keystore |
| `device` | câmera, codificador, leitor de QR Code, busca na rede, cabo, som e capacidades do aparelho |
| `ui` | telas em Compose, sem regra de negócio. `SensorAccess` passa cada sensor pela permissão do Android e avisa quando um deles liga sem ninguém pedir ali |
| `cpp` | ponte JNI, decodificação na `Surface` com `AMediaCodec` e som com AAudio ou OpenSL ES |

O estado tem um sentido só: o motor publica um retrato, a tela o mostra, e a pessoa devolve uma intenção. O retrato é conferido por um teste de contrato nos dois lados (`tests/fixtures/device-state.json`).

O mesmo código gera duas versões: a principal, para Android 11 ou mais novo, e a de aparelhos antigos, do 5.1 ao 10 ([decisão 0011](decisoes/0011-aparelhos-antigos.md)). A segunda tem bibliotecas de interface próprias e som pela OpenSL ES. O resto são conferências de versão no código comum, quase todas em `core`, `device` e `screen_player.cpp`.

Fora da frente, o aplicativo solta tudo. Não há serviço em segundo plano, de propósito ([decisão 0007](decisoes/0007-superficie-minima-no-android.md)).

À vista e sem sessão, o motor avisa os computadores pareados de que o aparelho está [por perto](protocolo.md#34-aparelho-por-perto), e eles podem chamá-lo. `DeviceController` só lhe entrega a lista deles, com o último endereço de cada um.

Para poupar bateria, o rádio do Wi-Fi cochila entre um pacote e outro, e a imagem atrasaria dezenas de milissegundos. Por isso `LocalNetwork` o mantém acordado durante uma sessão pela rede, e só durante ela.

### iPhone e iPad

As pastas têm os mesmos papéis: `app/core`, `app/device`, `app/ui` e `native`, com a ponte (`MDDeviceEngine`), a imagem em `AVSampleBufferDisplayLayer` e o som com cancelamento de eco. O estado é o mesmo JSON, conferido pelo mesmo arquivo de exemplo.

O sistema impõe três diferenças ([decisão 0019](decisoes/0019-iphone-e-ipad.md)): não há cabo, porque o iOS só aceita acessórios licenciados pela Apple; fora da frente, o aplicativo é suspenso em segundos, e a sessão volta quando ele reabre; e o iPhone conta no máximo cinco dedos.

## 10. Como estender

- **Outro sistema no computador**: crie `platform/<sistema>` com as funções de `host/include/md/system/` e o canal local em `host/agent/src/`. O motor, o protocolo e a interface não mudam.
- **Outro codificador**: acrescente uma linha a `kEncoders` em `platform/linux/src/video.cpp`, com o formato de imagem que ele aceita. `MULTIDISPLAY_ENCODER=<elemento>` força um deles ao investigar.
- **Mensagem de sessão nova**: declare a estrutura em `core/include/md/core/messages.hpp`, escreva a leitura com limites em `messages.cpp` e acrescente amostras em `tests/fuzz/make_seeds.cpp`.
- **Função nova**: comece pelo dono em `features.cpp`. Sem dono definido ela não pode ser ligada.

## 11. Testes

| Camada | O que prova | Onde |
| --- | --- | --- |
| Unidade | regras do núcleo com relógio manual, codecs, RTP e formatos | `tests/core`, `tests/media` |
| Integração | TLS, pareamento, WebRTC e cabo simulado entre dois lados reais; busca do aparelho no cabo com a libusb de verdade em um barramento simulado pelo umockdev | `tests/transport`, `tests/usb` |
| Motores | Host e Device completos, um contra o outro | `tests/host`, `tests/device` |
| Entrada hostil | todo formato recebido de fora | `tests/fuzz` |
| Portal | cada resposta possível do sistema, inclusive nenhuma, com um portal simulado | `tests/linux/portal_test.cpp` |
| Área de trabalho | KDE ou GNOME isolado em container: tela, toque, som e webcam de verdade | `tests/desktop` |
| Windows | codecs, som, câmera, serviço e cofre, com o Windows simulado pelo Wine; no Windows de verdade, também a vida do instalador e uma sessão completa | `tests/windows`, `tests/packaging/lifecycle.ps1` |
| macOS | as mesmas peças e uma sessão completa em um Mac | `tests/macos` |
| Interface | telas QML contra um agente simulado | `tests/ui` |
| Ponta a ponta | aplicativo real em Android virtual contra o agente real; no simulador do iPhone e do iPad, contra o motor do computador | `tests/android`, `apps/ios/tests` |
| Aparelho de verdade | aplicativo real em um aparelho ligado só pelo adb, que faz o papel do cabo (`CableOverAdb`), contra o agente real | `tests/desktop/adb_cable.cpp`, `tools/device-test.sh` |

Os comandos estão em [compilação](compilacao.md).
