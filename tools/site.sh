#!/bin/bash
# Monta a página do projeto em build/site, com os documentos de docs/ dentro dela, e confere o resultado.
# Um link quebrado reprova.
# Exemplo: tools/site.sh               monta como vai ao ar
#          tools/site.sh --servir      mostra em http://localhost:1313/multidisplay/ e acompanha as mudanças
# Ajuste: MD_SITE_URL, o endereço final (padrão, o do GitHub Pages do projeto).
set -euo pipefail

hugo_versao=0.173.2
hugo_soma=39c0e752107a8c38249cc44d5202c702b449a691619f977c4d011bec052c8d02
mermaid_versao=12.4.1
mermaid_soma=a5863cdcac31ecc078eb8ed29d9fad20c8a82c362c229d42c472c106c5986328

raiz=$(cd "$(dirname "$0")/.." && pwd)
cache=${MD_CACHE_DIR:-${XDG_CACHE_HOME:-$HOME/.cache}/multidisplay-dev}/site
mkdir -p "$cache"

# Baixa um pacote, confere a soma e só então o abre, em uma pasta nova.
obter() {
    local pasta=$cache/$1 soma=$2 endereco=$3 obra
    [ -d "$pasta" ] && return
    obra=$(mktemp -d "$cache/.obra-XXXXXX")
    curl --proto '=https' --tlsv1.2 -fsSL --retry 3 -o "$obra/pacote.tar.gz" "$endereco"
    if ! echo "$soma  $obra/pacote.tar.gz" | sha256sum --check --status -; then
        rm -rf "$obra"
        echo "$endereco não confere com a soma esperada" >&2
        exit 1
    fi
    mkdir "$obra/aberto"
    tar -xzf "$obra/pacote.tar.gz" -C "$obra/aberto"
    mv "$obra/aberto" "$pasta"
    rm -rf "$obra"
}
obter "hugo-$hugo_versao" "$hugo_soma" \
    "https://github.com/gohugoio/hugo/releases/download/v$hugo_versao/hugo_${hugo_versao}_linux-amd64.tar.gz"
obter "mermaid-$mermaid_versao" "$mermaid_soma" \
    "https://registry.npmjs.org/@mermaid-js/tiny/-/tiny-$mermaid_versao.tgz"

# O site só enxerga arquivos do projeto. Este é de terceiros e fica de fora do repositório.
diagramas=$raiz/build/site-terceiros/mermaid
mkdir -p "$diagramas"
cp "$cache/mermaid-$mermaid_versao/package/dist/mermaid.tiny.js" "$diagramas/"
cat "$cache/mermaid-$mermaid_versao/package/"{LICENSE,THIRD_PARTY_NOTICES} >"$diagramas/LICENSE.txt"

opcoes=(--source "$raiz/site" --cacheDir "$cache/imagens" --noBuildLock)
[ -n "${MD_SITE_URL:-}" ] && opcoes+=(--baseURL "$MD_SITE_URL")
if [ "${1:-}" = --servir ]; then
    exec "$cache/hugo-$hugo_versao/hugo" server "${opcoes[@]}" --disableFastRender --renderToMemory
fi
nice "$cache/hugo-$hugo_versao/hugo" build "${opcoes[@]}" --destination "$raiz/build/site" \
    --cleanDestinationDir --gc --minify --panicOnWarning
exec python3 "$raiz/tests/site/check_site.py" "$raiz/build/site"
