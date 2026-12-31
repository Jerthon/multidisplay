# 0019 — iPhone e iPad pelo Wi-Fi, assinados por quem instala

**Contexto.** O PRD trata o iPhone e o iPad como evolução opcional, primeiro por Wi-Fi. Um aplicativo só abre neles assinado por uma conta da Apple, e este projeto não tem uma conta paga de desenvolvedor.

**Decisão.** Publicar o aplicativo em um arquivo `.ipa` sem assinatura. Quem o instala o assina com a própria conta, por um programa no computador ou pelo Xcode. O motor é o mesmo do Android, em C++. A interface e os sensores são em Swift, com as telas e os textos do Android.

**Por quê.**

- É o único caminho que dispensa a conta paga e deixa cada pessoa com a própria assinatura. Uma assinatura compartilhada seria revogada, e levaria junto o aplicativo de todos.
- Um segundo motor em Swift repetiria o protocolo, o pareamento e a adaptação à rede, com outros defeitos.
- O cabo exigiria um acessório licenciado pela Apple.

**Consequências.**

- Com uma conta gratuita, a assinatura vale sete dias e precisa ser renovada.
- Os programas que fazem isso são de terceiros e pedem a conta da Apple. O [guia](../guia-do-usuario.md#instalar-no-iphone-e-no-ipad) avisa, sugere uma conta só para isso e mostra o Xcode como a saída mais segura.
- Fora da frente, o sistema suspende o aplicativo em segundos. A sessão se refaz quando ele reabre, como no Android.
- Se houver uma conta paga, o mesmo projeto do Xcode serve para o TestFlight ou para a loja.
