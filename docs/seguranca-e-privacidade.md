# Segurança e privacidade

Escrito para quem avalia o produto (Segurança da Informação, DPO) e para quem o mantém. O formato exato das mensagens está no [protocolo](protocolo.md).

## 1. O que está em jogo

O MultiDisplay leva a imagem da área de trabalho ao aparelho e traz de volta câmera, microfone e toque. As perdas possíveis são:

| Bem | Se falhar |
| --- | --- |
| Imagem da segunda tela | alguém vê documentos, conversas e dados pessoais |
| Câmera e microfone do aparelho | alguém vê e ouve o ambiente da pessoa |
| Toque | alguém comanda o computador |
| Chaves de identidade | alguém se passa pelo computador ou pelo aparelho |

## 2. Fronteiras de confiança

```mermaid
flowchart LR
    REDE["Rede local<br/>hostil"] -->|TLS 1.3 e DTLS-SRTP| AG["Agente"]
    CABO["Aparelho no cabo<br/>desconhecido"] -->|TLS 1.3| AG
    OUTROS["Outros usuários do PC"] -.->|barrados pelo sistema| IPC["Canal local"]
    IPC --> AG
    AG -->|autorização da pessoa| PORTAL["Tela, toque e som do sistema"]
    AG -->|cria e fecha telas| SERVICO["Serviço com privilégios<br/>(só no Windows)"]
```

A rede é sempre tratada como hostil, mesmo em casa. O cabo também: estar plugado não prova nada. O agente confia no usuário que o iniciou e no sistema operacional.

## 3. Ameaças e controles

