#!/bin/bash
# Prepara, dentro do container e da área de trabalho isolada, tudo de que o ensaio precisa: uma rede
# privada que só existe aqui, DHCP, Avahi, cofre de senhas, som e o aparelho virtual.
set -u
[ -e /run/.containerenv ] || { echo "Rode com tools/emulator-test.sh, que isola a área de trabalho." >&2; exit 2; }
registros=/tmp/registros
mkdir -p "$registros"

# Barramento de sistema com um logind simulado e o Avahi verdadeiro.
DBUS_SYSTEM_BUS_ADDRESS=$(dbus-daemon --session --fork --print-address)
export DBUS_SYSTEM_BUS_ADDRESS
mkfifo /tmp/system.fifo
python3 /src/tests/desktop/fake_system.py /tmp/system.fifo sem-avahi >"$registros/system.log" 2>&1 &
echo -n ensaio | gnome-keyring-daemon --unlock --components=secrets >/dev/null 2>&1

# O Wi-Fi do aparelho virtual e o agente se encontram em uma ponte sem saída para lugar nenhum.
ip link add casa0 type bridge
ip address add 192.168.77.1/24 dev casa0
ip tuntap add mode tap tap0
ip link set tap0 master casa0 up
ip link set casa0 up
dnsmasq --conf-file=/dev/null --user=root --interface=casa0 --bind-interfaces --port=0 \
    --dhcp-range=192.168.77.10,192.168.77.50,1h --dhcp-option=3 --dhcp-option=6 \
    --dhcp-leasefile=/tmp/dhcp.leases --log-facility="$registros/dnsmasq.log"
avahi-daemon --no-drop-root --no-chroot --no-rlimits >"$registros/avahi.log" 2>&1 &

# Alto-falante e microfone do aparelho virtual, separados dos dispositivos do MultiDisplay. O segundo
# toca sem parar um tom de 1000 Hz, que faz o papel da voz. A prioridade é a de uma placa de som de
# verdade; sem ela, os dispositivos do MultiDisplay virariam o padrão desta sessão.
for nome in aparelho-voz:1000 aparelho-alto-falante:1100; do
    pw-cli create-node adapter "{ factory.name=support.null-audio-sink object.linger=true
        node.name=${nome%:*} media.class=Audio/Sink audio.position=[ FL FR ]
        priority.session=${nome#*:} priority.driver=${nome#*:} }" >/dev/null
done
# O pw-play substitui o pipewiresink, que às vezes trava ao iniciar e segura todo o PipeWire.
python3 -c '
import math, struct, sys
ciclo = struct.pack("<48h", *(round(9000 * math.sin(math.tau * n / 48)) for n in range(48)))
while True:
    sys.stdout.buffer.write(ciclo * 100)
' | pw-play --target aparelho-voz --rate 48000 --channels 1 --format s16 --raw - >"$registros/voz.log" 2>&1 &

if [ -n "${MD_ANTIGO:-}" ]; then
    aparelho=md-antigo nivel=22 memoria=1024 # a memória de um tablet da época
    # O Android 5.1 não conhece o Wi-Fi emulado e sai pela rede interna do emulador. Sem ninguém nela, a
    # ponte apareceria desligada, e o agente não a aceitaria.
    ip link add ponta0 type veth peer name ponta1
    ip link set ponta1 up
    ip link set ponta0 master casa0 up
    opcoes=()
else
    aparelho=md nivel=36 memoria=2048
    # Sem o netsim, o Wi-Fi emulado usa a ponte acima.
    opcoes=(-feature -WiFiPacketStream -wifi-tap tap0)
fi

# Tablet virtual de 1280x800. Criado à mão para não depender do avdmanager. As travas que sobram de
# um ensaio interrompido impediriam o emulador de abrir; tools/emulator-test.sh garante um por vez.
mkdir -p "/avd/$aparelho.avd"
rm -rf "/avd/$aparelho.avd"/*.lock
cat >"/avd/$aparelho.ini" <<INI
avd.ini.encoding=UTF-8
path=/avd/$aparelho.avd
target=android-$nivel
INI
cat >"/avd/$aparelho.avd/config.ini" <<INI
AvdId=$aparelho
abi.type=x86_64
disk.dataPartition.size=2G
hw.audioInput=yes
hw.audioOutput=yes
hw.camera.back=virtualscene
hw.camera.front=emulated
hw.cpu.arch=x86_64
hw.cpu.ncore=3
hw.gpu.enabled=yes
hw.gpu.mode=swangle
hw.initialOrientation=landscape
hw.keyboard=yes
hw.lcd.density=160
hw.lcd.width=1280
hw.lcd.height=800
hw.mainKeys=no
hw.ramSize=$memoria
image.sysdir.1=$MD_IMAGEM/
tag.id=default
INI
export PATH=$ANDROID_HOME/platform-tools:$PATH
# O emulador sem janela não traz suporte a servidor de som. A janela dele abre em um X à parte, que é só
# mais uma janela na tela principal da área de trabalho isolada.
Xwayland :7 -ac -geometry 1280x800 >"$registros/xwayland.log" 2>&1 &
until [ -S /tmp/.X11-unix/X7 ]; do sleep 0.1; done
# O SwiftShader puro derruba o emulador 37.3; pela ANGLE ele é estável. Uma falha do emulador não deve
# deixar despejos de memória no computador. A placa de som virtual não se recupera do primeiro atraso;
# 20 ms é a reserva com que ela mantém os dois sentidos.
(
    ulimit -c 0
    export DISPLAY=:7 QT_QPA_PLATFORM=xcb
    export PULSE_SINK=aparelho-alto-falante PULSE_SOURCE=aparelho-voz.monitor PULSE_LATENCY_MSEC=20
    exec "$ANDROID_HOME/emulator/emulator" "@$aparelho" \
        -no-boot-anim -no-snapshot -wipe-data -no-metrics -netfast -port 5554 \
        -gpu swangle "${opcoes[@]}" -audio pa -allow-host-audio \
        -camera-back virtualscene -camera-front emulated
) >"$registros/emulator.log" 2>&1 &
emulador=$!
for _ in 1 2 3 4 5; do
    sleep 1
    kill -0 "$emulador" 2>/dev/null || { echo "O emulador não abriu:"; cat "$registros/emulator.log"; exit 1; }
done

# Para investigar de fora: podman exec -it <container> bash -c '. /tmp/ambiente; bash'
export -p >/tmp/ambiente
exec "$@"
