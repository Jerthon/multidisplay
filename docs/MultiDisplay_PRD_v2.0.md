# MultiDisplay — segundo monitor e periféricos por USB e Wi-Fi

**Documento de requisitos do produto (PRD) e arquitetura proposta**  
Versão 2.0, 25 de dezembro de 2026. Revisão para prototipagem e homologação.

O **MultiDisplay** transforma um celular ou tablet Android em uma extensão da área de trabalho do Windows ou Linux. O usuário pode mover uma janela para o aparelho, interagir com ela por toque, ouvir o som do computador e usar o microfone e a câmera do aparelho em programas instalados no PC.

**Cenário de referência.** Em uma reunião iniciada no PC, a pessoa deixa a apresentação no monitor físico e arrasta o chat para o tablet. Seleciona os dispositivos MultiDisplay no aplicativo de reunião, ouve os participantes pelo tablet e usa a câmera frontal e o microfone dele. Rola o chat com o dedo. Ao desligar a câmera, a tela, o toque e o áudio continuam funcionando.

**Arquitetura recomendada.** C++20 no núcleo e no agente do computador, Kotlin no Android e Swift na expansão para a Apple. A tela e o som seguem para o aparelho. Toques, voz e câmera voltam para o PC. A seção 3 explica as escolhas e a seção 4 mostra os fluxos. As metas e os testes estão nas seções 8 e 10.

**O que mudou desde a versão 1.0.** O produto adota o nome MultiDisplay. Áudio bidirecional, controle por toque e webcam passam a integrar os requisitos de lançamento. O PRD define a tecnologia por componente, o isolamento entre recursos e os testes simultâneos. Todas as metas numéricas são propostas para validação em hardware real.

## 1. Escopo e critérios de sucesso

| Plataforma ou recurso | Compromisso de produto |
| --- | --- |
| Aparelho principal | Android 11 ou superior, celular ou tablet. Homologação por modelo, versão do sistema e capacidade de mídia. |
| Computador | Windows 11 x64 e Linux com Wayland. Iniciar os ensaios com Fedora GNOME, Fedora KDE Plasma e Ubuntu LTS GNOME. Publicar somente as combinações aprovadas. |
| Conexão | USB direto e Wi-Fi local nos dois sistemas. Um aparelho por sessão. O PC pode usar Ethernet na mesma rede. Sem cadastro, servidor externo ou acesso à internet para operar. |
| Obrigatório na versão completa | Área estendida independente, toque, reprodução, microfone e webcam. Cada função pode ser ligada e desligada separadamente. Todos os cinco recursos devem funcionar ao mesmo tempo nas combinações homologadas como completas. |
| Evolução opcional | iPhone e iPad, primeiro por Wi-Fi. USB na Apple sujeito a prova de conceito. Perfis acima de Full HD e uso somente como periférico, sem ativar monitor, dependem de validação própria. |
| Fora do escopo inicial | Caneta com pressão, teclado remoto, acesso pela internet, gravação das chamadas, vários aparelhos simultâneos, macOS como computador e suporte geral ao X11. |

O monitor físico continua como principal. A segunda área precisa aceitar conteúdo independente. O mouse e o teclado físicos permanecem funcionais. O usuário pode optar por somente visualizar a tela sem conceder acesso ao toque, ao microfone ou à câmera.

**Regra de aprovação.** Uma demonstração com a tela espelhada, uma prévia da câmera dentro do agente ou um medidor de volume não basta para aprovar a integração. Um aplicativo externo no computador deve conseguir selecionar e usar os dispositivos virtuais. Os testes de tela e periféricos devem passar juntos.

## 2. Jornada e requisitos funcionais

1. Instalar **MultiDisplay Host** no computador e **MultiDisplay** no aparelho. O instalador apresenta os componentes necessários, permissões e requisitos de reinicialização.
2. Escolher **Conectar por USB** ou **Conectar por Wi-Fi**. Autorizar o vínculo e verificar se o PC criou apenas uma nova tela.
3. Escolher posição, orientação e escala. Na barra de sessão, habilitar separadamente **Toque**, **Som do PC**, **Microfone** e **Câmera**. Os controles mantêm indicação textual do estado.
4. No programa de reunião, selecionar os dispositivos desejados. O agente oferece um teste de saída, um medidor de entrada e uma prévia local da câmera, sem gravar.
5. Encerrar em qualquer lado. O agente para as capturas, libera contatos, remove a tela e desfaz somente as mudanças que aplicou.

### Funções da tela e da sessão

| ID | Ação | Critério de aceite |
| --- | --- | --- |
| RF01 | Preparar o computador | Verificar sistema gráfico, codecs, driver de vídeo, dispositivos virtuais e permissões. Mostrar o que está disponível e como resolver pendências por função. |
| RF02 | Conectar o cabo | Detectar o aparelho compatível e iniciar após autorização, sem exigir root, opções de desenvolvedor ou depuração USB. |
| RF03 | Usar a rede local | Descobrir o PC ou ler o QR Code. Aceitar endereço local e conferência manual sem câmera. Operar mesmo com a internet indisponível. |
| RF04 | Estender a área | Criar uma saída independente. Arrastar e maximizar janelas nos dois sentidos. Mostrar um único ponteiro. Nunca capturar a tela física como substituta. |
| RF05 | Posicionar | Permitir esquerda, direita, acima e abaixo quando a plataforma oferecer essa configuração. Nos demais casos, abrir os ajustes do sistema com orientação. |
| RF06 | Ajustar a imagem | Oferecer retrato, paisagem, trava de rotação, escala e perfil de qualidade. Confirmar mudanças que reorganizem a área de trabalho. |
| RF07 | Controlar a sessão | Exibir conexão, resolução e fps efetivos. Uma alça na borda abre o painel local. Com toque ativo, a área da imagem pertence ao PC. Interações no painel jamais são encaminhadas. |
| RF08 | Desconectar | Encerrar recursos, preservar a topologia física e verificar se as janelas voltam a uma tela acessível. Evitar duplicações após reconexão. |

### Funções interativas e de mídia

