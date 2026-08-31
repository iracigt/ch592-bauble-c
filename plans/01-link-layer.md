# Link Layer (LL)

Biggest piece of the whole project. Owns packet framing above the raw PHY,
advertising, connection setup, and the connection's lifetime state machine.

All spec citations are to Bluetooth Core Specification v5.4, cited as
`[6X §a.b, p. NNNN]` = `[Vol 6] Part X, Section a.b`, at the printed spec
page number. Sources in `docs/spec/`:

| Key | File | Contents |
|---|---|---|
| `6B` | `core-v5.4-6B.pdf` | Link Layer Specification — the bulk of this document |
| `6D` | `core-v5.4-6D.pdf` | Message Sequence Charts. Drawn in terms of HCI commands/events, which we do not implement; only the over-the-air PDU ordering is relevant |
| `6E` | `core-v5.4-6E.pdf` | Low Energy Link Layer Security — CCM nonce, counter/encryption blocks, session keys |

Plain-text transcriptions of all three are in `docs/spec/txt/` (produced
with `pdftotext -layout`) for grepping; the PDFs remain authoritative,
particularly for figures and tables, which the text extraction mangles.

Still missing and worth obtaining: **[Vol 6] Part C**, which carries the
CCM sample data / test vectors referenced from [6E §2, p. 3041], and
**[Vol 3] Part H** (SMP cryptographic toolbox) for `05-smp.md`.

## 0. Scope and role

We implement exactly two Link Layer states plus the transitions between
them: **Standby** and **Advertising**, and **Connection state in the
Peripheral role** [6B §1.1, p. 2673]. Connection state entered from
Advertising is always the Peripheral role [6B §1.1, p. 2674]. Central role,
Scanning, Initiating, Synchronization, and Isochronous Broadcasting states
are out of scope.

Devices supporting only some states are not required to support features
used only by unsupported states [6B §1.1.2, p. 2676] — this is the spec
basis for skipping Central-side procedures entirely.

Bit ordering: all LL fields are little-endian, LSB first over the air;
multi-octet fields go least-significant-octet-first, with the sole
exceptions of CRC and MIC [6B §1.2, p. 2676].

### Deviations from `00-overview.md` worth noting

`00-overview.md` states the PHY already handles whitening/CRC/access-address
framing at the bit level. That is assumed here. What remains genuinely in
the Link Layer's scope is *parameterizing* that machinery per packet:
selecting the access address, the CRC init value, and the whitener channel
index for every TX and RX. Section 1 below is written as that parameter
contract, not as a re-implementation.

---

## 1. Framing parameters owned by the LL

The PHY performs, per packet: `encryption → CRC generation → whitening` on
TX and the inverse on RX [6B §3, Fig. 3.1, p. 2746]. The LL must supply
three parameters per packet.

### 1.1 Access Address

- Advertising physical channel packets: fixed `0x8E89BED6`
  (`0b10001110_10001001_10111110_11010110`) [6B §2.1.2, p. 2684].
- Connection packets: the 32-bit `AA` field received in `CONNECT_IND`.

As a Peripheral we never *generate* an access address; the initiator does.
We should still validate the received value against the constraint list in
[6B §2.1.2, p. 2685] (no more than six consecutive zeros or ones; not the
advertising AA nor a one-bit variant of it; not all four octets equal; no
more than 24 transitions; at least two transitions in the most significant
six bits) purely as a sanity check on a malformed or hostile
`CONNECT_IND` — the spec places the generation obligation on the initiator,
so a violation is a peer bug, and the reasonable local action is to ignore
the `CONNECT_IND` and keep advertising.

### 1.2 CRC

24-bit CRC over the PDU, polynomial
`x^24 + x^10 + x^9 + x^6 + x^4 + x^3 + x + 1`, LSB-first, transmitted MSB
first [6B §3.1.1, p. 2746–2747]. Computed *after* encryption on TX
[6B §3.1.1, p. 2746].

Shift-register preset:
- Advertising physical channel PDUs: `0x555555`.
- Data physical channel PDUs: the 24-bit `CRCInit` from `CONNECT_IND`.

RX rule: check access address first; wrong AA ⇒ packet rejected outright.
Wrong CRC ⇒ packet rejected but **still received**, which matters — a
CRC-failed packet still counts for anchor-point resynchronization and for
connection establishment [6B §3.1, p. 2746; §4.5.5, p. 2813; §4.5, p. 2805].

### 1.3 Whitening

7-bit LFSR, polynomial `x^7 + x^4 + 1`, reset per packet. Position 0 = 1;
positions 1..6 = the channel index, MSB in position 1 [6B §3.2,
p. 2747–2748]. Applied to PDU and CRC only — never to preamble or access
address.

The channel index here is the *physical channel index*, not the RF channel
number: 37/38/39 are the primary advertising channels (2402/2426/2480 MHz)
and 0..36 are the general-purpose channels, with a numbering gap where
advertising channel 38 sits [6B §1.4.1, Table 1.3, p. 2681–2682].

### 1.4 PDU headers

**Advertising physical channel PDU header** — 16 bits [6B §2.3, Fig. 2.5,
p. 2689]:

| Field | Bits | Notes |
|---|---|---|
| PDU Type | 4 | `0b0000` ADV_IND, `0b0011` SCAN_REQ, `0b0100` SCAN_RSP, `0b0101` CONNECT_IND [6B Table 2.3, p. 2689] |
| RFU | 1 | |
| ChSel | 1 | Set to 1 only if we support CSA #2. **We set 0.** [6B §2.3.1.1, p. 2691] |
| TxAdd | 1 | 0 = our AdvA is public, 1 = random |
| RxAdd | 1 | Peer address type, where the PDU defines it |
| Length | 8 | Payload octets, valid range 1–255 [6B §2.3, p. 2690] |

**Data physical channel PDU header** — 16 bits (24 with CTEInfo, which we
never send) [6B §2.4, Fig. 2.25 and Table 2.19, p. 2712–2714]:

| Field | Bits | Notes |
|---|---|---|
| LLID | 2 | `0b01` continuation fragment or Empty PDU; `0b10` start of / complete L2CAP message; `0b11` LL Control PDU. `0b00` reserved |
| NESN | 1 | Next Expected Sequence Number [6B §4.5.9] |
| SN | 1 | Sequence Number [6B §4.5.9] |
| MD | 1 | More Data [6B §4.5.6] |
| CP | 1 | CTEInfo Present — **always 0 for us** |
| RFU | 2 | |
| Length | 8 | Payload **plus MIC if present**; payload ≤ 251 octets, MIC is 4 [6B §2.4, p. 2713] |

Constraints we must honor: an LL Control PDU shall never have `Length = 0`
[6B §2.4.2, p. 2715]; an `LLID = 0b10` PDU shall not have `Length = 0` and
should not have it < 4 [6B §2.4.1, p. 2714].

---

## 2. Internal state

State is grouped by lifetime. Everything in "per-connection" is reset or
re-derived on each new connection.

### 2.1 Persistent / device-scope

