"""Ensaio do agente instalado: canal local, linha de comando e sessão com o aparelho simulado."""
import hashlib
import json
import os
import re
import signal
import stat
import struct
import subprocess
import sys
import time

import harness
from harness import RUNTIME, Agent, Device, check, eventually, pair

BUILD = sys.argv[1]
AGENT = f"{BUILD}/host/agent/multidisplay-agent"
CONTROL = f"{BUILD}/host/agent/multidisplayctl"
SETTINGS = os.environ["HOME"] + "/.config/multidisplay/settings.json"
# Um celular no cabo, como o umockdev o descreve: aparece no barramento, mas não atende a nenhum pedido.
PHONE = r"""P: /devices/usb1/1-1
N: bus/usb/001/002
E: SUBSYSTEM=usb
E: DEVTYPE=usb_device
E: DEVNAME=/dev/bus/usb/001/002
E: BUSNUM=001
E: DEVNUM=002
A: busnum=1\n
A: devnum=2\n
A: bConfigurationValue=1\n
A: speed=480\n
A: serial=R5CX\n
A: product=Celular do cabo\n
H: descriptors=1201000200000040d118e14e0001000000010902200001010080fa0904000002060101000705810200020007050102000200
"""


def with_phone():
    """O agente em um computador com um celular no cabo."""
    with open("/tmp/celular.umockdev", "w") as file:
        file.write(PHONE)
    # O umockdev entra antes da biblioteca do AddressSanitizer, que sem a opção recusaria a ordem.
    return harness.start_agent("env", "ASAN_OPTIONS=verify_asan_link_order=0",
                               "umockdev-run", "--device", "/tmp/celular.umockdev", "--", AGENT)


def cable_alone(device, address):
    """A lista mostra quem está no cabo, e a conexão automática só chama quem já se conectou por ele."""
    process = with_phone()
    agent = Agent()
    agent.call("set_settings", usbAutomatic=True, startScreen=False)
    row = eventually(agent.on_cable)
    check(row and row["name"] == "Celular do cabo" and not row["paired"], "celular visto no cabo, pelo nome dele")
    eventually(lambda: agent.state()["address"])
    check(pair(agent, device, address), "outro aparelho pareado, pela rede")
    time.sleep(1)
    check(agent.on_cable()["status"] == "available", "o desconhecido do cabo espera o pedido da pessoa")
    check("Celular do cabo" in subprocess.run([CONTROL, "aparelhos"], capture_output=True, text=True, check=True).stdout,
          "e a linha de comando também o lista")
    # Este celular não atende, e a recusa é a prova de que ele foi chamado.
    subprocess.run([CONTROL, "conectar", f"device={row['key']}"], check=True)
    check(eventually(lambda: agent.on_cable()["status"] == "unsupported"), "a pessoa pede, e ele é chamado")
    check(agent.session()["phase"] == "connected", "sem atrapalhar quem já estava conectado")
    known = agent.paired()[0]
    host = device.state()["state"]["host_id"]
    agent.call("quit")
    process.wait(10)

    # Como ficaria depois de uma sessão pelo cabo: a marca liga este celular ao aparelho pareado.
    settings = json.load(open(SETTINGS))
    settings["devices"][known["key"]]["cable"] = hashlib.sha256(f"{host}|R5CX".encode()).hexdigest()[:16]
    json.dump(settings, open(SETTINGS, "w"))
    process = with_phone()
    agent = Agent()
    check(eventually(lambda: (row := agent.on_cable()) and row["status"] == "unsupported"), "o conhecido é chamado sozinho")
    check([each["key"] for each in agent.state()["devices"]] == [known["key"]], "e aparece uma vez só na lista")
    return process


