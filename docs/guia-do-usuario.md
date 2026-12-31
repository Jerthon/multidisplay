# Guia do usuário

O MultiDisplay transforma um celular ou tablet em um segundo monitor do computador. O aparelho também pode servir de tela de toque, alto-falante, microfone e webcam. Funciona pelo cabo USB ou pela rede local, sem conta e sem internet. Até quatro aparelhos podem ser usados [ao mesmo tempo](#vários-aparelhos).

## Antes de começar

- **Computador**: um destes três.
  - Windows 11, ou Windows 10 a partir da versão 2004, com processador Intel ou AMD de 64 bits.
  - macOS 13.3 ou mais novo, com processador da Apple ou da Intel.
  - Linux com área de trabalho Wayland. Testado no Fedora 44, com KDE Plasma 6 e com GNOME 50, e no Ubuntu 26.04 LTS.
- **Aparelho**: Android 11 ou mais novo, ou iPhone e iPad com o sistema 16.4 ou mais novo. Do Android 5.1 ao 10, use a [versão para aparelhos antigos](#aparelhos-antigos).
- **Conexão**: os dois na mesma rede ou, com um aparelho Android, um cabo USB que transfira dados.

### O que muda de um sistema para outro

| Função | Windows | macOS | Linux |
| --- | --- | --- | --- |
| Segunda tela | sim | sim | sim |
| Toque | com vários dedos | como um mouse: um dedo clica e arrasta, dois rolam a página | com vários dedos |
| Som do PC | o aparelho repete o som do computador | o aparelho repete o som do computador | o aparelho é uma saída de som à parte |
| Microfone | com um [cabo de áudio virtual](#no-windows-e-no-mac) | com um [cabo de áudio virtual](#no-windows-e-no-mac) | sim |
| Câmera | no Windows 11 | não | sim |
| Cabo USB, com Android | pelo [compartilhamento de internet](#pelo-cabo-usb) | sim | sim |

No iPhone e no iPad, a conexão é pelo Wi-Fi e só dura enquanto o MultiDisplay está aberto na tela.

## Instalar

Baixe o programa do computador e o aplicativo do aparelho na [página do MultiDisplay](https://jerthon.github.io/multidisplay/#instalar) e instale os dois. Depois, abra o **MultiDisplay** no computador e no aparelho.

### Instalar no Windows

1. Abra o arquivo baixado e aceite o pedido de administrador. Se aparecer **O Windows protegeu o computador**, escolha **Mais informações** e **Executar assim mesmo**.
2. Quando o Windows perguntar sobre o software da **SignPath Foundation**, escolha **Instalar**. É o driver que cria a segunda tela.
3. No fim, deixe marcado **Abrir o MultiDisplay**. Depois, ele fica no menu Iniciar.

O aviso do passo 1 aparece porque o instalador não tem uma assinatura digital. Para ter certeza de que o arquivo é o original, compare a soma dele com a que está na página, em **Conferir os arquivos baixados**.

Com o **Controle Inteligente de Aplicativos** ligado, o Windows 11 recusa o instalador e não oferece essa escolha. Não desligue a proteção só por causa do MultiDisplay.

### Instalar no Mac

1. Abra o arquivo baixado e arraste o MultiDisplay para **Aplicativos**.
2. Abra o MultiDisplay. O macOS bloqueia a primeira tentativa. Em **Ajustes do Sistema → Privacidade e Segurança**, role até o fim e escolha **Abrir Mesmo Assim**. O botão some cerca de uma hora depois da tentativa.
3. Se o macOS perguntar, permita o acesso à rede local, as conexões de entrada e o uso das chaves.
4. Na primeira conexão, ligue o MultiDisplay em **Privacidade e Segurança → Gravação do Áudio do Sistema e da Tela** (no macOS 13, **Gravação de Tela**). Depois, encerre-o e abra de novo. Sem essa permissão, não há tela nem som.
5. Para usar o toque, ligue-o também em **Privacidade e Segurança → Acessibilidade**.

O macOS esquece essas permissões a cada versão nova do MultiDisplay e volta a pedi-las.

### Instalar no Linux

Na pasta do arquivo baixado, abra o terminal e rode:

- **Fedora**: `sudo dnf install ./multidisplay-host-*.rpm`
- **Ubuntu**: `sudo apt install ./multidisplay-host_*.deb`

Na primeira vez que o MultiDisplay abre, o sistema pode pedir a senha do cofre. É para proteger a chave deste computador.

### Instalar no Android

Abra o arquivo no aparelho. Se o Android perguntar, permita instalar pelo programa que o baixou.

### Instalar no iPhone e no iPad

O iPhone só abre aplicativos assinados com uma conta da Apple, e aqui a conta é a sua. A instalação é feita por um computador, com o cabo.

1. No Windows ou no Mac, instale o [Sideloadly](https://sideloadly.io). No Windows, ele também precisa do iTunes e do iCloud baixados do site da Apple.
2. Ligue o aparelho pelo cabo, desbloqueie-o e toque em **Confiar**.
3. Arraste o arquivo do MultiDisplay para o Sideloadly, informe a sua conta da Apple e comece a instalação.
4. No aparelho, em **Ajustes → Geral → Gerenciamento de Dispositivo e VPN**, toque na sua conta e em **Confiar**.
5. Em **Ajustes → Privacidade e Segurança**, ligue o **Modo de Desenvolvedor**. O aparelho reinicia e pede uma confirmação.
6. Abra o MultiDisplay e permita o acesso à rede local.

Com uma conta gratuita da Apple, o aplicativo vale por sete dias. O Sideloadly o renova sozinho enquanto o computador estiver ligado e o aparelho, na mesma rede.

> **O Sideloadly não é da Apple nem do MultiDisplay, e pede a sua conta.** Crie uma conta só para isso. Quem tem um Mac pode usar o Xcode, da própria Apple, como mostra a [compilação](compilacao.md#iphone-e-ipad). Em um aparelho da empresa, fale antes com a equipe de TI e de segurança.

### Atualizar e remover

| Computador | Para atualizar | Para remover |
| --- | --- | --- |
| Windows | abra o instalador novo | **Configurações → Aplicativos** |
| macOS | encerre o MultiDisplay e arraste o novo para **Aplicativos** | encerre-o e arraste-o para o Lixo |
| Fedora | `sudo dnf install ./multidisplay-host-*.rpm` | `sudo dnf remove multidisplay-host` |
| Ubuntu | `sudo apt install ./multidisplay-host_*.deb` | `sudo apt remove multidisplay-host` |

Atualizar mantém os ajustes e os aparelhos pareados. No Linux, depois de atualizar, escolha **Encerrar** no ícone da bandeja (sem bandeja, feche a janela) e abra o MultiDisplay de novo. Atualize também o aplicativo em cada aparelho, do mesmo jeito que o instalou.

Remover o programa deixa os ajustes e a chave no computador, para uma instalação futura. Para apagar tudo, rode o comando antes de remover e apague a pasta depois:

| Computador | Comando que apaga a chave | Pasta dos ajustes |
| --- | --- | --- |
| Windows | `"C:\Program Files\MultiDisplay\multidisplay-agent.exe" --apagar-chave` | `%LOCALAPPDATA%\MultiDisplay` |
| macOS | `/Applications/MultiDisplay.app/Contents/MacOS/multidisplay-agent --apagar-chave` | `~/Library/Application Support/MultiDisplay` |
| Linux | `multidisplay-agent --apagar-chave` | `~/.config/multidisplay` |

## Conectar pela primeira vez

### Pelo Wi-Fi

1. No computador, em **Conexões**, escolha **Conectar por Wi-Fi**. Se perguntar, indique a rede em que o aparelho está.
2. No aparelho, toque em **Ler código do computador** e aponte para o código. Ele vale 60 segundos.
3. No computador, confira o nome do aparelho e escolha **Parear**.

Sem câmera, escolha o computador na lista **Na sua rede agora**, ou toque em **Digitar endereço**. Nesse caso os dois lados mostram um número de seis dígitos. Confirme com **O número é igual** só se forem iguais.

### Pelo cabo USB

Só com aparelhos Android. No Linux e no Mac:

1. Ligue o cabo e desbloqueie o aparelho. Ele aparece em **Aparelhos encontrados**.
2. No computador, escolha **Conectar** na linha dele.
3. No aparelho, aceite o acesso USB e abra o MultiDisplay, se ele não abrir sozinho. O Android só pergunta uma vez se você marcar a opção de usar sempre.
4. Compare o número de seis dígitos e confirme nos dois lados.

No Windows, o cabo funciona como uma rede entre os dois:

1. Ligue o cabo e desbloqueie o aparelho.
2. No aparelho, abra os ajustes de **Ponto de acesso e tethering** e ligue **Tethering USB**. O nome muda de um fabricante para outro.
3. No computador, em **Ajustes → Rede local**, escolha **Cabo USB do aparelho**. Depois, siga os passos do [Wi-Fi](#pelo-wi-fi).

Enquanto o tethering estiver ligado, o computador também pode usar a internet do aparelho. Se o plano de dados for pequeno, desligue nele os dados móveis.

### Autorizar a tela

No **Windows**, não há o que autorizar: a tela abre com a conexão.

No **Mac**, a permissão é a de gravar a tela, dada uma vez nos ajustes do sistema ([instalar no Mac](#instalar-no-mac)). O MultiDisplay só grava a tela que ele mesmo criou.

No **Linux**, o sistema pergunta se o MultiDisplay pode criar uma tela. Aceite. Ele nunca pede o seu monitor de verdade. No GNOME, a janela se chama **Área de trabalho remota**:

1. Deixe **Monitor virtual** selecionado.
2. Ligue **Permitir interação remota**, se quiser usar o toque. Ela vem desligada, e sem ela o toque não funciona.
3. Escolha **Compartilhar**.

Para não responder a essa janela em toda conexão, ligue antes **Ajustes → Lembrar a autorização da tela** no MultiDisplay. A opção de lembrar já aparece marcada na janela do sistema. A partir daí, um aparelho pareado abre a segunda tela sem perguntar nada no computador. Para esquecer, desligue o mesmo ajuste.

### Da próxima vez

Não é preciso parear de novo. Comece pelo lado que preferir:

- **No computador**, escolha **Conectar** na linha do aparelho. Ele aparece na lista quando está no cabo ou, na mesma rede, quando o MultiDisplay está aberto nele.
- **No aparelho**, toque em **Conectar** ao lado do computador, em **Já pareados**.

Pelo cabo, no Linux e no Mac, dá para dispensar até esse toque: ligue **Ajustes → Conectar assim que o cabo for ligado** no computador. O ajuste vale para quem já se conectou uma vez pelo cabo; um aparelho novo sempre espera o seu pedido.

## Vários aparelhos

A aba **Conexões** lista todos os aparelhos encontrados, no cabo e na rede, cada um com o próprio botão. Conecte um, depois outro, em qualquer ordem e por qualquer caminho. São até quatro ao mesmo tempo; o quinto recebe um aviso.

- **Cada um é uma tela à parte**, com o lugar, o tamanho do texto e as funções dele. Na mesa, arraste cada tela para onde o aparelho está. Uma também pode encostar na outra.
- **As funções à direita são de um aparelho por vez.** Para ver as de outro, clique na tela dele ou no nome dele na lista.
- **No Linux, cada aparelho tem os seus dispositivos nos programas.** Os do primeiro se chamam MultiDisplay Speakers, MultiDisplay Microphone e MultiDisplay Camera. Os do segundo ganham o número 2, como em **MultiDisplay Camera 2**, e assim por diante. O número não muda enquanto ele estiver pareado. No Windows, isso vale para a câmera; o som do computador toca em todos os aparelhos que estiverem com **Som do PC** ligado.
- **Desconectar** encerra só aquele aparelho. **Parar compartilhamento**, no computador, desliga toque, microfone e câmera de todos.
- **As perguntas aparecem uma de cada vez** e dizem de que aparelho são. A janela do sistema que autoriza a tela não diz: ela é sempre do aparelho que a janela do MultiDisplay cita naquele momento.

Dois aparelhos do mesmo modelo aparecem com o mesmo nome. Troque-o em **Ajustes**, no próprio aparelho.

## O que fica lembrado

O MultiDisplay guarda, para cada aparelho, o que você deixou ligado: tela, toque, som, microfone e câmera. Na próxima conexão, tudo volta como estava. **Só você desmarca**: ao desligar a função ou em **Parar compartilhamento**.

- **A permissão é pedida uma vez.** Depois de **Permitir**, aquele aparelho e aquele computador não perguntam mais.
- **O acesso ao cabo é uma pergunta do próprio Android.** Marque nela a opção de usar sempre, e ela também não se repete.
- **Em pausa** quer dizer que a função continua marcada e volta sozinha. O texto ao lado diz quando: com a conexão, com a segunda tela, com o aplicativo na frente, com o MultiDisplay aberto no computador, com o computador desbloqueado ou quando o aparelho esfriar.
- **Parado** quer dizer que algo falhou, como outro aplicativo usando a câmera. Toque em **Tentar de novo**.
- **O aparelho avisa** quando a câmera ou o microfone ligam sem ninguém pedir ali, com um botão para desligar na hora.

> **Terminou uma reunião ou vai emprestar o aparelho?** Use **Parar compartilhamento**. Com a câmera ou o microfone marcados, eles ligam assim que o aparelho se conectar com o aplicativo aberto.

Para que a permissão volte a ser pedida, sem desfazer o pareamento, escolha **Voltar a perguntar**: no computador, em **Aparelhos**, para o toque; no aparelho, em **Ajustes**, para a câmera e o microfone.

## Usar a segunda tela

A janela do computador mostra uma mesa com os seus monitores e a tela de cada aparelho, como estão de verdade. **Arraste a tela do aparelho** para onde ela está na sua mesa e solte: ela muda de lugar na hora. Depois, é só levar as janelas para lá.

Enquanto você arrasta, a tela corre encostada nas outras e se prende sozinha às pontas e ao centro delas, como nos ajustes do sistema. Fora desses pontos, ela fica onde você soltar. A faixa azul mostra o trecho por onde o ponteiro passa de uma tela para a outra.

- **Desfazer** devolve a tela ao lugar anterior.
- **Pelo teclado**, chegue à tela com **Tab** e use as setas. **Enter** confirma já, e **Esc** desiste.
- **O lugar é lembrado** para cada aparelho. Se você mudar a posição nos ajustes do sistema, a mesa acompanha, e a próxima conexão usa esse lugar.

| Para | Faça |
| --- | --- |
| Aumentar letras e botões | **Tamanho do texto** no computador, e depois **Aplicar** |
| Usar em pé ou deitado | gire o aparelho, ou fixe em **Orientação** e escolha **Aplicar** |
| Impedir que gire | **Travar rotação** no aparelho |
| Privilegiar texto nítido | **Quando faltar desempenho → Manter nitidez** |
| Privilegiar movimento | **Quando faltar desempenho → Manter fluidez** |

No Mac, o texto tem dois tamanhos: o normal e o dobro. O GNOME só aceita alguns tamanhos de texto para cada resolução. O MultiDisplay aplica o mais próximo do que você escolheu. Nele também, uma janela que ocupa a tela inteira pode voltar para a principal quando você gira o aparelho ou muda a tela de lugar. Leve-a de volta com **Super + Shift + seta**.

### Duplicar a tela, no Windows

O aparelho começa como uma tela a mais. Para ele repetir a do computador, aperte **Windows + P** e escolha **Duplicar**. Para voltar, escolha **Estender** no mesmo lugar. O MultiDisplay acompanha a troca na hora e lembra a escolha de cada aparelho.

Duplicada, a imagem tem as proporções da tela do computador, e o que sobrar no aparelho fica preto. O toque controla a própria tela do computador, e as margens não respondem.

### Outros ambientes

Se aparecer **Posicionar nos ajustes do sistema**, o seu ambiente não permite mudar a posição por aqui. Use os ajustes de tela dele.

No aparelho, o botão na borda abre o painel com todas as funções. Tocar fora do painel só o fecha.

## Toque

Ligue **Toque** no computador. Se ligar pelo aparelho, o computador pergunta na primeira vez. A área da imagem passa a controlar a segunda tela, e só ela. Se o Windows estiver [duplicando as telas](#duplicar-a-tela-no-windows), controla a do computador.

No Mac, o toque faz o que faria o mouse: um dedo clica e arrasta, e dois rolam a página. O ponteiro vai para onde você tocou.

No GNOME, um computador sem mouse abre o teclado virtual do sistema quando a tela é tocada.

## Som, microfone e câmera nas reuniões

Ligue cada função no painel e depois escolha o dispositivo **no programa de reunião**:

| Função | No Linux | No Windows | No Mac |
| --- | --- | --- | --- |
| Som do PC | MultiDisplay Speakers | nada a escolher | nada a escolher |
| Microfone | MultiDisplay Microphone | o do cabo de áudio virtual, como **CABLE Output** | **BlackHole 2ch** |
| Câmera | MultiDisplay Camera | MultiDisplay Camera, no Windows 11 | não disponível |

No Linux, o MultiDisplay não muda o padrão do sistema: os outros programas continuam no som do computador. Para mandar tudo ao aparelho, escolha **MultiDisplay Speakers** no ícone de som do sistema.

### No Windows e no Mac

**O som** que toca no computador toca também no aparelho. Para ouvir só no aparelho, silencie o computador: a cópia continua com o volume normal.

**O microfone** precisa de um cabo de áudio virtual, um programa à parte que leva a voz do aparelho até os outros programas. Instale um, reinicie o computador e conecte o aparelho de novo:

- no Windows, o [VB-CABLE](https://vb-audio.com/Cable/);
- no Mac, o [BlackHole](https://existential.audio/blackhole/) de dois canais (**2ch**). Na primeira vez, o macOS pergunta se o MultiDisplay pode usar o microfone: permita. Ele conta o cabo como um, e o microfone do Mac não é usado.

Cada cabo leva a voz de um aparelho só.

### Em todos os sistemas

Com mais de um aparelho, os do segundo em diante têm um [número no nome](#vários-aparelhos). O painel mostra o nome certo ao lado de cada função.

- **Testar som** toca dois bipes no aparelho.
- A barra ao lado de **Microfone** se mexe quando alguém fala.
- **Ver prévia** mostra a câmera só para você, no computador.
- Troque entre a lente frontal e a traseira em qualquer um dos lados.
- Se houver eco, use fone no aparelho.

Na primeira vez, microfone e câmera pedem autorização no aparelho. Depois, voltam sozinhos só se você os deixou ligados ([o que fica lembrado](#o-que-fica-lembrado)). Abrir a câmera em um programa nunca a liga.

### O programa não encontra a câmera no Linux

O **Câmera** do GNOME já a encontra. O OBS Studio também, na fonte **Dispositivo de captura de vídeo (PipeWire)**. O Chrome e os programas feitos com a mesma base precisam de um ajuste, feito uma vez e sem senha de administrador:

| Programa | O que fazer |
| --- | --- |
| Chrome | Abra `chrome://flags/#enable-webrtc-pipewire-camera`, escolha **Enabled** e reinicie o navegador |
| Teams for Linux, instalado pelo Flathub | Abra com `flatpak run com.github.IsmaelMartinez.teams_for_linux --enable-features=WebRtcPipeWireCamera` |

Outros programas só enxergam câmeras do tipo V4L2. Para eles, o MultiDisplay usa um dispositivo com o nome dele, criado pelo módulo v4l2loopback do Linux. **Ajustes → Verificar computador** mostra, em **Câmera em todos os programas**, o comando certo para este computador, pronto para copiar.

Sem o módulo carregado, instale o v4l2loopback da sua distribuição e rode:

```bash
sudo modprobe v4l2loopback card_label="MultiDisplay Camera" exclusive_caps=1
```

Se outro programa, como o OBS Studio, já o tiver carregado, crie só a câmera:

```bash
sudo v4l2loopback-ctl add --name "MultiDisplay Camera" --exclusive-caps 1
```

Para a câmera de um segundo aparelho, crie outra com o número dele no nome: `MultiDisplay Camera 2`.

Com o Secure Boot ligado, o Linux só aceita um módulo assinado com uma chave registrada no computador. Siga a orientação da distribuição para registrá-la; não desligue a proteção.

Os dois comandos valem até reiniciar o computador. Depois deles, desligue e ligue a câmera no MultiDisplay, e só então abra o programa de reunião.

## Parar

- **Parar compartilhamento** desliga toque, microfone e câmera de uma vez, nos dois lados. Eles não voltam na próxima conexão. No computador, vale para todos os aparelhos.
- **Tela**, desligada no computador, ou **Segunda tela**, no aparelho, sai da área de trabalho, e as janelas voltam para o monitor principal. As outras funções continuam, e ela só abre de novo quando você a ligar. Pode ser preciso autorizar no computador.
- **Desconectar** encerra a sessão daquele aparelho. As janelas dele voltam para o monitor principal.
- Sair do aplicativo ou bloquear o aparelho interrompe tudo. Ao voltar, a conexão se refaz sozinha, com o que estava ligado. Pelo cabo, depois de uma ausência longa, escolha de novo **Conectar** no computador.
- Uma ligação telefônica tem preferência sobre o som do computador e o microfone. Quando ela termina, o som volta sozinho. O microfone volta quando você reabre o MultiDisplay ou, se ele ficou na frente o tempo todo, em **Tentar de novo**.

O ícone na bandeja ganha um ponto vermelho enquanto toque, microfone ou câmera estiverem ligados em algum aparelho. Pare o ponteiro sobre ele para ver em qual. O menu dele também desconecta cada aparelho.

Com o ícone na bandeja, fechar a janela só a esconde. Para sair de vez, escolha **Encerrar** nele. No Mac, ele fica na barra de menus, e **Comando-Q** também encerra. Onde não há bandeja, como no GNOME do Fedora, fechar a janela encerra também a sessão, porque nada mais mostraria o que está compartilhado. Para continuar usando a segunda tela, minimize a janela.

## Quando o computador bloqueia ou dorme

| O computador | O aparelho | Na volta |
| --- | --- | --- |
| Bloqueou | No KDE, mostra a tela de bloqueio, como os outros monitores. No Windows, a imagem fica preta. No GNOME, mostra um aviso, porque o próprio GNOME fecha a segunda tela. O som continua | Tudo volta sozinho no desbloqueio |
| Dormiu ou trocou de usuário | Mostra um aviso. Ele pode se apagar nesse tempo | Com o MultiDisplay aberto no aparelho, a conexão se refaz no desbloqueio. Pelo cabo, o computador chama o aparelho |

- **Toque, microfone e câmera** fazem uma pausa enquanto o computador está bloqueado. A senha só se digita nele.
- **O aparelho fica aceso** durante o bloqueio, mesmo com a imagem preta. Para apagá-lo, bloqueie também o aparelho; ao desbloqueá-lo, a conexão volta.
- **Nenhuma conexão nova** começa com o computador bloqueado. O aparelho que tentar espera o desbloqueio.
- **A janela do sistema** que autoriza a segunda tela aparece de novo quando ela precisa ser refeita: depois de dormir e, no GNOME, a cada bloqueio. **Ajustes → Lembrar a autorização da tela** evita a pergunta.

## Aparelhos antigos

Um tablet com Android 5.1 a 10 também serve de segunda tela, com a versão do aplicativo que traz **antigo** no nome. Ela se instala e se usa do mesmo jeito, e o programa do computador é o mesmo.

- **Prefira o cabo.** Um sistema antigo não recebe mais correções de segurança. Use o aparelho com o Wi-Fi desligado, sem contas nem outros aplicativos, e não leve para ele informação restrita.
- **Confira a versão de verdade.** Alguns tablets mostram nos ajustes um Android mais novo do que têm. A versão antiga funciona nos dois casos.
- **As cores** podem sair um pouco diferentes das do monitor.
- **A imagem** acompanha a velocidade do painel, que costuma ser menor.
- **Nas reuniões**, prefira fone: em sistemas antigos o eco não é cancelado.
- **A bateria** carrega pelo próprio cabo. Se mesmo assim ela baixar, a porta USB fornece pouca energia: use outra.
- **Captura de tela** não funciona no aplicativo, para que a imagem do computador não fique guardada no aparelho.

## Desfazer o pareamento

No computador, abra **Aparelhos** e escolha **Revogar**. No aparelho, abra **Ajustes** e toque em **Esquecer**. Fazer de um lado vale para os dois, e apaga também o que estava lembrado.

## Se algo não funcionar

Comece por **Ajustes → Verificar computador**. Ele aponta o que falta e como resolver.

| Situação | O que fazer |
| --- | --- |
| Nada acontece ao ligar o cabo | Troque o cabo: muitos só carregam. Tente outra porta e desbloqueie o aparelho |
| "O sistema negou o acesso ao cabo" | Instale pelo pacote do sistema e reconecte o cabo |
| No Windows, a tela pisca e aparece **Algo falhou** | O Windows não estendeu as telas. Aperte **Windows + P**, escolha **Estender** e ligue **Tela** de novo |
| No Windows, a segunda tela não abre | O driver dela pode ter ficado de fora. Rode o instalador de novo e escolha **Instalar** quando o Windows perguntar |
| No Mac, a segunda tela ou o toque diz que está sem permissão | Ligue o MultiDisplay em [Privacidade e Segurança](#instalar-no-mac), encerre-o e abra de novo |
| No Mac, o aparelho não encontra o computador | Ligue o MultiDisplay em **Privacidade e Segurança → Rede Local** |
| No iPhone ou no iPad, o aplicativo não abre mais | Passaram os sete dias da conta gratuita da Apple. Instale-o de novo pelo Sideloadly: os ajustes continuam |
| No iPhone ou no iPad, nenhum computador aparece | Permita o MultiDisplay em **Ajustes → Privacidade e Segurança → Rede Local** |
| "O computador não reconhece este aparelho" | Ele ainda não foi pareado, ou o pareamento foi desfeito. No computador, escolha **Conectar** na linha dele e confirme o número nos dois lados. Pelo Wi-Fi, escolha **Conectar por Wi-Fi** e leia o código novo |
| O aparelho não aparece em **Aparelhos encontrados** | Pelo cabo, veja a linha acima sobre o cabo. Pela rede, só aparece quem já se conectou uma vez a este computador por ela, com o MultiDisplay aberto na tela. Ele leva até dez segundos para aparecer. Um aparelho novo começa por **Conectar por Wi-Fi** |
| "O computador já está com quatro aparelhos" | Desconecte um deles. Mais do que isso deixaria todos lentos |
| "O MultiDisplay foi atualizado" | O programa antigo ainda está em uso. Escolha **Reiniciar agora** e conecte o aparelho de novo |
| "O sistema não moveu a tela" | Escolha **Abrir ajustes**, ao lado do aviso, e mude a posição por lá. O MultiDisplay passa a usar esse lugar |
| O computador não aparece na lista | Escolha **Conectar por Wi-Fi** nele e leia o código, que funciona mesmo quando a rede bloqueia a busca |
| "O computador não foi encontrado" | O endereço dele pode ter mudado: leia o código de novo. Confira se os dois estão na mesma rede. Se continuar, o firewall do computador pode estar bloqueando (veja o comando abaixo) ou a rede isola os aparelhos, como as de visitantes; nesse caso, use o cabo |
| O toque não liga e diz que não foi permitido | Ligue **Toque** de novo no computador e, na janela do sistema, permita também a interação remota |
| A tela fica em "Aguardando autorização" e a janela do sistema não aparece | O serviço de telas do sistema pode ter parado de responder. Espere até dois minutos: a tela abre sozinha quando ele volta, e o som já funciona nesse tempo. Se não abrir, saia da conta e entre de novo |
| Imagem borrada ou lenta | O MultiDisplay reduz a imagem quando a rede ou o computador não dá conta, e mostra o motivo no computador, em **Tela**, e no aparelho, em **Segunda tela**. Ela volta sozinha em até um minuto depois que o aperto passa. Se for frequente, prefira o cabo ou uma rede de 5 GHz, ou escolha uma **Resolução máxima** menor em **Ajustes**. Com vários aparelhos, eles dividem a rede e o computador |
| "O aparelho está quente demais" | Tire da capa e do sol, e desligue a câmera por alguns minutos |
| O som sai pelo computador | No Linux, escolha MultiDisplay Speakers como saída no programa ou no ícone de som do sistema. No Windows e no Mac, silencie o computador |
| No Linux, MultiDisplay Speakers não aparece no ícone de som | Confira se o aparelho está conectado: o dispositivo só existe durante a conexão |
| No Linux, preciso reiniciar o PipeWire, o serviço de som | No GNOME, encerre antes a sessão do MultiDisplay: o próprio GNOME fecha tudo quando o serviço para com uma segunda tela virtual aberta. No Ubuntu, a tela pode levar pouco mais de um minuto para voltar |
| "O cofre de senhas do sistema não está disponível" | No Linux, abra o KWallet ou o GNOME Keyring. No Mac, permita o uso das chaves quando ele perguntar. Sem o cofre, será preciso parear a cada uso |

Para liberar a conexão no firewall do Fedora, só na rede de casa ou do escritório:

```bash
sudo firewall-cmd --permanent --zone=home --add-service=multidisplay
sudo firewall-cmd --reload
```

Troque `home` pela zona da sua rede. `firewall-cmd --get-active-zones` mostra qual é.

No Ubuntu, o firewall vem desligado. Se você o ligou, libere só a faixa da sua rede no lugar de `192.168.0.0/24`:

```bash
sudo ufw allow proto tcp from 192.168.0.0/24 to any port 47800
```

Ao pedir ajuda, use **Copiar relatório técnico**. Ele não contém nomes, endereços nem imagens.

## Privacidade em uma frase

Nada é gravado e nada sai do cabo ou da sua rede: não há servidor. Os detalhes estão em [segurança e privacidade](seguranca-e-privacidade.md).