| Ameaça | Controle | Onde se prova |
| --- | --- | --- |
| Escuta na rede ou no cabo | TLS 1.3 no controle; DTLS-SRTP na mídia pela rede; tudo dentro do TLS no cabo | `tests/transport/secure_link_test.cpp` |
| Intermediário no pareamento | O QR Code traz a impressão digital do PC, conferida antes de o aparelho revelar qualquer coisa. Sem QR Code, a pessoa compara seis dígitos derivados do próprio túnel, com compromisso prévio e três tentativas por janela. Desistir no meio também gasta uma | `tests/transport/pairing_test.cpp`, `link_test.cpp` |
| QR Code fotografado ou reutilizado | Vale 60 s e uma vez; três erros, ou uma troca de rede, fecham a janela; o PC ainda pergunta à pessoa | `pairing_test.cpp`, `agent_e2e.py`, ensaio Android |
| Aparelho revogado que volta | Sem retomada de sessão TLS. O registro é apagado antes de encerrar a sessão | `tests/host/engine_test.cpp` |
| Um aparelho que interfere em outro | Cada um tem sessão, permissões, tela e dispositivos próprios, e o toque só alcança a tela dele. São quatro vagas: quem passa disso é recusado sem afetar ninguém | `tests/host/engine_test.cpp`, `several_e2e.py` |
| Clique que responde a outra pergunta | Um pedido por vez, com o nome do aparelho e um segundo entre um e outro. Um botão que acabou de aparecer ou de mudar de sentido ignora cliques por meio segundo | `tests/host/engine_test.cpp`, `tests/ui/ui_test.cpp` |
| Falso computador à espera de um aparelho por perto | O aparelho só procura os PCs pareados, no último endereço de cada um, e confere a impressão digital antes de mostrar a dele. O aviso não abre sessão nem pareia | `tests/transport/link_test.cpp`, `tests/device/engine_test.cpp` |
| Mensagem malformada ou gigante | Todo campo tem limite; violação encerra a conexão; formatos exercitados com entradas aleatórias | `tests/fuzz` |
| Comando repetido ou fora de ordem | Comandos só valem no canal confiável e ordenado. Pelo caminho sem garantia passam apenas provas de vida e totais de rede; qualquer outra coisa ali encerra a sessão | `tests/core/session_test.cpp` |
| Conexões em excesso | No máximo oito apresentações simultâneas pela rede, cada uma com prazo. Um aparelho pareado, que já se identificou, não ocupa esse limite | `tests/host/engine_test.cpp` |
| Desvio da mídia para outro endereço | Só candidatos UDP locais, com o endereço trocado pelo do par já autenticado; o caminho é conferido antes de liberar | `tests/transport/session_transport_test.cpp` |
| Ligar câmera ou microfone à distância | Só o aparelho liga. O PC apenas pede, e o primeiro pedido exige a resposta de quem está com o aparelho e a permissão do Android. Os seguintes, daquele PC, só valem com o aplicativo à vista | `tests/device/engine_test.cpp`, ensaio Android |
| Sensor que volta sem ninguém perceber | Só volta o que a pessoa deixou marcado, com o aplicativo à vista e com um indicador aberto no PC. O aparelho avisa e oferece **Desligar** | `tests/device/engine_test.cpp`, `agent_e2e.py`, ensaio Android |
| Tocar em algo sem autorização | Só o PC libera, uma vez para cada aparelho, só para a tela virtual, só contatos de toque. Teclado nunca é pedido ao sistema. O GNOME só entrega o toque a quem pede também o ponteiro; ele é pedido ali e nunca usado | `platform/linux/src/eis_touch.cpp` e, no KDE, `ei_channel.cpp`; ensaio Android |
| Transmitir a tela errada | No Linux, o agente recusa a sessão se o ambiente devolver um monitor real em vez de um virtual, inclusive a partir de uma autorização lembrada. No Windows e no macOS, ele só captura a tela que ele mesmo criou, achada pela identificação dela. A captura é presa à saída concedida: se ela some, falha, em vez de passar para outra fonte, como a webcam ([decisão 0016](decisoes/0016-imagem-direto-do-pipewire.md)) | `tests/linux/portal_test.cpp`, `desktop_probe` |
| Autorização lembrada usada por outra pessoa | Desligada de fábrica. Há uma para cada aparelho, que vale uma vez e é trocada a cada uso; fica no cofre da sessão, nunca em arquivo, registro ou relatório. Só um aparelho já pareado chega a usá-la | `tests/linux/portal_test.cpp`, `system_probe` |
| Outro usuário do mesmo computador | No Linux e no macOS, diretório 0700, soquete 0600 e conferência do usuário pelo núcleo. No Windows, um pipe que só a conta de quem o abriu alcança | `host/agent/src/posix/ipc.cpp`, `host/agent/src/windows/ipc.cpp` |
| Programa comum que usa o serviço do Windows para ganhar privilégios | O `MultiDisplayTela` só atende quem está diante do computador e só entende um pedido: uma tela de certo tamanho, entre limites, que some quando a conexão acaba. Não recebe caminhos, comandos nem texto, e a pasta dele só aceita escrita de administradores | `tests/windows/service_test.cpp` |
| Biblioteca plantada ao lado do programa, no Windows | O agente e o serviço só carregam bibliotecas da própria pasta e do sistema, e a instalação é sempre em **Arquivos de Programas** | `host/agent/src/windows/process.cpp`, `packaging/windows/instalador.nsi` |
| Página ou aplicativo que tenta iniciar uma conexão no aparelho | O endereço `multidisplay://` não é registrado no Android | [decisão 0007](decisoes/0007-superficie-minima-no-android.md) |
| Nome que engana quem lê | Nomes têm até 64 bytes e perdem controles, caracteres invisíveis, marcas de direção e bytes que não formam UTF-8 válido. A janela os mostra como texto puro: uma marcação no nome não muda a pergunta nem busca imagens | `tests/core/messages_test.cpp`, `tests/fuzz/fuzz_text.cpp`, `tests/ui/ui_test.cpp` |
| Despejo de memória com chave ou imagem | Despejos desativados no agente | `host/agent/src/posix/process.cpp`, `host/agent/src/windows/process.cpp` |

