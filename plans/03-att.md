# ATT (Attribute Protocol)

Server-only role (peripheral never needs to act as an ATT client). Backed
by the static attribute table defined in `04-gatt-hogp.md`.

## PDUs to implement

- `Exchange MTU Request` → `Exchange MTU Response` (optional — can decline
  to implement and stay at 23-byte default MTU; see `02-l2cap.md`).
- `Read By Group Type Request` → `Read By Group Type Response` — primary
  service discovery (host asks "what services exist").
- `Read By Type Request` → `Read By Type Response` — characteristic
  discovery within a service, and used for reading well-known UUIDs
  directly (e.g. reading Appearance by type instead of by handle).
- `Find Information Request` → `Find Information Response` — descriptor
  discovery (needed so host can find each Report's CCCD/Report Reference
  descriptor handles).
- `Read Request` → `Read Response` — reading a single attribute value by
  handle (Report Map, HID Information, Device Information strings, CCCD
  current value, etc.).
- `Write Request` → `Write Response` — writing CCCD (enable notifications)
  and Protocol Mode.
- `Write Command` (no response) — HID Control Point, Report (Output,
  e.g. Caps Lock LED) writes typically use this.
- `Handle Value Notification` — server-initiated, sent for each key
  report on the Input Report characteristic. No response expected from
  peer (unlike Indication).
- `Error Response` — must return proper error codes (e.g.
  `Invalid Handle`, `Attribute Not Found`, `Insufficient Authentication`)
  rather than silently ignoring malformed requests.

## Explicitly skipped

- `Handle Value Indication`/`Confirmation` — keyboard only needs
  fire-and-forget notifications, not acknowledged indications.
- `Prepare Write Request`/`Execute Write Request` (queued/long writes) —
  no attribute in this GATT DB exceeds a single-write size.
- `Read Blob Request` — only needed for values longer than MTU-1 bytes;
  none of ours are.
- `Read Multiple Request` — optional GATT client convenience, not needed
  server-side.
- Signed Write Command — requires CSRK from bonding; not needed for HID
  output reports at this scope.

## Security gating

- Reads/writes to the Report characteristics (and CCCD) should require an
  encrypted link once SMP pairing is implemented (`05-smp.md`); return
  `Insufficient Authentication` / `Insufficient Encryption` error codes if
  a central attempts access before pairing, matching real host behavior
  expectations.

## Implementation shape

- No need for a generic/dynamic attribute database engine — a fixed array
  of `{handle, uuid, properties, permissions, value_ptr}` records, walked
  linearly for discovery requests, indexed directly by handle for
  read/write. Keep it a compile-time table.
