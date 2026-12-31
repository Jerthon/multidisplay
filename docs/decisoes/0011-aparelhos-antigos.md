# 0011 — Uma segunda versão para aparelhos antigos

**Contexto.** Um tablet parado na gaveta é candidato natural a segunda tela, mas o aplicativo exige o Android 11. Antes dele faltam peças: o decodificador só avisa que terminou a partir do Android 9, a AAudio só é confiável dali em diante, o cofre só guarda chaves AES a partir do 6, e as bibliotecas de interface atuais também pedem o 6. Além disso, há aparelhos que anunciam uma versão que não têm: o primeiro tablet ensaiado dizia Android 10 e era o 5.1.

**Decisão.** O mesmo código gera duas versões. Com `-Pmultidisplay.antigo=true`, o mínimo passa a ser o Android 5.1, a arquitetura passa a ser a de 32 bits, a OpenSL ES entra no lugar da AAudio e as bibliotecas de interface são as últimas que ainda aceitam esses sistemas. A versão principal continua no Android 11, com as bibliotecas atuais.

**Consequências.**

- Quem tem um aparelho novo não paga pelo antigo. Baixar o mínimo da versão principal prenderia todos a bibliotecas que não recebem mais correções.
- As bibliotecas congeladas só desenham a interface e leem o QR Code. Quem fala com o computador é o código nativo, com a mesma OpenSSL, a mesma WebRTC e o mesmo Opus nas duas versões.
- Cada diferença é uma conferência de versão no código comum, e o lint recusa, nas duas, qualquer recurso que o aparelho não tenha.
- Os aparelhos de 64 bits dessa época também executam o pacote de 32 bits.
- O sistema do aparelho não recebe mais correções, e nenhum aplicativo compensa isso. As recomendações estão em [segurança e privacidade](../seguranca-e-privacidade.md#8-riscos-que-permanecem).
- Toda mudança na imagem precisa ser repetida em um aparelho antigo de verdade. O Android virtual não mostrou dois dos defeitos que o tablet mostrou: a imagem congelada na mudança de nível do vídeo ([decisão 0009](0009-h264-bt709.md)) e o cabo preso à sessão anterior ([decisão 0004](0004-cabo-em-modo-acessorio.md)).
- O resto se prova no Android 5.1 virtual, com `MD_ANTIGO=1 tools/emulator-test.sh`. Ele existe porque a primeira versão entregue tinha três defeitos que só esse sistema mostra, e nenhum aparecia no Android 16: a câmera desligava assim que era ligada, porque o codificador dele recusa o perfil do H.264 sem o nível; a prévia do leitor apagava o texto da tela inteira; e a lista do painel passava por baixo dos botões.
- Antes do Android 7, o perfil do vídeo da câmera fica a critério do aparelho. O computador decodifica qualquer um deles.
- Ninguém avisa a versão antiga de que uma ligação telefônica tomou o microfone: o Android só passou a contar isso no 10, e a OpenSL ES não diz qual captura é a nossa. Com o microfone em uso, ela pergunta ao sistema quatro vezes por segundo se há uma ligação, para que a conversa nunca siga para o computador.
- A OpenSSL é compilada uma vez para cada arquitetura e cada mínimo do Android, em pastas separadas. A de um mínimo mais alto usaria funções que o sistema antigo não tem.