## 4. Consentimento

- Microfone e câmera pertencem ao aparelho; tela, toque e som, ao computador. Só o dono liga. Qualquer lado desliga na hora.
- A primeira vez de cada função exige a resposta de quem é exposto por ela. Dali em diante vale a última escolha, guardada para cada par: o que ficou ligado volta depois de uma queda e na próxima conexão, e só uma pessoa desmarca. O PRD pedia que nada voltasse sozinho; a mudança, o motivo e o preço estão na [decisão 0012](decisoes/0012-escolhas-lembradas.md).
- Câmera e microfone só voltam com o aplicativo à vista, e o aparelho avisa. Abrir a webcam em um programa não a liga.
- **Voltar a perguntar**, nos dois lados, retira a permissão sem desfazer o pareamento. Se o Android negar a dele, a que foi dada ao PC cai junto.
- Quem desliga não espera resposta: a mídia para antes de o aviso sair.
- Os dois lados mostram o par conectado e cada sensor ligado. Com vários aparelhos, a janela e a bandeja dizem o que cada um usa, e **Parar compartilhamento**, no PC, vale para todos. Se a janela do PC que mostra os indicadores desaparecer por mais de 5 s, toque, microfone e câmera fazem uma pausa, e sem ela não voltam sozinhos. Onde não há bandeja, fechar a janela encerra o agente. Quem usa só a linha de comando pode ligá-los, sabendo que não há aviso.
- No Linux, a janela do sistema que autoriza a segunda tela aparece a cada sessão. A pessoa pode ligar **Lembrar a autorização da tela**; a partir daí, um aparelho pareado mostra a segunda tela sem pergunta no PC, com o toque, se ele já foi permitido. Isso não alcança microfone e câmera. O Windows não pergunta nada antes de mostrar uma tela, e o macOS pergunta uma vez, para o programa inteiro: neles, quem libera um aparelho é o pareamento.
- No Windows e no macOS, **Som do PC** repete tudo o que o computador toca, e não o som de um programa só.
- Com o computador bloqueado, a sessão aberta continua, e o aparelho mostra o que o próprio ambiente põe nos monitores: a tela de bloqueio. Toque, microfone e câmera fazem uma pausa até o desbloqueio, e nenhuma sessão, segunda tela ou pareamento começa. Quem ainda estiver se conectando ou esperando a resposta de uma pergunta é dispensado na hora. O PRD pedia o fim da sessão; o motivo e o preço da mudança estão na [decisão 0013](decisoes/0013-computador-bloqueado.md).
- Trocar de usuário ou suspender encerra a sessão. Ela volta sozinha no desbloqueio, com o aplicativo à vista.
- Fora da frente, o aplicativo não captura, não toca e não mostra nada, no Android e no iPhone.
- A miniatura da lista de recentes não guarda a imagem do computador. Até o Android 12, a mesma proteção impede capturas de tela durante a sessão; no Android 10 ou anterior, em todo o aplicativo.

## 5. Permissões

| Onde | Permissão | Para quê | Quando |
| --- | --- | --- | --- |
| Android | Rede (`INTERNET`, `ACCESS_NETWORK_STATE`) | falar com o PC na rede local; o Android não separa rede local de internet | instalação |
| Android | Impedir a suspensão (`WAKE_LOCK`) | manter o rádio do Wi-Fi acordado durante a sessão pela rede | instalação |
| Android | Câmera | ler o QR Code e ser a webcam | no primeiro uso de cada função |
| Android | Microfone | levar a voz ao PC | ao ligar a função |
| iPhone e iPad | Rede local, câmera e microfone | o mesmo que no Android | no primeiro uso de cada função |
| Linux | Portal de tela e controle remoto | criar a segunda tela e tocar nela | na janela do próprio sistema |
| Linux | Regra udev para aparelhos Android | abrir o cabo sem ser administrador | instalação do pacote; só para quem está na frente do computador |
| Windows | Administrador | instalar o driver e o serviço da tela, registrar a câmera e deixar o firewall aceitar o agente, só para a rede local | só durante a instalação e a remoção |
| Windows | Serviço `MultiDisplayTela`, com privilégios do sistema | criar e fechar a tela de cada aparelho | só enquanto houver uma |
| macOS | Gravação da tela e do áudio do sistema | levar ao aparelho a tela virtual e o som | na primeira conexão |
| macOS | Acessibilidade | fazer do toque um mouse | ao ligar o toque |
| macOS | Rede local, chaves e microfone | falar com o aparelho, guardar a identidade e escrever no cabo de áudio virtual | no primeiro uso de cada um |