| Variable | Type | Source / notes |
|---|---|---|
| `deviceAddress` | 48-bit | Public, or random **static**: two MSBs = `0b11`, random part not all-zero and not all-one, fixed until power cycle [6B §1.3.2.1, p. 2678] |
| `deviceAddressIsRandom` | bool | Drives `TxAdd` |
| `featureSet` | 64-bit | See §8. Shall not change while any connection exists [6B §4.6, p. 2844] |
| `llVersion`, `companyId`, `subVersion` | 1/2/2 octets | For `LL_VERSION_IND` [6B §2.4.2.13, p. 2721] |

### 2.2 Advertising state

| Variable | Notes |
|---|---|
| `advInterval` | Multiple of 0.625 ms, 20 ms … 10485.759375 s [6B §4.4.2.2.1, p. 2763] |
| `advChannelMap` | Subset of {37, 38, 39}; used channel indices |
| `advDelay` | Fresh pseudo-random 0–10 ms per advertising event [6B §4.4.2.2.1, p. 2763] |
| `advData` | ≤ 31 octets [6B §2.3.1.1, p. 2692] |
| `scanRspData` | ≤ 31 octets [6B §2.3.2.2, p. 2700] |
| `currentAdvChannel` | Position within the event |
| `nextAdvEventTime` | `= previousStart + advInterval + advDelay` |

### 2.3 Per-connection — negotiated parameters

Parsed from `CONNECT_IND` `LLData` (22 octets) [6B §2.3.3.1, Fig. 2.13,
p. 2702]:

| Field | Width | Derived value |
|---|---|---|
| `AA` | 4 oct | connection access address |
| `CRCInit` | 3 oct | CRC preset |
| `WinSize` | 1 oct | `transmitWindowSize = WinSize × 1.25 ms` |
| `WinOffset` | 2 oct | `transmitWindowOffset = WinOffset × 1.25 ms` |
| `Interval` | 2 oct | `connInterval = Interval × 1.25 ms` |
| `Latency` | 2 oct | `connPeripheralLatency = Latency` |
| `Timeout` | 2 oct | `connSupervisionTimeout = Timeout × 10 ms` |
| `ChM` | 5 oct | `channelMap`, bit *n* = channel index *n*; bits 37–39 RFU |
| `Hop` | 5 bit | `hopIncrement`, valid range 5–16 [6B §2.3.3.1, p. 2703] |
| `SCA` | 3 bit | `centralSCA`, worst-case ppm per Table 2.11 [6B p. 2703] |

`SCA` encoding [6B Table 2.11, p. 2703]: 0→500, 1→250, 2→150, 3→100, 4→75,
5→50, 6→30, 7→20 ppm (worst case of each band).

Validation to perform on receipt, before accepting the connection:
- `connInterval` a multiple of 1.25 ms in 7.5 ms … 4.0 s [6B §4.5.1,
  p. 2807].
- `connSupervisionTimeout` a multiple of 10 ms in 100 ms … 32.0 s, and
  strictly greater than `(1 + connPeripheralLatency) × connSubrateFactor ×
  connInterval × 2` (with `connSubrateFactor = 1`) [6B §4.5.2, p. 2811].
- `transmitWindowSize` a multiple of 1.25 ms in 1.25 ms …
  min(10 ms, `connInterval` − 1.25 ms); `transmitWindowOffset` a multiple
  of 1.25 ms in 0 … `connInterval` [6B §4.5.3, p. 2812].
- `hopIncrement` in 5..16.
- `channelMap` has at least 2 used channels [6B §4.5.8.1, p. 2816].

### 2.4 Per-connection — running state

| Variable | Init | Notes |
|---|---|---|
| `connEventCounter` | 0 at first connection event | 16-bit, +1 per connection event **even if we do not listen**, wraps 0xFFFF→0x0000 [6B §4.5.1, p. 2807] |
| `lastUnmappedChannel` | 0 for the first connection event | CSA #1 [6B §4.5.8.2, p. 2817] |
| `numUsedChannels`, `remappingTable[]` | from `channelMap` | used channels, ascending [6B §4.5.8.2, p. 2817] |
| `transmitSeqNum` (SN) | 0 on entering Connection state | [6B §4.5.9, p. 2825] |
| `nextExpectedSeqNum` (NESN) | 0 on entering Connection state | [6B §4.5.9, p. 2825] |
| `lastTxPdu` | — | retained verbatim for retransmission |
| `anchorPoint` | first packet received in the transmit window | regardless of CRC validity [6B §4.5.5, p. 2813] |
| `connectionEstablished` | false | true once *any* data channel packet received, CRC valid or not [6B §4.5, p. 2805] |
| `T_LLconnSupervision` | reset on entering Connection state | [6B §4.5.5, p. 2813] |
| `peripheralLatencyEnabled` | false | may only be used after receiving a packet with `NESN = 1` [6B §4.5.5, p. 2814] |
| `connSubrateFactor` / `connContinuationNumber` | 1 / 0 | fixed; we do not declare Connection Subrating [6B §4.5.1, p. 2808] |
| `connMaxTxOctets`/`RxOctets` | 27 | no DLE [6B §4.5.10, Table 4.6, p. 2828] |
| `connRemoteMaxTxOctets`/`RxOctets` | 27 | [6B §4.5.10, p. 2830] |
| `connMaxTxTime`/`RxTime` | 328 µs | LE 1M, no DLE, no CTE [6B Table 4.6, p. 2828] |
| `versionIndSent` / `versionIndReceived` | false | at most one `LL_VERSION_IND` queued per connection [6B §5.1.5, p. 2868] |
| `featureExchangeDone` | false | gates CtrData > 26 octets [6B §4.5.11, p. 2831] |
| `peerFeatureSet` | unknown | cached per connection |

### 2.5 Per-connection — LLCP engine state

| Variable | Notes |
|---|---|
| `activeProcedure` | At most one locally initiated procedure at a time, per connection [6B §5, p. 2859] |
| `T_PRT` | Procedure response timeout, 40 s [6B §5.2, p. 2899] |
| `T_terminate` | Started when `LL_TERMINATE_IND` queued; initial value = `connSupervisionTimeout` [6B §5.1.6, p. 2869] |
| `pendingInstantProcedure` | Instant + parameters for a pending connection or channel-map update |

### 2.6 Per-connection — encryption state

| Variable | Notes |
|---|---|
| `encryptionState` | `off` / `starting` / `on` (plus `pausing` if the Pause procedure is implemented) |
| `SKD_C`, `IV_C` | 8 / 4 octets, from `LL_ENC_REQ` |
| `SKD_P`, `IV_P` | 8 / 4 octets, locally generated random |
| `SK` (session key) | 128-bit, `AES-128(LTK, SKD)` [6B §5.1.3.1, p. 2865; 6E §2.4, p. 3044] |
| `IV` | 8 octets, `IV_P ‖ IV_C`; feeds nonce octets 5–12 [6E §2.1, p. 3042] |
| `txPacketCounter`, `rxPacketCounter` | 39-bit each, one per role; zeroed at the first encrypted PDU of the encryption start procedure; not incremented on retransmission [6E §2.1, p. 3042] |
| `LTK` | supplied by SMP — see `05-smp.md` |

---

## 3. Top-level state machine

