#!/bin/bash
# Cria a chave que assina o aplicativo Android, fora do projeto, e ajuda a registrá-la no GitHub.
# Exemplo: tools/android-key.sh                    cria em ~/multidisplay-chave
#          tools/android-key.sh /outra/pasta
# É uma vez só na vida do aplicativo: o Android recusa a atualização assinada com outra chave.
set -euo pipefail

# Os dois sem atalhos: por um link simbólico, a comparação abaixo deixaria passar uma pasta do projeto.
raiz=$(realpath "$(dirname "$0")/..")
pasta=$(realpath -m "${1:-$HOME/multidisplay-chave}")
case $pasta/ in
"$raiz"/*) echo "Escolha uma pasta fora do projeto: esta chave nunca pode ser publicada." >&2 && exit 1 ;;
esac
[ ! -e "$pasta" ] || { echo "$pasta já existe. Se a chave está nela, continue com essa." >&2; exit 1; }

# A senha não aparece na tela nem na linha de comando de nenhum programa.
MD_SENHA=$(head -c 32 /dev/urandom | base64 -w 0 | tr -d '+/=')
export MD_SENHA
chave=$(MD_PODMAN_ARGS="--network none -e MD_SENHA" "$raiz/tools/dev.sh" bash -c '
    keytool -genkeypair -keystore /tmp/chave.p12 -storetype PKCS12 -storepass:env MD_SENHA \
        -alias multidisplay -keyalg RSA -keysize 4096 -validity 10950 -dname CN=MultiDisplay >&2 &&
        base64 -w 0 /tmp/chave.p12' </dev/null)

umask 077
mkdir -p "$pasta"
printf %s "$chave" | tee "$pasta/ANDROID_KEYSTORE_BASE64" | base64 -d >"$pasta/multidisplay.p12"
printf %s "$MD_SENHA" >"$pasta/ANDROID_KEYSTORE_PASSWORD"
cat <<TEXTO

A chave está em $pasta, que só a sua conta abre.
Guarde uma cópia dessa pasta em outro lugar seguro. Sem ela, ninguém mais atualiza o aplicativo.

Para o GitHub assinar cada versão, abra https://github.com/Jerthon/multidisplay/settings/environments/new
  1. Dê o nome versao e escolha Configure environment.
  2. Em Deployment branches, escolha Selected branches and tags. Em Add deployment branch or tag rule,
     marque Tag e escreva v*. Assim, só a publicação de uma versão lê a chave.
  3. Em Add environment secret, crie dois, com o nome e o conteúdo destes arquivos da pasta:
     ANDROID_KEYSTORE_BASE64 e ANDROID_KEYSTORE_PASSWORD.
TEXTO

# Marcado como sigiloso, o valor não entra no histórico da área de transferência.
if [ -t 0 ] && [[ $(wl-copy --help 2>&1) == *--sensitive* ]]; then
    for nome in ANDROID_KEYSTORE_BASE64 ANDROID_KEYSTORE_PASSWORD; do
        read -r -p $'\n'"Enter copia o valor de $nome "
        wl-copy --sensitive <"$pasta/$nome"
        echo "No passo 3, escreva o nome $nome, cole o valor com Ctrl+V e escolha Add secret."
    done
    read -r -p $'\n'"Enter limpa a área de transferência "
    wl-copy --clear
fi
