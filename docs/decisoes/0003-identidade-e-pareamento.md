# 0003 — Identidade autoassinada e pareamento presencial

**Contexto.** O produto funciona sem conta, sem internet e sem servidor. Ainda assim, ninguém na mesma rede pode se passar pelo PC ou pelo aparelho.

**Decisão.** Cada instalação cria uma chave P-256 e um certificado que não diz de quem é. A identidade é a impressão digital do certificado. A confiança nasce de um ato presencial: ler um QR Code que traz a impressão digital do PC, ou conferir seis dígitos iguais nos dois lados. Depois disso, o TLS 1.3 com autenticação mútua basta.

**Consequências.**

- Não há senha para vazar, nem autoridade certificadora para administrar.
- O número é calculado com compromisso prévio e com um segredo da própria conexão, então um intermediário não consegue fazer os dois números coincidirem além da sorte de 1 em 1 milhão por tentativa, com três tentativas por janela.
- Trocar de computador ou limpar os dados do aplicativo exige parear de novo.
- A chave do PC fica no cofre de senhas da sessão gráfica. Sem cofre, ela vale só até o agente fechar, e a interface avisa.
