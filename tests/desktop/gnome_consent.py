"""Faz o papel da pessoa nas janelas de autorização do GNOME, só na sessão isolada dos ensaios.

Liga "Permitir interação remota", sem a qual não há toque, e confirma. A opção de lembrar, quando o
programa a pede, já vem marcada. Tudo pelos atalhos de teclado da janela verdadeira do sistema.
Depende do `--unsafe-mode` do GNOME Shell, que nenhuma sessão comum usa.
"""
import json
import time

import gi

gi.require_version("Gio", "2.0")
from gi.repository import Gio, GLib

bus = Gio.bus_get_sync(Gio.BusType.SESSION)

# Um computador comum tem teclado e mouse. Sem o mouse, o GNOME entra no modo de toque e abre o teclado
# na tela, que ficaria com parte dos toques do ensaio.
DEVICES = """{
    const {KEYBOARD_DEVICE, POINTER_DEVICE} = imports.gi.Clutter.InputDeviceType;
    const seat = global.stage.context.get_backend().get_default_seat();
    globalThis.teclado = seat.create_virtual_device(KEYBOARD_DEVICE);
    globalThis.mouse = seat.create_virtual_device(POINTER_DEVICE);
    mouse.notify_relative_motion(global.get_current_time() * 1000, 1, 1);
}"""
# Os códigos são os do evdev.
PRESS = """{
    const codes = %s;
    for (const code of codes) teclado.notify_key(global.get_current_time() * 1000, code, 1);
    for (const code of codes.reverse()) teclado.notify_key(global.get_current_time() * 1000, code, 0);
}"""
# Número da janela de autorização, só quando ela já recebe o teclado.
DIALOG = """(() => {
    const dialog = global.get_window_actors().map(a => a.meta_window)
        .find(w => w.get_wm_class() === 'xdg-desktop-portal-gnome');
    if (!dialog) return 0;
    if (dialog.has_focus()) return dialog.get_id();
    dialog.activate(global.get_current_time());
    return 0;
})()"""
LEFT_ALT, LEFT_SHIFT, I, S = 56, 42, 23, 31


def evaluate(code):
    """Roda JavaScript no GNOME Shell e devolve o resultado, ou nada enquanto ele não responde."""
    try:
        text = bus.call_sync("org.gnome.Shell", "/org/gnome/Shell", "org.gnome.Shell", "Eval",
                             GLib.Variant("(s)", (code,)), None, 0, 8000, None).unpack()[1]
    except GLib.Error:
        return None
    return json.loads(text) if text else None


def press(*codes):
    evaluate(PRESS % json.dumps(codes))
    time.sleep(0.15)


while evaluate("Main.layoutManager._startingUp") is not False:
    time.sleep(0.1)
# O GNOME abre na visão geral, onde as janelas aparecem reduzidas. E um toque durante a animação de
# abertura cairia no desenho dela, e não na janela.
evaluate("Main.overview.hide()")
evaluate("imports.gi.St.Settings.get().inhibit_animations()")
# Os dois só passam a existir no primeiro uso, e as janelas perderiam as teclas que chegassem junto.
evaluate(DEVICES)
press(LEFT_SHIFT)
print("pronto", flush=True)
answered = 0
while True:
    window = evaluate(DIALOG)
    if window and window != answered:
        time.sleep(0.4)  # o foco chega um pouco antes de a janela terminar de se montar
        press(LEFT_ALT, I)
        # Antes de confirmar: quem conta as janelas olha assim que a tela abre.
        print("autorizado", flush=True)
        press(LEFT_ALT, S)
        answered = window
    time.sleep(0.1)
