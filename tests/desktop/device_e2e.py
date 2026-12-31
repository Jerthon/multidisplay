"""Ensaio com um aparelho de verdade ligado só pelo adb, que faz o papel do cabo. Chamado por tools/device-test.sh."""
import os
import statistics
import subprocess
import sys
import time

import harness
from harness import Agent, check, eventually

BUILD = sys.argv[1]
SECONDS = int(os.environ["MD_SECONDS"])
CAMERA = "MD_CAMERA" in os.environ


def connect(agent):
    """Do pedido à sessão aberta. Na primeira vez, uma pessoa compara os números e confirma no aparelho."""
    agent.call("connect")
    asked = False

    def ready():
        nonlocal asked
        pairing = agent.pairing()
        if pairing["asking"] and not asked:
            asked = True
            code = pairing["code"]
            print(f"Número deste computador: {code[:3]} {code[3:]}. Confirme no aparelho só se for igual.", flush=True)
            agent.call("answer_pairing", accepted=True)
        return agent.session()["phase"] == "connected" and agent.feature("screen") == "on"

    return eventually(ready, 60, 0.2)


def measure(agent):
    """Uma medida por segundo com a imagem em movimento."""
    delays, rates = [], []
    outside = 0
    limit = time.monotonic() + SECONDS
    while time.monotonic() < limit:
        time.sleep(1)
        session = agent.session()
        outside += session["phase"] != "connected"
        delays.append(session["metrics"]["latencyMs"])
        rates.append(session["metrics"]["screenFps"])
    print(f"atraso até o painel: mediana {statistics.median(delays):.0f} ms, pior segundo {max(delays):.0f} ms; "
          f"{statistics.median(rates):.0f} quadros por segundo", flush=True)
    check(outside == 0, "nenhuma queda")
    check(min(rates[2:]) > 0, "a imagem não parou")


def filmed(seconds):
    """Imagens novas por segundo que um programa comum recebe da câmera, e quanto a luz varia dentro delas.

    Cada uma é medida na memória e descartada: o ensaio pode estar filmando uma pessoa.
    """
    size = 64 * 36
    program = subprocess.Popen(
        ["gst-launch-1.0", "-q", "pipewiresrc", "target-object=multidisplay.camera", "!",
         "video/x-raw,format=YUY2,width=1280,height=720", "!", "videoconvertscale", "!",
         "video/x-raw,format=GRAY8,width=64,height=36", "!",
         # Como uma janela de vídeo: a imagem que não vier na hora dela não conta.
         "fdsink", "sync=true", "max-lateness=20000000"], stdout=subprocess.PIPE)
    fresh, contrast, previous, limit = 0, 0, b"", 0
    while len(frame := program.stdout.read(size)) == size:
        limit = limit or time.monotonic() + seconds
        if time.monotonic() > limit:
            break
        fresh += frame != previous
        contrast = max(contrast, max(frame) - min(frame))
        previous = frame
    program.kill()
    return fresh / seconds, contrast


def camera(agent):
    """As duas lentes, com a segunda tela em uso. No fim, a câmera fica ligada."""
    agent.call("set_feature", feature="camera", on=True)
    print("Toque em Permitir no aparelho.", flush=True)
    check(eventually(lambda: agent.feature("camera") == "on", 30), "câmera ligada")
    contrasts = []
    for front, height in ((True, 720), (False, 720), (False, 1080)):
        agent.call("set_camera", front=front, maxHeight=height)
        time.sleep(3)
        rate, contrast = filmed(5)
        contrasts.append(contrast)
        lens = "frontal" if front else "traseira"
        check(rate > 10, f"lente {lens} em {height}p: {rate:.0f} imagens novas por segundo em um programa, "
                         f"{agent.session()['metrics']['cameraFps']:.0f} recebidas")
    # Com o aparelho deitado na mesa, a lente de baixo só vê o escuro.
    check(max(contrasts) > 20, f"alguma delas mostra uma cena de verdade {contrasts}")
    agent.call("set_camera", front=True, maxHeight=720)


def main():
    process = harness.start_agent(f"{BUILD}/tests/desktop/adb_agent")
    agent = Agent()
    check(connect(agent), "sessão aberta, com a segunda tela")
    window = subprocess.Popen([f"{BUILD}/tests/desktop/touch_window", "movimento", "textura"],
                              stdout=open("/tmp/touches.log", "w"))
    for feature in ("touch", "playback"):
        agent.call("set_feature", feature=feature, on=True)
        check(eventually(lambda name=feature: agent.feature(name) == "on"), f"{feature} ligado")
    measure(agent)
    print("Toque na imagem do aparelho.", flush=True)
    check(eventually(lambda: "toque" in open("/tmp/touches.log").read(), 30), "o toque chega à janela")
    if CAMERA:
        camera(agent)
        measure(agent)
        check(agent.feature("camera") == "on", "a câmera continua ligada")

    agent.call("disconnect")
    check(eventually(lambda: agent.session()["phase"] == "idle"), "sessão encerrada")
    paired = len(agent.paired())
    check(connect(agent) and paired == 1, "a segunda conexão abre sem parear de novo")
    marked = ["touch", "playback"] + ["camera"] * CAMERA
    check(eventually(lambda: all(agent.feature(name) == "on" for name in marked)),
          "e religa sem perguntar o que estava ligado")
    agent.call("forget", device=1)
    check(eventually(lambda: agent.session()["phase"] == "idle" and not agent.paired()),
          "o pareamento é desfeito")
    window.kill()
    process.terminate()
    check(process.wait(10) == 0, "encerramento ordenado")
    return harness.failures


sys.exit(main() != 0)
