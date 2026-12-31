# 0002 — libdatachannel no lugar da biblioteca WebRTC do Google

**Contexto.** O PRD pede WebRTC nativo na rede local, com revisão fixada e compilação automatizada para todos os alvos. A biblioteca do Google exige as ferramentas do Chromium, dezenas de gigabytes de código e um ramo novo por mês, sem interface estável. Ela também traz captura, codecs e tratamento de áudio que este projeto não usaria: aqui o vídeo já sai codificado pela placa e o eco é cancelado pelo próprio Android.

**Decisão.** Usar a [libdatachannel](https://github.com/paullouisageneau/libdatachannel) 0.25.0, fixada pelo identificador do *commit*. Ela implementa os mesmos padrões (ICE, DTLS-SRTP, SCTP) e compila em segundos com CMake, no Linux e no Android. Fica isolada em `transport/src/webrtc_transport.cpp`; nenhum outro arquivo a inclui.

**Consequências.**

- Foi preciso escrever o que a biblioteca do Google daria pronto: empacotamento H.264 e Opus, NACK, pedido de quadro de referência, espera adaptável do áudio, espaçamento dos pacotes e adaptação da taxa. Esse código está em `media/`, `transport/src/video_pacer.cpp` e `core/src/quality.cpp`, com testes próprios e com entradas hostis.
- A adaptação usa os relatórios da própria sessão, iguais no cabo e na rede. Não há estimativa de banda do tipo GCC. Em redes muito disputadas a reação pode ser menos precisa que a do Google.
- Os canais de dados são lidos com `onAvailable` e `receive()`, e não com `onMessage`. Enquanto um canal abre, a biblioteca entrega por `onMessage` em duas threads e pode trocar a ordem das primeiras mensagens, o que encerrava raras sessões com `protocol_error`. Vale conferir isso ao atualizar a versão.
- A biblioteca só desfaz uma conexão depois de fechada, em threads próprias. No fim do processo, `WebRtcTransport::finish()` espera por elas, para a OpenSSL não ser desmontada durante o uso. A espera tem limite, porque o SCTP dela às vezes perde a conta de uma associação interrompida e nunca termina.
- A OpenSSL é a mesma do canal seguro. Não há duas pilhas criptográficas no binário.
- Se o produto precisar de navegador como cliente, de TURN ou de várias pessoas na sessão, esta decisão deve ser revista.
