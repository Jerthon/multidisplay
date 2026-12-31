# Decisões de arquitetura

Cada arquivo registra uma escolha que custaria caro mudar, com o motivo e o preço dela. Uma decisão revista não é apagada: ganha um novo arquivo que a substitui.

| Nº | Decisão | Difere do PRD? |
| --- | --- | --- |
| [0001](0001-agente-separado-da-interface.md) | Agente em processo próprio, separado da interface | Não |
| [0002](0002-libdatachannel.md) | libdatachannel no lugar da biblioteca WebRTC do Google | Sim |
| [0003](0003-identidade-e-pareamento.md) | Identidade autoassinada e pareamento presencial, sem conta nem autoridade | Não |
| [0004](0004-cabo-em-modo-acessorio.md) | Cabo em modo acessório do Android, com TLS e multiplexação própria | Não; deixa de fora a rede por USB |
| [0005](0005-dispositivos-virtuais-no-pipewire.md) | Dispositivos virtuais no PipeWire, com v4l2loopback opcional | Não |
| [0006](0006-aaudio.md) | AAudio no Android | Sim |
| [0007](0007-superficie-minima-no-android.md) | Sem endereço próprio e sem serviço em segundo plano no Android | Não |
| [0008](0008-retorno-e-revogacao.md) | Quando uma sessão volta sozinha e o que revogar significa | Detalha o PRD |
| [0009](0009-h264-bt709.md) | H.264 Baseline e BT.709 de faixa limitada nos dois sentidos | Não |
| [0010](0010-adaptacao-a-rede.md) | Adaptação à rede com medida própria | Não |
| [0011](0011-aparelhos-antigos.md) | Uma segunda versão do aplicativo, para Android 5.1 a 10 | Acrescenta ao PRD |
| [0012](0012-escolhas-lembradas.md) | Escolhas lembradas em cada aparelho e permissão dada uma vez | Sim, a pedido de quem usa |
| [0013](0013-computador-bloqueado.md) | Computador bloqueado: a imagem fica, os sensores fazem uma pausa | Sim, a pedido de quem usa |
| [0014](0014-varios-aparelhos.md) | Vários aparelhos ao mesmo tempo, cada um com a sua sessão | Sim, a pedido de quem usa |
| [0015](0015-toque-no-kde.md) | No KDE, um canal de toque próprio no lugar da libei | Sim, só no KDE |
| [0016](0016-imagem-direto-do-pipewire.md) | A imagem da segunda tela vem direto do PipeWire | Não |
| [0017](0017-windows.md) | Windows com driver de tela de terceiros, já assinado, e as peças do próprio sistema | Sim |
| [0018](0018-macos.md) | macOS com uma tela virtual que a Apple não documenta | Acrescenta ao PRD |
| [0019](0019-iphone-e-ipad.md) | iPhone e iPad pelo Wi-Fi, com um arquivo que quem instala assina | Não; opcional no PRD |
