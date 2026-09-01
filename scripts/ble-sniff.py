#!/usr/bin/env python3
"""Capture BLE traffic with the nRF sniffer and write it to a pcap.

The Wireshark extcap wrapper cannot be used as a normal user on this machine:
it takes an advisory lock under /var/lock, which is root-owned here, and the
resulting PermissionError is swallowed so the sniffer looks absent. This drives
the same SnifferAPI directly instead.
"""

import argparse
import sys
import time

EXTCAP_DIR = "/home/iracigt/.local/lib/wireshark/extcap"
sys.path.insert(0, EXTCAP_DIR)

from SnifferAPI import Filelock, Pcap, Sniffer  # noqa: E402

# The serial port is opened exclusively anyway, so the advisory lock we cannot
# write buys us nothing.
Filelock.lock = lambda port: None
Filelock.unlock = lambda port: None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("out", help="pcap file to write")
    ap.add_argument("-p", "--port", default="/dev/ttyACM0")
    ap.add_argument("-b", "--baudrate", type=int, default=1000000)
    ap.add_argument("-d", "--device", help="follow the device advertising this name")
    ap.add_argument("-s", "--seconds", type=float, default=60)
    args = ap.parse_args()

    out = open(args.out, "wb", 0)
    out.write(Pcap.get_global_header())

    followed = [False]

    def on_packet(notification):
        packet = notification.msg["packet"]
        out.write(Pcap.create_packet(
            bytes([packet.boardId] + packet.getList()), packet.time))

    def on_device(notification):
        device = notification.msg
        # The API hands back the advertised name wrapped in literal quotes.
        name = device.name.strip('"')
        if followed[0] or not args.device or name != args.device:
            return
        print("following %r" % device, file=sys.stderr)
        sniffer.follow(device)
        followed[0] = True

    sniffer = Sniffer.Sniffer(args.port, args.baudrate)
    sniffer.subscribe("NEW_BLE_PACKET", on_packet)
    sniffer.subscribe("DEVICE_ADDED", on_device)
    sniffer.subscribe("DEVICE_UPDATED", on_device)
    sniffer.setAdvHopSequence([37, 38, 39])
    sniffer.start()
    # Legacy pairing with a passkey of 000000, which is what Just Works uses.
    # Without it the sniffer cannot derive the LTK and the connection stays
    # opaque once it is encrypted.
    sniffer.sendTK([0, 0, 0])
    sniffer.scan()

    deadline = time.time() + args.seconds
    try:
        while time.time() < deadline:
            time.sleep(0.2)
    except KeyboardInterrupt:
        pass
    finally:
        sniffer.doExit()
        out.close()

    print("wrote %s" % args.out, file=sys.stderr)


if __name__ == "__main__":
    main()