```
                 +-----------+
      power on → |  Standby  | ←──────────────────┐
                 +-----------+                    │
                       │ host enables advertising │
                       ▼                          │ adv disabled
               +---------------+                  │ / conn lost
               |  Advertising  |──────────────────┤ / terminated
               +---------------+                  │
                       │ valid CONNECT_IND        │
                       │ addressed to us          │
                       ▼                          │
        +--------------------------------+        │
        | Connection (Peripheral role)   |────────┘
        +--------------------------------+
```

Standby transmits and receives nothing and can be entered from any state
[6B §1.1, p. 2673]. On connection loss or completed termination, the LL
shall exit Connection state and transition to Standby [6B §4.5.12,
p. 2831–2832]; our policy is then to re-enter Advertising.

---

## 4. Advertising

### 4.1 Event type and PDUs

We use the **connectable and scannable undirected** event type, i.e.
`ADV_IND` [6B §4.4.2.3, p. 2767]. This event type permits exactly two
responses: `SCAN_REQ` and `CONNECT_IND` [6B Table 4.2, p. 2761]. Any other
PDU received in the event shall be ignored [6B §4.4.2, p. 2761].

**`SCAN_RSP` is mandatory, not optional.** `ADV_IND` is by definition
scannable, and on receiving a `SCAN_REQ` carrying our device address from a
scanner allowed by the advertising filter policy, the advertiser *shall*
reply with `SCAN_RSP` on the same channel index [6B §4.4.2.3, p. 2767].
`ScanRspData` may be empty (0 octets) [6B §2.3.2.2, p. 2700], so this costs
a fixed 6-octet payload plus the T_IFS turnaround, but the response path
must exist. (The only way to advertise connectably without being scannable
is the connectable-undirected event type, which requires
`ADV_EXT_IND`/`AUX_ADV_IND` — explicitly out of scope.)

`ADV_NONCONN_IND` is not needed for a keyboard.

### 4.2 PDU layouts

