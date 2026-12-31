# Uma conferência por linha, com o relato de quem falhou. Usado pelos ensaios desta pasta.
# shellcheck shell=bash
falhas=0

conferir() {
    local texto=$1 inicio=$SECONDS
    shift
    if "$@" >/tmp/saida.log 2>&1; then
        echo "[ok]    $texto ($((SECONDS - inicio)) s)"
    else
        echo "[FALHA] $texto ($((SECONDS - inicio)) s)"
        tail -n 20 /tmp/saida.log
        falhas=$((falhas + 1))
    fi
}
