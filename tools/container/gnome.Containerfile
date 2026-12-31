# Sessão GNOME para os ensaios, sobre a imagem de desenvolvimento. Separada porque só quem ensaia o
# GNOME precisa dela.
FROM localhost/multidisplay-dev:44
RUN dnf -y --setopt=install_weak_deps=False install \
      gnome-shell mutter xdg-desktop-portal-gnome xdg-desktop-portal-gtk \
    && dnf clean all \
    && (setcap -r /usr/bin/gnome-shell || true)