def main():
    process = harness.start_agent(AGENT)
    agent = Agent()
    sensors_on = lambda: agent.feature("touch") == agent.feature("microphone") == "on"
    sensors_off = lambda: "on" not in (agent.feature("touch"), agent.feature("microphone"))
    check(agent.state()["version"] != "", "o agente responde")
    check(stat.S_IMODE(os.stat(RUNTIME + "/agent.sock").st_mode) == 0o600, "canal restrito à conta")
    check(subprocess.run([AGENT], stderr=subprocess.DEVNULL, check=False).returncode == 1, "um só agente por sessão")
    check(not agent.state()["ephemeral"], "identidade guardada no cofre")
    check(agent.state()["address"] == "", "rede local desligada até ser escolhida")
    check(not agent.call("open_pairing")["ok"], "parear pela rede exige escolher a placa")

    check(not agent.call("set_settings", networkInterface="docker0")["ok"], "placa desconhecida recusada")
    check(not agent.call("arrange", side="right", scale=99)["ok"], "escala fora da faixa recusada")
    check(not agent.call("arrange", side=5, scale=1)["ok"], "tipo errado recusado")
    check(not agent.call("arrange", side="right", scale=1, align="meio")["ok"], "alinhamento desconhecido recusado")
    check(not agent.call("subscribe", indicator="sim")["ok"], "tipo errado na assinatura recusado")
    check(not agent.call("rm -rf")["ok"], "comando desconhecido recusado")
    check(agent.call("metrics")["result"] is None, "sem sessão, o relatório técnico vem vazio")
    intruder = Agent()
    intruder.socket.sendall(struct.pack("<I", 0x7FFFFFFF) + b"x")
    try:
        intruder.read()
        check(False, "mensagem gigante derruba o cliente")
    except ConnectionError:
        check(True, "mensagem gigante derruba o cliente")
    broken = Agent()
    broken.send(b"{nao e json")
    check(agent.state()["version"] != "", "JSON inválido não afeta o agente")

    # Quarenta letras cabem no campo da interface, mas em outros alfabetos passam do limite do protocolo.
    check(agent.call("set_settings", networkInterface="lo", displayName="ж" * 40, rememberScreen=True)["ok"],
          "rede escolhida")
    address = eventually(lambda: agent.state()["address"])
    check(address == "127.0.0.1:47800", "endereço e porta fixos")
    agent.call("open_pairing")
    invited = eventually(lambda: agent.pairing()["uri"])
    agent.call("set_settings", networkInterface="")
    check(invited and eventually(lambda: not agent.pairing()["open"], 3),
          "o convite some junto com a rede que ele ensina")
    agent.call("set_settings", networkInterface="lo")
    check(eventually(lambda: agent.state()["address"]) == address, "a rede volta no mesmo endereço")

    # Pareamento por conferência numérica, com a linha de comando no papel da interface.
    device = Device(BUILD)
    check(subprocess.run([CONTROL, "parear"], check=False).returncode == 0, "linha de comando abre o pareamento")
    device.tell(f"conectar {address}")
    pairing = eventually(lambda: (p := agent.pairing())["asking"] and p)
    check(pairing and len(pairing["code"]) == 6, "código de conferência no computador")
    check(pairing and device.state()["state"]["code"] == pairing["code"], "o mesmo código no aparelho")
    device.tell("aceitar")
    agent.call("answer_pairing", accepted=True)
    check(eventually(lambda: agent.session()["phase"] == "connected"), "sessão aberta")
    check(eventually(lambda: device.state()["frames"] > 0, 12), "imagem no aparelho")
    check(len(agent.paired()) == 1, "aparelho lembrado")

    # O nome da tela leva o identificador do programa, com pontos, e o KDE ignora em silêncio um pedido
    # que o cite. Só a posição real prova que ela mudou.
    subprocess.run([CONTROL, "posicao", "side=below", "align=center", "scale=1.25"], check=True)
    arranged = eventually(lambda: (s := agent.session())["preferences"].get("neighbor") and
                          s["preferences"]["side"] == "below" and s)
    check(arranged and arranged["preferences"]["align"] == "center" and not arranged["misplaced"],
          "posição pedida pela linha de comando")
    if not harness.GNOME:
        output = arranged["screenOutput"]
        check(output.endswith("br.multidisplay.Host"), f"a tela leva o nome do programa ({output})")
        ours, main_screen, distance = harness.kde_screens(output)
        spare = main_screen["size"]["width"] - ours["size"]["width"] / 1.25
        check(ours["scale"] == 1.25 and distance == (spare / 2, main_screen["size"]["height"]),
              f"o KDE a pôs no lugar pedido {distance}")
        # A pessoa prefere outro ponto e o escolhe nos ajustes do sistema. Conectar de novo não o desfaz.
        mine = (300, distance[1])
        subprocess.run(["kscreen-doctor", f"output.{ours['id']}.position."
                        f"{main_screen['pos']['x'] + mine[0]},{ours['pos']['y']}"], check=True)
        check(harness.kde_screens(output)[2] == mine, "a pessoa a move nos ajustes do sistema")
        agent.call("disconnect")
        eventually(lambda: agent.session()["phase"] == "idle")
        device.tell(f"conectar {address}")
        eventually(lambda: agent.session()["screenOutput"], 12)
        check(harness.kde_screens(output)[2] == mine and agent.session()["preferences"]["side"] == "below",
              "o lugar escolhido nos ajustes do sistema volta na conexão seguinte")

    check(subprocess.run([f"{BUILD}/tests/desktop/desk_probe"], check=False).returncode == 0,
          "arrastar a tela na janela muda a posição dela")
    if not harness.GNOME:
        mine = harness.kde_screens(output)[2]

    window = subprocess.Popen([f"{BUILD}/tests/desktop/touch_window"], stdout=open("/tmp/touches.log", "w"))
    check(eventually(lambda: device.state()["window"]), "janela visível no aparelho")
    subprocess.run([CONTROL, "funcao", "feature=touch", "on=true"], check=True)
    check(eventually(lambda: agent.feature("touch") == device.feature("touch") == "on"),
          "toque ligado pela linha de comando")
    device.tell("toque")
    check(eventually(lambda: "toque tipo=194" in open("/tmp/touches.log").read()), "toque chega à janela")

    agent.call("set_feature", feature="playback", on=True)
    check(eventually(lambda: agent.feature("playback") == "on"), "som ligado")
    time.sleep(0.5)
    device.state()
    agent.call("test_tone")
    time.sleep(1.5)
    tone = device.state()["tone"]
    check(300 < tone < 900, f"teste de som chega ao aparelho ({tone} Hz)")
    asked = re.findall(r"^tempo real (\d+)$", open("/tmp/system.log").read(), re.M)
    check(set(asked) & set(os.listdir(f"/proc/{process.pid}/task")), "a thread de som pede prioridade direto ao RTKit")
    # O prazo do primeiro toque vence no meio do segundo e não pode encerrá-lo.
    agent.call("test_tone")
    time.sleep(1.2)
    check(harness.mentions("multidisplay.test", "pw-cli", "ls", "Node"), "repetir o teste não corta o segundo toque")

    agent.call("subscribe")
    agent.call("set_feature", feature="microphone", on=True)
    eventually(lambda: "microphone" in device.state()["state"]["approvals"])
    device.tell("aprovar microphone")
    limit = time.monotonic() + 8
    level = 0
    while time.monotonic() < limit and level < 0.3:
        level = max(level, agent.read().get("level", 0))
    microphone = agent.session()["features"]["microphone"]
    check(level > 0.3, f"medidor de voz (pico {level:.2f}, microfone {microphone['state']}, {microphone['reason']})")
    agent.call("subscribe", indicator=True)
    # Quem só acompanha o estado não mostra aviso nenhum, e não pode manter os sensores ligados.
    follower = Agent()
    follower.call("subscribe")
    agent.socket.close()
    agent = Agent()
    check(eventually(sensors_off) and agent.feature("playback") == "on",
          "sem interface aberta, toque e microfone fazem uma pausa")
    follower.socket.close()
    agent.call("subscribe", indicator=True)
    check(eventually(sensors_on) and not device.state()["state"]["approvals"],
          "com ela de volta, os dois religam sem perguntar de novo")

    # Aqui só o aviso do bloqueio é simulado. A tela de bloqueio de verdade está em lock_e2e.py.
    harness.logind("bloquear")
    check(eventually(sensors_off) and agent.state()["locked"],
          "computador bloqueado: toque e microfone fazem uma pausa")
    check(device.feature("screen") == device.feature("playback") == "on",
          "computador bloqueado: a tela e o som continuam")
    harness.logind("desbloquear")
    check(eventually(sensors_on) and not device.state()["state"]["approvals"],
          "desbloqueado, os dois religam sem perguntar de novo")
    # Um computador dorme bloqueado e acorda bloqueado.
    harness.logind("bloquear")
    harness.logind("suspender")
    check(eventually(lambda: agent.session()["phase"] == "idle" and not harness.second_screen()),
          "ao dormir, o computador encerra a sessão e desfaz a tela")
    harness.logind("acordar")
    check(eventually(lambda: (now := device.state()["state"])["phase"] == "reconnecting" and now["reason"] == "locked"),
          "o aparelho espera o desbloqueio")
    harness.logind("desbloquear")
    check(eventually(lambda: agent.feature("screen") == "on" and sensors_on(), 15),
          "desbloqueado, a sessão volta sozinha com tudo o que estava ligado")

    metrics = agent.call("metrics")["result"]
    text = json.dumps(metrics)
    check(metrics and "Tablet" not in text and "127.0.0.1" not in text, "métricas sem dados pessoais")

    # Reiniciar o serviço de som leva embora a tela e os dispositivos. A sessão se refaz sem ajuda.
    if harness.GNOME:
        # O próprio GNOME Shell cai se o PipeWire sumir com uma tela virtual aberta, seja de quem for.
        agent.call("set_feature", feature="screen", on=False)
        eventually(lambda: not harness.second_screen())
    harness.restart_pipewire()
    eventually(lambda: agent.session()["phase"] != "connected")
    check(eventually(lambda: agent.feature("playback") == agent.feature("microphone") == "on", 20),
          "serviço de som reiniciado: a sessão, o som e o microfone voltam sozinhos")
    if harness.GNOME:
        check(agent.session()["screenPhase"] == "closed", "a tela desligada antes não volta sozinha")
        agent.call("set_feature", feature="screen", on=True)
    # O portal do Ubuntu 26.04 costuma travar por mais de um minuto quando perde o PipeWire.
    check(eventually(lambda: agent.session()["screenPhase"] == "open", 130), "a tela volta, mesmo que o portal demore")
    frames = device.state()["frames"]
    check(eventually(lambda: device.state()["frames"] > frames), "a imagem volta ao aparelho")
    check(eventually(sensors_on), "e o toque com ela")
    agent.call("test_tone")
    time.sleep(1.5)
    tone = device.state()["tone"]
    check(300 < tone < 900, f"o som volta ao aparelho ({tone} Hz)")

    # Com o portal do sistema travado, só a tela espera. Quando ele volta, ela abre sem ajuda.
    harness.freeze_portal(True)
    agent.call("disconnect")
    eventually(lambda: agent.session()["phase"] == "idle")
    device.tell(f"conectar {address}")
    check(eventually(lambda: agent.session()["phase"] == "connected"), "portal travado: a sessão abre")
    check(eventually(lambda: agent.feature("playback") == agent.feature("microphone") == "on"),
          "portal travado: o som e o microfone voltam como estavam")
    check(agent.session()["screenPhase"] == "asking", "portal travado: só a tela espera")
    harness.freeze_portal(False)
    check(eventually(lambda: agent.session()["screenPhase"] == "open"), "a tela abre quando o portal volta")
    # Reiniciar o portal é receita comum contra problemas de compartilhamento. A tela não pode ficar esquecida.
    eventually(harness.second_screen)
    harness.kill_portal()
    agent.call("set_feature", feature="screen", on=False)
    check(eventually(lambda: not harness.second_screen()), "portal reiniciado: a tela desligada some")
    agent.call("set_feature", feature="screen", on=True)
    check(eventually(lambda: agent.session()["screenPhase"] == "open"), "portal reiniciado: a tela abre de novo")
    frames = device.state()["frames"]
    check(eventually(lambda: device.state()["frames"] > frames), "portal reiniciado: a imagem volta ao aparelho")

    # Reinício: nada de novo pareamento, e nenhum recurso esquecido na área de trabalho. O portal trava no pior
    # instante, com a captura abrindo: o PipeWire de dentro do GStreamer também espera por ele.
    agent.call("set_feature", feature="screen", on=False)
    eventually(lambda: agent.session()["screenPhase"] == "closed")
    agent.call("set_feature", feature="screen", on=True)
    eventually(lambda: agent.session()["screenPhase"] == "open", pause=0.01)
    harness.freeze_portal(True)
    process.send_signal(signal.SIGTERM)
    check(process.wait(10) == 0 and "sem esperar" not in open("/tmp/agent.log").read(),
          "encerramento ordenado, mesmo com o portal travado")
    harness.freeze_portal(False)
    check(eventually(lambda: not harness.mentions("multidisplay", "pw-cli", "ls", "Node")
                     and not harness.second_screen()), "nenhuma tela ou dispositivo sobra")
    answered = harness.consents()
    if not harness.GNOME:
        # Como a versão 0.1.2 deixava o arquivo: só o lado, sem dizer em que ponto dele.
        settings = json.load(open(SETTINGS))
        for device_settings in settings["devices"].values():
            for key in ("align", "shift", "neighbor"):
                device_settings.pop(key, None)
        json.dump(settings, open(SETTINGS, "w"))
    process = harness.start_agent(AGENT)
    agent = Agent()
    check(len(agent.paired()) == 1, "vínculo preservado no reinício")
    eventually(lambda: agent.state()["address"])
    device.tell(f"conectar {address}")
    check(eventually(lambda: agent.session()["phase"] == "connected"), "reconexão sem novo pareamento")
    check(eventually(lambda: agent.session()["screenPhase"] == "open"), "a tela volta com o aparelho")
    check(harness.consents() == answered, "a autorização lembrada dispensa outra janela do sistema")
    if not harness.GNOME:
        eventually(lambda: agent.session()["screenOutput"], 12)
        check(harness.kde_screens(output)[2] == mine, "atualizar o programa não tira a tela do lugar")
    check(sensors_off(), "sem janela aberta, o toque e o microfone marcados esperam por ela")
    agent.call("subscribe", indicator=True)
    check(eventually(sensors_on) and not device.state()["state"]["approvals"],
          "com a janela, voltam como antes do reinício, sem perguntar de novo")

    # Só a pessoa desmarca, e o que ela desmarcou continua assim.
    subprocess.run([CONTROL, "parar"], check=True)
    check(eventually(sensors_off), "parar o compartilhamento desliga os dois")
    agent.call("disconnect")
    eventually(lambda: agent.session()["phase"] == "idle")
    if harness.GNOME:
        agent.call("set_settings", rememberScreen=False)
    device.tell(f"conectar {address}")
    check(eventually(lambda: agent.session()["screenPhase"] == "open" and agent.feature("playback") == "on"),
          "a conexão seguinte traz a tela e o som")
    marked = [name for name, status in agent.session()["features"].items() if status["wanted"]]
    check(sorted(marked) == ["playback", "screen"], f"e nada do que a pessoa parou {marked}")
    if harness.GNOME:
        check(harness.consents() == answered + 1, "sem lembrar, o sistema volta a perguntar")

    agent.call("set_feature", feature="touch", on=True)
    check(eventually(lambda: agent.feature("touch") == "on" and agent.paired()[0]["touchAllowed"], 15),
          "o toque ligado aqui vale como permissão")
    subprocess.run([CONTROL, "perguntar"], check=True)
    check(eventually(lambda: agent.feature("touch") != "on"), "\"perguntar\" retira a permissão do toque")
    device.tell("ligar touch")
    check(eventually(lambda: "touch" in agent.session()["approvals"]), "e o próximo pedido espera a resposta")
    agent.call("forget", device=agent.paired()[0]["key"])
    check(eventually(lambda: not agent.state()["devices"] and not agent.state()["sessions"]),
          "revogar encerra a sessão e o tira da lista")
    check(eventually(lambda: device.state()["state"]["reason"] == "revoked"), "o aparelho sabe o motivo")
    check(subprocess.run([CONTROL, "encerrar"], check=False).returncode == 0 and process.wait(10) == 0,
          "encerramento a pedido da interface")
    process = cable_alone(device, address)
    subprocess.run([CONTROL, "encerrar"], check=False)
    check(process.wait(10) == 0, "o cabo não atrapalha o encerramento")
    window.kill()
    device.close()
    return 1 if harness.failures else 0


sys.exit(main())
