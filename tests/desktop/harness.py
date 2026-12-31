"""Apoio aos ensaios em Python: conferências, espera e cliente do canal local do agente."""
import json
import os
import socket
import struct
import subprocess
import time

RUNTIME = os.environ["XDG_RUNTIME_DIR"] + "/multidisplay"
GNOME = os.environ.get("XDG_CURRENT_DESKTOP") == "GNOME"
# O que se veria de um aparelho desconectado, com tudo desligado.
IDLE = {"phase": "idle", "screenPhase": "closed", "screenOutput": "", "approvals": [],
        "features": {name: {"state": "off", "reason": "none", "wanted": False}
                     for name in ("screen", "touch", "playback", "microphone", "camera")}}
failures = 0

# Os ensaios derrubam o PipeWire e o portal. Fora do container, seriam os da pessoa.
if not os.path.exists("/run/.containerenv"):
    raise SystemExit("Rode com tools/desktop-suite.sh, que isola a área de trabalho.")


def check(ok, what):
    """Mostra o resultado e conta as falhas."""
    global failures
    print("[ok]   " if ok else "[FALHA]", what, flush=True)
    failures += not ok
    return ok


def eventually(ready, seconds=8.0, pause=0.05):
    """Repete a consulta até dar certo ou o prazo vencer."""
    limit = time.monotonic() + seconds
    while time.monotonic() < limit:
        if value := ready():
            return value
        time.sleep(pause)
    return ready()


def mentions(text, *command):
    """Verdadeiro quando a saída do comando contém o texto."""
    return text in subprocess.run(command, capture_output=True, text=True, check=False).stdout


def restart_pipewire():
    """Derruba o PipeWire e o religa. É mais duro que o `systemctl --user restart`, que mantém o soquete aberto."""
    services = ("pipewire", "wireplumber", "pipewire-pulse")
    for name in services:
        subprocess.run(["pkill", "-x", name], check=False)
    time.sleep(1)
    for name in services:
        subprocess.Popen([name], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        time.sleep(0.3)


def freeze_portal(frozen):
    """Congela ou solta o portal do sistema, que continua no barramento sem responder."""
    subprocess.run(["pkill", "-STOP" if frozen else "-CONT", "-f", "/xdg-desktop-portal$"], check=True)


def kill_portal():
    """Derruba o portal do sistema. O barramento o inicia de novo quando alguém precisar dele."""
    subprocess.run(["pkill", "-KILL", "-f", "/xdg-desktop-portal$"], check=True)


def second_screen():
    """Verdadeiro enquanto o ambiente listar alguma saída virtual."""
    return mentions("remote monitor", "gdctl", "show") if GNOME else mentions("xdp", "kscreen-doctor", "-j")


def kde_screens(ours):
    """Telas do KDE como os ajustes do sistema as mostram: a do aparelho, a principal e a distância entre as duas."""
    listed = subprocess.run(["kscreen-doctor", "-j"], capture_output=True, text=True, check=True).stdout
    screens = json.loads(listed)["outputs"]
    second = next(screen for screen in screens if screen["name"] == ours)
    main = next(screen for screen in screens if screen["name"] != ours)
    return second, main, (second["pos"]["x"] - main["pos"]["x"], second["pos"]["y"] - main["pos"]["y"])


def consents():
    """Janelas de autorização respondidas até agora. O KDE dos ensaios já nasce autorizado."""
    return open("/tmp/consentimento.log").read().count("autorizado") if GNOME else 0


def carry_window():
    """Leva de volta a janela de ensaio que o GNOME devolveu à tela principal. No KDE ela não sai do lugar."""
    if GNOME:
        subprocess.run(["/src/tests/desktop/carry_window.sh"], check=False)


class Agent:
    """Cliente do canal local, como a interface gráfica."""

    def __init__(self):
        self.socket = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.socket.connect(RUNTIME + "/agent.sock")
        self.socket.settimeout(10)
        self.number = 0

    def read(self):
        """Lê uma mensagem completa."""
        size = struct.unpack("<I", self.exactly(4))[0]
        return json.loads(self.exactly(size))

    def exactly(self, size):
        data = b""
        while len(data) < size:
            chunk = self.socket.recv(size - len(data))
            if not chunk:
                raise ConnectionError
            data += chunk
        return data

    def send(self, text):
        self.socket.sendall(struct.pack("<I", len(text)) + text)

    def call(self, command, **arguments):
        """Envia um pedido e espera a resposta dele, ignorando os avisos."""
        self.number += 1
        self.send(json.dumps({"id": self.number, "command": command, **arguments}).encode())
        while True:
            answer = self.read()
            if answer.get("id") == self.number:
                return answer

    def state(self):
        return self.call("state")["result"]

    def session(self, number=1):
        """A sessão do aparelho com este número. O primeiro a se conectar é o 1."""
        return next((each for each in self.state()["sessions"] if each["number"] == number), IDLE)

    def feature(self, name, number=1):
        return self.session(number)["features"][name]["state"]

    def pairing(self):
        """O pareamento em andamento, se houver."""
        return self.state()["pairing"]

    def paired(self):
        """Os aparelhos pareados, como a lista da janela os mostra."""
        return [each for each in self.state()["devices"] if each["paired"]]

    def on_cable(self):
        """O primeiro aparelho do cabo, ou nada."""
        return next((each for each in self.state()["devices"] if each["port"]), None)


class Device:
    """Aparelho simulado em outro processo."""

    def __init__(self, build, name="Tablet de ensaio"):
        self.name = name
        self.process = subprocess.Popen([f"{build}/tests/desktop/device_sim", name], stdin=subprocess.PIPE,
                                        stdout=subprocess.PIPE, text=True)

    def tell(self, line):
        self.process.stdin.write(line + "\n")
        self.process.stdin.flush()

    def state(self):
        self.tell("estado")
        return json.loads(self.process.stdout.readline())

    def feature(self, name):
        return self.state()["state"]["features"][name]["state"]

    def close(self):
        self.process.stdin.close()
        self.process.wait(10)


def pair(agent, device, address, number=1):
    """Pareia pela conferência do número, com os dois lados aceitando."""
    agent.call("open_pairing")
    device.tell(f"conectar {address}")
    eventually(lambda: agent.pairing()["asking"])
    device.tell("aceitar")
    agent.call("answer_pairing", accepted=True)
    return eventually(lambda: agent.session(number)["phase"] == "connected")


def logind(command):
    """Dá uma ordem ao logind simulado. A lista está em fake_system.py."""
    with open("/tmp/system.fifo", "w") as orders:
        orders.write(command + "\n")


def answers():
    """Verdadeiro quando há um agente atendendo. O arquivo do canal sozinho pode ser de um que saiu à força."""
    try:
        Agent().socket.close()
        return True
    except OSError:
        return False


def start_agent(*command):
    """Inicia o agente e espera o canal abrir."""
    process = subprocess.Popen([*command, "--depurar"], stderr=open("/tmp/agent.log", "a"))
    eventually(answers)
    return process
