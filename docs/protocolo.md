# Protocolo do MultiDisplay

Versão 1. Descreve o que trafega entre o computador (**Host**) e o aparelho (**Device**), pelo cabo ou pela rede local. As constantes citadas ficam no código indicado em cada seção; se os dois divergirem, vale o código.

## 1. Camadas

| Camada | Cabo USB | Rede local | Código |
| --- | --- | --- | --- |
| Canal de bytes | Modo acessório do Android (AOA) | TCP, porta 47800 | `platform/usb`, `transport/src/{posix,windows}` |
| Identidade e sigilo | TLS 1.3 com os dois certificados | TLS 1.3 com os dois certificados | `transport/src/secure_link.cpp` |
| Enlace: apresentação e pareamento | JSON com tamanho | JSON com tamanho | `transport/src/link.cpp` |
| Mídia, toque e controle | Quadros multiplexados no mesmo TLS | WebRTC (DTLS-SRTP e SCTP) sinalizado pelo TLS | `core/src/mux.cpp`, `transport/src/webrtc_transport.cpp` |
| Sessão | Mensagens JSON, iguais nos dois casos | Mensagens JSON, iguais nos dois casos | `core/src/session.cpp`, `core/src/messages.cpp` |

O protocolo é o mesmo em Linux, Windows, macOS, Android, iPhone e iPad, e nenhuma mensagem tem um campo para o sistema. Só o cabo é exclusivo do Android.

Cada aparelho tem uma sessão só, por uma rota de cada vez, e ela não sabe por qual está passando. O Host mantém até quatro sessões, sem nada em comum no protocolo ([decisão 0014](decisoes/0014-varios-aparelhos.md)).

## 2. Canal seguro

- TLS 1.3 e nada mais antigo, com `TLS_AES_128_GCM_SHA256` ou `TLS_CHACHA20_POLY1305_SHA256` e assinatura ECDSA P-256.
- ALPN `multidisplay/1`. Outro serviço na mesma porta não é confundido com este.
- Os dois lados apresentam certificado. Ele é autoassinado, tem sempre o nome `MultiDisplay` e não identifica pessoa nem máquina.
- A identidade é a **impressão digital**: SHA-256 do certificado em DER. Não há autoridade certificadora; a confiança vem do pareamento.
- O aparelho confere a impressão digital do PC **antes** de mostrar o próprio certificado.
- Sem retomada de sessão nem tíquetes: revogar um par vale já na conexão seguinte.
- A chave é renovada a cada 4 milhões de registros.

## 3. Fase de enlace

Cada mensagem é um número de 32 bits em ordem de rede com o tamanho, seguido de um objeto JSON com o campo `type`. O teto é 64 KiB. Mensagem desconhecida, campo ausente ou valor fora da faixa encerra a conexão. Os tipos desta fase começam por `link.`, e uma mensagem de sessão nunca é aceita aqui.

| Tipo | Quem envia | Conteúdo |
| --- | --- | --- |
| `link.hello` | Device | `protocol`, `app`, `name`, `intent` (`session`, `pair_token`, `pair_code` ou `standby`), `token`, `resume` |
| `link.welcome` | Host | `protocol`, `app`, `name`, `known` |
| `link.reject` | os dois | `reason` |
| `link.pair_commit` | Device | `commitment` |
| `link.pair_nonce` | Host | `nonce` |
| `link.pair_reveal` | Device | `nonce` |
| `link.pair_confirm` | Device | `accepted` |
| `link.pair_result` | Host | `accepted`, `reason` |
| `link.rtc_description` | os dois | `offer`, `sdp` |
| `link.rtc_candidate` | os dois | `candidate`, `mid` |
| `link.ready` | os dois | no cabo, início da sessão; na rede, sinal de quem está por perto e convite do Host |

Cada passo tem 8 s. A resposta de uma pessoa tem 60 s. Se ela recusar, o outro lado recebe `permission_denied`. Nomes exibidos têm até 63 bytes, o limite de um anúncio na rede: o que passar é cortado em uma letra inteira antes do envio. Eles também perdem caracteres de controle, invisíveis e de direção do texto.

### 3.1 Aparelho conhecido

