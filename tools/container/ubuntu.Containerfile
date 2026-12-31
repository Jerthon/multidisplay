# Compilação e ensaios no Ubuntu LTS com GNOME, o terceiro ambiente Linux que o PRD pede.
FROM docker.io/library/ubuntu:26.04
ENV DEBIAN_FRONTEND=noninteractive

# Compilação do computador e do pacote DEB.
RUN apt-get update && apt-get install -y --no-install-recommends \
      g++ cmake ninja-build ccache git ca-certificates pkg-config python3 dpkg-dev file \
      libssl-dev libopus-dev libpipewire-0.3-dev libei-dev libusb-1.0-0-dev libsystemd-dev \
      libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev libsecret-1-dev libqrencode-dev \
      nlohmann-json3-dev libgtest-dev libgmock-dev \
      qt6-base-dev qt6-declarative-dev qt6-svg-dev qt6-svg-plugins \
      qml6-module-qtquick qml6-module-qtquick-controls qml6-module-qtquick-layouts \
      qml6-module-qtquick-templates qml6-module-qtquick-window qml6-module-qtqml-workerscript \
    && rm -rf /var/lib/apt/lists/*

# Sessão gráfica isolada, com os mesmos serviços da imagem do Fedora.
RUN apt-get update && apt-get install -y --no-install-recommends \
      gnome-shell mutter xdg-desktop-portal xdg-desktop-portal-gnome xdg-desktop-portal-gtk \
      pipewire pipewire-bin pipewire-pulse wireplumber gstreamer1.0-pipewire gstreamer1.0-tools \
      gstreamer1.0-plugins-base gstreamer1.0-plugins-good gstreamer1.0-plugins-bad gstreamer1.0-plugins-ugly \
      dbus dbus-user-session gnome-keyring avahi-daemon avahi-utils v4l-utils \
      libgl1-mesa-dri libegl1 fonts-noto-core python3-gi python3-dbus gir1.2-glib-2.0 \
      iproute2 iputils-ping imagemagick procps libglib2.0-bin \
    && rm -rf /var/lib/apt/lists/*

# Celular simulado no barramento USB, para ensaiar o cabo sem hardware nem privilégios.
RUN apt-get update && apt-get install -y --no-install-recommends umockdev libumockdev-dev \
    && rm -rf /var/lib/apt/lists/*

# O lado do KWin no canal de toque, para os testes.
RUN apt-get update && apt-get install -y --no-install-recommends libeis-dev \
    && rm -rf /var/lib/apt/lists/*

WORKDIR /src
