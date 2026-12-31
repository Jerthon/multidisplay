"""Ensaio de dois aparelhos com o agente entregue: a lista, os pedidos a cada um e tudo o que vale para os dois."""
import re
import signal
import subprocess
import sys
import time

import harness
from harness import Agent, Device, check, eventually, pair

BUILD = sys.argv[1]
AGENT = f"{BUILD}/host/agent/multidisplay-agent"
CONTROL = f"{BUILD}/host/agent/multidisplayctl"
MONITOR = (1280, 720)
PANEL = (1920, 1200)
BOTH = (1, 2)
CHOSEN = ("screen", "touch", "playback")


def control(*arguments):
    """A linha de comando, como a pessoa a usa."""
    return subprocess.run([CONTROL, *arguments], capture_output=True, text=True, check=False)


def log(number):
    return f"/tmp/janela-{number}.log"


def places():
    """Onde o ambiente pôs cada saída, contado do canto do monitor. Quem conta é a janela de ensaio."""
    found = {}
    for line in open(log(1)):
        if seen := re.match(r"tela (\S+) (\d+)x(\d+) em (-?\d+),(-?\d+)$", line):
            found[seen[1]] = tuple(map(int, seen.groups()[1:]))
        elif line.startswith("saiu "):
            found.pop(line.split()[1], None)
    corner = next((area[2:] for area in found.values() if area[:2] == MONITOR), (0, 0))
    return {name: (x - corner[0], y - corner[1]) for name, (_, _, x, y) in found.items()}


def stands(agent, number, where):
    """Verdadeiro quando a tela do aparelho chega ao lugar esperado."""
    there = lambda: places().get(agent.session(number)["screenOutput"]) == where
    return eventually(there, 8) or print("       ", number, "em", places(), "e não em", where)


def open_window(agent, number):
    """Uma janela de ensaio só para a tela deste aparelho."""
    output = agent.session(number)["screenOutput"]
    window = subprocess.Popen([f"{BUILD}/tests/desktop/touch_window", f"saida={output}"], stdout=open(log(number), "w"))
    carry(output)
    return window


def carry(output):
    """No GNOME, a janela nasce no monitor, e a pessoa a leva até a tela."""
    if harness.GNOME:
        subprocess.run(["/src/tests/desktop/carry_window.sh", output], check=False)


def touched(number):
    return open(log(number)).read().count("toque tipo=194")


