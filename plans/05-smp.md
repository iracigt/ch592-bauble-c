# SMP (Security Manager Protocol)

Needed because most modern hosts (Windows, macOS, Android) will not accept
HID input from an unencrypted/unbonded link, or won't let the user enable
notifications at all until paired. Budget real time for this layer.

## Pairing method

- **Just Works** only — no I/O capability (no display, no keyboard entry
  on the peripheral side beyond the HID reports themselves, no OOB
  channel). This is the correct/only sensible method for a keyboard with
  no other input mechanism during pairing.
- Prefer **LE Secure Connections** (uses P-256 ECDH) over Legacy Pairing:
  modern hosts prefer it and some flag/refuse legacy-only devices.
  Requires implementing P-256 key exchange plus the SC confirm/random
  flow. Legacy pairing (STK derivation via TK=0 for Just Works) is
  simpler to implement first and useful as a fallback/bring-up path, but
  plan to add LE Secure Connections before calling this "done."

## SMP PDUs to implement

- `Pairing Request` (received from central) / `Pairing Response` (sent) —
  negotiate IO capability (`NoInputNoOutput`), OOB flag (none), auth
  requirements (Bonding flag set, SC flag set once LE Secure Connections
  is implemented), key size, key distribution flags.
- Legacy: `Pairing Confirm` / `Pairing Random` exchange (both directions)
  to derive STK with TK=0 for Just Works.
- LE Secure Connections: `Pairing Public Key` exchange (P-256), `Pairing
  Confirm`/`Pairing Random` per SC state machine, `Pairing DHKey Check`.
- `Pairing Failed` — must send/handle for any negotiation mismatch or
  abort.
- Key distribution phase: distribute/receive `Encryption Information`
  (LTK), `Master Identification` (EDIV/Rand), `Identity Information` (IRK,
  optional), `Identity Address Information` (optional), `Signing
  Information` (CSRK, optional — skip since Signed Write isn't used).
  As peripheral, minimum required distribution is the LTK (+ EDIV/Rand
  for legacy resume) so the central can re-encrypt on reconnect.

## Bonding storage

- Persist per-bonded-central: LTK, EDIV, Rand (legacy) or just LTK (SC —
  EDIV/Rand are zero), and the central's identity (address or IRK) so a
  reconnect can be matched to stored keys.
- On reconnect: central sends `LL_ENC_REQ` with EDIV/Rand (or the SC
  marker); look up stored LTK, respond via `LL_ENC_RSP` and complete
  `LL_START_ENC_REQ/RSP` per `01-link-layer.md` without repeating the full
  SMP pairing dance.
- Single-bond storage is sufficient for v1 (one host at a time); a real
  product would support a small bond list with slot management, but
  that's beyond "minimum subset."

## Sequencing with the Link Layer

1. Connection established (unencrypted).
2. Central initiates SMP pairing over L2CAP CID 0x0006.
3. Pairing completes; LTK distributed and stored.
4. Central sends `LL_ENC_REQ`; peripheral responds `LL_ENC_RSP`, both
   sides complete `LL_START_ENC`; link is now encrypted (AES-CCM, see
   `01-link-layer.md`).
5. Only after encryption is active should the ATT server allow
   CCCD writes / Report notifications (gate per `03-att.md`'s security
   section).

## Explicitly skipped

- Passkey Entry / Numeric Comparison / OOB pairing methods — no display
  or extra input channel exists to support them.
- CSRK / Signed Write support — not used by this HID implementation.
- Multi-bond management UI/eviction policy — single bond slot is enough
  for v1.
