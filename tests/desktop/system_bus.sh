# shellcheck shell=bash
# Barramento de sistema simulado, uma vez por sessão. Quem o carrega antes do ambiente, como o ensaio
# do bloqueio, dá aos dois o mesmo logind. O endereço não serve de sinal: o GNOME traz um vazio.
if [ ! -p /tmp/system.fifo ]; then
    DBUS_SYSTEM_BUS_ADDRESS=$(dbus-daemon --session --fork --print-address)
    export DBUS_SYSTEM_BUS_ADDRESS
    mkfifo /tmp/system.fifo
    python3 /src/tests/desktop/fake_system.py /tmp/system.fifo >/tmp/system.log 2>&1 &
    until grep -q pronto /tmp/system.log 2>/dev/null; do sleep 0.1; done
fi