| ID | Ação | Critério de aceite |
| --- | --- | --- |
| RF09 | Ouvir o PC | Selecionar **MultiDisplay Speakers** como saída. Ouvir no aparelho o áudio enviado a essa saída. Volume e mudo locais independentes do microfone. Não duplicar automaticamente nos alto-falantes do PC. |
| RF10 | Falar pelo aparelho | Selecionar **MultiDisplay Microphone** como entrada. O programa no PC recebe a fala do aparelho, inclusive durante a reprodução. Silenciar em qualquer lado corta o áudio enviado. |
| RF11 | Tocar a segunda tela | Testar toque simples, toque duplo, pressionamento longo, arrasto e rolagem. Encaminhar dois contatos simultâneos para zoom e gestos em aplicações compatíveis. Restringir toda interação à tela estendida. |
| RF12 | Usar a webcam | Selecionar **MultiDisplay Camera** como fonte no PC. Alternar câmera frontal e traseira quando disponíveis. Ajustar rotação, preservar proporção e limitar o espelhamento à prévia local por padrão. |
| RF13 | Combinar funções | Manter tela, toque, som, microfone e vídeo da câmera simultâneos. Ligar, silenciar ou desligar uma função sem derrubar as demais. |
| RF14 | Manter o controle local | Pedir autorização por recurso, mostrar indicadores persistentes nos dois lados e disponibilizar **Parar compartilhamento**. A autorização do QR Code não habilita a webcam. |
| RF15 | Recuperar uma sessão | Tratar perda do cabo, mudança Wi-Fi/USB, rotação, bloqueio, chamada telefônica e revogação de acesso. Descartar quadros e eventos da sessão antiga. |
| RF16 | Diagnosticar | Exibir os nomes reais dos dispositivos no PC, explicar permissões negadas e mostrar a qualidade por fluxo. Permitir exportação de métricas sem conteúdo pessoal. |

Os nomes acima são identificadores de produto. O sistema pode adicionar prefixos ou sufixos. O agente deve mostrar a descrição efetivamente apresentada ao usuário. Nenhum dispositivo se torna padrão global sem uma escolha explícita. Ao sair, preservar opções que o usuário tenha alterado durante a sessão.

**Uso recorrente.** Salvar posição e perfil de qualidade por aparelho. A opção de iniciar a tela ao conectar o cabo exige vínculo prévio e dispositivos desbloqueados. Cada nova sessão começa sem câmera, microfone e controle remoto por toque. Um pedido do PC pode abrir uma confirmação no aparelho. A aprovação precisa partir do usuário local. Os controles terão rótulos em português e suporte a teclado ou leitor de tela.

## 3. Linguagens e organização do projeto

**Decisão recomendada.** Usar **C++20 como linguagem principal** do núcleo e do agente de desktop. Manter a experiência Android em **Kotlin** e reservar **Swift** para o cliente Apple. A escolha concentra o trabalho de integração de mídia, GPU e dispositivos em uma base comum. Fluidez depende principalmente dos codecs por hardware, das cópias de memória e do tempo de espera nas filas.