```mermaid
sequenceDiagram
    participant D as Aparelho
    participant H as Host
    D->>H: TLS 1.3, os dois certificados
    D->>H: link.hello (session)
    H-->>D: link.welcome (known)
    alt Pelo cabo
        H->>D: link.ready
        D->>H: link.ready
    else Pela rede
        H->>D: link.rtc_description (oferta) e candidatos
        D->>H: link.rtc_description (resposta) e candidatos
    end
```

Se o Host não reconhecer o aparelho, responde `not_paired`. O aparelho então apaga o próprio registro daquele PC, porque ele deixou de valer.

### 3.2 Pareamento por QR Code

O código contém `multidisplay://pair?v=1&h=<endereço:porta>&t=<32 hexadecimais>&f=<64 hexadecimais>`:

- `h` só pode ser um endereço de rede privada, de enlace local ou de loopback;
- `t` tem 128 bits aleatórios, vale 60 s e uma única vez. Três erros fecham a janela;
- `f` é a impressão digital do Host. O aparelho recusa qualquer outro certificado antes de revelar `t`.

Depois disso o Host ainda pergunta à pessoa se aceita aquele aparelho.

### 3.3 Pareamento por conferência numérica

Usado no cabo, pela busca na rede e pelo endereço digitado. O número impede que alguém no meio do caminho se passe por um dos lados.

```mermaid
sequenceDiagram
    participant D as Aparelho
    participant H as Host
    D->>H: link.hello (pair_code)
    H-->>D: link.welcome
    D->>H: link.pair_commit: SHA-256(certificados, Nd)
    H->>D: link.pair_nonce: Nh
    D->>H: link.pair_reveal: Nd
    Note over D,H: Número = HMAC-SHA-256(Nd e Nh,<br/>com os certificados e o segredo desta conexão)
    D->>H: link.pair_confirm (a pessoa conferiu no aparelho)
    H-->>D: link.pair_result (a pessoa conferiu no PC)
```

O compromisso enviado primeiro impede escolher `Nd` depois de conhecer `Nh`. O segredo vem do exportador do TLS, então dois túneis diferentes nunca mostram o mesmo número de propósito. São seis dígitos, com a mesma janela de 60 s e as mesmas três tentativas. Cada `Nh` revelado gasta uma, mesmo que o outro lado desista em seguida: quem o recebeu já sabe que número o PC mostraria, e poderia repetir em silêncio até coincidir com o do aparelho verdadeiro.

### 3.4 Aparelho por perto

Com o aplicativo à vista e sem nenhuma sessão, o aparelho avisa a cada PC pareado que pode ser chamado. Ele procura cada um no último endereço em que o encontrou pela rede. É assim que o PC lista quem está disponível sem o aparelho abrir porta nem se anunciar.

```mermaid
sequenceDiagram
    participant D as Aparelho
    participant H as Host
    D->>H: TLS 1.3, só com o PC esperado
    D->>H: link.hello (standby)
    H-->>D: link.welcome (known)
    loop a cada 5 s
        D->>H: link.ready
    end
    Note over H: uma pessoa escolhe Conectar
    H->>D: link.ready
    D->>H: encerra esta conexão e abre outra, com link.hello (session)
```

- Esta conexão nunca vira sessão nem pareamento, mesmo com um código aberto no PC. Quem foi esquecido recebe `not_paired`, apaga o registro e deixa de procurar aquele PC.
- O Host tira da lista quem passa 15 s sem dar sinal.
- Uma conexão que não se completa ou que cai é refeita depois de 10 s. Ao sair da frente ou ao iniciar uma sessão, com qualquer PC, o aparelho encerra todas.
- Quando a pessoa troca ou desliga a rede local no Host, ele encerra estas conexões. As sessões abertas continuam.
- Um Host que não conheça `standby` encerra a conexão, e o aparelho continua podendo iniciar a sessão.

## 4. Mídia pelo cabo

Tudo segue dentro do TLS em fragmentos com cabeçalho de 28 bytes, em ordem de rede:

| Bytes | Campo | Regra |
| --- | --- | --- |
| 0 | versão | 1 |
| 1 | fluxo | 0 controle, 1 toque, 2 som, 3 voz, 4 tela, 5 câmera |
| 2 | marcas | 1 início, 2 fim, 4 quadro de referência, 8 mensagem abandonada |
| 3 | reservado | 0 |
| 4–7 | geração | geração da tela ou época da função |
| 8–11 | sequência | cresce por fluxo; repetir ou voltar é violação |
| 12–19 | instante da captura | microssegundos do relógio de quem captura |
| 20–23 | tamanho do fragmento | até 16 356 bytes, para caber em um registro TLS |
| 24–27 | tamanho da mensagem | até 64 KiB no controle, 1 KiB no toque, 4 KiB no áudio e 4 MiB no vídeo |