def main():
    process = harness.start_agent(AGENT)
    agent = Agent()
    agent.call("subscribe", indicator=True)
    agent.call("set_settings", networkInterface="lo", rememberScreen=True)
    address = eventually(lambda: agent.state()["address"])
    phones = {1: Device(BUILD, "Tablet da sala"), 2: Device(BUILD, "Celular")}
    on = lambda name: all(agent.feature(name, number) == "on" for number in BOTH)
    connected = lambda: all(agent.session(number)["phase"] == "connected" for number in BOTH)
    pictured = lambda: all(phone.state()["window"] for phone in phones.values())
    chosen = lambda: connected() and all(map(on, CHOSEN))

    # ---- Dois na lista, cada um com o que é seu ----
    check("Nenhum aparelho" in control("aparelhos").stdout, "sem aparelhos, a lista explica o que fazer")
    check(all(pair(agent, phones[number], address, number) for number in BOTH), "dois aparelhos conectados")
    rows = agent.state()["devices"]
    check([(row["number"], row["name"], row["status"]) for row in rows] ==
          [(1, "Tablet da sala", "connected"), (2, "Celular", "connected")], "a lista mostra os dois, pela ordem")
    listed = control("aparelhos").stdout.splitlines()
    check(len(listed) == 2 and "Tablet da sala" in listed[0] and "conectado" in listed[1],
          "e a linha de comando também")
    names = [agent.session(number)["names"] for number in BOTH]
    check(all(names[0][key] != names[1][key] for key in names[0]), "nenhum nome se repete entre os dois")
    # Aberta antes, a janela de ensaio tiraria do sistema o teclado com que ele espera a resposta da pessoa.
    check(eventually(lambda: all(agent.session(number)["screenOutput"] for number in BOTH), 20), "cada um tem a sua tela")
    windows = [open_window(agent, number) for number in BOTH]
    check(eventually(pictured, 12), "e nela a sua janela")

    # ---- Pedidos ----
    refused = control("funcao", "feature=touch", "on=true")
    check(refused.returncode != 0 and "mais de um aparelho" in refused.stderr, "sem dizer qual, o pedido é recusado")
    check(not agent.call("disconnect", device=3)["ok"], "aparelho fora da lista recusado")
    check(control("funcao", "feature=touch", "on=true", "device=2").returncode == 0 and
          eventually(lambda: agent.feature("touch", 2) == "on"), "toque ligado só no segundo")
    check(agent.feature("touch", 1) == "off", "o primeiro continua como estava")
    phones[2].tell("toque")
    check(eventually(lambda: touched(2) == 1) and touched(1) == 0, "e o toque cai só na tela dele")
    agent.call("set_feature", device=rows[0]["key"], feature="touch", on=True)
    for number in BOTH:
        agent.call("set_feature", device=number, feature="playback", on=True)
    check(eventually(chosen), "toque e som ligados nos dois")
    for phone in phones.values():
        phone.state()
    agent.call("test_tone", device=2)
    time.sleep(1.5)
    tones = [phone.state()["tone"] for phone in phones.values()]
    check(tones[0] == 0 and 300 < tones[1] < 900, f"o teste de som toca só no aparelho pedido {tones}")

    # ---- Lugar de cada tela ----
    drawn = PANEL[0] / agent.session(1)["preferences"]["scale"]
    check(stands(agent, 1, (MONITOR[0], 0)) and stands(agent, 2, (MONITOR[0] + drawn, 0)),
          "as telas ficam lado a lado")
    check(subprocess.run([f"{BUILD}/tests/desktop/desk_probe", "2"], check=False).returncode == 0,
          "arrastar a segunda tela na janela muda só a posição dela")
    check(stands(agent, 1, (MONITOR[0], 0)), "e a primeira fica onde estava")
    first = agent.session(1)["names"]["screen"]
    control("posicao", "device=1", "side=left", "scale=1.0")
    control("posicao", "device=2", "side=above", "scale=1.0", f"neighbor={first}")
    settled = lambda: (stands(agent, 1, (-PANEL[0], 0)) and stands(agent, 2, (-PANEL[0], -PANEL[1])))
    check(settled(), "a segunda encosta em cima da primeira, a pedido")
    check(eventually(pictured, 12), "e as janelas continuam nelas")

    # ---- Sair, ficar por perto e ser chamado ----
    agent.call("disconnect", device=2)
    check(eventually(lambda: agent.session(2)["phase"] == "idle"), "o segundo é desconectado")
    shown = phones[1].state()["frames"]
    check(eventually(lambda: phones[1].state()["frames"] > shown) and agent.session(1)["phase"] == "connected",
          "e o primeiro continua recebendo imagem")
    check(not agent.call("connect", device=2)["ok"], "longe, ele não pode ser chamado")
    phones[2].tell(f"esperar {address}")
    check(eventually(lambda: agent.state()["devices"][1]["status"] == "available"), "por perto, aparece como disponível")
    check("por perto" in control("aparelhos").stdout, "também na linha de comando")
    agent.call("set_settings", networkInterface="")
    check(eventually(lambda: agent.state()["devices"][1]["status"] == "absent") and connected() is False
          and agent.session(1)["phase"] == "connected",
          "rede desligada: só quem está em sessão continua")
    agent.call("set_settings", networkInterface="lo")
    check(eventually(lambda: agent.state()["devices"][1]["status"] == "available", 15), "religada, ele volta à lista")
    check(control("conectar", "device=2").returncode == 0 and eventually(chosen, 15),
          "a pessoa o chama, e ele volta como estava")
    check(settled(), "no mesmo lugar")
    carry(agent.session(2)["screenOutput"])
    phones[2].tell("esperar")

    # ---- O que vale para os dois ----
    harness.logind("bloquear")
    check(eventually(lambda: agent.state()["locked"] and "on" not in [agent.feature("touch", n) for n in BOTH]),
          "computador bloqueado: o toque faz uma pausa nos dois")
    check(connected() and on("screen") and on("playback"), "e as telas e o som continuam")
    harness.logind("desbloquear")
    check(eventually(chosen), "desbloqueado, os dois voltam como estavam")
    harness.logind("bloquear")
    harness.logind("suspender")
    check(eventually(lambda: not agent.state()["sessions"] and not harness.second_screen()),
          "ao dormir, as duas sessões terminam")
    harness.logind("acordar")
    harness.logind("desbloquear")
    check(eventually(chosen, 20) and settled(), "ao acordar, voltam as duas, cada uma no seu lugar")
    if harness.GNOME:
        # O próprio GNOME Shell cai se o PipeWire sumir com uma tela virtual aberta, seja de quem for.
        for number in BOTH:
            agent.call("set_feature", device=number, feature="screen", on=False)
        eventually(lambda: not harness.second_screen())
    harness.restart_pipewire()
    eventually(lambda: not connected())
    check(eventually(lambda: connected() and on("playback"), 30), "serviço de som reiniciado: os dois voltam sozinhos")
    if harness.GNOME:
        for number in BOTH:
            agent.call("set_feature", device=number, feature="screen", on=True)
    # O portal do Ubuntu 26.04 costuma travar por mais de um minuto quando perde o PipeWire.
    check(eventually(chosen, 130) and settled(), "e as telas também, uma de cada vez e no lugar certo")

    # ---- Reinício ----
    process.send_signal(signal.SIGTERM)
    check(process.wait(10) == 0 and "sem esperar" not in open("/tmp/agent.log").read(), "encerramento ordenado")
    check(eventually(lambda: not harness.mentions("multidisplay", "pw-cli", "ls", "Node")
                     and not harness.second_screen()), "nenhuma tela ou dispositivo sobra")
    answered = harness.consents()
    process = harness.start_agent(AGENT)
    agent = Agent()
    agent.call("subscribe", indicator=True)
    check([row["name"] for row in agent.state()["devices"]] == ["Tablet da sala", "Celular"], "os dois são lembrados")
    eventually(lambda: agent.state()["address"])
    # Na ordem inversa: o número é de cada um, e não de quem chega primeiro.
    for phone in reversed(phones.values()):
        phone.tell(f"conectar {address}")
    check(eventually(chosen, 20), "voltam com o que tinham, sem parear de novo")
    check(settled(), "cada um no seu lugar")
    check(harness.consents() == answered, "e sem outra janela do sistema")
    check([agent.session(number)["device"]["name"] for number in BOTH] == ["Tablet da sala", "Celular"],
          "e com o mesmo número")

    # ---- Parar, esquecer e sair ----
    control("parar")
    check(eventually(lambda: "on" not in [agent.feature("touch", number) for number in BOTH]),
          "parar o compartilhamento vale para os dois")
    agent.call("forget", device=1)
    check(eventually(lambda: [row["name"] for row in agent.state()["devices"]] == ["Celular"]),
          "o esquecido sai da lista")
    shown = phones[2].state()["frames"]
    check(eventually(lambda: phones[2].state()["frames"] > shown) and agent.session(2)["phase"] == "connected",
          "e o outro continua recebendo imagem")
    check(eventually(lambda: phones[1].state()["state"]["reason"] == "revoked"), "o esquecido sabe o motivo")
    check(control("encerrar").returncode == 0 and process.wait(10) == 0, "o agente encerra com uma sessão aberta")
    check(eventually(lambda: not harness.mentions("multidisplay", "pw-cli", "ls", "Node")
                     and not harness.second_screen()), "nada sobra na área de trabalho")
    for window in windows:
        window.kill()
    for phone in phones.values():
        phone.close()
    return 1 if harness.failures else 0


sys.exit(main())