Até o Android 5.1, o sistema concede câmera e microfone já na instalação, sem perguntar. O aplicativo age do mesmo jeito neles: só liga o sensor que a pessoa ligou ou permitiu, e sempre mostra o indicador.

O aplicativo não pede localização, contatos, arquivos nem acessibilidade. O agente, que é quem fala com a rede, não usa privilégios de administrador em nenhum sistema.

## 6. Dados pessoais

O MultiDisplay **não tem servidor, conta, telemetria nem publicidade**. Nada sai da rede local ou do cabo, portanto não há transferência internacional nem operador externo envolvido.

| Dado | Onde fica | Por quanto tempo | Como apagar |
| --- | --- | --- | --- |
| Imagem, som, voz e toque | só em memória, em filas de frações de segundo | até serem mostrados ou descartados | — |
| Nome do aparelho e do PC | arquivo de pares dos dois lados | até desfazer o pareamento | **Revogar** no PC ou **Esquecer** no aparelho |
| Impressão digital, data do pareamento e último endereço na rede | arquivo de pares; o endereço fica só no aparelho | até desfazer o pareamento | idem |
| Marca do aparelho no cabo, para mostrar o nome dele antes de conectar | arquivo de ajustes | até desfazer o pareamento | idem |
| O que foi permitido e deixado ligado | arquivo de pares, no lado dono de cada função | até desfazer o pareamento | idem, ou **Voltar a perguntar** |
| Preferências por aparelho (posição, escala, orientação) | arquivo de ajustes | até desfazer o pareamento | idem |
| Chave privada | cofre de senhas da conta no PC: Secret Service, Gerenciador de Credenciais do Windows ou chaves do macOS. No aparelho, arquivo cifrado pelo Android Keystore ou chaves do iPhone. No Android 5.1, que não guarda chaves AES, uma chave RSA do Keystore protege a que cifra o arquivo | até apagar | `multidisplay-agent --apagar-chave`; desinstalar o aplicativo |
| Autorização da tela, só se a pessoa pedir para lembrar | cofre de senhas da sessão no PC, com o nome `MultiDisplay: autorização da tela` | até desligar o ajuste | desligar **Lembrar a autorização da tela**; `multidisplay-agent --apagar-chave`; ou revogar nos ajustes do sistema |
| Medidas de desempenho | memória | até o fim da sessão | — |

- Nada é gravado: nem tela, nem áudio, nem histórico de sessões.
- Os arquivos do computador ficam em `~/.config/multidisplay`, no Linux; `%LOCALAPPDATA%\MultiDisplay`, no Windows; e `~/Library/Application Support/MultiDisplay`, no macOS, fechados às outras contas.
- A marca do cabo é um pedaço de 64 bits do SHA-256 do número de série com a impressão digital deste computador. O número de série não é guardado, e a mesma marca não existe em nenhum outro lugar.
- O nome de fábrica do PC é aleatório (`MultiDisplay-` e quatro caracteres). O do aparelho é o modelo. Nenhum contém o nome da pessoa.
- O relatório técnico só é copiado a pedido e não traz nomes, endereços, impressões digitais, eventos nem chaves. Há um teste para isso em `tests/host/engine_test.cpp`.
- Os registros do agente não contêm nomes, endereços de rede nem conteúdo. No Windows, o da última execução fica em `agente.log`, na pasta dos ajustes.
- Os dados do aplicativo ficam fora das cópias de segurança do Android.
- A página do projeto não usa cookies nem mede visitas. Ela fica no GitHub, que registra os acessos como qualquer hospedagem.

