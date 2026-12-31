# 0005 — Dispositivos virtuais no PipeWire

**Contexto.** Os programas do computador precisam enxergar alto-falantes, microfone e webcam comuns. No Linux isso pode ser feito com módulos do núcleo ou com nós do PipeWire.

**Decisão.** O agente cria os três nós no PipeWire enquanto há sessão. A webcam é publicada também em um dispositivo v4l2loopback chamado `MultiDisplay Camera`, se a pessoa tiver criado um.

**Consequências.**

- Nada é instalado no núcleo nem exige senha de administrador, e os dispositivos somem junto com o agente.
- Navegadores com o portal de câmera e programas que usam PipeWire funcionam direto. Programas que só leem `/dev/video*` precisam do v4l2loopback.
- O pacote não carrega o módulo nem altera a configuração dele: outros programas podem depender do que já existe. O [guia](../guia-do-usuario.md) mostra o comando.
- Nenhum dispositivo vira o padrão do sistema por ação do MultiDisplay.
- Os nós de som não se declaram virtuais (`node.virtual`), porque há um aparelho de verdade na outra ponta. O ícone de som do KDE esconde os que se declaram, e quem usa só os encontrava nas configurações do sistema.
