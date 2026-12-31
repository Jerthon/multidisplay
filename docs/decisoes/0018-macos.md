# 0018 — macOS com tela virtual não documentada

**Contexto.** O PRD deixa o macOS como computador fora do escopo inicial, e a pessoa que usa o projeto o pediu. O macOS não oferece a um programa nenhum caminho documentado para criar um monitor. Câmera virtual e saída de som próprias pedem extensões que só uma conta paga de desenvolvedor da Apple assina.

**Decisão.** Criar a tela com `CGVirtualDisplay`, classes do CoreGraphics que a Apple não documenta, e o resto só com o que é documentado: ScreenCaptureKit para a imagem e o som, VideoToolbox para codificar e eventos de mouse para o toque. O microfone passa pelo BlackHole. A câmera do aparelho não é oferecida.

Cada tela virtual pertence a um processo só dela, o `multidisplay-display`. Mudar o modo ou o lugar de qualquer tela também é feito por ele, em um processo que só existe durante a mudança.

**Por quê.**

- Essas classes existem no macOS há anos, e o Chromium e outros programas livres dependem delas. São procuradas pelo nome em execução: se um macOS novo as mudar, o MultiDisplay abre e diz que a tela não está disponível, em vez de não abrir.
- Uma tela virtual que já trocou de tamanho só some quando o processo que a criou termina. Com um processo para cada uma, girar o aparelho não deixa restos, e um defeito ali não derruba as outras telas nem a rede.
- Um processo que muda uma tela deixa de ver o que acontece com elas depois: a leitura fica parada no que era. Medido em um macOS 26: no mesmo processo, dois de seis giros foram percebidos; com a mudança feita à parte, os seis, em três repetições.
- O macOS não tem telas de toque. Um dedo que clica e arrasta e dois que rolam a página é o que os programas de lá entendem.

**Consequências.**

- Um macOS futuro pode tirar a segunda tela até sair uma versão nova. A esteira confere a cada mudança que ela ainda aparece.
- O programa não pode ir para a loja da Apple, que recusa o que não é documentado.
- Sem certificado, o macOS bloqueia a primeira abertura e esquece as permissões a cada versão instalada.
- O programa precisa das permissões de gravar a tela e, para o toque, de acessibilidade. A captura pede só a tela que ele mesmo criou.
- O cabo funciona como no Linux, com a libusb e sem driver.
