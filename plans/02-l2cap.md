# L2CAP

Thin framing layer. No dynamic channels, no segmentation/reassembly needed
as long as ATT MTU stays at the default 23 bytes (fine for keyboard
reports).

## Fixed channels only

- CID `0x0004` — ATT
- CID `0x0006` — SMP

## Framing

- 4-byte header per L2CAP packet: 2-byte Length (payload length, not
  including header) + 2-byte Channel ID.
- On RX: read header, dispatch payload to ATT or SMP handler by CID.
- On TX: prepend header, hand payload+header to LL for transmission as a
  data channel PDU.

## Skipped entirely

- Dynamic channel creation/config (`L2CAP_CONNECTION_REQ`, etc.) — not
  used by ATT/SMP fixed channels.
- Credit-based flow control (LE Credit Based Flow Control channels) — not
  needed, ATT/SMP fixed channels don't use it.
- Segmentation and reassembly (SDU > single PDU) — only needed if payload
  exceeds negotiated MTU; default 23-byte ATT MTU keeps every keyboard
  report and GATT operation within one L2CAP frame within one LL data PDU
  (or, worst case, revisit if MTU exchange raises this later).

## Note on MTU

- Default ATT_MTU is 23 bytes. Can optionally respond to
  `Exchange MTU Request` (see `03-att.md`) but not required — an
  8-byte keyboard report fits easily under 23 bytes either way.