| Componente | Tecnologia recomendada | Responsabilidade |
| --- | --- | --- |
| Núcleo compartilhado | C++20, CMake e interfaces C pequenas para integração móvel | Protocolo, sessão, negociação de recursos, relógios, filas, adaptação de qualidade, métricas e testes. Reutilizado no PC e no aparelho. |
| Agente Windows e Linux | C++20, [Qt 6 e QML](https://doc.qt.io/qt-6/qtqml-cppintegration-overview.html) | Assistente de conexão, ícone de bandeja, configurações, permissões e diagnóstico. Nenhum quadro passa pela interface para ser codificado. |
| Mídia da rede local | [WebRTC nativo](https://webrtc.github.io/webrtc-org/native-code/native-apis/) com adaptadores de áudio e vídeo | Transportar áudio, vídeo e dados em tempo real. Fixar uma revisão testada da biblioteca, isolar sua API e automatizar a compilação para os [alvos suportados](https://webrtc.github.io/webrtc-org/native-code/development/). |
| Integrações Windows | C e C++ compatíveis com o WDK, UMDF/IddCx, WaveRT, Media Foundation e Win32 | Monitor, dispositivos de som, câmera e entrada. Compilar drivers separadamente com as restrições do WDK. |
| Integrações Linux | C++20 e APIs C do PipeWire, portais XDG, libei e V4L2 | Tela, áudio, câmera, associação dos dispositivos de entrada e permissões da sessão gráfica. |
| Android | Kotlin, [Jetpack Compose](https://developer.android.com/develop/ui/compose/documentation), [NDK e JNI](https://developer.android.com/studio/projects/add-native-code) | Interface, ciclo de vida, permissões, USB, toque e APIs nativas de mídia. Passar referências de superfícies e buffers ao núcleo, evitando cópias de cada quadro pela JVM. |
| iOS e iPadOS opcionais | Swift, SwiftUI, AVFoundation, VideoToolbox e uma interface C ou Objective-C++ | Integrar câmera, áudio e renderização com o mesmo contrato de sessão. |

**Por que C++20.** Há interfaces nativas do WebRTC e várias integrações diretas com Windows e Linux. Para uma equipe pequena, evitar um segundo núcleo em outra linguagem reduz código de interoperabilidade e simplifica o diagnóstico entre as plataformas. Rust é uma opção se a equipe já o dominar. Nesta proposta, usar Rust também exigiria manter as integrações com o WDK e a camada nativa de mídia. No C++, adotar gerenciamento automático de recursos, buffers com limites explícitos, análise estática e testes com sanitizadores nas compilações de desenvolvimento.

**Organização.** Um repositório com `core/`, `media/`, `transport/`, `host/`, `platform/windows/`, `platform/linux/`, `apps/android/`, `apps/ios/` e `tests/`. Usar CMake para os alvos nativos próprios, Gradle para Android e projetos do WDK para drivers. Cada integração expõe capacidades ao núcleo e tem testes de contrato. O aplicativo Apple pode ser adicionado sem alterar os drivers.

## 4. Arquitetura local e direção dos dados

A sessão une dois programas. O **Host** conecta as aplicações do PC aos dispositivos virtuais. O aplicativo **MultiDisplay** exibe a tela, reproduz o áudio e fornece os sensores que o usuário autorizou. A conexão usa uma única rota ativa por vez. O produto opera localmente sem serviços em nuvem. O diagrama mostra os componentes alternativos. O USB direto com AOA é exclusivo do Android. A rota inicial do cliente Apple opcional é o Wi-Fi.

```mermaid
flowchart TB
    WIN["Adaptadores do Windows 11"] <--> HOST["MultiDisplay Host em C++20"]
    LNX["Adaptadores do Linux com Wayland"] <--> HOST
    HOST <--> USB["USB direto via AOA e TLS"]
    HOST <--> LAN["Rede local via WebRTC"]
    USB <--> CORE["Núcleo móvel em C++20"]
    LAN <--> CORE
    CORE <--> AND["Android em Kotlin"]
    CORE <--> IOS["iOS e iPadOS em Swift"]
```

| Fluxo | Origem | Destino | Tratamento proposto |
| --- | --- | --- | --- |
| Tela | Saída virtual do PC | Painel do aparelho | H.264 por hardware, referência em 1080p60. |
| Reprodução | Saída de áudio virtual do PC | Alto-falantes ou fone do aparelho | Opus estéreo, volume local e referência para o cancelamento de eco. |
| Microfone | Entrada do aparelho | Microfone virtual do PC | Opus mono, redução de eco e corte local imediato. |
| Câmera | Sensor frontal ou traseiro | Webcam virtual do PC | H.264 independente da tela. Começar em 720p30. |
| Toque | Superfície interativa do aparelho | Sessão gráfica do PC | Contatos normalizados, sequência, geração do layout e conclusão garantida ou cancelada. |
| Controle | Ambos os lados | Ambos os lados | Versão, identidade, autorizações, início e fim de cada fluxo, indicadores e estatísticas. |

### Limites entre componentes

- **Sessão por usuário.** A interface controla o agente local. O agente autentica o par, negocia as funções e coordena os adaptadores. Nenhum comando externo acessa diretamente um driver.
- **Mídia.** Manter filas limitadas separadas para a tela, a câmera e cada sentido de áudio. Nunca esperar a codificação da webcam na fila de toque. O processo de interface não processa amostras em tempo real.
- **Integrações do sistema.** Usar canais locais com controle de acesso, identidade de sessão e buffers limitados entre componentes que rodam em processos diferentes. Manter rede, pareamento e processamento de conteúdo fora do kernel.
- **Transporte.** Uma camada comum recebe mídia e eventos com identificação de fluxo. O adaptador WebRTC administra a pilha de rede. O adaptador USB multiplexa fluxos no cabo. Ambos obedecem às mesmas regras de autorização e encerramento.

### Ativação segura de um periférico

```mermaid
sequenceDiagram
    participant U as Usuário
    participant M as Aparelho
    participant H as Host
    participant P as Programa no PC
    U->>M: Conectar e confirmar vínculo
    M->>H: Negociar capacidades e iniciar tela
    H-->>M: Imagem da área estendida
    U->>M: Ativar microfone ou câmera
    M->>M: Conferir permissão local
    alt Recurso autorizado
        M->>H: Autorizar somente o fluxo solicitado
        H-->>P: Disponibilizar dispositivo virtual
        P->>H: Abrir dispositivo selecionado
        M->>H: Enviar mídia autorizada
        H-->>P: Fornecer amostras
        U->>M: Desativar recurso
        M->>M: Parar sensor e limpar fila
        M->>H: Revogar fluxo
        H-->>P: Encerrar mídia real
    else Permissão negada
        M-->>U: Indicar recurso indisponível
        H-->>M: Manter a segunda tela
    end
```

A disponibilidade para seleção e a autorização de captura são estados distintos. Um dispositivo instalado pode permanecer listado sem mídia. O simples ato de abri-lo no PC nunca liga o sensor do aparelho.

## 5. Integração com o computador

### 5.1 Windows 11 x64

| Função | Implementação e limite de responsabilidade |
| --- | --- |
| Tela | Criar um [Indirect Display Driver](https://learn.microsoft.com/en-us/windows-hardware/drivers/display/indirect-display-driver-model-overview) em modo de usuário com UMDF e IddCx. Anunciar modos compatíveis e receber as superfícies DirectX da saída virtual. O IDD executa na sessão 0. Validar a transferência dos quadros para o agente da sessão correta, inclusive em PCs com duas GPUs. |
| Topologia | Consultar e aplicar o modo estendido com [SetDisplayConfig](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-setdisplayconfig) quando necessário. Se houver duplicação ou perda da identidade da saída, parar o envio até restabelecer o vínculo correto. |
| Som e microfone | Projetar um driver de áudio virtual com saída de reprodução e entrada de captura. Usar [SysVAD](https://learn.microsoft.com/en-us/samples/microsoft/windows-driver-samples/sysvad-virtual-audio-device-driver-sample/) e [WaveRT](https://learn.microsoft.com/en-us/windows-hardware/drivers/audio/introducing-the-wavert-port-driver) como referências. O agente recebe amostras de áudio sem compressão (PCM) da saída virtual e alimenta a entrada virtual com áudio do aparelho por uma interface local controlada. O exemplo precisa ser adaptado, testado e assinado. |
| Webcam | Implementar fonte de mídia COM para o [Frame Server](https://learn.microsoft.com/en-us/windows-hardware/drivers/stream/frame-server-custom-media-source) e registrar a câmera por [MFCreateVirtualCamera](https://learn.microsoft.com/en-us/windows/win32/api/mfvirtualcamera/nf-mfvirtualcamera-mfcreatevirtualcamera), com acesso do usuário atual e duração da sessão. A API está disponível a partir da compilação 22000. Negociar formatos e verificar o nome exibido após o sufixo do sistema. |
| Toque | O agente na sessão interativa usa [InitializeTouchInjection](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-initializetouchinjection) e [InjectTouchInput](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-injecttouchinput). Converter para coordenadas físicas do desktop virtual, inclusive com origem negativa. Suspender em troca de sessão, tela segura e superfícies não autorizadas. |

**Atenção ao áudio.** A [captura de reprodução do WASAPI](https://learn.microsoft.com/en-us/windows/win32/coreaudio/loopback-recording) pode ajudar a testar o caminho PC → aparelho. Ela captura uma saída existente. Para atender RF09 e RF10 são necessários destinos de reprodução e captura selecionáveis. O teste final deve provar o percurso real de PCM nos dois sentidos.

**Instalação.** Separar o pacote do monitor, o de áudio e o componente da câmera. Permitir instalação, atualização, reversão e remoção. Solicitar elevação somente para tarefas de sistema. Planejar a [assinatura conforme o canal de distribuição](https://learn.microsoft.com/en-us/windows-hardware/drivers/dashboard/driver-signing-offerings) e testar em instalação limpa com as proteções do Windows habilitadas. Executar o uso diário com usuário comum.

### 5.2 Linux com Wayland

| Função | Implementação e verificação |
| --- | --- |
| Tela | Consultar `AvailableSourceTypes` no [portal ScreenCast](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.ScreenCast.html). Solicitar `VIRTUAL` (4), confirmar o identificador da nova saída e obter o fluxo de vídeo por [PipeWire](https://docs.pipewire.org/page_portal.html). Capturar uma tela existente não aprova o cenário. |
| Toque | Para controle com tela, criar sessão combinada pelo [portal RemoteDesktop](https://flatpak.github.io/xdg-desktop-portal/docs/doc-org.freedesktop.portal.RemoteDesktop.html). Consultar `AvailableDeviceTypes`, solicitar `TOUCHSCREEN` (4) e selecionar a saída virtual na mesma sessão. Conferir as permissões concedidas. Se ativado depois, solicitar nova sessão quando exigido pelo portal. |
| Associação do toque | Preferir `ConnectToEIS` com [libei](https://libinput.pages.freedesktop.org/libei/). Relacionar `mapping_id` da saída à região absoluta do dispositivo. Sem EIS, avaliar `NotifyTouchDown`, `NotifyTouchMotion` e `NotifyTouchUp` nas coordenadas lógicas do fluxo. Nunca misturar esses métodos com EIS ativo. Sem mapeamento confiável, desabilitar o toque. |
| Som e microfone | Criar nós virtuais [PipeWire](https://docs.pipewire.org/page_streams.html) das classes `Audio/Sink` para receber som do PC e `Audio/Source` para fornecer a voz ao PC. Validar nomes, roteamento, silêncio e remoção no gerenciador de sessão. |
| Webcam | Publicar uma fonte [Video/Source no PipeWire](https://docs.pipewire.org/video-src-alloc_8c-example.html). Para programas que dependam de um dispositivo V4L2, oferecer [v4l2loopback](https://github.com/v4l2loopback/v4l2loopback) em configurações homologadas. Verificar enumeração com produtor ativo, formatos, permissões e aplicações isoladas. |

Nos ambientes GNOME, registrar versões de Mutter e do portal. No KDE Plasma, verificar o portal e o KWin. Uma [saída virtual específica do KWin](https://wayland.app/protocols/kde-zkde-screencast-unstable-v1) é uma alternativa experimental e precisa provar a associação do toque. A disponibilidade de tela, entrada e câmera deve ser verificada separadamente.

Se for necessário um módulo V4L2, exigir pacote compatível com o kernel e [assinatura adequada](https://docs.kernel.org/admin-guide/module-signing.html) com Secure Boot ativo. Testar atualizações de kernel. Não exigir desativação das proteções, acesso global a dispositivos de entrada ou execução do agente como root. Limitar o acesso à câmera virtual conforme a política local e impedir a entrega de mídia real a outra sessão.

### 5.3 Critério comum de independência

Manter o documento A na tela física e B na tela virtual. Maximizar, mover e rolar B pelo toque. A deve permanecer fora do vídeo transmitido, inclusive no primeiro quadro, em mudanças de resolução e na retomada. Se o computador não puder criar uma saída independente, informar o ambiente e interromper a tentativa sem passar para espelhamento.

## 6. Aplicativo móvel e tratamento dos cinco fluxos

### 6.1 Tela e vídeo de retorno

No PC, usar [H.264/AVC](https://www.rfc-editor.org/rfc/rfc7742.html#section-6) em SDR com modo de baixa latência, sem reordenação de quadros. Priorizar superfícies de GPU e evitar viagens pela memória da CPU. Avaliar [Media Foundation](https://learn.microsoft.com/en-us/windows/win32/medfound/codecapi-avlowlatencymode) no Windows e [VA-API](https://gstreamer.freedesktop.org/documentation/va/vah264enc.html) ou [NVENC](https://gstreamer.freedesktop.org/documentation/nvcodec/nvh264enc.html) no Linux. O adaptador de vídeo deve evitar dupla codificação ao integrar o WebRTC.

No Android, usar [MediaCodec](https://developer.android.com/reference/android/media/MediaCodec) com saída para uma `Surface`. Ativar [baixa latência](https://source.android.com/docs/core/media/low-latency-media) quando suportada. Consultar [perfis de desempenho](https://developer.android.com/media/optimize/performance/codec) e [limites de instâncias](https://developer.android.com/reference/android/media/MediaCodecInfo.CodecCapabilities#getMaxSupportedInstances()). Tratar esses dados como indicação inicial. Executar uma prova de decodificação da tela com codificação da câmera ao mesmo tempo antes de classificar o aparelho.

| Painel de exemplo | Resolução preferida se validada | Alternativa proporcional |
| --- | --- | --- |
| Tablet 16:10 | 2560 × 1600 a 60 fps | 1920 × 1200 a 60 fps |
| Celular 20:9 | 2400 × 1080 a 60 fps | 1920 × 864 a 60 fps |
| Tablet 16:9 | 2560 × 1440 a 60 fps | 1920 × 1080 a 60 fps |
| Painel Full HD | 1920 × 1080 a 60 fps | 1920 × 1080 a 30 fps |

A escala define o tamanho lógico do texto. A resolução do vídeo define os pixels enviados. Ajustar uma sem confundir com a outra. Preservar a proporção e centralizar com margens quando necessário. Trocar os eixos em retrato. O monitor e o vídeo da câmera têm orientações independentes. Em imagem imóvel, reduzir quadros repetidos e refinar a nitidez. Voltar ao ritmo ativo ao detectar movimento.

**Perfis de usuário.** Automático equilibra nitidez e movimento. Leitura preserva resolução e aceita cair de 60 para 30 fps. Fluidez tenta manter 60 fps e reduz primeiro a resolução do vídeo. Exibir a qualidade efetiva e preservar o tamanho lógico da área durante a adaptação.

### 6.2 Reprodução e microfone simultâneos

- **Reprodução.** O PC recebe as amostras destinadas a MultiDisplay Speakers. O aparelho decodifica e reproduz com [AudioTrack](https://developer.android.com/reference/android/media/AudioTrack). Acompanhar as mudanças de saída entre alto-falante e fone. Usar blocos curtos e compensar a diferença de velocidade dos relógios.
- **Captura.** Solicitar `RECORD_AUDIO` ao habilitar a função. Capturar com [AudioRecord](https://developer.android.com/reference/android/media/AudioRecord), tratar o sinal localmente e enviá-lo ao microfone virtual do PC. Se outra aplicação [assumir a entrada](https://developer.android.com/media/platform/sharing-audio-input), avisar o usuário e interromper o envio de voz.
- **Formato inicial.** Usar [Opus](https://www.rfc-editor.org/rfc/rfc7587.html) com processamento interno em 48 kHz. Começar com pacotes de 10 ou 20 ms, saída estéreo a 96–160 kb/s e voz mono a 24–48 kb/s. Negociar taxas compatíveis e reamostrar somente quando necessário.
- **Eco.** O cancelador acústico deve usar como referência o som que entra na saída do aparelho. Testar o processamento do Android e o [módulo de áudio do WebRTC](https://webrtc.googlesource.com/src/+/refs/heads/main/modules/audio_processing/g3doc/audio_processing_module.md) separadamente. Escolher uma cadeia de cancelamento por rota. Evitar processamento duplicado no aparelho. Nunca realimentar a voz diretamente na saída.
- **Privacidade.** Desativar a captura na origem ao silenciar pelo MultiDisplay. No PC, bloquear imediatamente a entrega e descartar buffers pendentes. Desmutar em um programa de reuniões não supera o bloqueio no aparelho. O mudo do programa pode ser independente do mudo do MultiDisplay.

### 6.3 Toque na tela estendida

O cliente captura [contatos multitoque](https://developer.android.com/develop/ui/views/touch-and-input/gestures/multi) na região da imagem. Transmitir identificador estável por dedo, fase, posição, sequência, horário monotônico e versão do layout. O Host aplica a transformação seguinte.

1. Descontar margens, recortes, barras e controles locais. Ignorar contatos iniciados fora da imagem.
2. Normalizar as coordenadas no retângulo efetivamente exibido. Desfazer a transformação de rotação aplicada ao vídeo, sem aplicar a escala duas vezes.
3. Converter para a origem e as dimensões da saída no PC. Usar pixels físicos no Windows e a região lógica autorizada no Wayland. Validar os limites antes de enviar cada contato.
4. Se o dedo sair da região, cancelar o contato. Ao girar, trocar a tela, perder o vínculo ou pausar, liberar todos os contatos. Bloquear eventos de um layout antigo até confirmar o novo.

**Modo compatível.** Se a plataforma só aceitar ponteiro, permitir emulação de mouse com autorização separada e indicador explícito. Mapear toque para clique, arrasto para botão pressionado e rolagem para roda. Não anunciar multitoque nativo nesse modo. Reservar uma alça acessível para as ações locais.

### 6.4 Câmera como webcam

Selecionar a lente frontal por padrão, se disponível. Com autorização `CAMERA`, usar [CameraX](https://developer.android.com/media/camera/camerax/architecture) ou [Camera2](https://developer.android.com/media/camera/camera2/capture-sessions-requests) conforme o controle exigido pelo codificador. Na integração com WebRTC, reutilizar um único proprietário do sensor. Evitar concorrência entre o leitor de QR Code e a webcam.

Começar com 1280 × 720 a 30 fps, com 1,5–4 Mb/s de vídeo. Oferecer 1920 × 1080 a 30 fps após validação simultânea. A saída no PC deve fornecer quadros no formato solicitado pelo dispositivo virtual, como NV12 ou YUY2 quando compatíveis. Corrigir orientação antes da publicação. Confirmar que texto visto pelo interlocutor está legível e não invertido.

Ao parar, liberar o sensor, descartar imagens em fila e fornecer quadro neutro ou encerrar a fonte. Não congelar a última imagem pessoal. Se a lente estiver ocupada, oferecer nova tentativa sem derrubar o monitor ou o áudio.

### 6.5 iOS e iPadOS opcionais

Começar pelo Wi-Fi. Usar [VideoToolbox](https://developer.apple.com/documentation/videotoolbox/vtdecompressionsession), [AVCaptureSession](https://developer.apple.com/documentation/avfoundation/avcapturesession), [AVAudioSession](https://developer.apple.com/documentation/avfaudio/avaudiosession) e [UITouch](https://developer.apple.com/documentation/uikit/uitouch). Declarar as finalidades de [câmera e microfone](https://developer.apple.com/documentation/avfoundation/requesting-authorization-to-capture-and-save-media), [rede local](https://developer.apple.com/documentation/bundleresources/information-property-list/nslocalnetworkusagedescription) e [Bonjour](https://developer.apple.com/documentation/bundleresources/information-property-list/nsbonjourservices). Repetir os testes em iPhone e em iPad somente Wi-Fi.

A conexão USB precisa de prova própria com APIs públicas e [regras de distribuição da Apple](https://developer.apple.com/app-store/review/guidelines/#software-requirements). [External Accessory](https://developer.apple.com/documentation/externalaccessory) documenta acessórios MFi específicos. O [Acesso Pessoal por USB](https://support.apple.com/en-us/111785) depende de aparelho e plano elegíveis e pode exigir Apple Devices ou iTunes no Windows. Nenhum desses caminhos comprova USB direto e geral com PCs Windows e Linux.

## 7. Conexão, permissões e troca de transporte

### 7.1 USB direto

O PC atua como host do [Android Open Accessory](https://source.android.com/docs/core/interaction/accessories/aoa). Detectar suporte, solicitar mudança para o modo acessório, acompanhar a nova enumeração USB e obter a [permissão do Android](https://developer.android.com/develop/connectivity/usb/accessory). No Windows, testar o acesso anterior e posterior à mudança de modo e o vínculo com [WinUSB](https://learn.microsoft.com/en-us/windows-hardware/drivers/usbcon/winusb-installation). No Linux, limitar a regra USB ao dispositivo e à sessão autorizados.

O modo direto transporta **dados nos dois sentidos**. Sobre as transferências em blocos, implementar um canal de bytes ordenado com [TLS 1.3](https://www.rfc-editor.org/rfc/rfc8446.html) por biblioteca consolidada. Usar mensagens com versão, fluxo, tamanho validado, sequência, geração e marca de tempo. Fragmentar vídeo em unidades pequenas para intercalar controle, toque e áudio. Manter leituras e escritas assíncronas e filas com prazo. Não depender da antiga [saída de áudio AOA 2.0](https://source.android.com/docs/core/interaction/accessories/aoa2), descontinuada no Android 8. O som e a voz seguem no protocolo do aplicativo.

Ao sair, fechar os canais, testar a reconexão e preservar o uso comum de arquivos. A prova do USB direto exige Wi-Fi e dados móveis desligados, sem depuração USB, com todos os fluxos ativos. Um cabo que apenas carrega deve gerar orientação para testar o cabo e a porta.

**Alternativa identificada como Rede por USB.** O [compartilhamento USB do Android](https://support.google.com/android/answer/9059108?hl=pt-BR) só será oferecido mediante escolha do usuário, aviso sobre dados móveis e confirmação da comunicação local. Reutilizar o caminho de rede restrito à interface do cabo. Se ela não puder ser isolada, interromper a tentativa. Esta opção não substitui o teste de USB direto.

### 7.2 Wi-Fi local

- **Localizar.** Anunciar o serviço apenas na interface autorizada, por janela limitada, usando DNS-SD/mDNS e [NSD no Android](https://developer.android.com/develop/connectivity/wifi/use-nsd). Solicitar [acesso à rede local](https://developer.android.com/privacy-and-security/local-network-permission) quando exigido, inclusive ao direcionar o aplicativo à API 37 ou superior no Android 17. Se a descoberta estiver bloqueada, oferecer QR Code ou endereço local. Se a rede isolar os clientes, sugerir USB.
- **Parear.** O PC exibe QR Code de uso único, válido por 60 s, com endereço local, identificador temporário e impressão digital do certificado. O aparelho confere o certificado e o PC solicita confirmação. Como alternativa, usar um mecanismo de pareamento com conferência numérica nos dois lados, expiração e limite de tentativas. Proteger a sinalização com TLS e vinculá-la ao par confirmado.
- **Transmitir.** Usar uma conexão WebRTC com fluxos distintos para tela, câmera, som e voz. Restringir os [candidatos ICE](https://www.rfc-editor.org/rfc/rfc8445.html#section-5.1.1.1) à interface e rede locais permitidas, sem servidores externos de descoberta ou retransmissão. Proteger a mídia com [DTLS-SRTP](https://www.rfc-editor.org/rfc/rfc8827.html#section-6.5). Validar o caminho escolhido antes de liberar a mídia.
- **Controlar.** Usar [canais de dados WebRTC](https://www.rfc-editor.org/rfc/rfc8831.html). Manter comandos e início, fim e cancelamento do toque em canal confiável e ordenado. Movimentos podem usar atualizações descartáveis, com sequência e versão do contato. Ignorar movimentos atrasados após o fim do gesto. Uma falha de sessão deve sempre liberar contatos pendentes.

### 7.3 Controles comuns

**Autorização.** Parear também no USB. Armazenar chaves no [Android Keystore](https://developer.android.com/privacy-and-security/keystore) e no cofre do sistema do PC. Revogar o vínculo em qualquer lado encerra a sessão. Não aceitar um segundo cliente. Restringir a sessão à saída específica e aos fluxos concedidos. Não autorizar leitura de arquivos, teclas arbitrárias, comandos de sistema ou captura de outras telas.

**Troca de rota.** Mostrar a conexão ativa. Ao colocar o cabo durante o uso por Wi-Fi, oferecer a troca. Autenticar a nova rota, cancelar contatos, trocar a geração da sessão, interromper o envio antigo e solicitar um quadro completo. Evitar duplicar a tela e os dispositivos virtuais. Se a nova rota falhar, manter a anterior quando possível. Não passar automaticamente do cabo para Wi-Fi. Se a troca exigir nova sessão, solicitar novamente os recursos sensíveis.

**Captura no aparelho.** Solicitar [permissões em tempo de execução](https://developer.android.com/training/permissions/requesting) somente quando a função for usada. Respeitar as [restrições de uso de câmera e microfone](https://developer.android.com/develop/background-work/services/fgs/service-types). Nesta versão, exigir o aplicativo visível para compartilhar sensores. Um bloqueio local tem precedência sobre qualquer pedido recebido do computador.

## 8. Orçamento de desempenho e adaptação

Os valores abaixo são **metas de aceitação**, sem medições de protótipo nesta revisão. O p95 é o limite que pelo menos 95% das observações precisam respeitar. Avaliar cada combinação de sistema, aparelho, rede e funções ativas. Uma média entre plataformas não compensa uma reprovação individual.

### 8.1 Imagem e interação

| Perfil | Imagem | Taxa inicial de vídeo | USB, latência p95 | Wi-Fi, latência p95 |
| --- | --- | ---: | ---: | ---: |
| Referência | 1920 × 1080 a 60 fps | 20–40 Mb/s por cabo e 12–25 Mb/s na rede | ≤ 50 ms | ≤ 80 ms |
| Alta resolução opcional | 2560 × 1440 ou 2560 × 1600 a 60 fps | 30–60 Mb/s | ≤ 65 ms | ≤ 95 ms |
| Contingência | 1280 × 720 a 30 fps | 4–8 Mb/s | ≤ 120 ms | ≤ 120 ms |

A latência da tela mede o intervalo entre uma ação local no PC e o resultado visível no aparelho. A meta Full HD vale tanto com a tela sozinha quanto na sessão completa de referência. A taxa de vídeo da tabela é uma faixa inicial para calibrar, sem somar voz, webcam ou sobrecarga do transporte.

| Medida adicional | USB p95 | Wi-Fi p95 | Pontos de medição |
| --- | ---: | ---: | --- |
| Retorno de toque | ≤ 75 ms | ≤ 110 ms | Contato no aparelho até o efeito visível nele, incluindo a ida ao PC e a volta do vídeo. |
| Som do computador | ≤ 80 ms | ≤ 120 ms | Pulso enviado à saída virtual até emissão no alto-falante do aparelho. |
| Microfone | ≤ 80 ms | ≤ 120 ms | Estímulo acústico no aparelho até amostra disponível na entrada virtual. |
| Webcam em 720p30 | ≤ 150 ms | ≤ 200 ms | Mudança óptica na lente até o quadro recebido por um consumidor local no PC. |
| Sincronia de voz e câmera | ≤ 60 ms | ≤ 80 ms | Diferença absoluta entre os dois sinais medidos no PC para o mesmo evento. |

As medições terminam no sistema local. A latência de uma chamada externa não faz parte do resultado. Marcar amostras com relógios monotônicos, estimar a diferença entre as duas pontas e corrigir a deriva ao longo do tempo. Medir sincronismo separadamente do atraso de cada trilha. Limitar a compensação para que um atraso na câmera não bloqueie indefinidamente a fala.

### 8.2 Estabilidade visual e sonora

- Em uma cena a 60 fps, exibir média de pelo menos 58 imagens únicas por segundo, intervalo p95 entre quadros de até 25 ms e nenhuma pausa superior a 100 ms em dez minutos de movimento contínuo.
- Preservar a resolução de referência no ensaio e refinar a imagem estática em até 500 ms. Um vídeo de 720p ampliado não qualifica como Full HD. Medir separadamente qualidade de texto e fluidez.
- Na webcam, entregar pelo menos 28 imagens únicas por segundo em média no perfil de 30 fps. Em áudio contínuo de teste, reprovar interrupções não solicitadas acima de 40 ms em qualquer sentido em dez minutos.
- Com alto-falante e microfone ativos, testar fala alternada e simultânea. A voz deve permanecer inteligível, sem reprodução recorrente da fala do participante remoto. Registrar a rota, volume, tratamento de eco e resultado de cada ensaio.

### 8.3 Política para recursos insuficientes

1. Separar filas e priorizar cancelamento de toque, comandos de privacidade, voz e reprodução. Manter no máximo um quadro bruto à espera por codificador. Descartar o mais antigo antes da codificação. Pedir quadro de referência ao perder dependências.
2. Monitorar [congestionamento](https://www.rfc-editor.org/rfc/rfc8834.html#section-7), capacidade nos dois sentidos, perda, tempo de ida e volta, tempo em fila, quadros descartados e [estado térmico do aparelho](https://developer.android.com/games/optimize/adpf/thermal). Começar a adaptação se a perda superar 1% ou a fila de vídeo exceder 33 ms por dois segundos.
3. Reduzir a taxa do fluxo que está saturado. Se a limitação for de câmera, energia ou GPU compartilhada, reduzir primeiro a webcam de 1080p para 720p e depois para 540p ou 480p. Se for a transmissão da tela, aplicar o perfil escolhido na seção 6. Nunca reduzir silenciosamente a área lógica do desktop.
4. Mostrar a qualidade ativa e a causa da redução. Oferecer USB se a rede continuar instável. Em condição térmica crítica, pausar recursos e informar o usuário. Em condições normais, recuperar um nível por vez após 15 s estáveis e voltar ao perfil de referência em até 60 s, sem reposicionar janelas.

## 9. Privacidade, falhas e recuperação

| Evento | Resposta exigida |
| --- | --- |
| Permissão negada ou dispositivo ocupado | Manter os fluxos independentes, exibir motivo e opção de nova tentativa. Não transferir a captura para outro sensor sem autorização. |
| Pausa, bloqueio, troca de usuário ou aplicativo em segundo plano | Interromper mídia, liberar sensores e contatos e limpar a superfície exibida. Bloqueio do computador ou troca de usuário invalida a sessão. Pedir confirmação local antes de reativar sensores ou toque. |
| Cabo retirado ou perda do sinal de atividade | Detectar a ausência de sinal independentemente dos quadros de vídeo. Em até 1 s, ocultar a imagem, silenciar o áudio, cancelar contatos e bloquear sensores. Reservar a saída por até 5 s para o mesmo par. Removê-la até 10 s após a perda se não houver retorno. |
| Desligamento da câmera ou do microfone | Interromper a captura e invalidar as filas. Um consumidor já aberto deve receber silêncio, vídeo neutro ou fim do fluxo. Nunca reenviar o último quadro ao reativar. |
| Agente encerrado ou PC suspenso | Liberar recursos pelo encerramento dos canais locais. Na inicialização, remover somente saídas órfãs do MultiDisplay. Verificar que as janelas voltaram à área acessível. |
| Conteúdo protegido ou ambiente sem suporte | Respeitar os bloqueios da plataforma e indicar a limitação. Não contornar políticas nem enviar a tela física. |

**Indicadores e dados.** Mostrar no aparelho e no computador o par ativo e cada sensor habilitado. Não gravar áudio, imagens, sessões ou eventos de toque. Manter métricas em memória. Exportar apenas sob ação explícita, excluindo nomes de janelas, endereços, eventos individuais, QR Codes e chaves. Registrar versão, modo de conexão, resoluções da saída e do vídeo, fps, tempos de fila, perdas, codecs, recursos ativos e motivos de adaptação.

## 10. Plano de homologação

### 10.1 Matriz obrigatória

Cada linha deve passar por duas execuções funcionais, primeiro com a tela isolada e depois com **tela Full HD a 60 fps, toque, som estéreo, microfone e câmera a 720p30 simultâneos**. Os ensaios de duração e repetição seguem a seção 10.2.

| Computador | Rota | Condição de referência |
| --- | --- | --- |
| Windows 11 x64 | USB direto | Instalação limpa, drivers assinados, cabo de dados, rede sem fio e dados móveis desligados. |
| Windows 11 x64 | Wi-Fi local | Pareamento com e sem QR Code, rede sem internet e dispositivos virtuais reconhecidos por aplicativos externos. |
| Linux com Wayland | USB direto | Acesso USB do usuário, criação de monitor virtual, mapeamento do toque e dispositivos de áudio e vídeo. |
| Linux com Wayland | Wi-Fi local | Mesmas verificações, incluindo permissões dos portais e visibilidade da webcam no programa de reunião. |

**Equipamentos.** Testar GPU integrada e dedicada, ao menos um celular e um tablet de fabricantes diferentes, painéis com 1920 × 1080 pixels ou mais e 60 Hz ou mais. Incluir portas USB 2.0 de alta velocidade e USB 3.x. Identificar o modo e a velocidade negociados. Registrar todas as versões relevantes, incluindo compositor, portal, kernel, GPU e driver.

**Rede.** Iniciar em 5 ou 6 GHz, PC por Ethernet e aparelho por Wi-Fi. Repetir com ambos via Wi-Fi. Para Full HD, exigir vazão útil simultânea de pelo menos 50 Mb/s para o aparelho e 10 Mb/s no retorno, ida e volta p95 de até 10 ms e perda de até 0,1%. Para alta resolução, reservar pelo menos 1,5 vez a taxa máxima agregada prevista em cada sentido. Registrar esses números como condições de laboratório.

**Aplicativos.** Validar a câmera e o microfone em um consumidor local e em um navegador. Fazer chamada de teste pelo Teams no Windows e pelo Teams na Web ou outro cliente web selecionado no Linux. Incluir OBS Studio para conferir captura local e sincronismo. Verificar a saída de áudio na aplicação ou nas configurações do sistema. Registrar versão, formato e função disponível por programa. Executar a chamada externa separadamente do ensaio sem internet.

### 10.2 Casos de teste e evidências

| ID | Procedimento e aprovação | Requisitos |
| --- | --- | --- |
| T01 | Repetir 30 conexões por combinação. Em pelo menos 29, obter o primeiro quadro após a última autorização em até 5 s por USB ou 8 s por rede. Sem autorização adicional, contar desde o cabo ou o comando Conectar. Nenhuma tela órfã. | RF01–RF04, RF08 |
| T02 | Posicionar o monitor à esquerda, direita, acima e abaixo. Variar retrato, paisagem e escala de 100%, 125%, 150% e 200% quando disponíveis. Conferir a independência das janelas. | RF04–RF06 |
| T03 | Aplicar 100 toques por layout numa grade calibrada. Exigir pelo menos 99 dentro de 1% da dimensão correspondente de cada eixo e nenhum evento fora da saída autorizada. Testar arrasto, dois dedos e rotação durante o gesto. Nenhum contato pode ficar preso. | RF05–RF07, RF11, RF15 |
| T04 | Reproduzir sinal de áudio de teste e capturar a voz simultaneamente durante dez minutos. Alternar mudo e trocar entre fone e alto-falante. Verificar eco com dois participantes e confirmar que a voz não retorna diretamente à saída. | RF09, RF10, RF13 |
| T05 | Abrir a câmera em aplicativo externo. Testar troca de lente, orientação, legibilidade, recusa de permissão, sensor ocupado e encerramento sem imagem congelada. | RF12–RF14 |
| T06 | Sincronizar um LED e um evento de entrada. Filmar LED e resultado a 240 fps ou mais. Medir 200 ações por cenário, incluindo toque instrumentado. Repetir com pulso de luz e som para a câmera e o microfone. Usar referência de tempo comum e relatar mediana e p95. | RF04, RF09–RF13 |
| T07 | Exibir sequência numerada a 60 fps por dez minutos, três vezes por perfil de referência. Contar imagens únicas. Em cada cartão de 100 caracteres a 12 e 14 px, dois avaliadores devem identificar individualmente pelo menos 99 em escala 1:1. Incluir acentos, dígitos, texto colorido e linhas de 1 px. | RF06, RF13 |
| T08 | Limitar a rede a 8 Mb/s e simular perda de 2%. Testar 2,4 GHz, descoberta bloqueada e isolamento de clientes. Verificar aviso, redução antes de acumular atraso e recuperação conforme a seção 8.3. | RF03, RF13, RF15 |
| T09 | Tentar usar QR Code vencido ou reutilizado, par revogado e segundo cliente. Bloquear o PC, revogar permissões, simular chamada telefônica e desconectar durante o toque. Nenhum sensor deve reativar sozinho. Confirmar ausência de mídia em interfaces não autorizadas. | RF02, RF03, RF07, RF14–RF16 |
| T10 | Executar duas horas com as cinco funções. Medir temperatura, bateria, CPU, GPU, memória e filas. Reprovar falha do processo, desconexão inesperada ou recurso órfão. Testar atualização, remoção e restauração dos dispositivos anteriores. | RF01, RF08–RF16 |
| T11 | Observar dez pessoas após instalação. Pelo menos oito devem mover uma janela, ativar o toque e selecionar os três dispositivos de reunião em até cinco minutos sem ajuda técnica. Registrar em qual etapa houve dificuldade. | RF01–RF14 |

**Relatório de cada ensaio.** Preencher data, versão, aparelho, PC, GPU, sistema e ambiente gráfico, programa consumidor, rota, funções, perfis reais, duração, medições, erros, resultado e evidência sem conteúdo pessoal. Separar os resultados de tela isolada e de sessão completa.

## 11. Sequência de desenvolvimento e liberação

| Etapa | Entrega | Critério de passagem |
| --- | --- | --- |
| 1. Provas de viabilidade | Criar monitor e toque em cada sistema. Publicar dispositivos virtuais com padrão de vídeo e sinais de áudio de teste. Abrir AOA no Windows e Linux. Medir decodificação e codificação concorrentes no Android. | Uma aplicação externa reconhece os periféricos e recebe dados. O toque atinge apenas a saída correta. O cabo funciona sem depuração. Registrar limitações antes de consolidar a interface. |
| 2. Sessão interativa | Integrar Android, Host, tela, toque e pareamento em Wi-Fi e USB direto. | Aprovar independência, mapeamento, reconhecimento do cabo e metas de imagem. |
| 3. Comunicação completa | Integrar áudio bidirecional, cancelamento de eco, webcam, consentimento e interrupções. | Executar reunião com as cinco funções nos dois sistemas e nos dois transportes. Validar o desempenho simultâneo. |
| 4. Piloto e distribuição | Produzir instaladores, diagnóstico, testes de regressão e matriz de compatibilidade. | Aprovar T01 a T11 e documentar versões, dependências e remoção. |
| 5. Expansão | Avaliar iOS e iPadOS, perfis de alta resolução, novos ambientes Linux e modo de periféricos independentes. | Divulgar cada combinação somente após testes próprios. |

**Primeiro marco técnico.** Antes de investir na interface completa, provar que o áudio e a câmera são reconhecidos por programas do PC, que o Wayland associa o toque à saída virtual e que o Android consegue receber a tela e enviar a webcam ao mesmo tempo. Esses testes identificam cedo as limitações que podem exigir alterações de arquitetura.

**Decisão de lançamento.** Liberar a experiência completa apenas com evidências para Windows 11 e pelo menos uma configuração Linux com Wayland, ambas em USB direto e Wi-Fi. Um recurso negado pelo usuário não encerra a sessão. Uma função ainda não implementada ou não homologada deve aparecer como limitação na matriz de compatibilidade. A versão Apple permanece opcional.
