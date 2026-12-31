# Compilar, testar e empacotar

Escrito para quem desenvolve. O caminho recomendado usa um container: nada é instalado na máquina e o resultado é igual em qualquer lugar. Dele saem as versões para Linux, Windows e Android. As da Apple só se compilam em um Mac.

## 1. O que é preciso

| Para | Precisa de |
| --- | --- |
| Computador com Linux ou Windows | Linux com Podman e internet na primeira vez |
| Computador com macOS | um Mac com as ferramentas do Xcode, CMake, Ninja, ccache e o Qt 6.11 de [qt.io](https://www.qt.io/download-qt-installer-oss), que serve aos dois processadores |
| Aplicativo de iPhone e iPad | um Mac com o Xcode 26 ou mais novo e o CMake |
| Aplicativo Android | também o SDK do Android com a plataforma 36, build-tools 36.0.0 e NDK 28.2.13676358 |
| Ensaio de ponta a ponta | também o emulador, a imagem `system-images;android-36;default;x86_64` e acesso a `/dev/kvm`. Para a versão antiga, a imagem `system-images;android-22;default;x86_64` |
| Ensaios com área de trabalho | no KDE, a sua sessão gráfica desbloqueada, por causa de `/dev/udmabuf`; no GNOME, nada mais |

O SDK da máquina é montado só para leitura. O `~/.gradle` da pessoa é aproveitado sem ser alterado.

## 2. Comandos do dia a dia

```bash
tools/dev.sh cmake --preset dev          # prepara (só na primeira vez)
tools/dev.sh cmake --build build/dev     # compila com AddressSanitizer e UBSan
tools/dev.sh ctest --preset dev          # testes de unidade e de integração
tools/tidy.sh                            # análise estática; leva alguns minutos
```

```bash
tools/android.sh :app:assembleDebug :app:testDebugUnitTest :app:lintDebug
```

O APK fica em `apps/android/app/build/outputs/apk/debug/app-debug.apk`, com o identificador `br.multidisplay.android.ensaio`, que convive com a versão publicada no mesmo aparelho.

Para aparelhos com Android 5.1 a 10, o mesmo comando recebe uma propriedade ([decisão 0011](decisoes/0011-aparelhos-antigos.md)). O APK sai em `apps/android/app/build/antigo/outputs/apk/debug/app-debug.apk`, em uma pasta de compilação só dele:

```bash
tools/android.sh -Pmultidisplay.antigo=true :app:assembleDebug :app:testDebugUnitTest :app:lintDebug
```

A chave que assina os pacotes de ensaio nasce na primeira compilação e fica em `~/.cache/multidisplay-dev/gradle/android`. Sem ela, o Android recusa atualizar o aplicativo já instalado: é preciso desinstalá-lo antes.

Para experimentar no computador, compile o preset `release` e abra a interface, que inicia o agente ao lado dela:

```bash
tools/dev.sh cmake --preset release
tools/dev.sh cmake --build build/release
PATH=$PWD/build/release/host/agent:$PATH build/release/host/ui/multidisplay
```

Isso exige, na máquina, as bibliotecas do Fedora 44. Em outra distribuição, use a seção 7.

## 3. Limites de recursos

Compilações e emulador rodam em um container com teto, prioridade mínima e sem *swap*. Se faltar memória, só ele é encerrado.

| Variável | Padrão | Efeito |
| --- | --- | --- |
| `MD_CPUS` | 3 (4 no emulador) | núcleos que o container pode usar |
| `MD_CORES` | os últimos | núcleos exatos, como `8-10`, no lugar de `MD_CPUS` |
| `MD_MEMORY` | 3 GB; de 3 a 4 GB no Android; 5 GB no emulador | memória máxima |
| `MD_JOBS` | uma tarefa a cada 2 GB livres, até quatro | compilações simultâneas |
| `MD_CACHE_DIR` | `~/.cache/multidisplay-dev` | ccache, Gradle, pacotes baixados e aparelho virtual |

Rode uma tarefa pesada por vez. Dois ensaios leves podem correr juntos, cada um com os seus núcleos em `MD_CORES`, se houver 3 GB livres para cada um; os que medem tempo, só sozinhos. O ensaio Android se recusa a começar com menos de 7 GB livres.

O limite de processador é por núcleos (`taskset`), não por cota (`--cpus` do Podman). Com cota, o Linux congela o container inteiro assim que ela se esgota: o som corta e as medidas de tempo passam a mostrar o container, não o programa.

## 4. Presets do CMake

| Preset | Uso |
| --- | --- |
| `dev` | desenvolvimento, com AddressSanitizer, UndefinedBehaviorSanitizer e as redes de ensaio liberadas |
| `tsan` | corridas entre threads |
| `release` | distribuição, com as proteções de binário |
| `windows` | o mesmo para o Windows, compilado no Linux com o MinGW. Use com `MD_DESKTOP=windows` |
| `macos` | o mesmo para o macOS, com os dois processadores no mesmo programa. Só em um Mac |
| `ensaio` | igual ao `release`, com as redes de ensaio liberadas; **nunca distribuir** |
| `coverage` | cobertura de testes |
| `fuzz` | entrada hostil, com Clang. Os testes de unidade e de integração também rodam nele, com os verificadores do Clang |

No preset `tsan`, `tests/tsan.supp` silencia defeitos conhecidos de bibliotecas de terceiros, cada um com o motivo. Um aviso no código do projeto é sempre falha.

O ensaio do cabo (`usb_host_tests`) liga um celular simulado a um barramento USB de mentira, feito pelo umockdev, que já vem nas imagens. Ele não precisa de aparelho nem de permissão. O CMake o deixa de fora no preset `tsan`, que não aceita o pré-carregamento do umockdev, e onde a biblioteca faltar.

Opções próprias: `MD_BUILD_HOST`, `MD_BUILD_UI`, `MD_BUILD_TESTS`, `MD_BUILD_FUZZERS`, `MD_TEST_HOOKS`, `MD_WARNINGS_AS_ERRORS` e `MD_SANITIZE`.

## 5. Ensaios

| O que | Comando |
| --- | --- |
| Computador, em uma área de trabalho isolada | `tools/desktop-suite.sh` |
| Aplicativo Android contra o agente | `tools/emulator-test.sh` |
| Aplicativo em um aparelho de verdade, pelo adb | `tools/device-test.sh <número de série>` |
| Programa do Windows, no Wine | `MD_DESKTOP=windows tools/dev.sh tests/windows/wine.sh ctest --preset windows` |
| Programa do Windows, em um Windows de verdade | `tests/packaging/lifecycle.ps1` |
| Programa do macOS | `tools/macos.sh` |
| Aplicativo de iPhone e iPad, no simulador | `tools/ios.sh testes` |
| Pacote em um sistema limpo | `tools/package-test.sh` (seção 6) |
| Entrada hostil | `MD_FUZZ_SECONDS=300 tools/fuzz.sh` |

- `desktop-suite.sh` usa o preset `dev` e roda cada ensaio em uma sessão KDE nova, sem janela. Com `MD_DESKTOP=gnome`, a sessão é GNOME, e com `MD_DESKTOP=ubuntu`, o GNOME do Ubuntu LTS. Cada uma tem a sua imagem, montada na primeira vez. A sua área de trabalho não participa: os ensaios congelam o portal e reiniciam o PipeWire, por isso se recusam a rodar fora do container. Para um ensaio só, passe o nome:

  | Nome | O que prova |
  | --- | --- |
  | `system_probe` | cofre, bloqueio de tela, suspensão, anúncio na rede e diagnóstico |
  | `devices_probe` | alto-falante, microfone e câmera virtuais usados por programas comuns |
  | `desktop_probe` | saída virtual, captura, codificação e toque |
  | `session_probe` | computador completo contra um aparelho simulado: posições, escalas, precisão do toque, som, voz, câmera, giro e ausência do aplicativo |
  | `several_probe` | dois aparelhos ao mesmo tempo: cada um com a sua imagem, o seu toque, o seu som, a sua voz e a sua câmera, inclusive quando um gira, se fecha ou cai |
  | `stall_probe` | sessão completa em um computador que engasga: cada toque chega à janela, mesmo no instante em que a imagem é pedida de novo; nenhum dedo fica preso quando a área de trabalho congela no meio do toque; e a última mudança de uma tela parada chega ao aparelho |
  | `title_probe` | só no KDE: dedos que se perdem na barra de título de uma janela, por um cancelamento, um gesto, uma mudança das telas, outro aparelho, um KWin parado ou uma queda. Os toques seguintes chegam às janelas, e o KWin continua de pé |
  | `agent_e2e.py` | agente instalado: canal local, linha de comando, pareamento, posição da tela pela linha de comando, pelo mouse na janela de verdade e pelos ajustes do sistema, escolhas lembradas com e sem janela aberta, reinício do PipeWire e do próprio agente, portal do sistema travado, revogação e conexão automática com um celular simulado no cabo. Só nos presets `dev` e `ensaio`, que aceitam a rede interna |
  | `several_e2e.py` | dois aparelhos com o agente instalado: a lista, os pedidos a cada um, uma tela encostada na outra, pela linha de comando e pelo mouse, a chamada de quem está por perto e a volta dos dois depois do bloqueio, do sono e do reinício do PipeWire. Só nos presets `dev` e `ensaio` |
  | `lock_e2e.py` | a tela de bloqueio verdadeira do ambiente, com os monitores acesos e apagados: nenhuma imagem das janelas chega ao aparelho, a sessão e o som continuam, e tudo volta no desbloqueio. No GNOME, também um toque no instante em que a tela apaga. Só nos presets `dev` e `ensaio` |
  | `ui_e2e.py` | a janela inicia o agente, não abre duas vezes, o traz de volta se ele cair e, sem bandeja, o encerra ao ser fechada |

- Quatro ensaios medem, em vez de só conferir. Rode-os no preset `release`, com a máquina livre: o ambiente desenha sem placa de vídeo e precisa de folga. Os dois primeiros pedem seis núcleos e passam os dados por uma rede simulada dentro do próprio programa (`tests/support/simulated_network.cpp`), sem privilégio e sem mexer na rede do computador. O terceiro pede doze threads.

  ```bash
  MD_CPUS=6 MD_BUILD=release MD_TIMEOUT=1200 tools/desktop-suite.sh "endurance_probe 600 video"
  MD_CPUS=6 MD_BUILD=release MD_TIMEOUT=400 tools/desktop-suite.sh "network_probe"
  MD_CPUS=12 MD_BUILD=release tools/desktop-suite.sh "several_probe 60"
  MD_BUILD=release tools/desktop-suite.sh "text_probe"
  ```

  | Nome | O que mede |
  | --- | --- |
  | `endurance_probe [segundos] [texto\|video] [largura] [altura]` | trinta conexões e depois a sessão completa na rede de referência do PRD: fluidez, atraso, toque, som e memória. `video` tem conteúdo que enche a taxa; `texto`, só um cursor em movimento. Cada pausa longa vem com a origem: o programa que desenha, a captura ou o caminho até o aparelho. A partir de 100 segundos, uma tabela por trecho põe as medidas ao lado do processador gasto por outros programas, para não culpar o MultiDisplay por uma máquina ocupada. Para as duas horas do T10, use `7200` e `MD_TIMEOUT=8000` |
  | `network_probe` | a rede cai de 50 para 8 Mb/s com 2% de perda e depois volta (T08): aviso, redução sem acumular atraso, funções que resistem e recuperação |
  | `several_probe [segundos]` | dois aparelhos em Full HD com as duas telas em movimento, e o som, a voz e a câmera dos dois em uso contínuo: quantas imagens chegam a cada um, se alguma para e a maior falha do som. Sem argumento, faz só as conferências da tabela acima |
  | `text_probe [Mb/s] [slides]` | uma tela cheia de letras de 12 e 14 pontos rola depressa, para, e troca de uma vez: em quanto tempo a imagem parada volta a ficar igual ao que foi desenhado, e se o fluxo descansa depois. Com `slides`, as páginas só trocam. Sem argumento, usa a taxa do produto na rede |

- O Ubuntu tem outras bibliotecas, então precisa de uma pasta de compilação só dele:

  ```bash
  export MD_DESKTOP=ubuntu
  tools/dev.sh cmake --preset ensaio -B build/ubuntu-ensaio
  tools/dev.sh cmake --build build/ubuntu-ensaio
  tools/dev.sh ctest --test-dir build/ubuntu-ensaio
  MD_BUILD=ubuntu-ensaio tools/desktop-suite.sh
  ```

- Um comando qualquer na mesma sessão isolada: `tools/desktop-test.sh <comando>`. `MD_DESKTOP` também vale aqui e em `emulator-test.sh`.
- No GNOME, `tests/desktop/gnome_consent.py` responde às janelas de autorização no papel da pessoa, com um teclado virtual. No KDE, a sessão de ensaio já nasce autorizada, então a janela dele só é conferida à mão.
- `emulator-test.sh` liga um Android virtual só dele a uma rede que existe apenas no container, sem saída. Precisa do preset `ensaio` compilado e do APK de depuração para `x86_64`:

  ```bash
  tools/dev.sh cmake --preset ensaio
  tools/dev.sh cmake --build build/ensaio
  tools/android.sh :app:assembleDebug -Pmultidisplay.abis=x86_64
  tools/emulator-test.sh
  ```

  As imagens de cada etapa e as gravações dos tons de teste ficam em `build/emulador`. Com `tools/emulator-test.sh sleep infinity` o ambiente continua no ar para investigar. O emulador abre com janela, em um servidor X só do container, porque a versão sem janela não tem som.

  Para a versão antiga, em um Android 5.1 virtual:

  ```bash
  tools/android.sh -Pmultidisplay.antigo=true -Pmultidisplay.abis=x86_64 \
      :app:assembleDebug :app:assembleDebugAndroidTest
  MD_ANTIGO=1 tools/emulator-test.sh
  ```

  Nesse sistema, o emulador não tem rede em ponte nem som no microfone. O adb faz o papel do cabo, e um tom sintético, o da voz. A imagem do Android pode ficar fora do SDK: aponte a pasta dela em `MD_IMAGEM`.

  O pacote que vai a público também se ensaia, com qualquer chave de assinatura ([seção 6](#android)):

  ```bash
  tools/android.sh :app:assembleRelease -Pmultidisplay.abis=x86_64
  MD_APK=outputs/apk/release/app-release.apk tools/emulator-test.sh
  ```

  O da versão antiga fica em `antigo/outputs/apk/release/app-release.apk` e passa pelo ensaio completo no Android 16. No 5.1, vai só até o pedido de pareamento, porque o cabo de ensaio pelo adb não existe nele.
- `device-test.sh` instala o pacote de ensaio em um aparelho ligado pelo adb, que faz o papel do cabo, e o remove no fim. Mede o atraso e o ritmo com a imagem em movimento, confere o toque e abre uma segunda sessão. Duas coisas ficam com quem está na frente do aparelho: comparar o número e tocar na imagem. Com `MD_CAMERA=1`, mede também as duas lentes: conta as imagens que um programa comum recebe e as descarta, sem mostrar nem guardar nenhuma. Ele se recusa a rodar em um aparelho que já tenha o aplicativo de ensaio, para não apagar os pareamentos dele. Para a versão antiga, use `MD_ANTIGO=1`:

  ```bash
  tools/dev.sh cmake --build build/ensaio
  tools/android.sh -Pmultidisplay.antigo=true :app:assembleDebug :app:assembleDebugAndroidTest
  MD_ANTIGO=1 tools/device-test.sh <número de série>
  ```

  A busca na porta USB e a troca para o modo acessório ficam de fora: elas só se provam com o pacote instalado e o cabo ligado.
- `wine.sh` prepara, no container, um Windows simulado com uma tela, uma saída de som e um cabo de áudio virtual de mentira. Um comando qualquer pode ir no lugar do `ctest`. O Wine não tem o driver da tela, a câmera do Windows 11 nem o toque sintético: esses testes são pulados ou usam uma peça simulada.
- `lifecycle.ps1` cobre o que falta ao Wine: instala, cria as telas, mede imagem, toque, som, microfone e câmera com dois aparelhos simulados, atualiza e remove. Ele aceita o driver sem perguntar e muda os ajustes de tela. Por isso só roda com `CI=1`, em um Windows descartável, como os do GitHub.
- `macos.sh` e `ios.sh` compilam, testam e geram o pacote. No Mac, os testes criam telas virtuais e mexem no mouse por alguns segundos; os que dependem das permissões de gravar a tela e de acessibilidade são pulados se o terminal não as tiver. O `ios.sh` cria um simulador só dele e o apaga no fim.
- `fuzz.sh` guarda o que aprendeu em `build/fuzz/corpus` e cada falha em `build/fuzz/falhas`. Uma falha se repete com `build/fuzz/tests/fuzz/<alvo> <arquivo>`.

## 6. Distribuição

A versão fica só no `CMakeLists.txt` da raiz, e os aplicativos a leem de lá. Suba o número a cada entrega: com o mesmo, o `dnf` responde que o pacote já está instalado, e o agente que ficou na memória não dá lugar ao novo.

### Linux

```bash
tools/dev.sh cmake --preset release
tools/dev.sh cmake --build build/release
tools/package-test.sh
```

```bash
export MD_DESKTOP=ubuntu
tools/dev.sh cmake --preset release -B build/ubuntu
tools/dev.sh cmake --build build/ubuntu
MD_BUILD=ubuntu tools/package-test.sh
```

O primeiro bloco gera o RPM do Fedora, e o segundo, o DEB do Ubuntu LTS. Precisam de internet. O pacote fica em `build/pacotes/rpm/atual` ou `build/pacotes/deb/atual`. `package-test.sh` também o confere em um sistema recém-criado: instala, abre, atualiza para uma versão seguinte e remove, sem deixar arquivos e sem perder os ajustes da pessoa.

O pacote traz o agente, a linha de comando, a interface, a regra do cabo USB, o serviço opcional do systemd e a definição do serviço para o firewalld. Nenhum script próprio roda na instalação. Descrição, contato e licença ficam em `packaging/linux/Packaging.cmake`, e `cmake/Notices.cmake` reúne as licenças das bibliotecas embutidas.

Os pacotes não têm assinatura GPG. Quem baixa confere a soma SHA-256 ou o atestado de origem, que a [publicação](#publicar-uma-versão) gera.

### Windows

```bash
export MD_DESKTOP=windows
tools/dev.sh cmake --preset windows
tools/dev.sh cmake --build build/windows
tools/package-test.sh
```

O instalador sai em `build/pacotes/exe/atual`. `package-test.sh` o confere no Wine: instala, abre a janela só com o que foi instalado, atualiza com o programa aberto e remove.

O NSIS monta o instalador (`packaging/windows/instalador.nsi`) com os programas, as bibliotecas do Qt que a janela usa, o driver da tela e as licenças. O driver vem pronto do projeto [Virtual Display Driver](https://github.com/VirtualDrivers/Virtual-Display-Driver), com a soma fixada em `cmake/Versions.cmake`: o Windows só o aceita exatamente como foi assinado ([decisão 0017](decisoes/0017-windows.md)). O instalador não tem assinatura digital.

`cmake/windows-mingw.hpp` entra em tudo o que se compila para o Windows. Ele troca a `std::shared_mutex` do MinGW, que pode encerrar o programa quando duas threads a usam pela primeira vez juntas.

### macOS

```bash
QT_ROOT_DIR=~/Qt/6.11.3/macos tools/macos.sh
```

O resultado é `build/macos/MultiDisplay-<versão>-macos.dmg`, para os processadores da Apple e da Intel, a partir do macOS 13.3. `packaging/macos/bundle.sh` põe no aplicativo o Qt e uma assinatura local, sem certificado. O Qt fica na 6.11 porque a 6.12 exige o macOS 14.4.

### iPhone e iPad

```bash
tools/ios.sh pacote
```

O resultado é `build/ios/MultiDisplay-<versão>-ios.ipa`, sem assinatura: quem o instala assina com a própria conta da Apple ([decisão 0019](decisoes/0019-iphone-e-ipad.md)). Para instalar direto pelo Xcode, gere o projeto, escolha a sua equipe e um identificador só seu, e execute no aparelho:

```bash
cmake -S apps/ios -B build/ios/xcode -G Xcode -DCMAKE_SYSTEM_NAME=iOS -DCMAKE_OSX_SYSROOT=iphoneos
open build/ios/xcode/MultiDisplayiOS.xcodeproj
```

### Android

A chave de assinatura vem só do ambiente e nunca entra no repositório:

```bash
tools/android-key.sh    # uma vez só na vida do aplicativo
export MD_ANDROID_KEYSTORE=~/multidisplay-chave/multidisplay.p12
export MD_ANDROID_KEYSTORE_PASSWORD=$(<~/multidisplay-chave/ANDROID_KEYSTORE_PASSWORD)
tools/android.sh :app:assembleRelease
tools/android.sh :app:assembleRelease -Pmultidisplay.antigo=true
```

Sem essas variáveis, o pacote sai sem assinatura e não instala. Guarde uma cópia da pasta em um cofre: o Android recusa a atualização assinada com outra chave.

**Verificação de desenvolvedor.** O Google anunciou que, em 2027, os aparelhos certificados do mundo todo passam a tratar de outro jeito o aplicativo de quem não se registrou com ele: a pessoa só o instala depois de liberar essa opção nos ajustes, com um dia de espera. O registro pede uma conta no Android Developer Console, com taxa e documentos, o identificador `br.multidisplay.android` e a impressão SHA-256 da chave, que a etapa **Confere a assinatura** da publicação mostra. As regras estão em [developer.android.com](https://developer.android.com/developer-verification).

### Publicar uma versão

1. Mude o número no `CMakeLists.txt` e escreva a seção `## X.Y.Z` em `site/content/novidades.md`. Ela também vira o texto da versão no GitHub.
2. Rode os ensaios da [seção 5](#5-ensaios) e o `tools/package-test.sh` dos três formatos.
3. Envie para `main` e espere a esteira **Testes** passar.
4. Crie e envie a etiqueta:

   ```bash
   git tag -a v1.2.3 -m "MultiDisplay 1.2.3"
   git push origin v1.2.3
   ```

A esteira **Versão** confere a etiqueta, repete os testes, compila os sete arquivos do zero, confere os pacotes em sistemas limpos, assina os aplicativos, gera as somas e o atestado de origem, publica tudo e manda montar a página de novo. Se uma etapa falhar, nada é publicado: corrija, apague a etiqueta e crie-a outra vez.

O repositório precisa de três ajustes, uma vez só:

| Onde, no GitHub | O quê |
| --- | --- |
| **Settings → Pages → Build and deployment** | em **Source**, escolher **GitHub Actions** |
| **Settings → Environments** | o ambiente `versao`, com a chave do Android, como explica o `tools/android-key.sh` ao terminar |
| **Settings → Advanced Security** | ligar **Private vulnerability reporting**, para receber falhas de segurança em particular |

## 7. Compilar sem container

As dependências estão em `tools/container/Containerfile`. Em resumo: compilador com C++20 (GCC 13 ou Clang 17, no mínimo), CMake 3.25, OpenSSL 3.2, Opus 1.4, PipeWire 1.2, libei 1.4, libusb 1.0.26, GStreamer 1.22, libsecret, libsystemd, libqrencode e Qt 6.5. Os testes usam GoogleTest e a libeis, que vem da libei.

A libdatachannel é baixada pelo CMake no *commit* fixado. Para trabalhar sem internet, aponte uma cópia local com `-DFETCHCONTENT_SOURCE_DIR_LIBDATACHANNEL=<pasta>`.

## 8. Dependências de terceiros

| Componente | Versão | Onde se fixa | Licença |
| --- | --- | --- | --- |
| libdatachannel (com libjuice, usrsctp, libsrtp, plog) | 0.25.0 | `cmake/Versions.cmake` | MPL-2.0, BSD e MIT |
| nlohmann/json | a que acompanha a anterior | idem | MIT |
| Opus | 1.6.1; a do sistema no Linux | `cmake/Versions.cmake` | BSD |
| OpenSSL | 3.5.10; a do sistema no Linux | `tools/build-openssl.sh` | Apache-2.0 |
| Virtual Display Driver, no Windows | 26.12.3 | `cmake/Versions.cmake` | MIT |
| libqrencode, no Windows e no macOS | 4.1.1; a do sistema no Linux | idem | LGPL-2.1 ou posterior, em biblioteca separada |
| libusb, no macOS | 1.0.30; a do sistema no Linux | idem | LGPL-2.1 ou posterior, em biblioteca separada |
| Qt, no Windows e no macOS | 6.11; o do sistema no Linux | a imagem do container e `testes.yml` | LGPL-3.0, em bibliotecas separadas |
| AndroidX, Compose e corrotinas do Kotlin | — | `apps/android/gradle/libs.versions.toml`, com as somas em `verification-metadata.xml` | Apache-2.0 |
| ZXing | 3.6.0 | idem | Apache-2.0 |
| Montserrat | — | `apps/android/app/src/main/res/font` | OFL-1.1 |
| Hugo, só para montar a página | 0.173.2 | `tools/site.sh`, com a soma | Apache-2.0 |
| Mermaid, só na página | 12.4.1 | idem | MIT |
| Montserrat e Atkinson Hyperlegible Next, na página | — | `site/assets/fonts` | OFL-1.1 |

A versão para aparelhos antigos usa outras versões de AndroidX, Compose e ZXing: as últimas que aceitam o Android 5.1, marcadas com `Antigo` no mesmo `libs.versions.toml`. Elas não recebem mais correções e só mudam se esse mínimo mudar.

Os textos completos acompanham:

- os aplicativos, em **Ajustes → Licenças de terceiros** (no Android, `apps/android/app/src/main/res/raw/licencas.txt`; no iPhone, o CMake os reúne);
- o programa do computador: na pasta de licenças do sistema, no Linux; em `licencas`, dentro da pasta do programa, no Windows; e dentro do aplicativo, no macOS;
- as fontes da página (`site/assets/fonts/LICENCAS.txt`).

O MultiDisplay usa a Apache-2.0. O CMake põe o `NOTICE` e o `LICENSE` da raiz no começo do texto de cada pacote; o do Android é mantido à mão.

Ao atualizar uma delas: mude o identificador ou a soma no arquivo indicado, rode os testes, os ensaios e `tools/fuzz.sh`, e revise as licenças.

O Gradle confere a soma SHA-256 de tudo o que baixa, inclusive as ferramentas de compilação, e para se algo não bater. Depois de mudar uma versão, grave as somas novas a partir de um cache vazio e revise o que mudou no arquivo:

```bash
export MD_CACHE_DIR=$PWD/build/cache-vazio GRADLE_USER_HOME=/dev/null
for antigo in false true; do
    tools/android.sh --write-verification-metadata sha256 -Pmultidisplay.antigo=$antigo \
        :app:assembleDebug :app:assembleDebugAndroidTest :app:assembleRelease \
        :app:testDebugUnitTest :app:lintDebug :app:lintRelease
done
rm -r build/cache-vazio
```

Com o cache de sempre, o Gradle deixa de anotar o que já tinha lido, e a compilação falha em uma máquina nova, como as do GitHub. As somas registradas são as do Linux. Uma compilação em outro sistema pede as ferramentas dele e precisa do mesmo comando uma vez.

## 9. Padrões do código

- Estilo em `.clang-format`: `tools/format.sh` aplica e `tools/format.sh --conferir` só aponta o que está fora dele.
- Análise em `.clang-tidy`, que explica cada regra desligada: `tools/tidy.sh` a roda sobre o preset `dev` já compilado e não aceita nenhum achado. Avisos do compilador também são erros, nos dois lados.
- Scripts passam pelo `shellcheck --severity=warning`.
- Comentários em português explicam o motivo. Identificadores em inglês.
- Toda entrada que vem de fora tem limite explícito e um alvo em `tests/fuzz`.
- Uma mudança de comportamento atualiza o documento correspondente em `docs/`.

## 10. Problemas comuns

| Mensagem | Causa e saída |
| --- | --- |
| `Sem acesso a /dev/udmabuf` | A tela está bloqueada ou outra pessoa está na frente. Desbloqueie a sessão |
| `Só há N GB livres` | Feche programas ou espere. Não aumente os tetos sem folga real |
| `Já há um ensaio com o aparelho virtual em andamento` | Um por vez. A trava some junto com o container |
| O emulador não abre | Confira `/dev/kvm` e a imagem `android-36/default/x86_64`, ou `android-22/default/x86_64` com `MD_ANTIGO=1` |
| O ensaio Android reprova com `0 Hz` | A placa de som do emulador emudece quando falta processador. O ensaio confere isso no registro do próprio Android e repete algumas vezes; se ainda assim reprovar, feche programas e rode de novo |
| `SDK do Android não encontrado` | Defina `ANDROID_HOME` |
| `Dependency verification failed` | Uma biblioteca não confere com a soma registrada. Se nenhuma versão mudou, não prossiga: descubra por quê. Se mudou, veja a [seção 8](#8-dependências-de-terceiros) |
| `INSTALL_FAILED_UPDATE_INCOMPATIBLE` | O aplicativo no aparelho foi assinado com outra chave. Desinstale-o, o que apaga os pareamentos, e instale de novo |
| Um codificador falha em uma máquina | Force outro com `MULTIDISPLAY_ENCODER=x264enc` e compare |

## 11. Página do projeto

A [página](https://jerthon.github.io/multidisplay/) mora em `site/` e mostra os documentos de `docs/` sem copiá-los: o que se corrige lá aparece nela.

```bash
tools/site.sh             # monta em build/site e confere o resultado
tools/site.sh --servir    # mostra em http://localhost:1313/multidisplay/ e acompanha as mudanças
```

O script baixa o Hugo e o Mermaid nas versões fixadas nele e confere as somas. A montagem para em um link sem destino, e `tests/site/check_site.py` reprova também um trecho que não existe, uma imagem sem descrição ou qualquer coisa carregada de fora. A página não usa cookies, medição de visitas nem recursos de terceiros.

| Onde | O quê |
| --- | --- |
| `site/content/` | lista de documentos e novidades |
| `site/layouts/home.html` | página inicial |
| `site/hugo.toml` | ordem dos documentos no menu; um documento novo precisa entrar nela |
| `site/assets/js/desk.js` | a mesa da página inicial, com as mesmas regras de `core/src/arrangement.cpp` |
| `site/assets/imagens/` | fotos do programa e a imagem que acompanha o link nas redes |

As fotos da janela saem do próprio programa. Refaça-as quando ele mudar:

```bash
tools/dev.sh env MD_UI_SHOTS=/src/site/assets/imagens QT_SCALE_FACTOR=2 QT_QPA_PLATFORM=offscreen \
    build/ensaio/tests/ui/ui_tests fotosDaPagina
```

A do painel é uma captura do aplicativo no Android virtual, com `tools/emulator-test.sh sleep infinity`. Use sempre nomes e textos inventados.

## 12. Esteiras do GitHub

| Esteira | Quando roda | O que faz |
| --- | --- | --- |
| `testes.yml` | a cada mudança em `main` ou em um ramo `ensaio/…` e em cada proposta de mudança | estilo, compilação e testes no Fedora e no Ubuntu; instalador do Windows no Wine e em dois Windows de verdade; pacotes e testes do macOS e do iPhone; testes, lint e pacote das duas versões do Android; scripts e página |
| `pagina.yml` | quando a página, os documentos ou a marca mudam, e depois de cada versão | monta e publica a página, com os arquivos da última versão |
| `versao.yml` | na etiqueta `v*` | [publica uma versão](#publicar-uma-versão) |

Elas rodam os mesmos comandos deste documento, sem os tetos da [seção 3](#3-limites-de-recursos). Os ensaios de área de trabalho e do Android virtual ficam com quem desenvolve: medem tempo e pedem `/dev/udmabuf`, `/dev/kvm` e uma máquina livre.

Os pacotes do Windows, do macOS e do iPhone saem de `testes.yml`, com nomes que começam por `pacote-`, e `versao.yml` publica os da mesma execução. Assim, o arquivo que vai ao público é o mesmo que passou nos testes.

As ações são as oficiais do GitHub e mais duas, que instalam o Qt no Mac e um cabo de áudio virtual no Windows de ensaio. Todas são fixadas pelo *commit*. Para atualizar uma, troque o *commit* e a versão no comentário ao lado. Cada tarefa recebe apenas as permissões que usa, e a publicação de uma versão não aproveita nenhum cache.
