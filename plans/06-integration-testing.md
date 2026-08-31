# Integration, Milestones, and Test Order

## Milestones (build in this order — each should be independently testable)

1. **Advertise only.** LL sends `ADV_IND` correctly; verify with a phone
   scanner app (e.g. nRF Connect, LightBlue) that we appear with the right
   name/appearance.
2. **Connect and stay connected.** Accept `CONNECT_IND`, implement channel
   hopping + empty-PDU keepalive, hold a connection open for minutes
   without a supervision timeout, handle clean disconnect
   (`LL_TERMINATE_IND`) both directions.
3. **L2CAP + ATT skeleton.** Fixed-channel framing works; ATT server
   responds to service/characteristic discovery with a *minimal* fake
   table (even just GAP service) to prove the plumbing before building
   the full HOGP table.
4. **Full GATT/HOGP table.** Real HID service, Battery, Device Info
   present; a scanner tool can browse the full attribute tree and read
   every characteristic.
5. **Unencrypted notification path.** Host (or test tool) writes CCCD,
   peripheral sends `Handle Value Notification` for a manufactured
   keypress; confirm bytes arrive correctly against a permissive test
   harness (not necessarily a real OS yet, since OSes may refuse
   unencrypted HID).
6. **SMP Just Works pairing (legacy first).** Full pairing flow, LTK
   stored, encryption started via LL control PDUs.
7. **End-to-end against a real host.** Try Windows, macOS/iOS, Android,
   Linux/BlueZ in that rough order of leniency-to-strictness (expect
   different hosts to expose different bugs in your LL/SMP timing).
8. **LE Secure Connections upgrade + reconnect/resume.** Add SC pairing,
   verify bonded reconnect skips full pairing and goes straight to
   `LL_ENC_REQ`/resume.

## Host compatibility notes (expect surprises, verify empirically)

- Windows and Android tend to be relatively tolerant of minor connection
  parameter quirks; macOS/iOS can be stricter about timing and about
  battery/device-info service presence.
- Some hosts refuse to complete pairing if `NoInputNoOutput` + Just Works
  is offered without Secure Connections — implement SC sooner rather than
  treating it as a stretch goal if real-host testing stalls at step 7.
- Keep a packet sniffer (e.g. an nRF52 dev board running Nordic's sniffer
  firmware, or Ubertooth) in the test loop from milestone 2 onward — LL
  timing bugs are very hard to diagnose from host-side logs alone.

## Definition of done for "minimum viable BLE keyboard"

- Advertises, pairs (Just Works, ideally LE Secure Connections), bonds.
- Survives reconnect using stored LTK without repairing.
- Delivers correctly-formatted 8-byte HID keyboard input reports via
  notification, recognized as keystrokes by at least one mainstream OS.
- Accepts Output Report writes for Caps/Num/Scroll Lock LED state (even
  if not wired to physical LEDs yet).
