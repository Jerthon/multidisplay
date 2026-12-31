"""Ensaio da versão para aparelhos antigos em um Android 5.1 virtual, com o adb no papel do cabo.

Chamado por `MD_ANTIGO=1 tools/emulator-test.sh`. As telas ficam em build/emulador para revisão. Com o pacote que vai
a público em MD_APK, vai até o computador pedir a confirmação do pareamento.
"""
import contextlib
import glob
import math
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import threading
import time

sys.path.insert(0, "/src/tests/desktop")
import harness
from emulator_e2e import (APK, ATTEMPTS, BUILD, CALLER, PUBLIC, SHOTS, SPEAKER, Phone, all_on, answered,
                          filmed_on_computer, quadrants, recorded, show_code, walk_to_code)
from harness import Agent, check, eventually

CABLE = "/tmp/cabo"
# O papel do cabo é feito por um pacote de teste, que não encontra mais nada dentro do pacote público, já reduzido.
CABLE_PACKAGE = APK.replace("debug/app-debug.apk", "androidTest/debug/app-debug-androidTest.apk")


class OldPhone(Phone):
    def screenshot(self, name):
        """Fotografa pelo emulador: a foto do próprio Android 5.1 sai em branco com a câmera na tela."""
        folder = "/tmp/fotos"
        shutil.rmtree(folder, ignore_errors=True)
        os.makedirs(folder)
        self.run("emu", "screenrecord", "screenshot", folder)
        os.makedirs(SHOTS, exist_ok=True)
        for path in glob.glob(folder + "/*.png"):
            shutil.move(path, f"{SHOTS}/antigo-{name}.png")

    def accept_rgbx(self):
        """Faz o codificador de vídeo do Android 5.1 virtual aceitar RGBX, o formato que a câmera dele entrega.

        É um limite do codificador de ensaio do Android; os aparelhos de verdade trazem o do fabricante. Só muda a cópia
        em uso.
        """
        library = "/system/lib/libstagefright_omx.so"
        code = bytearray(self.run("exec-out", f"cat {library}"))
        # A comparação do formato recebido com o RGBA, que é 1. O RGBX é 2, com os bytes na mesma ordem.
        at = code.find(b"\x83\xff\x01\x75\x63")
        if at < 0:
            return  # já trocado, por um ensaio anterior neste mesmo aparelho
        code[at + 2] = 2
        with open("/tmp/omx.so", "wb") as file:
            file.write(code)
        copy = "/data/local/tmp/omx.so"
        self.run("push", "/tmp/omx.so", copy)
        self.shell(f"chcon u:object_r:system_file:s0 {copy}; mount -o bind {copy} {library}")
        self.shell("stop media; start media")

    def incoming_call(self):
        """O Android 5.1 não descreve o aviso que mostra por cima do aplicativo; basta dar tempo de ele aparecer."""
        time.sleep(1)
        return True

    @contextlib.contextmanager
    def speaking(self):
        """Põe um tom de 1000 Hz no lugar da placa de som, que só entrega silêncio ao microfone do Android 5.1.

        Quem usava o som perde o serviço de mídia, e o alto-falante não volta mais: é o último ensaio do aparelho.
        """
        self.shell("stop media; mv /dev/eac /dev/eac0; mknod /dev/eac p; chmod 666 /dev/eac")
        card = subprocess.Popen(["adb", "exec-in", "cat > /dev/eac"], stdin=subprocess.PIPE)
        # Blocos de 20 ms na taxa da placa, 8 kHz.
        block = struct.pack("<8h", *(round(9000 * math.sin(math.tau * n / 8)) for n in range(8))) * 20
        quiet = threading.Event()

        def talk():
            due = time.monotonic()
            while not quiet.is_set():
                card.stdin.write(block)
                card.stdin.flush()
                due += 0.02
                time.sleep(max(0, due - time.monotonic()))

        speaker = threading.Thread(target=talk)
        speaker.start()
        self.shell("start media")
        try:
            yield
        finally:
            quiet.set()
            speaker.join()
            card.kill()

    def install(self):
        packages = {self.PACKAGE: APK}
        if not PUBLIC:
            packages[self.PACKAGE + ".test"] = CABLE_PACKAGE
        for name, package in packages.items():
            self.run("uninstall", name)
            if b"Success" not in self.run("install", package):
                return False
        self.run("logcat", "-b", "all", "-c")
        self.run("forward", f"localfilesystem:{CABLE}", "localabstract:multidisplay-cabo")
        return True

    def open(self):
        """Abre o aplicativo pelo pacote de teste, que recebe as conexões do adb como se fossem o cabo."""
        if PUBLIC:
            super().open()
        else:
            self.shell(f"am instrument -e capturas sim {self.PACKAGE}.test/br.multidisplay.android.CableOverAdb")
        return self.sees("Conecte ao computador", 60)


