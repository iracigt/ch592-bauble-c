#!/bin/sh
#
# Blink the LED by writing the state characteristic over an encrypted link.
#
# Pairs with the board and then writes 0x01 and 0x00 to the state
# characteristic in turn, which the application maps onto the LED. Everything
# after pairing is encrypted, so a blink that keeps time is an end to end check
# of the link layer, of AES-CCM in both directions, and of the GATT server.
#
# The board throws its keys away when the connection drops, so the pairing and
# the writes have to happen in one bluetoothctl session, which is why this
# feeds a command stream rather than calling bluetoothctl once per write.
#
# Writes closer together than about half a second come back as
# org.bluez.Error.Failed, which is the dropped-early-request issue in
# docs/known-issues.md rather than anything to do with encryption. The default
# period leaves room for that; shorten it and the test starts failing.
#
# Usage: ./blink-test.sh [address] [blinks] [half-period seconds]

set -e

ADDR=${1:-C0:05:04:03:02:01}
BLINKS=${2:-10}
PERIOD=${3:-1.0}

CHAR=/org/bluez/hci0/dev_$(echo "$ADDR" | tr ':' '_')/service0007/char0008
LOG=$(mktemp)
trap 'rm -f "$LOG"' EXIT

# A bond left over from a previous run would make the central reconnect with a
# key the board no longer has
bluetoothctl -- remove "$ADDR" 2>&1 > /dev/null || true
sleep 3

commands() {
    echo "scan on"
    sleep 8
    echo "pair $ADDR"
    sleep 2
    echo "menu gatt"
    echo "select-attribute $CHAR"
    sleep 2

    i=0
    while [ "$i" -lt "$BLINKS" ]; do
        echo "write 0x01"
        sleep "$PERIOD"
        echo "write 0x00"
        sleep "$PERIOD"
        i=$((i + 1))
    done

    echo "quit"
}

echo "pairing with $ADDR and blinking $BLINKS times..."
commands | bluetoothctl > "$LOG" || true

# bluetoothctl reports everything on stdout and always exits zero, so the
# result has to be read out of what it said
clean=$(sed 's/\x1b\[[0-9;]*m//g' "$LOG")

if ! echo "$clean" | grep -q "Pairing successful"; then
    echo "FAIL: pairing did not succeed" >&2
    echo "$clean" | grep -iE "pair|fail|error" >&2
    exit 1
fi

writes=$(echo "$clean" | grep -c "Attempting to write")
want=$((BLINKS * 2))
if [ "$writes" -lt "$want" ]; then
    echo "FAIL: $writes of $want writes went out" >&2
    exit 1
fi

if echo "$clean" | grep -qiE "Failed to write|Error"; then
    echo "FAIL: a write was rejected" >&2
    echo "$clean" | grep -iE "Failed to write|Error" >&2
    exit 1
fi

echo "OK: paired and made $writes encrypted writes"
