# Compila o programa do Windows a partir do Linux e o confere no Wine. O Qt é o do Fedora, da mesma
# versão nos dois lados: o do Linux gera o código das telas, e o do Windows vai no instalador.
FROM registry.fedoraproject.org/fedora:44

RUN dnf -y --setopt=install_weak_deps=False install \
      mingw64-gcc-c++ mingw64-winpthreads-static \
      mingw64-qt6-qtbase mingw64-qt6-qtdeclarative mingw64-qt6-qtsvg \
      qt6-qtbase-devel qt6-qtdeclarative-devel qt6-qtsvg-devel \
      cmake ninja-build ccache git patch perl-core python3 which procps-ng diffutils unzip \
      mingw64-nsis osslsigncode openssl ImageMagick \
    && dnf clean all

# Só a parte de 64 bits do Wine: os programas e o instalador não têm nada de 32.
RUN dnf -y --setopt=install_weak_deps=False install \
      wine-core.x86_64 wine-common xorg-x11-server-Xvfb google-noto-sans-fonts \
    && dnf clean all

# O que dá ao Wine uma placa de som de mentira e os codecs H.264, para os testes passarem por eles.
RUN dnf -y --setopt=install_weak_deps=False install \
      wine-pulseaudio pulseaudio pulseaudio-utils \
      gstreamer1-plugins-bad-free gstreamer1-plugin-openh264 \
    && dnf clean all

# O NSIS só começa com a parte de 32 bits dele presente, mesmo para um instalador de 64.
RUN dnf -y --setopt=install_weak_deps=False install mingw32-nsis && dnf clean all

WORKDIR /src
