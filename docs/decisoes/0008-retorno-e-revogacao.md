# 0008 — Retorno automático e revogação

**Contexto.** O PRD pede que quedas se recuperem sozinhas e que uma sessão encerrada ou um par revogado não volte. As duas regras se cruzam quando o aparelho estava longe no momento da decisão.

**Decisão.**

- O aparelho só insiste sozinho se a sessão chegou a funcionar e caiu por perda de sinal. Ele marca esse pedido como **retorno**.
- O PC aceita o retorno enquanto ninguém tiver encerrado a sessão, mesmo que a tela reservada já tenha sido desfeita. Se alguém encerrou, responde que foi por escolha de uma pessoa, e o aparelho para.
- Desfazer o pareamento em um lado vale para os dois. Quem estiver longe descobre na próxima conexão e apaga o próprio registro.

**Consequências.**

- Uma queda de 20 s no Wi-Fi não exige nada da pessoa.
- Clicar em Desconectar no PC é respeitado mesmo com o aparelho fora do ar.
- Não sobra uma entrada em "Já pareados" que nunca mais funcionaria.
- Sensores e toque não voltavam em nenhum caso. A [decisão 0012](0012-escolhas-lembradas.md) mudou este ponto: eles voltam se a pessoa os deixou marcados.
- O computador bloqueado encerrava a sessão, e o aparelho não voltava. A [decisão 0013](0013-computador-bloqueado.md) mudou este ponto: a sessão atravessa o bloqueio, e o aparelho espera o computador que dorme.
