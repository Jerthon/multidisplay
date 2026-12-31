"""Ensaio do bloqueio com a tela de bloqueio verdadeira do ambiente: o que o aparelho recebe e o que volta depois.

O KDE a desenha também na segunda tela. O GNOME fecha as telas compartilhadas, e o aparelho espera por ela.
"""
import subprocess
import sys
import time

import harness
from harness import Agent, Device, check, eventually, pair

BUILD = sys.argv[1]
TOUCHES = "/tmp/touches.log"
CURTAINS = 5


def screensaver(*arguments):
    """Fala com a tela de bloqueio como os atalhos e a economia de energia do ambiente falam."""
    name, path = ("org.gnome.ScreenSaver", "/org/gnome/ScreenSaver") if harness.GNOME else (
        "org.freedesktop.ScreenSaver", "/ScreenSaver")
    subprocess.run(["busctl", "--user", "call", name, path, name, *arguments], stdout=subprocess.DEVNULL, check=True)


def monitors(state):
    """Apaga ou acende os monitores do KDE, como a economia de energia."""
    subprocess.run(["kscreen-doctor", "--dpms", state], stdout=subprocess.DEVNULL, check=True)


def unlock():
    """Como o `loginctl unlock-session`: quem abre a tela é o ambiente."""
    harness.logind("pedir desbloqueio")


def close_when_locked():
    """Sem monitor de verdade, o GNOME pula o passo que fecha as telas compartilhadas. Faz com que ele o dê."""
    subprocess.run(["gdbus", "call", "--session", "--dest", "org.gnome.Shell", "--object-path", "/org/gnome/Shell",
                    "--method", "org.gnome.Shell.Eval", "global.backend.is_headless = () => false; 1"],
                   stdout=subprocess.DEVNULL, check=True)


def fingers(state):
    """Quantos dedos já encostaram na janela, ou já saíram dela."""
    return open(TOUCHES).read().count({"encostou": "toque tipo=194", "saiu": "toque tipo=196"}[state])


def gnome(signal):
    """Congela ou solta o GNOME Shell. Sem sinal, só diz se ele está de pé."""
    return subprocess.run(["pkill", signal, "-x", "gnome-shell"], check=False).returncode == 0


def touch_under_the_curtain(agent, device):
    """O GNOME ocupado recebe um toque e fecha a tela logo em seguida. Já houve pedido nosso que o derrubava aqui."""
    for _ in range(CURTAINS):
        eventually(lambda: agent.feature("touch") == device.feature("touch") == "on", 15)
        gnome("-STOP")
        device.tell("toque")
        time.sleep(0.1)
        curtain = subprocess.Popen(["busctl", "--user", "call", "org.gnome.ScreenSaver", "/org/gnome/ScreenSaver",
                                    "org.gnome.ScreenSaver", "SetActive", "b", "true"], stdout=subprocess.DEVNULL)
        time.sleep(0.1)
        gnome("-CONT")
        curtain.wait(15)
        eventually(lambda: agent.state()["locked"])
        time.sleep(0.5)
        if not gnome("-0"):
            break
        screensaver("SetActive", "b", "false")
        eventually(lambda: agent.session()["screenPhase"] == "open", 15)
        # Fechar uma tela que ainda está sendo arrumada também derruba o GNOME, mas por um defeito dele.
        time.sleep(1.5)
    check(gnome("-0"), "o GNOME continua de pé com toques no instante em que a tela apaga")
    check(agent.session()["screenPhase"] == "open", "e a segunda tela volta")


