#!/usr/bin/env python3
"""Register a BlueZ pairing agent that accepts everything.

Pairing stalls without an agent: BlueZ asks one to authorize the exchange and
waits indefinitely for the answer, so the peripheral sees a pairing request,
answers it, and then hears nothing more. bluetoothctl only registers an agent
for as long as it is running, which is no use to a script, so this registers
one and stays up.

We advertise no input and no output, which is what the peripheral claims too,
so every pairing is Just Works and there is nothing to display or type.
"""

import dbus
import dbus.mainloop.glib
import dbus.service
from gi.repository import GLib

AGENT_PATH = "/bauble/agent"
CAPABILITY = "NoInputNoOutput"


class Agent(dbus.service.Object):
    @dbus.service.method("org.bluez.Agent1", in_signature="", out_signature="")
    def Release(self):
        pass

    @dbus.service.method("org.bluez.Agent1", in_signature="o", out_signature="")
    def RequestAuthorization(self, device):
        print("authorizing %s" % device)

    @dbus.service.method("org.bluez.Agent1", in_signature="os", out_signature="")
    def AuthorizeService(self, device, uuid):
        print("authorizing %s for %s" % (device, uuid))

    @dbus.service.method("org.bluez.Agent1", in_signature="o", out_signature="u")
    def RequestPasskey(self, device):
        return dbus.UInt32(0)

    @dbus.service.method("org.bluez.Agent1", in_signature="o", out_signature="s")
    def RequestPinCode(self, device):
        return "0000"

    @dbus.service.method("org.bluez.Agent1", in_signature="ouq", out_signature="")
    def DisplayPasskey(self, device, passkey, entered):
        pass

    @dbus.service.method("org.bluez.Agent1", in_signature="os", out_signature="")
    def DisplayPinCode(self, device, pincode):
        pass

    @dbus.service.method("org.bluez.Agent1", in_signature="ou", out_signature="")
    def RequestConfirmation(self, device, passkey):
        print("confirming %s" % device)

    @dbus.service.method("org.bluez.Agent1", in_signature="", out_signature="")
    def Cancel(self):
        print("cancelled")


def main():
    dbus.mainloop.glib.DBusGMainLoop(set_as_default=True)
    bus = dbus.SystemBus()
    Agent(bus, AGENT_PATH)

    mgr = dbus.Interface(bus.get_object("org.bluez", "/org/bluez"),
                         "org.bluez.AgentManager1")
    mgr.RegisterAgent(AGENT_PATH, CAPABILITY)
    mgr.RequestDefaultAgent(AGENT_PATH)
    print("agent registered as %s" % CAPABILITY)

    try:
        GLib.MainLoop().run()
    except KeyboardInterrupt:
        pass
    finally:
        mgr.UnregisterAgent(AGENT_PATH)


if __name__ == "__main__":
    main()