def scan(phone, agent):
    """Código do computador lido pela câmera.

    A sessão não se abre por aqui: este emulador sai por uma rede traduzida, e o aplicativo recusa um caminho que não
    seja o da rede escolhida.
    """
    chosen = agent.call("set_settings", networkInterface="casa0", displayName="PC de ensaio")
    check(chosen["ok"], "rede privada escolhida")
    agent.call("open_pairing")
    show_code(phone, eventually(lambda: agent.pairing()["uri"]))
    phone.tap("Ler código do computador")
    check(phone.sees("Aponte para o código"), "leitor aberto")
    walk_to_code(phone)
    time.sleep(2)
    phone.screenshot("02-leitor")
    check(eventually(lambda: agent.pairing()["asking"], 45), "código lido; o computador pede a confirmação")
    agent.call("answer_pairing", accepted=False)
    check(phone.sees("O pareamento foi recusado no computador"), "a recusa no computador é explicada no aparelho")
    agent.call("close_pairing")


def pair(phone, agent):
    """Pareamento pelo cabo, com a conferência do número nos dois lados."""
    agent.call("connect")
    pairing = eventually(lambda: (p := agent.pairing())["asking"] and p, 20)
    check(pairing and phone.sees(" ".join(pairing["code"])), "pelo cabo, o mesmo número nos dois lados")
    phone.screenshot("03-conferencia")
    phone.tap("O número é igual")
    agent.call("answer_pairing", accepted=True)
    return check(eventually(lambda: agent.session()["phase"] == "connected", 20), "sessão aberta pelo cabo")


def picture_and_touch(phone, agent):
    """Imagem do computador e toque na posição certa."""
    check(eventually(lambda: agent.session()["metrics"]["screenFps"] > 0, 30), "transmissão iniciada")
    window = subprocess.Popen([f"{BUILD}/tests/desktop/touch_window"], stdout=open("/tmp/touches.log", "w"))
    check(eventually(lambda: quadrants(phone), 30, 0.5), "imagem do computador no aparelho")
    phone.screenshot("04-sessao")
    agent.call("set_feature", feature="touch", on=True)
    eventually(lambda: agent.feature("touch") == "on")
    phone.shell("input tap 300 200")
    found = eventually(lambda: re.search(r"toque tipo=194 id=\d+ x=(\d+) y=(\d+)", open("/tmp/touches.log").read()))
    at = tuple(map(int, found.groups())) if found else None
    check(at and abs(at[0] - 300) <= 2 and abs(at[1] - 200) <= 2, f"toque na posição certa {at}")
    return window


def sound(agent):
    """Som do computador no aparelho."""
    agent.call("set_feature", feature="playback", on=True)
    check(eventually(lambda: agent.feature("playback") == "on"), "som ligado")
    # A placa de som do emulador às vezes emudece quando o computador a faz esperar.
    tone = next((heard for _ in range(ATTEMPTS)
                 if (heard := recorded(SPEAKER, 4, lambda: agent.call("test_tone"),
                                       **{"stream.capture.sink": "true"})[0])), 0)
    check(640 < tone < 900, f"o tom do computador sai pelo aparelho ({tone} Hz)")


