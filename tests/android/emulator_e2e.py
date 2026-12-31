"""Ensaio de ponta a ponta: o aplicativo Android em um aparelho virtual contra o agente do computador.

Tudo passa pelos caminhos reais: QR Code lido pela câmera, busca na rede, conferência do número,
permissões do Android, imagem, toque, som, voz e câmera. As telas ficam em build/emulador para revisão.
"""
import cmath
import ctypes
import json
import math
import operator
import os
import re
import signal
import statistics
import struct
import subprocess
import sys
import time
import wave
from datetime import datetime, timedelta
from xml.etree import ElementTree

sys.path.insert(0, "/src/tests/desktop")
import harness
from harness import Agent, check, eventually

BUILD = "/src/build/" + os.environ["MD_BUILD"]
APK = "/src/apps/android/app/build/" + os.environ["MD_APK"]
# O pacote que vai a público tem outro identificador, para conviver com o de ensaio no mesmo aparelho.
PUBLIC = APK.endswith("-release.apk")
SHOTS = "/src/build/emulador"
SPEAKER = "aparelho-alto-falante"
AGENT = f"{BUILD}/host/agent/multidisplay-agent"


class Phone:
    """O aparelho virtual, operado pela tela como uma pessoa faria."""

    PACKAGE = "br.multidisplay.android" + ("" if PUBLIC else ".ensaio")

    def run(self, *arguments, **options):
        return subprocess.run(["adb", *arguments], capture_output=True, check=False, **options).stdout

    def shell(self, command):
        return self.run("shell", command).decode(errors="replace").strip()

    def started(self):
        try:
            return self.run("shell", "getprop sys.boot_completed", timeout=10).strip() == b"1"
        except subprocess.TimeoutExpired:
            # Um pedido feito enquanto o Android ainda começa pode ficar sem resposta e prender os seguintes.
            self.run("reconnect")
            return False

    def boot(self):
        """Espera o Android terminar de iniciar e o deixa pronto para o ensaio."""
        if not eventually(self.started, 240, 1):
            return False
        self.shell("settings put global window_animation_scale 0; settings put global transition_animation_scale 0")
        self.shell("svc power stayon true; wm dismiss-keyguard; wm user-rotation lock 0")
        # O aviso do sistema sobre tela cheia aparece só no primeiro uso e cobriria a imagem.
        self.shell("settings put secure immersive_mode_confirmations confirmed")
        # Com o computador ocupado, o lançador do Android virtual trava e o aviso dele cobre o aplicativo. O que
        # acontece com o nosso continua sendo conferido, no registro do sistema (`crashes`).
        self.shell("settings put global hide_error_dialogs 1")
        # As teclas são o único caminho que o Android virtual aceita para o volume de mídia.
        self.shell("for i in $(seq 20); do input keyevent KEYCODE_VOLUME_UP; done")
        return True

    def online(self):
        return eventually(lambda: "192.168.77." in self.shell("ip -4 address show wlan0"), 60, 1)

    def open(self):
        self.shell(f"am start -W -n {self.PACKAGE}/br.multidisplay.android.MainActivity")

    def nodes(self, windows=""):
        """Elementos anunciados aos leitores de tela, com texto e posição. `--windows` inclui os avisos do Android."""
        self.shell(f"rm -f /data/local/tmp/tela.xml; uiautomator dump {windows} /data/local/tmp/tela.xml")
        text = self.run("exec-out", "cat /data/local/tmp/tela.xml")
        if not text.startswith(b"<?xml"):
            return []
        found = []
        for node in ElementTree.fromstring(text).iter("node"):  # noqa: S314 — vem do aparelho virtual do ensaio
            left, top, right, bottom = map(int, re.findall(r"-?\d+", node.get("bounds")))
            labels = [node.get("text"), node.get("content-desc")]
            found.append((labels, ((left + right) // 2, (top + bottom) // 2), node))
        return found

    def find(self, label):
        """Posição do primeiro elemento cujo texto ou descrição começa com `label`."""
        return next((at for labels, at, _ in self.nodes() if any(text.startswith(label) for text in labels)), None)

    def sees(self, label, seconds=10):
        return eventually(lambda: self.find(label), seconds, 0.2)

    def tap(self, label, seconds=10):
        """Toca no elemento, como a pessoa."""
        at = self.sees(label, seconds)
        if at:
            self.shell(f"input tap {at[0]} {at[1]}")
        return bool(at)

    def write(self, text):
        """Escreve no único campo à vista, como a pessoa."""
        field = "android.widget.EditText"
        at = eventually(lambda: next((at for _, at, node in self.nodes() if node.get("class") == field), None), 10, 0.2)
        if at:
            self.shell(f"input tap {at[0]} {at[1]}")
            self.shell(f"input text {text}")
        return bool(at)

    def answer_permission(self, button):
        """Toca em um botão da janela de permissão do próprio Android."""
        button = "com.android.permissioncontroller:id/permission_" + button
        at = eventually(lambda: next((at for _, at, node in self.nodes() if node.get("resource-id") == button), None),
                        10, 0.2)
        if at:
            self.shell(f"input tap {at[0]} {at[1]}")
        return bool(at)

    def allow(self):
        """Concede a permissão enquanto o aplicativo estiver em uso."""
        return self.answer_permission("allow_foreground_only_button")

    def refuse(self):
        return self.answer_permission("deny_button")

    def key(self, name):
        self.shell(f"input keyevent KEYCODE_{name}")

    def line(self):
        """Situação do telefone: livre, tocando ou em ligação."""
        state = self.shell("dumpsys telephony.registry | grep -m 1 mCallState=").rpartition("=")[2]
        return {"0": "livre", "1": "tocando", "2": "em ligação"}.get(state)

    def incoming_call(self):
        """Posição do botão de atender, no aviso que o Android mostra por cima do aplicativo."""
        return next((at for labels, at, _ in self.nodes("--windows") if "ANSWER" in labels[0].upper()), None)

    def answer_on_screen(self):
        at = self.incoming_call()
        if at:
            self.shell(f"input tap {at[0]} {at[1]}")

    def screenshot(self, name):
        os.makedirs(SHOTS, exist_ok=True)
        with open(f"{SHOTS}/{name}.png", "wb") as file:
            file.write(self.run("exec-out", "screencap -p"))

    def pixels(self, points):
        """Cores da tela nos pontos dados, em frações da largura e da altura."""
        raw = self.run("exec-out", "screencap")
        width, height = struct.unpack("<II", raw[:8])
        start = len(raw) - width * height * 4
        colors = []
        for x, y in points:
            at = start + (int(y * height) * width + int(x * width)) * 4
            colors.append(tuple(raw[at:at + 3]))
        return colors

    def clock(self):
        return moment(self.shell("date '+%m-%d %H:%M:%S.%N'"))

    def sound_ms(self, direction, since):
        """Quanto som o próprio Android registrou até agora na entrada ("Input") ou na saída ("Output").

        O registro traz um nível a cada 50 ms, e a hora só no começo de cada linha.
        """
        until = self.clock()
        heard = 0
        for thread in re.split(r"\n(?=(?:Input|Output) thread)", self.shell("dumpsys media.audio_flinger")):
            history = thread.partition("(resolution: 50.0 ms):")[2] if thread.startswith(direction) else ""
            for start, levels in re.findall(r"(\d\d-\d\d [\d:]+\.\d+): ([-\d. \[\]]+)", history):
                for index, level in enumerate(re.findall(r"-?\d+\.\d+", levels)):
                    at = moment(start) + timedelta(milliseconds=50 * index)
                    heard += 50 * (since <= at <= until and float(level) > -40)
        return heard

    def radio_awake(self):
        """O aplicativo segura a trava que impede o rádio do Wi-Fi de cochilar."""
        return "WifiLock{MultiDisplay" in self.shell("dumpsys wifi")

    def kept_lit(self):
        """O aplicativo impede a tela do aparelho de se apagar sozinha."""
        return "SCREEN_BRIGHT_WAKE_LOCK" in self.shell("dumpsys power")

    def crashes(self):
        """Falhas do aplicativo e vezes em que ele deixou de responder, segundo o próprio Android."""
        failed = self.run("logcat", "-d", "-b", "crash").decode(errors="replace").splitlines()
        frozen = self.run("logcat", "-d", "-b", "events", "-s", "am_anr").decode(errors="replace").splitlines()
        return [line for line in failed + frozen if self.PACKAGE in line or "libmultidisplay" in line]


def moment(text):
    """Hora como o Android a escreve, sem o ano. O de 2000 aceita 29 de fevereiro."""
    return datetime.strptime("2000-" + text[:21], "%Y-%m-%d %H:%M:%S.%f")


def quadrants(phone):
    """Confere as quatro cores da janela de ensaio na tela do aparelho.

    A folga existe porque o Android virtual converte todo vídeo por BT.601, mesmo declarado BT.709.
    """
    colors = phone.pixels([(0.25, 0.3), (0.7, 0.3), (0.25, 0.7), (0.7, 0.7)])
    expected = [(200, 0, 0), (0, 200, 0), (0, 0, 200), (200, 200, 200)]
    return all(abs(a - b) < 40 for got, want in zip(colors, expected) for a, b in zip(got, want))


def dominant(samples, rate):
    """Tom do trecho audível e a duração dele em milissegundos.

    A placa de som do emulador intercala vazios de menos de 1 ms, com chiado em volta. Por isso só contam as
    trocas de sinal com força, e vale a mediana de blocos de 50 ms.
    """
    size = rate // 20
    tones = []
    for block in (samples[start:start + size] for start in range(0, len(samples) - size + 1, size)):
        floor = max(map(abs, block)) / 4
        strong = [(index, value > 0) for index, value in enumerate(block) if abs(value) > floor]
        crossings = [at for (_, before), (at, after) in zip(strong, strong[1:]) if before != after]
        if sum(map(abs, block)) > 300 * size and len(crossings) > 1:
            tones.append((len(crossings) - 1) / 2 * rate / (crossings[-1] - crossings[0]))
    return round(statistics.median(tones)) if tones else 0, 50 * len(tones)


def share(samples, rate, tone):
    """Parte do som, de 0 a 1, que é de um certo tom. Em blocos, porque as falhas do emulador quebram a onda."""
    size = rate // 20
    turn = [cmath.rect(1, -math.tau * tone * index / rate) for index in range(size)]
    blocks = (samples[start:start + size] for start in range(0, len(samples) - size + 1, size))
    of_tone = sum(abs(sum(map(operator.mul, block, turn))) ** 2 for block in blocks) * 2 / size
    return of_tone / max(1, sum(value * value for value in samples))


def recording(target, seconds, during=lambda: None, **properties):
    """O que um programa comum grava de um dispositivo do computador enquanto `during` acontece."""
    os.makedirs(SHOTS, exist_ok=True)
    path = f"{SHOTS}/{target}.wav"
    recorder = subprocess.Popen(
        ["timeout", "-s", "INT", str(seconds), "pw-record", "--target", target, "--rate", "48000", "--channels", "1",
         "--format", "s16", "-P", json.dumps(properties), path])
    during()
    recorder.wait()
    with wave.open(path, "rb") as sound_file:
        data = sound_file.readframes(sound_file.getnframes())
    return struct.unpack(f"<{len(data) // 2}h", data)


def recorded(target, seconds=2, during=lambda: None, **properties):
    """Tom dessa gravação, e a duração dele."""
    return dominant(recording(target, seconds, during, **properties), 48000)


# A placa de som do emulador emudece se o computador a fizer esperar, e só volta quando é reaberta. As duas funções
# abaixo consultam o que o próprio Android registrou, para não confundir isso com um defeito do aplicativo.
ATTEMPTS = 4


def restart(phone, agent, feature):
    """Desliga e religa uma função pelo computador, com tempo de o Android soltar a placa de som."""
    agent.call("set_feature", feature=feature, on=False)
    time.sleep(4)
    agent.call("set_feature", feature=feature, on=True)
    eventually(lambda: agent.feature(feature) == "on")


def test_tone(agent):
    """Tom que sai pelo alto-falante do aparelho virtual quando o computador toca o som de teste."""
    return recorded(SPEAKER, 4, lambda: agent.call("test_tone"), **{"stream.capture.sink": "true"})[0]


def heard_by_phone(phone, agent, listen=test_tone):
    """O que `listen` ouve no aparelho virtual. Repete se o Android tocou o som e o emulador não o entregou."""
    for attempt in range(ATTEMPTS):
        if attempt:
            restart(phone, agent, "playback")
        since = phone.clock()
        heard = listen(agent)
        if heard or not phone.sound_ms("Output", since):
            break
    return heard


def heard_from_phone(phone, agent):
    """Voz do aparelho virtual em um programa do computador: tom, duração e quanto o próprio Android captou.

    Repete se o emulador quase não entregou som ao Android.
    """
    for _ in range(ATTEMPTS):
        since = phone.clock()
        voice, heard = recorded("multidisplay.microphone", 12, lambda: restart(phone, agent, "microphone"))
        captured = phone.sound_ms("Input", since)
        if captured >= 300:
            break
    return voice, heard, captured


def filmed_on_computer(name):
    """Fotografa a webcam virtual como um programa de reunião e devolve quanto a imagem varia."""
    os.makedirs(SHOTS, exist_ok=True)
    raw = "/tmp/webcam.yuv"
    program = subprocess.run(["timeout", "15", "gst-launch-1.0", "-q", "pipewiresrc",
                              "target-object=multidisplay.camera", "num-buffers=15", "!",
                              "video/x-raw,format=YUY2,width=1280,height=720", "!", "filesink", "location=" + raw],
                             check=False, stderr=subprocess.PIPE, text=True)
    frame = 1280 * 720 * 2
    with open(raw, "rb") as file:
        data = file.read()[-frame:]
    if len(data) < frame:
        print(f"        sem imagem, saída {program.returncode}: {program.stderr[-600:]}", flush=True)
        return 0
    with open("/tmp/webcam.uyvy", "wb") as file:
        file.write(b"".join(bytes((data[i + 1], data[i], data[i + 3], data[i + 2])) for i in range(0, frame, 4)))
    subprocess.run(["magick", "-size", "1280x720", "-depth", "8", "UYVY:/tmp/webcam.uyvy", f"{SHOTS}/{name}.png"],
                   check=False)
    brightness = data[::2 * 97]
    return max(brightness) - min(brightness)


def show_code(phone, text):
    """Pendura o QR Code na parede da cena que a câmera traseira do aparelho virtual filma."""

    class Code(ctypes.Structure):
        _fields_ = [("version", ctypes.c_int), ("width", ctypes.c_int), ("data", ctypes.POINTER(ctypes.c_ubyte))]

    library = ctypes.CDLL("libqrencode.so.4")
    library.QRcode_encodeString.restype = ctypes.POINTER(Code)
    # Versão automática, correção de erros média e texto em bytes.
    code = library.QRcode_encodeString(text.encode(), 0, 1, 2, 1).contents
    # Com esta margem o código cabe inteiro na imagem de onde a câmera virtual termina o passeio.
    margin = code.width // 3
    side = code.width + 2 * margin
    dots = bytearray(b"\xff" * side * side)
    for index in range(code.width ** 2):
        if code.data[index] & 1:
            dots[(index // code.width + margin) * side + index % code.width + margin] = 0
    # O emulador ignora uma imagem com o mesmo nome da anterior.
    path = f"/tmp/codigo-{time.time_ns()}.png"
    subprocess.run(["magick", "-size", f"{side}x{side}", "-depth", "8", "gray:-", "-scale", "1600%", "PNG24:" + path],
                   input=bytes(dots), check=True)
    phone.run("emu", "virtualscene-image", "wall", path)


def walk_to_code(phone):
    """Leva a câmera traseira do aparelho virtual até diante do cartaz, onde ela fica."""
    phone.run("emu", "automation", "play", os.environ["ANDROID_HOME"] + "/emulator/resources/macros/Walk_to_image_room")


def scan(phone, agent):
    """Pareamento pelo QR Code, lido pela câmera de verdade, que não pode ser usado de novo."""
    phone.open()
    check(phone.sees("Conecte ao computador", 30), "tela inicial")
    phone.screenshot("01-inicio")
    agent.call("open_pairing")
    show_code(phone, eventually(lambda: agent.pairing()["uri"]))
    phone.tap("Ler código do computador")
    check(phone.refuse(), "o Android pede a permissão da câmera")
    check(phone.sees("O MultiDisplay precisa da câmera"), "sem a permissão, o leitor explica o que fazer")
    phone.tap("Abrir ajustes do Android")
    phone.shell(f"pm grant {phone.PACKAGE} android.permission.CAMERA")
    phone.key("BACK")
    check(phone.sees("No computador, escolha"), "a câmera liberada nos ajustes já abre o leitor")
    time.sleep(1)
    phone.screenshot("02-leitor")
    walk_to_code(phone)
    check(eventually(lambda: agent.pairing()["asking"], 45), "código lido; o computador pede a confirmação")
    agent.call("answer_pairing", accepted=True)
    check(eventually(lambda: agent.session()["phase"] == "connected", 15), "sessão aberta pelo código")
    check(eventually(phone.radio_awake), "o rádio do Wi-Fi fica acordado durante a sessão")
    agent.call("forget", device=1)
    check(phone.sees("O vínculo com este computador foi removido"), "revogação encerra a sessão e explica o motivo")
    phone.screenshot("03-revogado")
    check(eventually(lambda: not phone.radio_awake()), "sem sessão, o rádio volta a poupar bateria")
    check(not phone.find("Já pareados"), "o vínculo também sai da lista do aparelho")
    phone.tap("Ler código do computador")
    check(phone.sees("O computador não reconhece este aparelho", 45), "o mesmo código não vale duas vezes")
    agent.call("open_pairing")
    show_code(phone, eventually(lambda: agent.pairing()["uri"]))
    for _ in range(3):
        # O emulador demora a trocar o cartaz, e o leitor pode ver ainda o código antigo.
        phone.tap("Ler código do computador", 2)
        if eventually(lambda: agent.pairing()["asking"], 15):
            break
    agent.call("answer_pairing", accepted=False)
    check(phone.sees("O pareamento foi recusado no computador"), "a recusa no computador é explicada no aparelho")
    check(agent.pairing()["open"], "e o computador continua à espera do aparelho certo")
    agent.call("close_pairing")
    phone.tap("Digitar endereço")
    phone.write("192.168.77.99")
    phone.tap("Conectar")
    check(phone.sees("O computador não foi encontrado", 15), "sem alcançar o computador, o aplicativo diz o que fazer")
    phone.screenshot("04-fora-do-alcance")


def pair(phone, agent):
    """Pareamento por busca na rede e conferência do número."""
    check(eventually(lambda: not phone.find("PC de ensaio"), 20, 1),
          "sem pareamento aberto, o computador não se anuncia")
    agent.call("open_pairing")
    check(phone.sees("PC de ensaio", 20), "computador aparece na lista")
    phone.screenshot("05-computador-na-rede")
    phone.tap("Conectar")
    pairing = eventually(lambda: (p := agent.pairing())["asking"] and p, 15)
    check(pairing, "computador recebe o pedido")
    check(phone.sees(" ".join(pairing["code"])), "o mesmo número nos dois lados")
    phone.screenshot("06-conferencia")
    phone.tap("O número é igual")
    check(phone.sees("Confirme no computador"), "o aparelho espera a confirmação do computador")
    phone.screenshot("07-aguardando-computador")
    agent.call("answer_pairing", accepted=True)
    check(eventually(lambda: agent.session()["phase"] == "connected", 15), "sessão aberta")


def picture_and_touch(phone, agent):
    """Imagem, toque na posição certa e painel que não vaza toques para o computador."""
    check(eventually(lambda: agent.session()["screenPhase"] == "open", 20), "segunda tela criada")
    # A janela só entra depois que o computador ajustou a tela nova ao tamanho do aparelho.
    check(eventually(lambda: agent.session()["metrics"]["screenFps"] > 0, 20), "transmissão iniciada")
    window = subprocess.Popen([f"{BUILD}/tests/desktop/touch_window"], stdout=open("/tmp/touches.log", "w"))
    check(eventually(lambda: quadrants(phone), 20, 0.5), "imagem do computador no aparelho")
    phone.screenshot("08-sessao")
    touches = lambda: open("/tmp/touches.log").read()
    phone.shell("input tap 300 200")
    time.sleep(1)
    check("toque" not in touches(), "sem autorização, o toque não chega ao computador")
    phone.tap("Abrir painel")
    phone.tap("Toque")
    check(eventually(lambda: "touch" in agent.session()["approvals"]), "o toque pedido no aparelho espera o computador")
    agent.call("answer_approval", feature="touch", approved=True)
    check(eventually(lambda: agent.feature("touch") == "on"), "e liga com a permissão dele")
    phone.shell("input tap 300 400")
    eventually(lambda: not phone.find("Parar compartilhamento"))
    phone.shell("input tap 300 200")
    found = eventually(lambda: re.search(r"toque tipo=194 id=\d+ x=(\d+) y=(\d+)", touches()))
    at = tuple(map(int, found.groups())) if found else None
    check(at and abs(at[0] - 300) <= 2 and abs(at[1] - 200) <= 2, f"toque na posição certa {at}")
    phone.shell("input swipe 200 600 700 500 300")
    check(eventually(lambda: touches().count("tipo=195") > 5), "arrastar chega como movimento contínuo")
    phone.tap("Abrir painel")
    check(phone.sees("Parar compartilhamento"), "painel aberto")
    phone.screenshot("09-painel")
    before = touches()
    phone.shell("input tap 300 400")
    time.sleep(1)
    check(touches() == before and not phone.find("Parar compartilhamento"), "tocar fora só fecha o painel")
    return window


def sound(phone, agent):
    """Som do computador no aparelho e voz do aparelho no computador, com a permissão do Android."""
    phone.tap("Abrir painel")
    phone.tap("Som do PC")
    check(eventually(lambda: agent.feature("playback") == "on"), "som ligado pelo aparelho")
    phone.shell("input tap 300 400")
    tone = heard_by_phone(phone, agent)
    check(640 < tone < 900, f"o tom do computador sai pelo aparelho ({tone} Hz)")

    phone.tap("Abrir painel")
    phone.sees("Parar compartilhamento")
    agent.call("set_feature", feature="microphone", on=True)
    check(phone.sees("PC de ensaio quer usar o microfone"), "o aparelho pergunta antes de ligar o microfone")
    phone.screenshot("10-pedido-microfone")
    check(agent.feature("microphone") == "requested", "nada é captado antes da resposta")
    phone.tap("Permitir")
    check(phone.allow(), "o pedido é respondido por cima do painel, e o Android pede a permissão do microfone")
    check(eventually(lambda: agent.feature("microphone") == "on"), "microfone ligado")
    phone.shell("input tap 300 400")
    voice, heard, captured = heard_from_phone(phone, agent)
    # A correção dos relógios muda a altura do som em até 2%.
    check(975 < voice < 1025 and heard > 0.8 * captured,
          f"a voz do aparelho chega aos programas do computador ({voice} Hz, {heard} de {captured} ms captados)")
    tone = heard_by_phone(phone, agent)
    check(640 < tone < 900, f"o som continua no aparelho enquanto a voz é captada ({tone} Hz)")
    check(eventually(lambda: not phone.find("O microfone está ligado"), 12), "o aviso de que ele religou some sozinho")


def camera(phone, agent):
    """Webcam ligada pelo aparelho e vista por um programa comum do computador."""
    phone.tap("Abrir painel")
    phone.tap("Câmera")
    check(eventually(lambda: agent.feature("camera") == "on", 15), "câmera ligada pelo aparelho")
    time.sleep(2)
    phone.screenshot("11-painel-sensores")
    phone.shell("input tap 300 400")
    check(filmed_on_computer("webcam-frontal") > 60, "imagem da câmera frontal em um programa do computador")
    agent.call("set_camera", front=False, maxHeight=720)
    time.sleep(3)
    check(filmed_on_computer("webcam-traseira") > 60, "imagem da câmera traseira")


SENSORS = ("touch", "microphone", "camera")


def all_on(agent, *features):
    """Espera as funções ligarem. Se alguma não ligar, mostra a situação delas."""
    ready = eventually(lambda: all(agent.feature(name) == "on" for name in features), 15)
    if not ready:
        print({name: agent.session()["features"][name] for name in features}, flush=True)
    return ready


def all_off(agent, *features):
    return eventually(lambda: all(agent.feature(name) != "on" for name in features))


def privacy(phone, agent):
    """Parar tudo de uma vez e o que acontece quando o aplicativo sai da frente."""
    phone.tap("Abrir painel")
    phone.tap("Parar compartilhamento")
    check(all_off(agent, *SENSORS), "parar compartilhamento desliga os sensores")
    check(agent.feature("screen") == "on" and agent.feature("playback") == "on", "tela e som continuam")
    phone.tap("Câmera")
    phone.tap("Microfone")
    check(all_on(agent, "camera", "microphone"), "religar não repete a permissão do Android")
    phone.key("HOME")
    check(all_off(agent, *SENSORS, "screen", "playback"), "fora da frente, nada é captado nem exibido")
    phone.open()
    # O aviso some sozinho em poucos segundos, e por isso vem antes das outras conferências.
    check(phone.sees("A câmera e o microfone estão ligados", 15), "de volta, os dois religam, e o aparelho avisa")
    phone.screenshot("12-ligados-sozinhos")
    check(phone.tap("Desligar") and all_off(agent, "camera", "microphone"), "um toque no aviso os desliga")
    check(all_on(agent, "screen", "playback"), "a tela e o som também voltam")
    check(agent.feature("touch") != "on", "e o que a pessoa parou continua desligado")
    phone.shell("input tap 300 400")
    check(eventually(lambda: quadrants(phone), 15, 0.5), "a imagem reaparece")


CALLER = "5550100"


def answered(phone, answer):
    """Recebe uma ligação. Repete se o modem do emulador a derrubar no instante em que ela é atendida."""
    for _ in range(ATTEMPTS):
        phone.run("emu", "gsm", "call", CALLER)
        # O Android só aceita atender depois de mostrar o aviso.
        if eventually(lambda: phone.line() == "tocando" and phone.incoming_call(), 20, 0.5):
            answer()
        if eventually(lambda: phone.line() == "em ligação", 5):
            return True
        phone.run("emu", "gsm", "cancel", CALLER)
    return False


def call_on_headset(phone, agent):
    """Ligação atendida pelo fone: o aplicativo continua na frente, mas o som e o microfone são dela."""
    taken = lambda: agent.session()["features"]["microphone"]["reason"] == "sensor_busy"
    # Quanto do que se ouve no aparelho é a música que um programa toca sem parar no computador. Mesmo com as
    # falhas do emulador, passa da metade.
    music = lambda: share(recording(SPEAKER, 2, **{"stream.capture.sink": "true"}), 48000, 660)
    playing = lambda: heard_by_phone(phone, agent, lambda _: eventually(lambda: music() > 0.4, 6))

    def by_headset():
        phone.screenshot("13-telefone-tocando")
        phone.key("CALL")

    phone.tap("Abrir painel")
    phone.tap("Microfone")
    phone.shell("input tap 300 400")
    check(eventually(lambda: agent.feature("microphone") == "on"), "microfone em uso quando chega uma ligação")
    with wave.open("/tmp/musica.wav", "wb") as song:
        song.setparams((1, 2, 48000, 0, "NONE", ""))
        wave_cycles = (round(9000 * math.sin(math.tau * 11 * n / 800)) for n in range(800))
        song.writeframes(struct.pack("<800h", *wave_cycles) * 60 * 240)
    player = subprocess.Popen(["pw-play", "--target", "multidisplay.speakers", "/tmp/musica.wav"])
    check(playing(), "música do computador tocando no aparelho")
    check(answered(phone, by_headset), "o telefone toca, e a ligação é atendida pelo fone")
    check(eventually(taken, 15), "a ligação leva o microfone, e o computador fica sabendo")
    during = music()
    check(agent.feature("playback") == "on" and during < 0.05, f"a música espera a ligação terminar ({during:.0%})")
    check(quadrants(phone), "a imagem continua durante a ligação")
    agent.call("set_feature", feature="microphone", on=True)
    time.sleep(1)
    check(eventually(taken), "religar o microfone na ligação explica que ele está ocupado")
    phone.run("emu", "gsm", "cancel", CALLER)
    check(eventually(lambda: phone.line() == "livre", 15), "a ligação termina")
    time.sleep(3)  # daqui em diante, o telefone já se calou: o som que houver é do aplicativo
    check(playing(), "a música volta sozinha")
    player.terminate()
    check(agent.feature("microphone") == "off", "o microfone espera a pessoa")
    phone.tap("Abrir painel")
    check(phone.sees("Parado. Outro aplicativo está usando este recurso"), "o painel diz por que ele parou")
    check(phone.tap("Tentar de novo") and all_on(agent, "microphone"), "e o religa sem desmarcar")
    phone.shell("input tap 300 400")


def call_on_screen(phone, agent):
    """Ligação atendida na tela do telefone: o Android corta a rede do aplicativo, e a sessão espera por ele."""
    phone.tap("Abrir painel")
    phone.tap("Toque")
    phone.tap("Câmera")
    phone.shell("input tap 300 400")
    check(all_on(agent, *SENSORS), "toque, câmera e microfone em uso quando chega outra ligação, sem novas perguntas")
    check(answered(phone, phone.answer_on_screen), "ligação atendida na tela dela")
    check(all_off(agent, *SENSORS, "screen", "playback"), "com o telefone na frente, nada é captado nem exibido")
    check(eventually(lambda: agent.session()["phase"] == "idle", 40) and agent.paired()[0]["reason"] == "background",
          "numa ligação longa, o computador solta a sessão e diz por quê")
    phone.screenshot("14-em-ligacao")
    phone.run("emu", "gsm", "cancel", CALLER)
    check(eventually(lambda: agent.session()["phase"] == "connected", 30), "ao fim da ligação, a sessão volta sozinha")
    check(phone.sees("A câmera e o microfone estão ligados", 15), "com a câmera e o microfone, e o aviso deles")
    check(all_on(agent, *SENSORS, "screen", "playback") and not agent.session()["approvals"],
          "e o resto como estava, sem perguntar de novo")
    harness.carry_window()
    check(eventually(lambda: quadrants(phone), 20, 0.5), "a imagem volta com ela")
    agent.call("stop_sharing")
    check(all_off(agent, *SENSORS), "parar no computador desliga os sensores do aparelho")


def geometry(phone, agent):
    """Girar o aparelho refaz a tela do computador em pé."""
    phone.shell("wm user-rotation lock 1")
    tall = lambda: (s := agent.session()["screen"])["height"] > s["width"]
    check(eventually(tall, 10), "tela do computador em pé")
    harness.carry_window()
    check(eventually(lambda: quadrants(phone), 15, 0.5), "imagem inteira na nova posição")
    phone.screenshot("15-em-pe")
    phone.shell("wm user-rotation lock 0")
    check(eventually(lambda: not tall(), 10), "tela do computador deitada de novo")
    harness.carry_window()
    check(eventually(lambda: quadrants(phone), 15, 0.5), "de volta à posição deitada")


def screen_switch(phone, agent):
    """Desligar a segunda tela pelo aparelho a tira do computador, e só a pessoa a traz de volta."""
    phone.tap("Abrir painel")
    phone.tap("Segunda tela")
    gone = lambda: agent.session()["screenPhase"] == "closed" and not harness.second_screen()
    check(eventually(gone, 10), "desligada no aparelho, a segunda tela sai do computador")
    phone.shell("input tap 300 400")
    check(phone.sees("A segunda tela está desligada"), "o aparelho mostra que ela está desligada")
    phone.screenshot("16-tela-desligada")
    for rotation in (1, 0):
        phone.shell(f"wm user-rotation lock {rotation}")
        time.sleep(2)
    check(gone(), "girar o aparelho não a liga de novo")
    phone.tap("Abrir a segunda tela")
    check(eventually(lambda: agent.feature("screen") == "on", 20), "e o aparelho a abre outra vez")
    harness.carry_window()
    check(eventually(lambda: quadrants(phone), 20, 0.5), "com a imagem do computador")


def interruptions(phone, agent):
    """Quedas curtas e longas da rede, com o toque e o microfone ligados."""
    marked = ("touch", "microphone")
    for name in marked:
        agent.call("set_feature", feature=name, on=True)
    check(all_on(agent, *marked), "toque e microfone ligados antes das quedas")
    subprocess.run(["ip", "link", "set", "tap0", "down"], check=True)
    check(eventually(lambda: agent.session()["phase"] == "suspended", 5), "queda percebida")
    time.sleep(1)
    subprocess.run(["ip", "link", "set", "tap0", "up"], check=True)
    check(eventually(lambda: agent.session()["phase"] == "connected" and quadrants(phone), 10, 0.3),
          "queda curta: a mesma sessão volta sozinha")
    check(all_on(agent, *marked), "com o toque e o microfone")
    subprocess.run(["ip", "link", "set", "tap0", "down"], check=True)
    check(phone.sees("Reconectando", 12) or phone.find("Sem sinal"), "queda longa: a imagem antiga é coberta")
    phone.screenshot("17-sem-sinal")
    time.sleep(3)
    subprocess.run(["ip", "link", "set", "tap0", "up"], check=True)
    check(eventually(lambda: agent.session()["phase"] == "connected", 20), "queda longa: reconexão sem novo pareamento")
    harness.carry_window()
    check(eventually(lambda: quadrants(phone), 20, 0.5), "imagem de volta")
    check(all_on(agent, *marked) and not agent.session()["approvals"],
          "o toque e o microfone voltam marcados, sem perguntar de novo")
    check(agent.feature("camera") != "on", "e a câmera, que a pessoa parou, continua desligada")


def locking(phone, agent):
    """O computador bloqueado continua no aparelho, só que sem os sensores. O que dorme é esperado por ele."""
    marked = ("touch", "microphone")
    harness.logind("bloquear")
    check(all_off(agent, *marked) and quadrants(phone), "computador bloqueado: a imagem fica, sem toque nem microfone")
    phone.tap("Abrir painel")
    check(phone.sees("Em pausa. Volta quando o computador for desbloqueado"), "o painel diz o que os dois esperam")
    phone.screenshot("18-bloqueado")
    phone.shell("input tap 300 400")
    harness.logind("desbloquear")
    check(all_on(agent, *marked), "desbloqueado, os dois voltam sozinhos")
    check(eventually(phone.kept_lit), "o aparelho fica aceso durante a sessão")

    harness.logind("bloquear")
    harness.logind("suspender")
    check(phone.sees("Esperando o computador ser desbloqueado", 15), "o computador dormiu, e o aparelho o espera")
    phone.screenshot("19-esperando")
    check(eventually(lambda: not phone.kept_lit()), "e pode se apagar enquanto isso")
    harness.logind("acordar")
    # Mais do que as cinco tentativas de uma queda comum.
    time.sleep(12)
    check(phone.find("Esperando o computador ser desbloqueado"), "o computador acorda bloqueado, e a espera continua")
    harness.logind("desbloquear")
    check(eventually(lambda: agent.session()["phase"] == "connected", 20), "desbloqueado, a conexão volta sozinha")
    harness.carry_window()
    check(eventually(lambda: quadrants(phone), 20, 0.5), "com a imagem")
    check(all_on(agent, *marked) and not agent.session()["approvals"], "e com o toque e o microfone, sem perguntar")


def calling(phone, agent):
    """Com o aplicativo na frente, quem começa a conexão pode ser o computador."""
    status = lambda: agent.paired()[0]["status"]
    agent.call("disconnect")
    check(phone.sees("Conecte ao computador"), "encerrada no computador, a sessão dá lugar à tela inicial")
    check(eventually(lambda: status() == "available", 15), "com o aplicativo aberto, o aparelho fica à disposição")
    check(phone.find("Na mesma rede, eles também podem chamar"), "e a tela inicial avisa disso")
    phone.screenshot("20-a-disposicao")
    phone.key("HOME")
    check(eventually(lambda: status() == "absent", 15), "fora da frente, deixa de estar")
    phone.open()
    check(eventually(lambda: status() == "available", 20), "de volta ao aplicativo, está de novo")
    agent.call("connect", device=1)
    check(eventually(lambda: agent.session()["phase"] == "connected", 20), "o computador chama, e o aparelho atende")
    harness.carry_window()
    check(eventually(lambda: quadrants(phone), 20, 0.5) and not agent.pairing()["asking"],
          "com a imagem, sem parear de novo")


def main():
    phone = Phone()
    process = harness.start_agent(AGENT)
    agent = Agent()
    # A rede privada só fica ativa quando o aparelho virtual liga.
    check(phone.boot() and phone.online(), "aparelho virtual pronto e na rede privada")
    check(eventually(lambda: agent.call("set_settings", networkInterface="casa0", displayName="PC de ensaio")["ok"]),
          "rede privada escolhida")
    phone.run("uninstall", phone.PACKAGE)
    check(b"Success" in phone.run("install", "-t", APK), "aplicativo instalado")
    phone.run("logcat", "-b", "all", "-c")

    try:
        scan(phone, agent)
        pair(phone, agent)
        window = picture_and_touch(phone, agent)
        sound(phone, agent)
        camera(phone, agent)
        metrics = agent.session()["metrics"]
        print("        ", {name: round(value, 2) for name, value in metrics.items()}, flush=True)
        privacy(phone, agent)
        call_on_headset(phone, agent)
        call_on_screen(phone, agent)
        geometry(phone, agent)
        screen_switch(phone, agent)
        interruptions(phone, agent)
        locking(phone, agent)
        calling(phone, agent)

        crashes = phone.crashes()
        check(crashes == [], f"nenhuma falha no aplicativo {crashes or ''}")
        window.kill()
        process.send_signal(signal.SIGTERM)
        check(process.wait(10) == 0, "encerramento ordenado do agente")
    finally:
        if harness.failures:
            # O container some no fim; sem isto a causa se perderia, mesmo quando o ensaio para no meio.
            subprocess.run(["tail", "-n", "40", "/tmp/agent.log"], check=False)
            print(phone.shell("logcat -d -s MultiDisplay | tail -n 80"), flush=True)
    return 1 if harness.failures else 0


if __name__ == "__main__":
    sys.exit(main())
