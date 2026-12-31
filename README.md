<picture>
  <source media="(prefers-color-scheme: dark)" srcset="assets/logo-fundo-escuro.svg">
  <img src="assets/logo-fundo-claro.svg" alt="MultiDisplay" height="56">
</picture>

Transforma um celular ou tablet no segundo monitor do computador, com toque, som, microfone e webcam. Para Windows, macOS e Linux, com Android, iPhone e iPad. Pelo cabo USB ou pela rede local, sem conta, sem nuvem e sem depuração.

**[Baixar e instalar](https://jerthon.github.io/multidisplay/#instalar)** &nbsp; [Guia do usuário](https://jerthon.github.io/multidisplay/docs/guia-do-usuario/) &nbsp; [Novidades](https://jerthon.github.io/multidisplay/novidades/)

![Janela do MultiDisplay no computador, com um monitor e um tablet lado a lado](site/assets/imagens/janela-clara.png)

## Situação

A 1.0 é a primeira versão pública. Aceita até quatro aparelhos ao mesmo tempo.

| Sistema | Situação |
| --- | --- |
| Fedora 44 (KDE Plasma 6 ou GNOME 50) e Ubuntu 26.04 LTS | todas as funções. Pelo cabo, usado com um tablet de verdade, com Android 5.1; faltam o microfone e um aparelho atual. Pelo Wi-Fi, só com Androids virtuais |
| Windows 10 e 11 | tela, toque, som, microfone com um cabo de áudio virtual e, no 11, câmera. Usado em um notebook de verdade, com a tela estendida e duplicada; o resto passou por testes automáticos |
| macOS 13.3 ou mais novo | tela, toque como mouse, som e microfone com o BlackHole. Só passou por testes automáticos |
| Android 5.1 ou mais novo | todas as funções, pelo cabo e pelo Wi-Fi |
| iPhone e iPad com o sistema 16.4 ou mais novo | todas as funções, pelo Wi-Fi. Só passou por testes automáticos |

O que foi medido, como e o que falta está em [homologação](docs/homologacao.md). Se usar com o seu computador ou aparelho, [conte como foi](https://github.com/Jerthon/multidisplay/issues).

## Compilar

Em um computador com Linux, só é preciso ter o Podman. Tudo roda em um container com limite de processador e memória:

```bash
tools/dev.sh cmake --preset release && tools/dev.sh cmake --build build/release
tools/dev.sh cpack --config build/release/CPackConfig.cmake -B build/pacotes
sudo dnf install ./build/pacotes/multidisplay-host-*.rpm
```

O instalador do Windows sai do mesmo lugar, sem precisar de um Windows:

```bash
export MD_DESKTOP=windows
tools/dev.sh cmake --preset windows && tools/dev.sh cmake --build build/windows
tools/dev.sh cpack --config build/windows/CPackConfig.cmake -B build/pacotes
```

Com o SDK do Android, o aplicativo:

```bash
tools/android.sh :app:assembleDebug
adb install apps/android/app/build/outputs/apk/debug/app-debug.apk
```

Em um Mac com o Xcode, `tools/macos.sh` gera o programa para macOS, e `tools/ios.sh`, o aplicativo para iPhone e iPad. O DEB, a versão para aparelhos antigos, os ensaios e a publicação estão em [compilação](docs/compilacao.md).

## Documentação

| Para | Leia |
| --- | --- |
| usar o produto | [Guia do usuário](docs/guia-do-usuario.md) |
| entender e estender o código | [Arquitetura](docs/arquitetura.md) e [decisões](docs/decisoes/README.md) |
| saber o que trafega | [Protocolo](docs/protocolo.md) |
| avaliar riscos e LGPD | [Segurança e privacidade](docs/seguranca-e-privacidade.md) |
| compilar, testar e publicar | [Compilação](docs/compilacao.md) |
| saber o que foi provado | [Homologação](docs/homologacao.md) |
| conhecer os requisitos | [PRD 2.0](docs/MultiDisplay_PRD_v2.0.md) |

## Organização

```
core/        protocolo, sessão, consentimento, filas e qualidade (C++20, sem sistema operacional)
media/       RTP, H.264 e áudio Opus
transport/   TLS 1.3, pareamento, cabo e WebRTC
device/      motor do aparelho
host/        motor do computador, agente, linha de comando e interface Qt/QML
platform/    integração com o Linux, o Windows, o macOS e o cabo USB
apps/        aplicativos para Android (Kotlin e Compose) e para iPhone e iPad (Swift)
packaging/   instaladores de cada sistema
assets/      marca
tests/       unidade, integração, entrada hostil, áreas de trabalho isoladas e aparelhos virtuais
tools/       comandos de compilação, ensaio e publicação
docs/        documentação e decisões
site/        página do projeto, que também mostra os documentos
```

## Licença

[Apache 2.0](LICENSE). As dependências têm licenças próprias, listadas em [compilação](docs/compilacao.md#8-dependências-de-terceiros).