def call(phone, agent):
    """Uma ligação atendida pelo fone, com o aplicativo na frente: o microfone é dela, e o som do computador espera."""
    status = lambda: agent.session()["features"]["microphone"]
    tone = lambda: recorded(SPEAKER, 4, lambda: agent.call("test_tone"), **{"stream.capture.sink": "true"})
    agent.call("set_feature", feature="microphone", on=True)
    check(phone.tap("Permitir"), "o aparelho pergunta antes de ligar o microfone")
    check(all_on(agent, "microphone", "playback"), "microfone e som em uso quando chega uma ligação")
    check(answered(phone, lambda: phone.key("CALL")), "o telefone toca, e a ligação é atendida pelo fone")
    check(eventually(lambda: status()["reason"] == "sensor_busy", 10),
          f"a ligação leva o microfone, e o computador fica sabendo {status()}")
    _, heard = tone()
    check(agent.feature("playback") == "on" and heard < 200, f"o som do computador espera a ligação ({heard} ms)")
    phone.run("emu", "gsm", "cancel", CALLER)
    check(eventually(lambda: phone.line() == "livre", 15), "a ligação termina")
    time.sleep(3)  # daqui em diante, o telefone já se calou: o som que houver é do aplicativo
    check(any(640 < tone()[0] < 900 for _ in range(ATTEMPTS)), "o som volta sozinho")
    check(agent.feature("microphone") == "off", "o microfone espera a pessoa")
    agent.call("set_feature", feature="microphone", on=True)
    check(all_on(agent, "microphone"), "e volta quando ela o liga, sem perguntar de novo")
    agent.call("set_feature", feature="microphone", on=False)


def camera(phone, agent):
    """A câmera liga pelos dois lados, continua ligada e chega a um programa comum do computador."""
    agent.call("set_feature", feature="camera", on=True)
    check(phone.tap("Permitir"), "o aparelho pergunta antes de ligar a câmera")
    check(eventually(lambda: agent.feature("camera") == "on"), "câmera ligada pelo computador")
    time.sleep(3)
    status = agent.session()["features"]["camera"]
    check(status["state"] == "on", f"a câmera continua ligada {status}")
    check(filmed_on_computer("antigo-webcam-frontal") > 60, "imagem da câmera frontal em um programa do computador")
    for height in (1080, 720):
        agent.call("set_camera", front=False, maxHeight=height)
        time.sleep(3)
        check(filmed_on_computer(f"antigo-webcam-traseira-{height}") > 60, f"imagem da câmera traseira em {height}p")
    agent.call("set_feature", feature="camera", on=False)
    check(eventually(lambda: agent.feature("camera") == "off"), "câmera desligada pelo computador")
    phone.tap("Abrir painel")
    phone.tap("Câmera")
    check(eventually(lambda: agent.feature("camera") == "on"), "câmera ligada pelo aparelho")
    time.sleep(3)
    phone.screenshot("05-painel")
    check(agent.feature("camera") == "on", "e ela continua ligada")
    phone.tap("Parar compartilhamento")
    check(eventually(lambda: agent.feature("camera") == "off"), "parar compartilhamento a desliga")
    phone.shell("input tap 300 400")