def absence(agent, device, moment, leave, come_back):
    """A pessoa sai da frente do computador por um tempo e volta, com a sessão aberta."""
    touch = lambda: (agent.feature("touch"), device.feature("touch"))
    screen = lambda: agent.session()["features"]["screen"]
    if harness.GNOME:
        gone = lambda: screen()["state"] == "off" and not harness.second_screen()
    else:
        gone = lambda: not device.state()["window"]
    leave()
    asked = time.monotonic()
    check(eventually(gone, 2, 0.005), f"{moment}: a janela some do aparelho (em {time.monotonic() - asked:.2f} s)")
    check(eventually(lambda: agent.state()["locked"]), f"{moment}: o agente percebe")
    check(eventually(lambda: touch() == ("off", "off")), f"{moment}: o toque faz uma pausa")
    seen = device.state()["windowFrames"]
    time.sleep(4)
    check(device.state()["windowFrames"] == seen, f"{moment}: nenhuma imagem da janela chega ao aparelho")
    check(agent.session()["phase"] == "connected" and agent.feature("playback") == "on",
          f"{moment}: a sessão e o som continuam")
    if harness.GNOME:
        check(screen()["wanted"] and screen()["reason"] == "locked", f"{moment}: a segunda tela espera, ainda marcada")
    else:
        check(screen()["state"] == "on", f"{moment}: a segunda tela continua")

    come_back()
    check(eventually(lambda: not agent.state()["locked"]), f"{moment}: a volta é percebida")
    check(eventually(lambda: agent.session()["screenPhase"] == "open", 15),
          f"{moment}: a segunda tela está aberta na volta")
    harness.carry_window()
    # A última imagem de antes também mostrava a janela. Só uma nova prova que ela voltou.
    check(eventually(lambda: device.state()["windowFrames"] > seen, 12), f"{moment}: a janela reaparece no aparelho")
    check(eventually(lambda: touch() == ("on", "on")), f"{moment}: o toque religa sozinho")
    landed, lifted = fingers("encostou"), fingers("saiu")
    device.tell("toque")
    check(eventually(lambda: fingers("encostou") > landed), f"{moment}: e chega à janela")
    check(eventually(lambda: fingers("saiu") > lifted), f"{moment}: o dedo não fica preso")


def main():
    harness.start_agent(f"{BUILD}/host/agent/multidisplay-agent")
    agent = Agent()
    agent.call("subscribe", indicator=True)
    agent.call("set_settings", networkInterface="lo")
    device = Device(BUILD)
    check(pair(agent, device, eventually(lambda: agent.state()["address"])), "sessão aberta")
    eventually(lambda: agent.session()["screenPhase"] == "open", 15)
    window = subprocess.Popen([f"{BUILD}/tests/desktop/touch_window"], stdout=open(TOUCHES, "w"))
    harness.carry_window()
    for feature in ("touch", "playback"):
        agent.call("set_feature", feature=feature, on=True)
    ready = lambda: agent.feature("touch") == agent.feature("playback") == "on" and device.state()["window"]
    check(eventually(ready, 12), "janela visível no aparelho, com o toque e o som ligados")

    if harness.GNOME:
        close_when_locked()
        absence(agent, device, "computador bloqueado", lambda: screensaver("Lock"), unlock)
        # Com o bloqueio automático desligado ou com prazo, o GNOME só apaga a tela, e o logind não é avisado.
        absence(agent, device, "tela apagada sem bloqueio", lambda: screensaver("SetActive", "b", "true"),
                lambda: screensaver("SetActive", "b", "false"))
        touch_under_the_curtain(agent, device)
    else:
        # O KDE dá um número novo a cada tela que se abre.
        output = eventually(lambda: agent.session()["screenOutput"], 12)
        number = harness.kde_screens(output)[0]["id"]
        absence(agent, device, "computador bloqueado", lambda: screensaver("Lock"), unlock)
        absence(agent, device, "com os monitores apagados", lambda: (screensaver("Lock"), monitors("off")),
                lambda: (monitors("on"), unlock()))
        check(harness.kde_screens(output)[0]["id"] == number, "a tela é a mesma do começo ao fim")

    agent.call("quit")
    window.kill()
    device.close()
    return 1 if harness.failures else 0


sys.exit(main())