O emissor escolhe o próximo fragmento por prioridade: controle, toque, voz, som, tela, câmera. Assim um quadro de vídeo grande nunca segura um toque. Áudio parado por mais de 120 ms é descartado. Vídeo parado por mais de 250 ms é abandonado e recomeça por um quadro de referência. Se 256 comandos se acumularem, o enlace é considerado perdido.

Um cabeçalho inválido encerra a conexão, pois não há como voltar a sincronizar com segurança.

## 5. Mídia pela rede

O WebRTC é fornecido pela libdatachannel (ver [decisão 0002](decisoes/0002-libdatachannel.md)). A sinalização usa o mesmo TLS do pareamento. Não há servidor STUN nem TURN.

- Só entram candidatos UDP do tipo `host`, e o endereço de cada um é trocado pelo endereço do par que o TLS autenticou. O soquete local fica preso à interface escolhida. O caminho final é conferido antes de liberar a mídia.
- Só o Host oferece, uma única vez por sessão.

| Trilha | Tipo de carga | Formato | Sentido |
| --- | --- | --- | --- |
| `screen` | 96 | H.264, 90 kHz | Host → Device |
| `playback` | 111 | Opus estéreo | Host → Device |
| `microphone` | 112 | Opus de voz com redundância | Device → Host |
| `camera` | 97 | H.264, 90 kHz | Device → Host |

Cada pacote leva a extensão `urn:multidisplay:rtp-hdrext:frame-info`, com a geração (24 bits), o instante da captura (48 bits, em microssegundos) e quanto o pacote esperou antes de sair (16 bits, em décimos de milissegundo). Quem recebe desconta essa espera ao medir a fila da rede: sem isso, o vídeo que o remetente segura de propósito pareceria congestionamento. Perdas de vídeo são pedidas de volta por NACK e, se não chegarem em 120 ms mais a fila do momento, por um novo quadro de referência (PLI). Um buraco de mais de cem pacotes pede o quadro de referência na hora: ele custa menos à rede que o reenvio. O vídeo sai espaçado, em rajadas de até 12,5 KB, para não encher a fila do roteador. Os reenvios têm uma cota de 30% da taxa do vídeo (no mínimo 1 Mb/s, com reserva de 64 KB): em uma rede cheia, o que falta está preso na fila, e reenviar tudo só a encheria mais.

As provas de vida e os relatórios da seção 6 não passam pelo canal `control`: vão em pacotes RTCP do tipo APP (204), com o nome `MDIS` e a mensagem JSON completada com espaços até um múltiplo de quatro bytes. Sem garantia de entrega, eles não esperam retransmissões, e uma rede que perde pacotes não parece uma rede que caiu. Só `ping`, `pong` e `report` são aceitos por ali; qualquer outra mensagem encerra a sessão com `protocol_error`. No cabo, que não perde nada, as três seguem pelo fluxo de controle.

| Canal de dados | Identificador | Garantia | Uso |
| --- | --- | --- | --- |
| `control` | 0 | confiável e ordenado | mensagens de sessão |
| `touch` | 1 | confiável e ordenado | início, fim e cancelamento do toque |
| `touch-move` | 2 | sem ordem e sem retransmissão | movimentos |

## 6. Fase de sessão

A primeira mensagem de cada lado apresenta as capacidades. Antes dela só `bye` é aceito.

