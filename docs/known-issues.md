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

## Pairing stops at encryption

Legacy Just Works pairing runs to the end of the SMP exchange and settles on a
short term key. The central then sends `LL_ENC_REQ`, which gets
`LL_UNKNOWN_RSP`, so pairing fails there. LL encryption and AES-CCM on the data
path are the remaining work.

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
