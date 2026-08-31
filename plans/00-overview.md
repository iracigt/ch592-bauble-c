# BLE HID Keyboard From Scratch — Plan Overview

Goal: implement a BLE peripheral that acts as a HID keyboard, built entirely
in-house on top of a raw radio (PHY only assumed working — TX/RX of valid
BLE packets, whitening/CRC/access-address framing at the bit level is out of
scope for these docs since it's already done).

## Layers, bottom to top

1. [`01-link-layer.md`](./01-link-layer.md) — advertising, connection
   establishment, channel hopping, ACK/flow control, LL control procedures,
   encryption start/resume. The biggest piece of work.
2. [`02-l2cap.md`](./02-l2cap.md) — fixed-channel framing over ATT (0x0004)
   and SMP (0x0006). Thin.
3. [`03-att.md`](./03-att.md) — Attribute Protocol server: discovery,
   read/write, notifications.
4. [`04-gatt-hogp.md`](./04-gatt-hogp.md) — static GATT attribute table:
   GAP, HID (HOGP), Battery, Device Information services.
5. [`05-smp.md`](./05-smp.md) — pairing (Just Works + LE Secure
   Connections), bonding/LTK storage, encryption resume on reconnect.
6. [`06-integration-testing.md`](./06-integration-testing.md) — build/test
   order, host compatibility matrix, milestones.

## Non-goals (explicitly out of scope)

- Extended/periodic advertising, LE Coded PHY, 2M PHY negotiation
- L2CAP dynamic channels / credit-based flow control
- GATT service-changed / caching, multiple simultaneous bonds beyond one host
- Central role, scanning, multi-connection
- Boot Protocol Mode (BIOS-era keyboards only)
- CSA#2 channel selection (CSA#1 is sufficient)

## Suggested build order

Link Layer (unencrypted, advertise + connect + stay connected) →
L2CAP passthrough → ATT server with a fake/minimal DB → real GATT DB
(HOGP) → notifications flowing end to end on an unencrypted link, tested
against a host that tolerates it → SMP pairing/bonding → require encryption
before accepting HID subscriptions, matching real host expectations.