| Tipo | Quem envia | Finalidade |
| --- | --- | --- |
| `device` | Device | painel e a maior taxa dele, densidade, toques simultâneos, codecs, câmeras e microfone. Tamanho zero quer dizer que o aparelho ainda não mediu a tela, ou não tem o codec: o Host usa 1920×1080 até saber mais |
| `host` | Host | funções disponíveis e nomes dos dispositivos virtuais |
| `screen_config` | Host | geração, layout, tamanho lógico, tamanho do vídeo e quadros por segundo |
| `screen_ack` | Device | decodificador pronto para o layout |
| `feature_request` | quem não é dono | pedido para ligar ou desligar, com o motivo |
| `feature_update` | dono | situação oficial, motivo, época e marca (`wanted`) |
| `ping`, `pong` | os dois | prova de vida e alinhamento dos relógios |
| `report` | quem recebe vídeo | totais de pacotes esperados, perdidos e de bytes entregues, instante da leitura, fila no caminho e latência |
| `quality` | Host | qualidade em vigor e causa da redução |
| `profile` | os dois | equilibrar, manter nitidez ou manter fluidez. O Host manda o que guardou deste aparelho logo depois de o conhecer |
| `keyframe` | quem recebe vídeo | pede um quadro de referência |
| `camera_config` | Device | tamanho em uso, quadros por segundo, rotação, lente e limite de altura escolhido |
| `camera_control` | Host | preferência de lente e altura; não liga a câmera |
| `panel` | Device | o aparelho girou ou mudou de tamanho |
| `thermal` | Device | temperatura, na escala de 0 a 6 do Android. O iPhone e o iPad convertem para ela os quatro níveis do sistema |
| `bye` | os dois | motivo do encerramento |

Os totais do `report` contam desde o início da sessão. Quem envia o vídeo compara relatórios seguidos, então um relatório perdido não esconde nada, e um que chegue fora de ordem é reconhecido e ignorado.

### 6.1 Consentimento

Cada função tem um dono: quem é exposto por ela. Microfone e câmera são do aparelho; tela, toque e som são do PC. Só o dono liga; o outro lado pede. Qualquer lado desliga na hora.

- Cada ativação recebe uma **época** nova. A mídia leva a época no cabeçalho, e dados de uma época anterior são descartados.
- Quem liga anuncia `feature_update` antes de qualquer mensagem que dependa dele, como `camera_config`. Pela rede, a mídia não segue a ordem dos comandos e ainda pode chegar antes. Por isso o Host pede um quadro de referência assim que a câmera liga.
- A porta fecha antes de qualquer aviso. Quem desliga não depende da resposta do outro lado.
- Todo pedido recebe um `feature_update`. Se quem pediu desiste, ou se o aplicativo sai da frente com a pergunta na tela, ela some dali e o outro lado fica sabendo o motivo.
- Depois de uma recusa da pessoa, novos pedidos da mesma função são ignorados por 10 s.
- Toda sessão começa com tudo desligado. Em seguida, cada dono religa o que está marcado e pode voltar.
- **A marca** (`wanted`) diz que uma pessoa deixou a função ligada, mesmo que agora ela esteja em pausa. O dono decide e guarda; o outro lado só a mostra. Só `user_request` e `permission_denied` desmarcam, e o fim da sessão nunca.
- O campo é opcional. Sem ele, quem recebe deduz: ligada está marcada; desligada por escolha ou por recusa, não está; nos outros casos, nada muda.
- O dono que já permitiu a função àquele par atende ao pedido sem perguntar de novo.
- Ao voltar para a frente, o aparelho religa o que é dele e pede ao Host as funções marcadas que ele mesmo interrompeu ao sair.

### 6.2 Tela

1. O Host envia `screen_config` com geração e layout novos.
2. O aparelho cancela os contatos, prepara o decodificador e responde `screen_ack`.
3. Só então o Host começa a capturar. O primeiro quadro, que é de referência, nunca se perde.

Quadros de outra geração são ignorados. O Host nunca passa da taxa do painel, nem desce de 30 quadros por segundo por causa dela.

O vídeo é H.264 Baseline restrito, sem quadros B, em Annex B, com SPS e PPS antes de cada quadro de referência. O nível acompanha o tamanho e o ritmo da imagem, e não a taxa de bits. Uma mudança de qualidade não gera outro `screen_config`: o tamanho novo vem no SPS, no meio do fluxo, com um quadro de referência. O aparelho precisa aceitar essa troca ou refazer o decodificador.

As cores são **BT.709 de faixa limitada, em SDR, nos dois sentidos**. Os dois lados declaram isso ao próprio codec, porque nem todo codificador grava essa informação no fluxo.

### 6.3 Toque

Formato binário: versão (1 byte), quantidade de contatos (1), layout (4), sequência (4), instante (8) e, para cada contato, identificador (1), fase (1), época (2), x (2) e y (2). As posições vão de 0 a 65535 dentro da imagem, já sem margens. São no máximo 10 contatos.

