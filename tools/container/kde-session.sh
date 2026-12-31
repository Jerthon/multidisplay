#!/bin/bash
# Sobe uma sessão KDE sem monitor físico, dentro do container, e roda nela o comando recebido.
# A autorização do portal é concedida de antemão apenas neste ambiente descartável.
export HOME=/tmp/home XDG_RUNTIME_DIR=/tmp/rt
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"
# Instalado no computador, o atalho dá nome ao programa, e o ambiente usa esse nome na tela virtual.
mkdir -p "$HOME/.local/share/applications"
sed "s|^Exec=.*|Exec=true|" /src/packaging/linux/br.multidisplay.Host.desktop \
  >"$HOME/.local/share/applications/br.multidisplay.Host.desktop"
export XDG_CURRENT_DESKTOP=KDE XDG_SESSION_TYPE=wayland KDE_FULL_SESSION=true
export LIBGL_ALWAYS_SOFTWARE=1 QT_FORCE_STDERR_LOGGING=1
export MD_COMMAND="$*"

exec dbus-run-session -- bash -c '
  pipewire >/tmp/pipewire.log 2>&1 &
  sleep 0.3
  wireplumber >/tmp/wireplumber.log 2>&1 &
  pipewire-pulse >/tmp/pulse.log 2>&1 &
  # Só o ensaio do bloqueio quer a tela de bloqueio, e ela precisa do logind antes de abrir.
  bloqueio=--no-lockscreen
  if [ -n "${MD_LOCKER:-}" ]; then
    . /src/tests/desktop/system_bus.sh
    bloqueio=
  fi
  kwin_wayland --virtual --width 1280 --height 720 $bloqueio --socket wayland-md >/tmp/desktop.log 2>&1 &
  for _ in $(seq 100); do [ -S "$XDG_RUNTIME_DIR/wayland-md" ] && break; sleep 0.1; done
  export WAYLAND_DISPLAY=wayland-md QT_QPA_PLATFORM=wayland
  export LC_ALL=C.UTF-8
  dbus-update-activation-environment --all >/dev/null 2>&1
  gdbus call --session --dest org.freedesktop.impl.portal.PermissionStore \
    --object-path /org/freedesktop/impl/portal/PermissionStore \
    --method org.freedesktop.impl.portal.PermissionStore.SetPermission \
    kde-authorized true remote-desktop br.multidisplay.Host "[\"yes\"]" >/dev/null 2>&1
  eval "$MD_COMMAND"
'