def locking(phone, agent):
    """O computador bloqueado continua no aparelho. O que dorme encerra a sessão e, pelo cabo, ele chama de novo."""
    # Parar o compartilhamento, no ensaio anterior, também desmarcou o toque.
    agent.call("set_feature", feature="touch", on=True)
    check(all_on(agent, "touch"), "toque marcado de novo")
    harness.logind("bloquear")
    check(eventually(lambda: agent.feature("touch") == "off") and quadrants(phone),
          "computador bloqueado: a imagem fica, sem o toque")
    harness.logind("desbloquear")
    check(all_on(agent, "touch"), "desbloqueado, o toque volta sozinho")
    harness.logind("bloquear")
    harness.logind("suspender")
    check(phone.sees("O computador dormiu", 15), "ao dormir, ele encerra a sessão, e o aparelho diz por quê")
    phone.screenshot("06-computador-dormindo")
    harness.logind("acordar")
    time.sleep(2)
    check(agent.session()["phase"] == "idle", "acordado, mas bloqueado, ele ainda não chama ninguém")
    harness.logind("desbloquear")
    check(eventually(lambda: agent.session()["phase"] == "connected", 20), "desbloqueado, ele chama o aparelho sozinho")
    harness.carry_window()
    check(eventually(lambda: quadrants(phone), 30, 0.5), "a imagem volta")
    check(all_on(agent, "touch", "playback") and not agent.session()["approvals"],
          "com o toque e o som, sem perguntar de novo")

    agent.call("disconnect")
    eventually(lambda: agent.session()["phase"] == "idle")
    harness.logind("bloquear")
    eventually(lambda: agent.state()["locked"])
    agent.call("connect")
    check(phone.sees("O computador dormiu ou está bloqueado", 15),
          "ligado ao cabo com o computador bloqueado, o aparelho é recusado")
    harness.logind("desbloquear")
    check(eventually(lambda: agent.session()["phase"] == "connected", 20), "e chamado de novo no desbloqueio")
    harness.carry_window()
    check(eventually(lambda: quadrants(phone), 30, 0.5), "com a imagem")


def voice(phone, agent):
    """Uma sessão nova, com o aplicativo reaberto, volta como estava. Nela, a voz chega ao computador."""
    marked = ("touch", "camera")
    for name in marked:
        agent.call("set_feature", feature=name, on=True)
    check(all_on(agent, *marked), "toque e câmera religados pelo computador, sem perguntar de novo")
    # O alto-falante deste aparelho não volta mais, e ligado ele se misturaria à voz.
    agent.call("set_feature", feature="playback", on=False)
    eventually(lambda: agent.feature("playback") == "off")
    agent.call("disconnect")
    with phone.speaking():
        phone.open()
        agent.call("connect")
        check(eventually(lambda: agent.session()["phase"] == "connected", 20),
              "a segunda conexão abre sem parear de novo")
        check(phone.sees("A câmera está ligada", 15), "a câmera volta com ela, e o aparelho avisa")
        check(all_on(agent, *marked, "screen"), "a tela e o toque também")
        check(agent.feature("playback") == "off", "e o som, desligado antes, continua assim")
        agent.call("stop_sharing")
        agent.call("set_feature", feature="microphone", on=True)
        check(all_on(agent, "microphone"), "microfone ligado")
        time.sleep(2)
        tone, heard = recorded("multidisplay.microphone", 6)
        check(975 < tone < 1025 and heard > 5000,
              f"a voz do aparelho chega aos programas do computador ({tone} Hz, {heard} ms)")


def main():
    phone = OldPhone()
    os.environ["MD_ADB_CABLE"] = CABLE
    process = harness.start_agent(f"{BUILD}/tests/desktop/adb_agent")
    agent = Agent()
    check(phone.boot(), "aparelho virtual pronto")
    phone.accept_rgbx()
    check(phone.install(), "aplicativo instalado")
    try:
        check(phone.open(), "o aplicativo abre no Android 5.1")
        phone.screenshot("01-inicio")
        scan(phone, agent)
        if not PUBLIC:
            if not pair(phone, agent):
                return 1
            window = picture_and_touch(phone, agent)
            sound(agent)
            call(phone, agent)
            camera(phone, agent)
            locking(phone, agent)
            voice(phone, agent)
            window.kill()
        crashes = phone.crashes()
        check(crashes == [], f"nenhuma falha no aplicativo {crashes or ''}")
        process.send_signal(signal.SIGTERM)
        check(process.wait(10) == 0, "encerramento ordenado do agente")
    finally:
        if harness.failures:
            subprocess.run(["tail", "-n", "40", "/tmp/agent.log"], check=False)
            log = phone.shell("logcat -d -v time | grep -iE 'MultiDisplay|camera|codec|OMX'")
            print("\n".join(log.splitlines()[-80:]), flush=True)
    return 1 if harness.failures else 0


if __name__ == "__main__":
    sys.exit(main())
