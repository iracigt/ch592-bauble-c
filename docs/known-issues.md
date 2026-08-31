# Known issues

Running list of things that work but should not, or do not work yet.

## Connection events need a 1 ms receive lead

`CONN_RX_LEAD_US` in `ble.c` is 1000 us. That is how early the anchor timer has
to fire for the receiver to be listening before the central's packet starts;
400 us misses every event after the first. A radio warm-up alone should not
cost that much, so something in the interrupt path is slow -- most likely
`ble.c` running from flash rather than `__HIGH_CODE`. Worth measuring and
tightening, since the lead is paid as receive time on every connection event.

## Only one reception per receive window

`rf_on_rx_done()` can turn the radio around or end the sequence, but cannot ask
to keep listening. Any packet in the advertising receive window therefore ends
it, including another device's traffic and noise that fails CRC.

## Pairing is Just Works only, and nothing is kept

Legacy pairing with a temporary key of zero, so there is no protection against
a man in the middle. Bonding is declined, so the key is thrown away with the
connection and a reconnection runs in the clear until the central pairs again.
LE Secure Connections needs P-256, which the hardware does not help with.

## Encrypted frames have four bytes less room

The check takes four of the twenty-seven payload bytes, so an ATT response is
capped at nineteen bytes once the link is encrypted rather than the twenty-three
the MTU promises. Nothing the server holds is that large yet. Fragmenting
L2CAP frames across data PDUs is the real fix.

## Requests that arrive too early are dropped

`conn_on_rx_done()` only dispatches when `tx_len == 0`. A request that arrives
before the previous response has been acknowledged is discarded and reported as
`BLE_STATUS_ERROR`.

## Advertising interval overshoots

A 100 ms interval measures 103.8 ms on air. The per-channel time is added to
the interval rather than absorbed into it.

## The random source is a stand-in

`rand32()` in `aes.c` is an LFSR stirred with the RSSI of received packets. No
hardware entropy source has been found on this part yet. Pairing runs, but the
random values it commits to are guessable.

## Bring-up counters are scaffolding

`ble_counters_t` has grown a set of counters that exist only for debugging
(`rx_crc_ok`/`bad`, `last_hdr`, `win_timeouts`, `connect_seen`, `conn_misses`).
They should go once the stack is trusted.

## The RF2 enable bits are unexplained

`rf_start_tx()` and `rf_start_rx()` set `RF->RF2 |= 0x330000` (bits 16, 17, 20,
21) because `rf_cancel()` clears them with `RF2 &= 0xffcdffff` before every
operation. Dropping the re-set was measured A-B-A: with it the adapter finds us
at -52 dBm, without it neither a scanner nor a sniffer sees anything in 35 s,
while the link layer keeps running unchanged (same interrupt widths, same
advertising interval). So the bits act somewhere in the radio path alone. What
each of the four does, and whether all four are needed, is unknown.
