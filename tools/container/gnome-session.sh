#!/bin/bash
# Sobe uma sessão GNOME sem monitor físico, dentro do container, e roda nela o comando recebido. Um
# ajudante responde às janelas de autorização, no papel da pessoa.
export HOME=/tmp/home XDG_RUNTIME_DIR=/tmp/rt
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
# Instalado no computador, o atalho dá nome ao programa, e o ambiente usa esse nome na tela virtual.
mkdir -p "$HOME/.local/share/applications"
sed "s|^Exec=.*|Exec=true|" /src/packaging/linux/br.multidisplay.Host.desktop \
  >"$HOME/.local/share/applications/br.multidisplay.Host.desktop"
export XDG_CURRENT_DESKTOP=GNOME XDG_SESSION_TYPE=wayland XDG_SESSION_DESKTOP=gnome
export LIBGL_ALWAYS_SOFTWARE=1 GSK_RENDERER=cairo GSETTINGS_BACKEND=memory QT_FORCE_STDERR_LOGGING=1
export MD_COMMAND="$*"

# O GNOME Shell não termina de iniciar sem um barramento de sistema, mesmo vazio. Os avisos dos
# serviços que ele chama vão para um arquivo; os do ensaio continuam na saída de erros.
exec 3>&2
exec dbus-run-session -- bash -c '
  if [ -n "${MD_LOCKER:-}" ]; then
    # A tela de bloqueio do GNOME só existe com o logind e o GDM, e o ensaio dela os simula.
    mkdir -p /run/systemd/seats
    . /src/tests/desktop/system_bus.sh
    export XDG_SESSION_ID=1
  else
    export DBUS_SYSTEM_BUS_ADDRESS=$(dbus-daemon --session --fork --print-address)
  fi
  # Antes do GNOME: o portal dele abriria um cofre trancado, que esperaria uma senha para sempre.
  echo -n ensaio | gnome-keyring-daemon --unlock --components=secrets >/dev/null
  pipewire >/tmp/pipewire.log 2>&1 &
  sleep 0.3
  wireplumber >/tmp/wireplumber.log 2>&1 &
  pipewire-pulse >/tmp/pulse.log 2>&1 &
  gnome-shell --headless --unsafe-mode --virtual-monitor 1280x720 --wayland-display wayland-md >/tmp/desktop.log 2>&1 &
  for _ in $(seq 200); do [ -S "$XDG_RUNTIME_DIR/wayland-md" ] && break; sleep 0.1; done
  export WAYLAND_DISPLAY=wayland-md QT_QPA_PLATFORM=wayland
  export LC_ALL=C.UTF-8
  dbus-update-activation-environment --all >/dev/null 2>&1
  python3 /src/tests/desktop/gnome_consent.py >/tmp/consentimento.log 2>&1 &
  for _ in $(seq 300); do grep -q pronto /tmp/consentimento.log && break; sleep 0.1; done
  eval "$MD_COMMAND" 2>&3
' 2>/tmp/servicos.log
