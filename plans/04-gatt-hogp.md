# GATT Database & HOGP (HID over GATT Profile)

Static, hardcoded attribute table — no dynamic service registration
engine needed. Design it once as a fixed handle layout.

## GAP Service (UUID 0x1800)

- Device Name (0x2A00) — readable, e.g. "Bauble Keyboard".
- Appearance (0x2A01) — `0x03C1` (HID Keyboard category).
- (Peripheral Preferred Connection Parameters optional — skip unless a
  host complains about connection interval.)

## HID Service (0x1812) — HOGP core

- **HID Information** (0x2A4A) — read-only, fixed 4-byte value: bcdHID
  (e.g. 0x0111), country code (0x00), flags (RemoteWake / NormallyConnectable
  bits — set NormallyConnectable at minimum).
- **Report Map** (0x2A4B) — read-only, the fixed HID report descriptor
  bytes describing a standard 8-byte boot-keyboard-style input report
  (modifier byte + reserved + 6 keycodes) and an output report byte
  (LEDs: Num/Caps/Scroll Lock etc.).
- **HID Control Point** (0x2A4C) — write-without-response only; accept
  Suspend (0) / Exit Suspend (1), can be a no-op stub beyond ack'ing.
- **Protocol Mode** (0x2A4E) — read/write-without-response; always report
  "Report Protocol Mode" (value 1); Boot Protocol Mode is out of scope, so
  reject or ignore switches to Boot Mode (or simply always answer 1).
- **Report** (0x2A4D) — Input Report instance:
  - Properties: Read, Notify.
  - CCCD (0x2902) sibling descriptor — host writes 0x0001 here to enable
    notifications; this is the actual "subscribe" mechanism.
  - Report Reference descriptor (0x2908) — declares Report ID + Report
    Type (Input = 1), must match the Report Map's report ID scheme.
- **Report** (0x2A4D) — Output Report instance (optional but expected by
  many hosts for LED state):
  - Properties: Read, Write, Write Without Response.
  - Report Reference descriptor — Report Type Output (2).

## Battery Service (0x180F)

- Battery Level (0x2A19) — read + notify, single byte percentage. Include
  even though "optional" — several hosts (notably macOS/iOS) behave better
  or show battery UI when present; low cost to implement (can hardcode a
  reasonable value or wire to real ADC later).

## Device Information Service (0x180A)

- PnP ID (0x2A50) — vendor ID source, vendor ID, product ID, product
  version. Needed for correct OS driver/HID matching in some stacks.
- Manufacturer Name String (0x2A29) — optional nicety.

## GAP-level advertising payload contents

(Sent by the Link Layer, defined here since it's GATT/GAP-driven data):
- AD Type Flags (0x01): LE General Discoverable, BR/EDR Not Supported.
- AD Type Appearance (0x19): same 0x03C1 keyboard value.
- AD Type Complete/Shortened Local Name (0x09/0x08): device name, trimmed
  to fit remaining space in the 31-byte advertising payload.

## Handle layout

Assign fixed handles at compile time, grouped by service, in the order
above (GAP → HID → Battery → Device Info), leaving small gaps between
services only if you expect to add characteristics later — otherwise pack
tightly since this is a static table with no runtime "service changed"
support.

## Explicitly skipped

- Boot Keyboard Input/Output Report characteristics (0x2A22/0x2A32) — only
  matter for BIOS/pre-boot HID; can add later if a specific host demands
  it, but not required for any mainstream OS in Report Protocol Mode.
- Service Changed characteristic / GATT Service (0x1801) — table never
  changes at runtime, no bonded-host cache invalidation needed.
- Any second/extra Report Map complexity (mouse, consumer control keys,
  multiple interfaces) — single fixed 8-byte keyboard report only, per
  the "minimum subset" goal.
