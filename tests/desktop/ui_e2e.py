"""Ensaio da interface instalada: inicia o agente sozinha, abre uma vez só e o traz de volta."""
import os
import signal
import subprocess
import sys

import harness
from harness import GNOME, Agent, check, eventually

WINDOW = f"{sys.argv[1]}/host/ui/multidisplay"
CLOSE = """global.get_window_actors().map(a => a.meta_window)
    .filter(w => w.get_wm_class() === 'br.multidisplay.Host')
    .map(w => w.delete(global.get_current_time())).length"""


def agents():
    """Processos do agente em execução. O Linux guarda só os 15 primeiros caracteres do nome."""
    found = subprocess.run(["pgrep", "-x", "multidisplay-ag"], capture_output=True, text=True, check=False)
    return found.stdout.split()


def connected():
    """Ligação com o agente, ou nada enquanto ele ainda não abriu o canal."""
    try:
        return Agent()
    except OSError:
        return None


def close(window, agent):
    """Fecha a janela como a pessoa, pelo ambiente. O KDE não aceita esse pedido de um programa."""
    if GNOME:
        subprocess.run(["gdbus", "call", "--session", "--dest", "org.gnome.Shell", "--object-path", "/org/gnome/Shell",
                        "--method", "org.gnome.Shell.Eval", CLOSE], stdout=subprocess.DEVNULL, check=False)
        return
    window.send_signal(signal.SIGTERM)
    agent.call("quit")


def main():
    log = open("/tmp/ui.log", "w")
    window = subprocess.Popen([WINDOW], stderr=log)
    agent = eventually(connected, 15)
    check(agent, "a janela inicia o agente")
    check(agent.state()["version"] != "", "o agente responde")
    first = agents()
    check(len(first) == 1, "um só agente")
    check(subprocess.run([WINDOW], stderr=log, timeout=15, check=False).returncode == 0 and window.poll() is None,
          "abrir de novo só traz a janela existente")
    check(agents() == first, "abrir de novo não cria outro agente")

    os.kill(int(first[0]), signal.SIGKILL)
    check(eventually(lambda: len(now := agents()) == 1 and now != first, 15),
          "a janela traz de volta o agente que caiu")
    agent = eventually(connected, 15)
    check(agent.session()["phase"] == "idle", "o agente que voltou não compartilha nada")

    # Sem bandeja, como no GNOME, fechar a janela encerra tudo: não haveria indicador.
    close(window, agent)
    ended = eventually(lambda: window.poll() is not None, 10)
    expected = 0 if GNOME else -signal.SIGTERM
    check(ended and window.returncode == expected, f"a janela fecha sem falhar {window.returncode}")
    check(eventually(lambda: not agents(), 10), "encerrar não deixa processo para trás")
    log.close()
    warnings = [line for line in open("/tmp/ui.log") if "qrc:" in line]
    check(not warnings, f"nenhum aviso nas telas {warnings[:3]}")


main()
sys.exit(1 if harness.failures else 0)