### Para o encarregado de dados (LGPD)

- **Finalidade e necessidade**: usar o aparelho como tela, som, microfone e webcam do computador. Cada dado da tabela serve a isso, e os sensores só funcionam quando ligados.
- **Quem decide**: a organização que adota o produto define a base legal. O desenvolvedor não recebe dados.
- **Terceiros filmados ou gravados**: a webcam e o microfone virtuais entregam o que o aparelho capta a programas como o Teams. Valem as regras de reunião da organização; o MultiDisplay não as substitui.
- **Direitos do titular**: não há dado pessoal fora dos dois equipamentos. Apagar é desfazer o pareamento ou desinstalar.

## 7. Proteções do programa

- Compilação de distribuição com pilha protegida, `_FORTIFY_SOURCE=3`, verificações da biblioteca padrão, endereços aleatórios, tabelas só de leitura (RELRO completo) e proteção de fluxo do processador (CET no PC, BTI/PAC no ARM). O Windows e o macOS têm o equivalente de cada um: endereços aleatórios de 64 bits e memória de dados que não executa, no primeiro; *Hardened Runtime*, no segundo.
- Testes com AddressSanitizer, UndefinedBehaviorSanitizer e ThreadSanitizer.
- Unidade systemd opcional sem novos privilégios nem espaços de nomes, restrita às chamadas de sistema de um serviço comum e a três famílias de endereços. Os limites foram conferidos contra o que o agente realmente usa no ensaio completo.
- Dependências fixadas por identificador imutável ou soma SHA-256 em `cmake/Versions.cmake`, `tools/build-openssl.sh` e `apps/android/gradle/verification-metadata.xml`. Uma biblioteca trocada na origem interrompe a compilação. As licenças acompanham os programas.
- Os arquivos publicados são compilados do zero no GitHub, a partir da etiqueta da versão, e cada um leva um atestado de origem que qualquer pessoa confere. A chave que assina o aplicativo só pode ser lida por essa publicação ([compilação](compilacao.md#publicar-uma-versão)).
- As redes de ensaio (`MD_TEST_HOOKS`) só existem em compilações de teste. O pacote não as inclui.
- O cabo de ensaio pelo adb também fica fora do que se distribui: de um lado, é um programa à parte (`adb_agent`); do outro, um pacote de teste do Android (`CableOverAdb`).

## 8. Riscos que permanecem

| Risco | Situação |
| --- | --- |
| Quem controla a conta do usuário no PC controla o MultiDisplay | Igual a qualquer programa da sessão. O portal e o cofre do sistema limitam, mas não impedem |
| Programa malicioso no PC pode abrir a webcam virtual enquanto a câmera estiver ligada | Igual a uma webcam física. O indicador mostra que ela está ligada |
| Aparelho pareado nas mãos de outra pessoa | Com a autorização lembrada, ele abre uma segunda tela vazia sem pergunta no PC e, se o toque já foi permitido, a controla. Nada disso acontece com o PC bloqueado. Revogue o aparelho perdido em **Aparelhos** e, em lugar compartilhado, deixe o ajuste desligado |
| Câmera ou microfone marcados voltam a captar sem um toque naquele momento | É o que foi pedido para o uso diário ([decisão 0012](decisoes/0012-escolhas-lembradas.md)). O aplicativo precisa estar à vista, o indicador fica nos dois lados e o aparelho avisa. **Parar compartilhamento** ao terminar evita a volta. A alternativa mais segura é pedir os dois a cada conexão |
| Computador bloqueado com um aparelho conectado | Quem estiver perto do aparelho vê a tela de bloqueio e ouve o som, como ao lado de qualquer monitor com alto-falantes. Tocar nela não faz nada. Em lugar compartilhado, escolha **Desconectar** antes de sair |
| Quem vê o QR Code nos 60 s pode tentar parear | A pessoa ainda precisa aceitar no PC, onde aparece o nome do aparelho |
| Programas sem assinatura digital, no Windows e no macOS | O sistema avisa na instalação e não reconheceria um arquivo adulterado. Baixe só pela página do projeto e confira a soma ou o atestado de origem que ela mostra. Uma organização pode assinar os dois com o próprio certificado |
| Driver de tela de terceiros, no Windows | A segunda tela depende do Virtual Display Driver, assinado pela SignPath Foundation ([decisão 0017](decisoes/0017-windows.md)). Ele roda fora do núcleo do Windows, mas vê a imagem da tela que cria. O arquivo que vai no instalador é conferido pela soma na compilação |
| Conta da Apple em programa de terceiros | Instalar no iPhone sem o Xcode pede a conta a um programa que não é da Apple nem deste projeto. Use uma conta só para isso. Em aparelho da organização, assine com a conta dela e distribua por gestão de dispositivos |
| Som do computador no Windows e no macOS | O aparelho toca tudo, inclusive avisos e a voz de quem está em uma reunião. Quem estiver perto dele ouve. Desligue **Som do PC** quando não precisar |
| Aparelho com Android antigo | O sistema não recebe mais correções: o tablet ensaiado, com o 5.1, parou em 2015. O MultiDisplay leva a ele a mesma cifra e as mesmas confirmações, mas não o protege de outro aplicativo ou de uma falha do próprio sistema, que veriam a tela, o microfone e a câmera. Use-o pelo cabo, com o Wi-Fi desligado, sem contas e sem outros aplicativos, e não com informação restrita |
| Tráfego visível | Na mesma rede é possível notar que há uma sessão e o volume dela, não o conteúdo. Com o aplicativo aberto e sem sessão, nota-se também que o aparelho procura o computador pareado, a cada dez segundos |
| Negação de serviço | Um equipamento na rede local pode atrapalhar a conexão, como em qualquer serviço local |
| Sem auditoria externa | O protocolo de pareamento segue um desenho conhecido, mas não foi revisado por terceiros. Recomendado antes de uso com informação restrita |

## 9. Recomendações para a organização

1. Homologar o pacote e o aplicativo com a Segurança da Informação antes de distribuir.
2. Assinar os aplicativos e os instaladores com as chaves da organização e distribuí-los por gestão de dispositivos.
3. Liberar a porta TCP 47800 apenas na zona de rede confiável. Pelo cabo, no Linux e no macOS, nenhuma porta é necessária. No Windows, o cabo também é uma rede.
4. Preferir o cabo em ambientes com informação restrita e em redes de visitantes.
5. Tratar o aparelho como um monitor: quem pode ver a tela dele vê a do computador.
6. Distribuir a versão para aparelhos antigos só onde o risco da seção 8 for aceito por escrito. Onde não for, distribua só a principal.
7. Decidir se câmera e microfone podem voltar sozinhos ([decisão 0012](decisoes/0012-escolhas-lembradas.md)). Em sala de reunião e em aparelho compartilhado, oriente as pessoas a usar **Parar compartilhamento** ao terminar.

## 10. Falhas de segurança

Trate como incidente qualquer sensor ligado sem indicador, sessão aberta sem confirmação ou imagem de um monitor real no aparelho. Desfaça o pareamento, guarde o resultado de `multidisplayctl diagnostico` e avise quem cuida da segurança onde você trabalha.

Para relatar uma falha do programa, use o [aviso privado do GitHub](https://github.com/Jerthon/multidisplay/security/advisories/new), e não um relato público: ele dá tempo de corrigir antes que alguém a explore. Não anexe capturas de tela com conteúdo pessoal.