O Host descarta quadros de outro layout, movimentos de uma época encerrada e mensagens fora do formato. Trocar o layout, desligar o toque ou perder a conexão cancela tudo o que estiver pressionado.

### 6.4 Áudio

Opus em blocos de 10 ms a 48 kHz: som do PC em estéreo a 128 kb/s, voz em mono a 32 kb/s com redundância embutida. Quem recebe ajusta a espera entre 20 e 120 ms conforme a oscilação da chegada, medida pela sequência dos pacotes, e corrige a diferença entre os relógios variando a velocidade em até 2%.

## 7. Prazos

| Situação | Prazo |
| --- | --- |
| Intervalo entre provas de vida | 100 ms |
| Intervalo entre relatórios do vídeo recebido | 50 ms |
| Silêncio até ocultar a imagem, calar o som e soltar os contatos | 800 ms |
| Silêncio até encerrar a sessão | mais 5 s |
| Reserva da tela virtual para o mesmo aparelho | 5 s a partir da perda |
| Tentativas do aparelho para voltar, pela rede | cinco, ao longo de cerca de 9 s, mais o tempo de cada conexão. Se o motivo for `locked`, a cada 4 s, sem limite |
| Apresentação completa da sessão | 8 s |
| Sinal de um aparelho [por perto](#34-aparelho-por-perto) | a cada 5 s; sem três deles, ele sai da lista |
| Nova tentativa de avisar um PC que não atendeu | 10 s |
| Aparelho chamado pelo Host abrir a sessão | 10 s |
| Dados sem confirmação até a conexão TCP cair | 20 s |

O aparelho só insiste sozinho se a sessão chegou a funcionar e se a causa foi perda de sinal. Com o aplicativo fora da frente, as tentativas começam quando a pessoa volta a ele. Dentro dos 5 s ele encontra a mesma tela virtual. Depois disso o Host cria outra, desde que ninguém tenha encerrado a sessão. Se alguém a encerrou no PC, a volta automática é recusada com `user_request`. Com as quatro sessões ocupadas, um quinto aparelho recebe `busy`; quem volta de uma queda a tempo ainda tem a sua vaga.

Um PC bloqueado recusa quem chega com `locked`, exceto o aparelho cuja sessão já estava aberta. Ao dormir ou trocar de usuário, ele encerra a sessão com o mesmo motivo. Nos dois casos o aparelho espera: insiste até conseguir ou até a pessoa desistir, mesmo sem resposta nenhuma, porque um computador que dorme não responde.

## 8. Desfazer o pareamento

Vale para os dois lados. Quem desfaz apaga o registro, encerra a sessão com `bye` e o motivo `revoked`, e o outro lado apaga o dele. Se o aparelho estiver longe, descobre na conexão seguinte ao receber `not_paired`. O PC apaga também as preferências daquele aparelho.

## 9. Motivos

`none`, `user_request`, `permission_denied`, `sensor_busy`, `unsupported`, `link_lost`, `unreachable`, `background`, `locked`, `revoked`, `timeout`, `protocol_error`, `not_paired`, `busy`, `congestion`, `thermal`, `performance`, `replaced`, `internal`.

As duas interfaces traduzem cada motivo em uma frase que diz o que fazer. `unreachable` nunca trafega: o aparelho o usa quando nem conseguiu falar com o Host, por endereço errado, programa fechado, firewall ou uma rede que isola os aparelhos.

## 10. Descoberta na rede

O Host anuncia `_multidisplay._tcp` por mDNS, com o registro TXT `v=1`, somente na interface escolhida, a partir do momento em que a pessoa abre o pareamento e por no máximo 120 s. O anúncio termina antes se o pareamento for cancelado ou se um aparelho se conectar por escolha de alguém; quem só volta de uma queda não o encerra. O nome anunciado é o que a pessoa definiu em Ajustes. De fábrica ele é `MultiDisplay-` seguido de quatro hexadecimais, sem o nome da pessoa ou da máquina.

## 11. Evolução

`protocol` só muda quando dois lados deixam de se entender; versões diferentes são recusadas com `unsupported`. Campos novos podem ser acrescentados às mensagens existentes, pois campos desconhecidos são ignorados. Os números dos fluxos e das trilhas não podem ser reaproveitados.
