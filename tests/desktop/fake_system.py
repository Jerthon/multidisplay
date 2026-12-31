"""Barramento de sistema de ensaio: logind, GDM, Avahi e RTKit mínimos, comandados por um FIFO.

Com o segundo argumento `sem-avahi`, deixa o nome livre para o Avahi verdadeiro.
"""
import os
import sys

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

SESSION = "org.freedesktop.login1.Session"
MANAGER = "org.freedesktop.login1.Manager"
SESSION_PATH = "/org/freedesktop/login1/session/_1"
PROPERTIES = "org.freedesktop.DBus.Properties"


class Session(dbus.service.Object):
    """Sessão gráfica com as duas propriedades que o agente consulta."""

    state = {"LockedHint": dbus.Boolean(False), "Active": dbus.Boolean(True)}

    @dbus.service.method(PROPERTIES, in_signature="ss", out_signature="v")
    def Get(self, _interface, name):
        return self.state[name]

    @dbus.service.signal(PROPERTIES, signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, invalidated):
        pass

    @dbus.service.method(SESSION, in_signature="b")
    def SetLockedHint(self, locked):
        self.change("LockedHint", locked)

    @dbus.service.signal(SESSION)
    def Unlock(self):
        pass

    def change(self, name, value):
        self.state[name] = dbus.Boolean(value)
        self.PropertiesChanged(SESSION, {name: self.state[name]}, [])


class Manager(dbus.service.Object):
    """Gerente do logind: sessão, suspensão e adiamento."""

    @dbus.service.method(MANAGER, in_signature="s", out_signature="o")
    def GetSession(self, _name):
        return dbus.ObjectPath(SESSION_PATH)

    @dbus.service.method(MANAGER, in_signature="ssss", out_signature="h")
    def Inhibit(self, what, _who, _why, mode):
        reader, writer = os.pipe()
        print("adiamento", what, mode, flush=True)
        # O fim da leitura mostra quando o agente liberou a suspensão.
        GLib.io_add_watch(reader, GLib.IO_HUP, self.released)
        descriptor = dbus.types.UnixFd(writer)
        os.close(writer)
        return descriptor

    def released(self, reader, _condition):
        os.close(reader)
        print("liberado", flush=True)
        return False

    @dbus.service.signal(MANAGER, signature="b")
    def PrepareForSleep(self, starting):
        pass


class DisplayManager(dbus.service.Object):
    """GDM que só diz a versão. Sem ele, o GNOME não oferece a tela de bloqueio."""

    @dbus.service.method(PROPERTIES, in_signature="ss", out_signature="v")
    def Get(self, _interface, _name):
        return dbus.String("50.0")


class Avahi(dbus.service.Object):
    """Servidor Avahi que só registra o que foi pedido."""

    @dbus.service.method("org.freedesktop.Avahi.Server", out_signature="s")
    def GetVersionString(self):
        return "ensaio"

    @dbus.service.method("org.freedesktop.Avahi.Server", out_signature="o")
    def EntryGroupNew(self):
        return dbus.ObjectPath("/grupo")


class Group(dbus.service.Object):
    @dbus.service.method("org.freedesktop.Avahi.EntryGroup", in_signature="iiussssqaay")
    def AddService(self, interface, protocol, _flags, name, kind, _domain, _host, port, txt):
        entries = ",".join(bytes(entry).decode() for entry in txt)
        print("anúncio", interface, protocol, name, kind, port, entries, flush=True)

    @dbus.service.method("org.freedesktop.Avahi.EntryGroup")
    def Commit(self):
        print("publicado", flush=True)


class RealtimeKit(dbus.service.Object):
    """RTKit que só registra quem pediu prioridade de tempo real."""

    limits = {"RTTimeUSecMax": dbus.Int64(200000), "MaxRealtimePriority": dbus.Int32(20),
              "MinNiceLevel": dbus.Int32(-15)}

    @dbus.service.method(PROPERTIES, in_signature="ss", out_signature="v")
    def Get(self, _interface, name):
        return self.limits[name]

    @dbus.service.method("org.freedesktop.RealtimeKit1", in_signature="tu")
    def MakeThreadRealtime(self, thread, _priority):
        print("tempo real", thread, flush=True)

    @dbus.service.method("org.freedesktop.RealtimeKit1", in_signature="ttu")
    def MakeThreadRealtimeWithPID(self, _process, thread, _priority):
        print("tempo real", thread, flush=True)


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    simulated = ["org.freedesktop.login1", "org.freedesktop.RealtimeKit1", "org.gnome.DisplayManager"]
    if "sem-avahi" not in sys.argv:
        simulated.append("org.freedesktop.Avahi")
    names = [dbus.service.BusName(name, bus) for name in simulated]
    session = Session(bus, SESSION_PATH)
    manager = Manager(bus, "/org/freedesktop/login1")
    avahi, group = Avahi(bus, "/"), Group(bus, "/grupo")
    realtime = RealtimeKit(bus, "/org/freedesktop/RealtimeKit1")
    display = DisplayManager(bus, "/org/gnome/DisplayManager/Manager")
    commands = {
        "bloquear": lambda: session.change("LockedHint", True),
        "desbloquear": lambda: session.change("LockedHint", False),
        # Como o `loginctl unlock-session`: quem desbloqueia é o ambiente.
        "pedir desbloqueio": session.Unlock,
        "trocar": lambda: session.change("Active", False),
        "voltar": lambda: session.change("Active", True),
        "suspender": lambda: manager.PrepareForSleep(True),
        "acordar": lambda: manager.PrepareForSleep(False),
    }

    def command(source, _condition):
        line = source.readline()
        if not line:
            return False
        commands[line.decode().strip()]()
        return True

    # Um FIFO permite que o ensaio em C++ envie os comandos. Aberto também para escrita, não termina
    # quando um dos lados o fecha.
    pipe = os.fdopen(os.open(sys.argv[1], os.O_RDWR | os.O_NONBLOCK), "rb", buffering=0)
    GLib.io_add_watch(pipe, GLib.IO_IN, command)
    print("pronto", flush=True)
    GLib.MainLoop().run()
    del names, avahi, group, realtime, display


main()