`ADV_IND` payload: `AdvA` (6 octets) ‖ `AdvData` (0–31 octets)
[6B §2.3.1.1, Fig. 2.6, p. 2692]. `TxAdd` indicates whether `AdvA` is
public (0) or random (1). `ChSel` = 0 (no CSA #2).

`SCAN_REQ` payload (received): `ScanA` (6) ‖ `AdvA` (6) [6B §2.3.2.1,
Fig. 2.10, p. 2699]. `TxAdd` = scanner address type, `RxAdd` = our address
type.

`SCAN_RSP` payload (sent): `AdvA` (6) ‖ `ScanRspData` (0–31)
[6B §2.3.2.2, Fig. 2.11, p. 2700].

`CONNECT_IND` payload (received): `InitA` (6) ‖ `AdvA` (6) ‖ `LLData` (22)
[6B §2.3.3.1, Fig. 2.12, p. 2701].

AdvData content (Flags, Appearance, Local Name) is a GAP-level concern —
see `04-gatt-hogp.md`. Format is defined in [Vol 3] Part C, Section 11
[6B §2.3, p. 2690].

### 4.3 Advertising event structure and timing

Per advertising event:

1. For each used primary advertising channel index in {37, 38, 39}:
   a. Transmit `ADV_IND` (whitened with that channel index).
   b. Switch to RX on the **same** channel index [6B §4.4.2.3, p. 2767]
      and listen for a response starting at T_IFS.
   c. On `SCAN_REQ` addressed to us: transmit `SCAN_RSP` at T_IFS, then
      either advance to the next channel or close the event.
   d. On `CONNECT_IND` addressed to us: close the advertising event and
      enter Connection state (§5).
   e. Otherwise advance to the next channel index.
2. Event closes after one `ADV_IND` has been sent on each used channel
   index [6B §4.4.2, p. 2760].

Timing requirements:

- **T_IFS = 150 µs**, measured end-of-last-bit to start-of-first-bit
  [6B §4.1.1, p. 2750]. Our `SCAN_RSP` transmission is governed by the
  *active* clock accuracy: ±50 ppm drift, and each instantaneous timing
  within 2 µs of the average — i.e. the packet starts at 150 ± 2 µs
  [6B §4.2.1, p. 2752]. This is a hard real-time constraint on the
  RX-decode → TX-arm path and should drive the radio driver design.
- Time between the start of two consecutive `ADV_IND` PDUs within one
  event ≤ 10 ms; the event must close within the advertising interval
  [6B §4.4.2.3, p. 2768].
- `T_advEvent = advInterval + advDelay`, `advDelay` re-randomized in
  0–10 ms per event [6B §4.4.2.2.1, p. 2763]. Interval and `advDelay`
  are timed to *sleep* clock accuracy: ±500 ppm, ±16 µs instantaneous
  [6B §4.2.2, p. 2752–2753].
- When listening for `SCAN_REQ`/`CONNECT_IND` we must also allow for our
  own receive-clock inaccuracy and for range delay: listen ≈ 2·D·4 ns
  beyond the nominal latest arrival for a peer up to D metres away
  [6B §4.2.3, p. 2753].

### 4.4 Address filtering

Minimum viable filter policy: process `SCAN_REQ` / `CONNECT_IND` only if
the `AdvA` field matches our device address *and address type* — address
comparison always includes the type [6B §1.3, p. 2677]. A full Filter
Accept List [6B §4.3.1, p. 2757] is not required; a Link Layer that only
supports non-connectable/non-scannable advertising may skip filtering
entirely, but we are connectable, so the address match above is the floor.

---

## 5. Connection establishment (Peripheral role)

### 5.1 Entry

On receiving a `CONNECT_IND` containing our device address from an allowed
initiator, exit Advertising and enter Connection state in the Peripheral
role [6B §4.4.2.3, p. 2767–2768; §4.5.5, p. 2813].

At entry:
- Reset `T_LLconnSupervision` [6B §4.5.5, p. 2813].
- Set `transmitSeqNum = nextExpectedSeqNum = 0` [6B §4.5.9, p. 2825].
- Set `connEventCounter = 0` for the first connection event, and
  `lastUnmappedChannel = 0` [6B §4.5.1, p. 2807; §4.5.8.2, p. 2817].
- Connection is **created** but not **established**; it becomes
  established when the first data physical channel packet is received,
  valid CRC or not [6B §4.5, p. 2805].
- The connection uses the **LE 1M PHY** in both directions, since it was
  created via `CONNECT_IND` on the primary advertising channel
  [6B §4.5, p. 2805].
- CSA #1 applies because our `ChSel` is 0 [6B §4.5, p. 2806].

Ignore a `CONNECT_IND` from a device we are already connected to
[6B §4.5, p. 2806].

### 5.2 Transmit window

The first connection event's transmit window starts at
`transmitWindowDelay + transmitWindowOffset` after the **end of the packet
containing the `CONNECT_IND`**, and lasts `transmitWindowSize`
[6B §4.5.3, p. 2811–2812].

`transmitWindowDelay = 1.25 ms` for `CONNECT_IND` [6B §4.5.3, p. 2812].

The Central's first packet may extend past the end of the window, so we
must not stop the receiver at `receiveWindowEnd` mid-packet [6B §4.5.5,
p. 2813].

The first packet received in Connection state — access address match is
sufficient, CRC need not be valid — sets the anchor point for the first
connection event and thereby all subsequent event timing [6B §4.5.5,
p. 2813].

If nothing is received in a transmit window, retry: the next transmit
window starts `connInterval` after the start of the previous one, with the
same `transmitWindowSize`; advance the data channel index per CSA #1 and
increment `connEventCount` [6B §4.5.5, p. 2813–2814].

### 5.3 Window widening

While listening we must widen the receive window by `windowWidening =
transmitterAllowance + receiverAllowance`, where

```
transmitterAllowance = (txCA / 1e6) × (receiveWindowEnd − timeOfLastSync) + J µs
```

with `J = 16` when the sleep clock applies and `J = 2` when the active
clock applies [6B §4.2.4, p. 2754]. `receiverAllowance` covers our own
clock error over the same span.

Parameters per activity [6B Table 4.1, p. 2754]:

| Activity | `txCA` | `timeOfLastSync` | Window |
|---|---|---|---|
| Connection setup (first transmit windows) | `SCA` field of the `CONNECT_IND` | start of the `CONNECT_IND` packet | start … end of transmit window |
| Receiving the next connection event | current `centralSCA` | last anchor point where a packet was received from the Central | scheduled anchor point (a point, not a span) |
| Adjacent packets within one connection event | 50 ppm | end of the previous packet | T_IFS after `timeOfLastSync` |

Note the `centralSCA` values in Table 2.11 are *worst case per band*; using
the band's upper bound is the safe reading [6B §4.2.2, p. 2752].

We must resynchronize the anchor point at **every** connection event where
we receive a packet from the Central, regardless of CRC match
[6B §4.5.7, p. 2815].

Hard limit: if `windowWidening` reaches `(connInterval ÷ 2) − T_IFS`, the
connection should be considered lost [6B §4.2.4, p. 2756]. This is a real
termination path, not a theoretical one, for long connection intervals with
a poor peripheral clock — implement it as an explicit check.

Our own transmit timing obligation as Peripheral, in the absence of a Sleep
Clock Accuracy Update procedure, is ±500 ppm or better [6B §4.2.2,
p. 2752].

---

## 6. Connection events and channel hopping

### 6.1 Channel selection — CSA #1

At the start of each connection event [6B §4.5.8.2, p. 2817]:

```
unmappedChannel = (lastUnmappedChannel + hopIncrement) mod 37
if unmappedChannel ∈ channelMap:
    dataChannelIndex = unmappedChannel
else:
    remappingIndex   = unmappedChannel mod numUsedChannels
    dataChannelIndex = remappingTable[remappingIndex]   # used channels, ascending
```

`lastUnmappedChannel` is set to `unmappedChannel` when the connection event
closes — note it tracks the **unmapped** value, not the remapped one
[6B §4.5.8.2, p. 2817]. It is 0 for the first connection event.

The same data channel index is used for every packet in the event
[6B §4.5.1, p. 2806].

### 6.2 Event structure

- The Central transmits first, at the anchor point; the Peripheral listens
  there [6B §4.5.1, p. 2807].
- The Peripheral **shall always send a packet if it receives a packet from
  the Central**, regardless of CRC validity — except after the consecutive
  invalid-CRC condition in §6.4 [6B §4.5.1, p. 2806]. This is why the empty
  PDU (`LLID = 0b01`, `Length = 0`) exists and why the TX path must be able
  to produce one with no queued data.
- When determining where a received packet ends, `Length` and `CP` in the
  header are assumed correct even on CRC failure [6B §4.5.1, p. 2806].
- Alternate TX/RX at T_IFS = 150 ± 2 µs for the whole event, active clock
  accuracy [6B §4.1.1, p. 2750; §4.2.1, p. 2752].

### 6.3 `connEventCounter`

16-bit, 0 at the first connection event, +1 per connection event, wrapping
0xFFFF → 0x0000. **Incremented for all connection events, even those where
we do not listen and even where the Central did not transmit**
[6B §4.5.1, p. 2807]. It is the reference for LLCP instants (§7.6), so
drift here breaks connection updates.

### 6.4 Closing the event

- If neither device set `MD`, the Peripheral's packet closes the event.
  If either set `MD`, the Central may continue and the Peripheral should
  listen after sending [6B §4.5.6, Table 4.4, p. 2814–2815].
- Failure to receive a packet, **or two consecutive packets with invalid
  CRC**, closes the event [6B §4.5.6, p. 2815].
- The Central guarantees the event closes at least T_IFS before the next
  anchor point [6B §4.5.1, p. 2807]; we do not have to enforce this, but
  scheduling should assume it.

### 6.5 Peripheral latency

`connPeripheralLatency` is the number of consecutive connection events the
Peripheral need not listen for [6B §4.5.1, p. 2808]. Constraints:

- We shall be active in **every** connection event until we receive a
  packet from the Central with `NESN = 1` [6B §4.5.5, p. 2814].
- If we receive a valid packet at a (subrated) connection event, we shall
  listen at every continuation event before the next one; with
  `connSubrateFactor = 1` and `connContinuationNumber = 0` this collapses
  to the plain case [6B §4.5.1, p. 2809].
- If we do *not* receive a valid packet after applying latency, we should
  stop applying latency until we hear from the Central again [6B §4.5.1,
  p. 2809].
- Irrespective of latency or scheduling conflicts, we shall listen at least
  once within each supervision timeout period [6B §4.5.1, p. 2809].

For a first implementation, honoring latency is optional (listening more
often than required is always spec-legal). Skipping it costs power, not
correctness. Implement it after the connection is stable.

### 6.6 Supervision timeout and connection loss

Two distinct rules [6B §4.5.2, p. 2810–2811]:

1. **Before establishment**: if `T_LLconnSupervision` reaches
   `6 × connInterval`, the connection may be considered lost; if the
   connection is not established after 6 connection events, it **shall** be
   considered lost. Because a CRC-failed packet establishes the connection,
   establishment can happen without the timer being reset.
2. **After establishment**: if, outside a connection event,
   `T_LLconnSupervision` reaches `connSupervisionTimeout`, the connection
   shall be considered lost.

The timer is reset on reception of any **valid** packet on the ACL
[6B §4.5.2, p. 2810]. Note the asymmetry with anchor resynchronization,
which happens on *any* packet including CRC failures — these are two
separate triggers off the same RX event.

Additional loss triggers:
- `windowWidening ≥ (connInterval ÷ 2) − T_IFS` [6B §4.2.4, p. 2756].
- `T_PRT` reaching 40 s [6B §5.2, p. 2899].
- Instant in the past on `LL_CONNECTION_UPDATE_IND` [6B §5.5.1, p. 2901].
- Unexpected data PDU during the encryption start/pause procedure
  [6B §5.1.3.1, p. 2866].

On loss: send and receive nothing further on the connection, exit
Connection state, transition to Standby [6B §4.5.12, p. 2831].

---

## 7. Acknowledgment, flow control, and LLCP

### 7.1 ARQ — `SN` / `NESN`

Stop-and-wait, one bit each way [6B §4.5.9, p. 2825–2826]:

**Transmit side**
- New PDU: set header `SN = transmitSeqNum`.
- Retransmitted PDU: `LLID`, `SN`, `CP`, and payload shall be byte-identical
  to the last PDU sent. Do not touch `SN`.
- Always set header `NESN = nextExpectedSeqNum`.

**On receiving a PDU**
- If received `NESN == transmitSeqNum`: our last PDU was **not** acked —
  resend it.
- If received `NESN != transmitSeqNum`: our last PDU was acked — increment
  `transmitSeqNum`, and a new PDU may be sent.
- If received `SN != nextExpectedSeqNum`: this is a retransmission — do not
  change `nextExpectedSeqNum`, and **ignore the payload** (dedupe)
  [6B §4.5.9, p. 2826].
- If received `SN == nextExpectedSeqNum`: new PDU — `nextExpectedSeqNum`
  *may* be incremented (see flow control below).

**On CRC failure**: do not change `nextExpectedSeqNum` (so the peer will
resend), and do not change `transmitSeqNum` — the peer's `NESN` cannot be
trusted, so our last PDU must be retransmitted [6B §4.5.9, p. 2826].

`SN`, `NESN`, and `MD` shall be used from every received data PDU that
passed CRC [6B §4.5.9, p. 2826].

### 7.2 Flow control

Deliberately failing to increment `nextExpectedSeqNum` — e.g. when no
receive buffer is free — is the sanctioned flow control mechanism; the peer
will resend later [6B §4.5.9.1, p. 2827].

### 7.3 `MD` bit

Set `MD = 1` when we have another PDU queued after the one being sent. See
§6.4 for the closing semantics.

### 7.4 PDU length limits

Without the LE Data Packet Length Extension feature: payload ≤ 27 octets,
packet time ≤ 328 µs, in both directions, for the whole connection
[6B §4.5.10, Table 4.6, p. 2828; p. 2830]. `connRemoteMaxTxOctets` and
`connRemoteMaxRxOctets` are 27 for a new connection [6B §4.5.10, p. 2830].
27 octets is ample for HID keyboard reports over a 23-octet default ATT MTU
(see `02-l2cap.md`).

LL Control PDUs are exempt from those limits [6B §4.5.10, p. 2831], but a
separate rule applies: we shall not transmit an LL Control PDU with a
`CtrData` field longer than 26 octets until a Feature Exchange procedure
has completed on the connection [6B §4.5.11, p. 2831]. Our largest
`CtrData` is `LL_ENC_REQ` at 22 octets (received, not sent) and
`LL_FEATURE_RSP` at 8, so this never binds — but it is worth an assertion.

### 7.5 LLCP engine rules

- Only one locally initiated LL control procedure at a time per connection.
  A new one shall not start until the previous one completes. We may,
  however, initiate a procedure while responding to a peer-initiated one
  [6B §5, p. 2859].
- The ACL Termination procedure may be initiated at any time, even with
  another procedure active [6B §5, p. 2859].
- If the peer responds `LL_UNKNOWN_RSP` with `UnknownType` equal to our
  opcode, the procedure terminates at that point [6B §5, p. 2859].
- **`T_PRT` = 40 s.** Reset and started on procedure initiation; reset by
  *each* LL Control PDU queued for transmission; stopped on completion.
  Reaching 40 s ⇒ connection lost. Does not apply to the Connection Update
  or Channel Map Update procedures [6B §5.2, p. 2898–2899].
- Prioritization of LL Control vs LL Data PDUs is implementation-specific
  [6B §5, p. 2859]; control PDUs first is the sane default.

### 7.6 Procedures with instants

`LL_CONNECTION_UPDATE_IND` and `LL_CHANNEL_MAP_IND` carry a 2-octet
`Instant` = the `connEventCount` at which the change applies. Comparisons
are mod 65536 [6B §5.5, p. 2900].

Peripheral obligations [6B §5.5.1, p. 2901]:
- If `(Instant − connEventCount) mod 65536 < 32767` and `Instant !=
  connEventCount`: listen to **all** connection events until either the
  Central has confirmed receipt of our acknowledgment or `connEventCount ==
  Instant`. Peripheral latency is suspended for this window.
- If `(Instant − connEventCount) mod 65536 ≥ 32767` (instant is in the
  past): for `LL_CONNECTION_UPDATE_IND` the connection **shall** be
  considered lost; for others it may be. On loss, transition to Standby
  with error code Instant Passed (`0x28`).

### 7.7 Procedure collisions

Two procedures are incompatible if both involve an instant [6B §5.3,
p. 2899]. As Peripheral, if we initiated procedure A and receive an
incompatible procedure B from the Central:
- If the Central has already sent a PDU as part of A, exit to Standby.
- Otherwise, handle the Central-initiated procedure B and take no further
  action on A except processing the Central's rejection.

Since the only instant-bearing procedures are Central-initiated
(`LL_CONNECTION_UPDATE_IND`, `LL_CHANNEL_MAP_IND`) and we never originate
one, collisions are structurally unreachable in our design. Documenting the
rule is enough; no code is required.

---

## 8. Feature set

`FeatureSet` is a 64-bit mask; 1 = supported [6B §4.6, p. 2844]. It shall
not change while a connection exists. If the peer indicates via feature
exchange or `LL_UNKNOWN_RSP` that it does not support a procedure, we shall
not use that procedure [6B §4.6, p. 2844].

Bits we set [6B Table 4.7, p. 2845–2846]:

| Bit | Feature | Set? | Consequence |
|---|---|---|---|
| 0 | LE Encryption | **1** | Obligates `LL_ENC_REQ`/`RSP`, `LL_START_ENC_REQ`/`RSP`, **`LL_PAUSE_ENC_REQ`/`RSP`**, and both the Encryption Start *and* Encryption Pause procedures [6B §4.6.1, p. 2847] |
| 1 | Connection Parameters Request procedure | 0 | Would also obligate Extended Reject Indication [6B §4.6.2, p. 2847] |
| 2 | Extended Reject Indication | 0 | Without it we use `LL_REJECT_IND`, not `LL_REJECT_EXT_IND` |
| 3 | Peripheral-initiated Features Exchange | 0 | We never send `LL_PERIPHERAL_FEATURE_REQ` |
| 4 | LE Ping | 0 | "O" in Send-to-Peer, so 0 is always legal; skips `LL_PING_REQ`/`RSP` and Authenticated Payload Timeout [6B §4.6.5, p. 2847] |
| 5 | LE Data Packet Length Extension | 0 | 27-octet payloads throughout |
| 6 | LL Privacy | 0 | "O"; no RPA generation/resolution |
| 8, 11 | LE 2M PHY, LE Coded PHY | 0 | LE 1M only |
| 14 | Channel Selection Algorithm #2 | 0 | Must match `ChSel = 0` in `ADV_IND` |
| all others | — | 0 | |

Note the **Encryption Pause** obligation attached to bit 0. The original
draft of this plan omitted it. Two honest options: implement
`LL_PAUSE_ENC_REQ`/`RSP` and the pause procedure [6B §5.1.3.2, p. 2866], or
respond `LL_UNKNOWN_RSP` and accept the non-compliance. Hosts do initiate
key refresh in practice (see [6D §6.10, p. 2986]); the pause procedure is
small (four PDUs, no new crypto — it re-enters the start procedure), so
implement it.

---

## 9. Message inventory

### 9.1 Advertising physical channel

| PDU | Direction | Notes |
|---|---|---|
| `ADV_IND` (`0b0000`) | TX | Every advertising event, per used channel |
| `SCAN_REQ` (`0b0011`) | RX | Ignore unless `AdvA` matches us |
| `SCAN_RSP` (`0b0100`) | TX | Mandatory reply at T_IFS; `ScanRspData` may be empty |
| `CONNECT_IND` (`0b0101`) | RX | Ignore unless `AdvA` matches us |

All other advertising PDU types (`ADV_DIRECT_IND`, `ADV_NONCONN_IND`,
`ADV_SCAN_IND`, and every extended/`AUX_*` type) are neither sent nor
processed. Reserved PDU types shall not be sent and shall be ignored on
receipt [6B §2.3, p. 2690].

### 9.2 Data physical channel — LL Data PDUs

| PDU | Direction | Notes |
|---|---|---|
| Empty PDU (`LLID=0b01`, `Length=0`) | TX, RX | Keep-alive / bare acknowledgment |
| L2CAP start / complete (`LLID=0b10`) | TX, RX | `Length ≥ 4` in practice |
| L2CAP continuation (`LLID=0b01`, `Length>0`) | TX, RX | Only if an L2CAP PDU exceeds 27 octets |

Each new L2CAP PDU shall start a new over-the-air packet, and L2CAP PDU
boundaries shall be preserved on delivery upward [6B §4.5.17, p. 2844].

### 9.3 Data physical channel — LL Control PDUs

| Opcode | PDU | We send | We receive | Notes |
|---|---|---|---|---|
| `0x00` | `LL_CONNECTION_UPDATE_IND` | no | **yes** | Instant-bearing; Peripheral shall not send [6B §5.1.1, p. 2860] |
| `0x01` | `LL_CHANNEL_MAP_IND` | no | **yes** | Instant-bearing; Peripheral shall not send [6B §5.1.2, p. 2862] |
| `0x02` | `LL_TERMINATE_IND` | **yes** | **yes** | `CtrData` = 1-octet ErrorCode |
| `0x03` | `LL_ENC_REQ` | no | **yes** | `Rand`(8) ‖ `EDIV`(2) ‖ `SKD_C`(8) ‖ `IV_C`(4) |
| `0x04` | `LL_ENC_RSP` | **yes** | no | `SKD_P`(8) ‖ `IV_P`(4) |
| `0x05` | `LL_START_ENC_REQ` | **yes** | no | No `CtrData`; sent unencrypted |
| `0x06` | `LL_START_ENC_RSP` | **yes** | **yes** | No `CtrData`; both encrypted |
| `0x07` | `LL_UNKNOWN_RSP` | **yes** | **yes** | `UnknownType` = offending opcode |
| `0x08` | `LL_FEATURE_REQ` | no | **yes** | `FeatureSet`(8) = Central's |
| `0x09` | `LL_FEATURE_RSP` | **yes** | no | See §10.2 for the octet-0 rule |
| `0x0A` | `LL_PAUSE_ENC_REQ` | no | **yes** | Required by feature bit 0 |
| `0x0B` | `LL_PAUSE_ENC_RSP` | **yes** | **yes** | Required by feature bit 0 |
| `0x0C` | `LL_VERSION_IND` | **yes** | **yes** | `Version`(1) ‖ `Company_Identifier`(2) ‖ `Subversion`(2) |
| `0x0D` | `LL_REJECT_IND` | **yes** | no | 1-octet ErrorCode; used in encryption failure paths |
| everything else | — | no | **yes** | Answer with `LL_UNKNOWN_RSP` |

**Catch-all rule**: an LL Control PDU that is unsupported or reserved for
future use shall be answered with `LL_UNKNOWN_RSP` carrying the received
opcode — never silently dropped [6B §2.4.2, p. 2717]. This includes
`LL_LENGTH_REQ`, `LL_PHY_REQ`, `LL_CONNECTION_PARAM_REQ`, `LL_PING_REQ`,
`LL_MIN_USED_CHANNELS_IND`, `LL_CTE_REQ`, `LL_CLOCK_ACCURACY_REQ`,
`LL_SUBRATE_REQ`, and the CIS/power-control family — all of which real
hosts do send. This dispatch default is load-bearing for interoperability.

An LL Control PDU received with the wrong length or invalid `CtrData` may
be processed with an implementation-specific interpretation; if we choose
not to, we shall answer `LL_UNKNOWN_RSP` or (where the procedure allows)
`LL_REJECT_IND` [6B §2.4.2, p. 2717]. Simplest consistent policy: strict
length check, `LL_UNKNOWN_RSP` on mismatch.

---

## 10. LL control procedures — required behavior

### 10.1 Version Exchange [6B §5.1.5, p. 2868]

- At most one `LL_VERSION_IND` shall be queued per connection.
- On receiving `LL_VERSION_IND`: if we have not already sent one, send ours.
  If we have, do **not** send another.
- Procedure completes when we have received the peer's `LL_VERSION_IND`.

Most centrals initiate this immediately after connection; `versionIndSent`
and `versionIndReceived` must both be tracked.

### 10.2 Feature Exchange [6B §5.1.4.1, p. 2867]

Central sends `LL_FEATURE_REQ` with `FeatureSet_C`. We respond
`LL_FEATURE_RSP` where:
- **octet 0** = `FeatureSet_USED` = bitwise AND of the least significant
  octets of `FeatureSet_C` and our `FeatureSet_P`;
- **octets 1–7** = the corresponding octets of our own `FeatureSet_P`.

That asymmetry in octet 0 is easy to get wrong. Procedure completes at the
Central when it receives our response. Set `featureExchangeDone` on send.

We never send `LL_PERIPHERAL_FEATURE_REQ` (feature bit 3 not declared).

### 10.3 Connection Update [6B §5.1.1, p. 2859–2862]

Receive-only. On `LL_CONNECTION_UPDATE_IND`:
- Apply §7.6 instant rules; treat a past instant as connection loss with
  error `0x28`.
- Listen to every connection event from receipt until the instant.
- At the instant, adopt `connIntervalNEW`, `connPeripheralLatencyNEW`,
  `connSupervisionTimeoutNEW`.
- A new transmit window applies, starting `connIntervalOLD +
  transmitWindowOffset` after the anchor point of the connection event
  *before* the instant, with the given `transmitWindowSize`. Apply window
  widening across it [6B Table 4.1, p. 2754]. If we first receive the PDU
  *on* the instant, we may use that packet directly as the new anchor point
  and ignore the offset/size [6B §5.1.1, p. 2861].
- Reset `T_LLconnSupervision` at the start of the transmit window
  [6B §5.1.1, p. 2861].
- The first packet from the Central after the instant defines the new
  anchor point.
- No `T_PRT` applies to this procedure [6B §5.2, p. 2898].

Because we do not declare Connection Parameters Request, a Peripheral
wanting to *propose* parameters must use the L2CAP LE Signaling channel
[6B §5.1.1, p. 2860] — out of scope here; see `02-l2cap.md` if this is ever
wanted.

### 10.4 Channel Map Update [6B §5.1.2, p. 2862]

Receive-only. At the instant, `channelMap := channelMapNEW`.
**`lastUnmappedChannel` shall not be reset** — only the map changes, and
the new map is used for remapping from that event onward [6B §5.1.2,
p. 2862]. Rebuild `remappingTable` and `numUsedChannels`. No `T_PRT`.

### 10.5 ACL Termination [6B §5.1.6, p. 2869]

**Sending**: queue `LL_TERMINATE_IND` with an ErrorCode ([Vol 1] Part F),
start `T_terminate = connSupervisionTimeout`, and keep retransmitting until
acknowledged or the timer expires; then exit to Standby.

**Receiving**: send the acknowledgment (an empty PDU suffices), then exit
Connection state and transition to Standby [6B §5.1.6, p. 2869; 6D §6.11,
p. 2987].

May be initiated at any time, including with another procedure active.

### 10.6 Encryption Start [6B §5.1.3.1, p. 2863–2866]

Peer-initiated only. The `LTK` comes from SMP (`05-smp.md`).

Sequence (Peripheral column), matching [6D §6.6, Fig. 6.8, p. 2983]:

1. Receive `LL_ENC_REQ` (`Rand`, `EDIV`, `SKD_C`, `IV_C`).
2. Generate `SKD_P` (64-bit) and `IV_P` (32-bit) as random numbers meeting
   [Vol 2] Part H, Section 2.
3. Finalize the current data PDU (and optionally other queued ones). Once
   those are acknowledged, until the procedure completes, send **only**
   empty PDUs, `LL_TERMINATE_IND`, and PDUs required by this procedure.
4. Send `LL_ENC_RSP` (`SKD_P`, `IV_P`).
5. Compose `SKD = SKD_P ‖ SKD_C` and `IV = IV_P ‖ IV_C`, where the least
   significant octet of `SKD_C` is the least significant octet of `SKD` and
   the most significant octet of `SKD_P` is the most significant octet of
   `SKD`; likewise for `IV` [6B §5.1.3.1, p. 2864–2865].
6. If no LTK is available: send `LL_REJECT_IND` with ErrorCode PIN or Key
   Missing (`0x06`); the procedure completes for us when the Central
   acknowledges it, and the link stays unencrypted [6B §5.1.3.1, p. 2865].
   If this start procedure follows a Pause procedure and no LTK is
   available, we shall instead run ACL Termination with `0x06`.
   If we did not support encryption at all we would reject with Unsupported
   Remote Feature (`0x1A`) — not applicable, since we declare bit 0.
7. Otherwise `SK = AES-128(LTK, SKD)` [6B §5.1.3.1, p. 2865].
8. Send `LL_START_ENC_REQ` **unencrypted**, and arm the receiver to accept
   an **encrypted** response.
9. Receive `LL_START_ENC_RSP` (encrypted) from the Central; transmit our
   own `LL_START_ENC_RSP` **encrypted**.
10. The procedure completes for us on receipt of the Central's
    `LL_START_ENC_RSP`. Note the asymmetry: three `LL_START_ENC_*` PDUs
    total, and the *Peripheral* sends the last one.

Failure rule: after we have received `LL_ENC_REQ`, receiving any unexpected
data physical channel PDU means we shall immediately exit Connection state
to Standby, reporting Connection Terminated Due to MIC Failure (`0x3D`)
[6B §5.1.3.1, p. 2866].

Also: after sending `LL_ENC_RSP` we may receive an `LL_UNKNOWN_RSP`
corresponding to an earlier control PDU of ours, and should **not**
disconnect on it [6B §5.1.3.1, p. 2864].

### 10.7 Encryption Pause [6B §5.1.3.2, p. 2866–2867]

Peer-initiated. On `LL_PAUSE_ENC_REQ`:

1. Finalize/flush queued data PDUs; thereafter send only empty PDUs,
   `LL_TERMINATE_IND`, and procedure PDUs.
2. Send `LL_PAUSE_ENC_RSP` **encrypted**; arm the receiver for an
   **unencrypted** packet.
3. Receive the Central's unencrypted `LL_PAUSE_ENC_RSP`; from then on send
   unencrypted too.
4. Run the Encryption Start procedure (§10.6) to re-key. The pause
   procedure completes when that encapsulated start procedure completes.

Same `0x3D` failure rule on an unexpected PDU [6B §5.1.3.2, p. 2867].
See [6D §6.10, Fig. 6.12, p. 2986] for the full PDU ordering.

---

## 11. Encryption of data PDUs (AES-CCM)

### 11.1 Scope of encryption

Rules from [6B §2.4, p. 2712–2713] and [6E §1, p. 3038]:

- When encryption is enabled, **all** data physical channel PDUs with a
  non-zero length payload shall be encrypted and authenticated.
- MIC **shall not** be included on an unencrypted connection, or on an
  encrypted connection when the payload length is zero — i.e. **empty PDUs
  are never encrypted or MIC'd**. Common bring-up bug.
- The MIC is computed over the PDU **payload plus the first octet of the
  header** (with some bits masked, §11.4). Encryption is then applied to
  **payload and MIC**. The header itself is never encrypted.
- The over-the-air `Length` field counts payload **plus** the 4-octet MIC.
- Encryption precedes CRC generation; CRC is computed over the encrypted
  PDU [6B §3.1.1, p. 2746].

### 11.2 Algorithm parameters

CCM per IETF RFC 3610 with AES-128 (FIPS-197) [6E §1, p. 3038]:

| Parameter | Value |
|---|---|
| `M` (MIC / authentication field length) | 4 octets |
| `L` (length field length) | 2 octets |
| Nonce length | 13 octets |
| Session key `SK` | `AES-128(LTK, SKD)` [6B §5.1.3.1, p. 2865; 6E §2.4, p. 3044] |

Note the spec's renaming: RFC 3610's block cipher key `K` is our *session
key*, and RFC 3610's `MAC` is the *MIC* [6E §1, p. 3038].

### 11.3 Nonce

13 octets, little-endian throughout [6E §2.1, Table 2.1, p. 3041]:

| Octet | Contents |
|---|---|
| 0–3 | `packetCounter[31:0]`, least significant octet first |
| 4 | bits 6–0 = `packetCounter[38:32]`; **bit 7 = `directionBit`** |
| 5–12 | `IV[63:0]`, least significant octet first |

`directionBit` = **1** for PDUs sent by the Central, **0** for PDUs sent by
the Peripheral [6E §2.1, p. 3042]. So for us: `0` when encrypting our TX,
`1` when decrypting the Central's PDUs.

`IV` = `IV_P ‖ IV_C` as assembled in §10.6, and is common to both roles
[6E §2.1, p. 3042]. A new `IV` is used every time encryption is started or
restarted, which is exactly why the Pause procedure (§10.7) re-runs the
start procedure rather than reusing state.

### 11.4 packetCounter discipline

One `packetCounter` **per role** for the ACL [6E §2.1, p. 3041] — i.e. two
independent 39-bit counters, ours for TX and the Central's for RX.

Per [6E §2.1, p. 3042]:
- Set to zero for the **first encrypted data PDU sent during the encryption
  start procedure**. Note the phrasing: the counter is anchored to the
  encryption start procedure, not to connection entry. On our side that
  first encrypted PDU is our `LL_START_ENC_RSP` (§10.6 step 9).
- Incremented by one for **each new** data PDU that is encrypted.
- **Not incremented for retransmissions.** This falls out of [6B §4.5.9,
  p. 2825]: a retransmitted PDU is byte-identical to the original,
  including its MIC, so it must reuse its original nonce.

Both counters restart at zero when a new session key takes effect after a
pause/restart.

The RX counter is maintained by *us* tracking the peer's transmissions — it
is not carried in the packet. Combined with the "no increment on
retransmission" rule, this means the receive path must decide *before*
choosing a nonce whether an incoming PDU is new or a retransmission, which
is exactly the `SN != nextExpectedSeqNum` test from §7.1. Sequencing:
classify by `SN` first, then decrypt with the appropriate counter value.

### 11.5 Block construction

**B0** (first counter-mode block, for the MIC) [6E §2.2, Table 2.2,
p. 3043]:

| Offset | Size | Value |
|---|---|---|
| 0 | 1 | `Flags` = `0x49` |
| 1–13 | 13 | Nonce (`Nonce0` at offset 1 … `Nonce12` at offset 13) |
| 14 | 1 | `Length[MSO]` = `0x00` |
| 15 | 1 | `Length[LSO]` = payload length |

The length here is the **payload length excluding the MIC** — not the
over-the-air `Length` header field, which includes it. Off-by-four here is
a silent MIC mismatch.

**B1** (additional authenticated data) [6E §2.2, Table 2.3, p. 3043]:

| Offset | Size | Value |
|---|---|---|
| 0 | 1 | `AAD_Length[MSO]` = `0x00` |
| 1 | 1 | `AAD_Length[LSO]` = `0x01` |
| 2 | 1 | AAD = PDU header octet 0 with `NESN`, `SN`, `MD` masked to zero |
| 3–15 | 13 | zero padding — never transmitted |

Given the header bit layout in §1.4 (`LLID` bits 0–1, `NESN` bit 2, `SN`
bit 3, `MD` bit 4, `CP` bit 5, RFU bits 6–7), the mask is
`headerOctet0 & 0xE3`. Masking those three bits is what makes the MIC
survive retransmission and acknowledgment changes. `LLID` **is** authenticated,
so an attacker cannot reclassify a data PDU as a control PDU.

Subsequent B blocks carry the payload, per the CCM specification.

**Ai** (keystream blocks) [6E §2.3, Table 2.4, p. 3044]:

| Offset | Size | Value |
|---|---|---|
| 0 | 1 | `Flags` = `0x01` |
| 1–13 | 13 | Nonce |
| 14 | 1 | `i[MSO]` |
| 15 | 1 | `i[LSO]` |

`A0` encrypts/decrypts the MIC; `A1` the first 16 octets of payload;
further blocks the remainder. With a 27-octet maximum payload we need at
most `A0`..`A2`.

### 11.6 Authentication failure

On MIC failure in a received data PDU, the connection **shall be considered
lost**, with error code Connection Terminated due to MIC Failure (`0x3D`)
[6E §1, p. 3038]. Follow the §6.6 loss path: stop transmitting, exit to
Standby. The peer detects the loss via its own supervision timeout — we do
**not** send `LL_TERMINATE_IND` [6E §1, p. 3038].

Authentication is independent of the LL acknowledgment scheme and does not
have to complete before the packet is acknowledged [6E §1, p. 3038]. This
is a useful latitude: the T_IFS-bounded response can be an acknowledgment
emitted before AES has finished, with the MIC-failure teardown following.

---

## 12. Explicitly skipped

- Extended and periodic advertising PDUs (`ADV_EXT_IND`, `AUX_*`),
  advertising sets, `AdvDataInfo`.
- `ADV_DIRECT_IND`, `ADV_NONCONN_IND`, `ADV_SCAN_IND`.
- LE 2M and LE Coded PHY; `LL_PHY_REQ`/`RSP`/`UPDATE_IND` and the PHY
  Update procedure.
- Channel Selection Algorithm #2.
- Central role: Scanning, Initiating, and all Central-originated procedures.
- Data Length Extension (`LL_LENGTH_REQ`/`RSP`) — 27-octet payload suffices.
- Connection Parameters Request procedure and `LL_REJECT_EXT_IND`.
- LE Ping / Authenticated Payload Timeout.
- Connection Subrating (`connSubrateFactor` fixed at 1).
- Constant Tone Extension (`CP` always 0), CIS/BIS/isochronous anything.
- LL Privacy, Resolving List, resolvable private addresses.
- Filter Accept List (address-match filtering only).
- Sleep Clock Accuracy Update, Minimum Number of Used Channels, Channel
  Classification reporting, Power Control.

Every skipped *received* control PDU is handled by the `LL_UNKNOWN_RSP`
catch-all in §9.3.

---

## 13. Suggested test order

1. **Advertise.** `ADV_IND` on 37/38/39 with correct `advDelay` jitter,
   whitening per channel index, `ChSel = 0`. Verify with a phone scanner
   (nRF Connect or similar) before writing any connection code.
2. **Scan response.** Confirm `SCAN_REQ` → `SCAN_RSP` within T_IFS ± 2 µs.
   A sniffer capture is the only reliable way to check the turnaround; an
   app-level scanner will show the scan response data but not the timing.
3. **Accept `CONNECT_IND`.** Verify the parsed `LLData` against a sniffer
   capture, then hold the connection open with empty-PDU keep-alive only.
   Confirm CSA #1 channel sequence matches the sniffer's, and that no
   supervision timeout occurs for 30+ seconds.
4. **Establishment edge cases.** Force a missed first transmit window and
   confirm we recover on the next one with the correct channel index and
   incremented `connEventCount`. Confirm the pre-establishment 6-event
   rule fires when the Central never transmits.
5. **ARQ.** Deliberately drop/corrupt packets and verify retransmission,
   `SN`/`NESN` advance, and payload dedupe on a repeated `SN`.
6. **`LL_VERSION_IND` / `LL_FEATURE_REQ`.** Verify the octet-0 AND rule in
   `LL_FEATURE_RSP` and the send-at-most-once rule for `LL_VERSION_IND`.
7. **`LL_UNKNOWN_RSP` catch-all.** Confirm a real host's unsupported
   control PDUs (typically `LL_LENGTH_REQ`, `LL_PHY_REQ`,
   `LL_PERIPHERAL_FEATURE_REQ`) all get answered and the connection
   survives.
8. **`LL_CONNECTION_UPDATE_IND`.** Most hosts issue one shortly after
   connecting. Verify instant handling, the new transmit window, and
   supervision-timer reset.
9. **Termination.** Both directions, including `T_terminate` expiry.
10. **L2CAP/ATT** on top (`02-l2cap.md`) once the raw connection is stable
    and long-lived.
11. **Encryption last**, after ATT/GATT notifications already work
    unencrypted against a permissive test host. Sub-order within this step:
    a. Validate the CCM primitive offline against the sample data in
       [Vol 6] Part C §1 and §1.2 (referenced from [6E §2, p. 3041]) —
       obtain that part first. Getting nonce endianness, the `0xE3` AAD
       mask, and the payload-length-excluding-MIC rule right on paper is
       far cheaper than debugging them over the air.
    b. Then the `LL_ENC_REQ` → `LL_START_ENC_RSP` handshake, checking the
       unencrypted/encrypted transition points in §10.6 steps 8–10.
    c. Then sustained encrypted traffic, specifically exercising a
       retransmission to confirm the packet counter does **not** advance.
    d. Then the Pause/restart procedure (§10.7), confirming both counters
       reset and a fresh `IV` is used.
