# minichlink silently drops the final partial page when flashing (CH592)

## Summary

`minichlink -w <image> flash` writes only whole 256-byte sectors. When the image
length is not a multiple of 256, the trailing partial sector is silently
discarded: the tool prints `Image written.` and exits successfully, but those
bytes never reach flash.

For an 8940-byte image, exactly 8704 bytes (`0x2200`, 34 × 256) are written and
the final 236 bytes are missing.

## Why this is easy to miss

Three things conspire to hide it:

1. **No diagnostic.** The write reports success. Nothing indicates truncation.
2. **The lost region does not look blank.** Unwritten CH592 flash does not read
   back as `0xFF`. After a whole-chip erase, the unwritten tail reads as the
   repeating pattern `a9 bd f9 f3` (`0xf3f9bda9`), which looks like plausible
   data rather than an obviously erased region.
3. **The truncated bytes are the ones that matter most.** Linkers place `.data`
   initializers at the very end of the image, so the dropped tail is typically
   exactly the initial values of statics. Code and rodata are unaffected, so the
   firmware boots and mostly works.

The failure therefore appears as initialized statics coming up with garbage,
arbitrarily far from anything to do with flashing.

### The symptom that led us here

A Rust/embassy firmware for CH592 hung on its first `Timer::after`. The cause
was the embassy systick time driver's queue, a
`Mutex<CriticalSectionRawMutex, RefCell<Queue>>` living at the start of `.data`.
Its `RefCell` borrow flag should be zero at boot; it came up as `0xf3f9bda9`, so
the first `borrow_mut()` panicked with a double borrow. Since the project used
`panic-halt`, the panic was silent and presented as a hang inside the timer
driver.

The startup code was correct and did copy `.data` from flash faithfully — it
copied garbage, because the initializers were never flashed.

## Environment

| | |
|---|---|
| Tool | `minichlink` from ch32fun; binary built 2026-01-03 (the tool reports no version string) |
| Programmer | WCH-LinkE, firmware `LinkE version 2.18` |
| Target | CH592, 448 kB flash, `sector_size = 256` per `minichlink/chips.c` |
| Host | Linux |

## Minimal reproduction

This needs no compiler or toolchain — just a binary whose length is not a
multiple of 256. `-b` is deliberately omitted so the board never executes the
test pattern.

```bash
# 8940 bytes = 34 full 256-byte sectors + 236 bytes
python3 -c "open('pattern.bin','wb').write(bytes((i*7+3)&0xff for i in range(8940)))"

minichlink -E                          # whole-chip erase
minichlink -w pattern.bin flash        # prints "Image written."
minichlink -r readback.bin 0x0 8940

cmp pattern.bin readback.bin
```

**Expected:** the files match.

**Actual:** they differ from offset 8704 (`0x2200`) to the end of the image.

```
$ cmp pattern.bin readback.bin
pattern.bin readback.bin differ: byte 8705, line 1
```

Bytes 0..8703 are written correctly. From `0x2200` onward the image contains
`03 0a 11 18 1f 26 2d 34 3b 42 49 50 ...` while flash reads
`a9 bd f9 f3 a9 bd f9 f3 a9 bd f9 f3 ...`.

## Confirming the granularity is 256 bytes

Padding the same firmware to 8960 bytes — a multiple of 256, but deliberately
*not* a multiple of 512 — is written completely:

```bash
riscv64-elf-objcopy -O binary --pad-to 8960 firmware.elf pad8960.bin
minichlink -E
minichlink -w pad8960.bin flash -b
minichlink -r rb.bin 0x0 8960
cmp pad8960.bin rb.bin        # no differences
```

So the boundary is 256 bytes, matching `sector_size` for CH592, and not a larger
transfer or erase granularity.

## Workaround

Pad the image up to a sector boundary before flashing. The image is linked at
address 0, so the padded size doubles as the `--pad-to` address:

```bash
objcopy -O binary firmware.elf firmware.bin
size=$(stat -c%s firmware.bin)
padded=$(( (size + 255) / 256 * 256 ))
objcopy -O binary --pad-to "$padded" firmware.elf firmware.bin
minichlink -w firmware.bin flash -b
```

## Likely cause

Unverified — the installed binary predates the source checkout inspected here
(it does not emit the debug line that `LEWriteBinaryBlob` currently prints), so
this is a reading of current source rather than of the binary that reproduced
the bug.

In `minichlink/pgm-wch-linke.c`, `LEWriteBinaryBlob` computes a sector-rounded
`padlen` and correctly pads the final short sector with `0xff` before the bulk
transfer:

```c
int padlen = ((len-1) & (~(iss->sector_size-1))) + iss->sector_size;
...
for( pplace = 0; pplace < padlen; pplace += iss->sector_size )
```

However, the length announced to the programmer in the preceding command packet
is the *unpadded* `len`:

```c
char rksbuff[11] = { 0x81, 0x01, 0x08,
                    (uint8_t)(address_to_write >> 24), ...
                    // Length to write
                    (uint8_t)(len >> 24), (uint8_t)(len >> 16),
                    (uint8_t)(len >> 8), (uint8_t)(len & 0xff) };
```

If the on-probe flash loader commits only whole sectors of the announced length,
it would write `floor(len / 256) * 256` bytes and drop the remainder — which is
exactly what is observed (8940 → 8704). Sending `padlen` as the length, since
the data stream is already padded to that size, looks like the corresponding
fix.

## Suggested resolution

Either send the padded length so the full image is committed, or — failing that
— have `minichlink` warn when an image length is not a multiple of the target's
`sector_size`, so the truncation is not silent.
