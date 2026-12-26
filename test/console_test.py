"""PC side of the console test. Flash console_test, then run:

    python console_test.py COM3

Needs pyserial. The last case makes the board panic, so reset it before running again.
"""
import re
import sys
import time

import serial

EOT = b"\x04"
s = serial.Serial(sys.argv[1], 921600, timeout=0.1)
passed = failed = 0


def read_case(limit=3.0, end=EOT):
    got, start = b"", time.time()
    while not got.endswith(end) and time.time() - start < limit:
        got += s.read(max(1, s.in_waiting))
    return got[:-1] if end == EOT and got.endswith(EOT) else got


def check(name, ok, got):
    global passed, failed
    passed, failed = passed + bool(ok), failed + (not ok)
    print("PASS " if ok else "FAIL ", name, "" if ok else repr(got[-200:]))


def case(name, keys, want):
    s.write(keys)
    got = read_case()
    check(name, got == want, got)


# Get in step, whatever the board has printed so far.
s.reset_input_buffer()
s.write(b"?")
if not read_case().endswith(b"?"):
    sys.exit("no answer: is console_test on the board?")

case("no input returns -1 at once", b"e", b"-1")
case("line endings", b"n", b"one\r\ntwo\r\nthree\r\nfour\r\n")
case("mute stops stdout, not stderr", b"m", b"aerr1bc0")
case("column count", b"c", b"\rabc3\r\n0")
case("repeat", b"r", b"-----\r\n===")
case("line", b"lhello\r", b"hello\r\n[5|hello|1]")
case("empty line", b"l\r", b"\r\n[0||1]")
case("backspace and delete", b"labc\b\x7fd\r", b"abc\b \b\b \bd\r\n[2|ad|1]")
case("backspace on empty", b"l\b\r", b"\r\n[0||1]")
case("length limit", b"l0123456789AB\r", b"0123456789\r\n[10|0123456789|1]")
case("Ctrl-X clears", b"lab\x18c\r", b"ab\b \b\b \bc\r\n[1|c|1]")
case("ESC cancels", b"lab\x1b", b"ab\b \b\b \b<Cancel>\r\n[-1||1]")
case("Ctrl-C is silent", b"lab\x03", b"ab[-2||1]")

# Up to three tries: the probe's serial link to the PC can drop a byte by itself.
want = b"".join(b"%04d ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz\r\n" % i for i in range(1000))
for attempt in range(3):
    s.write(b"b")
    got = read_case(5)
    if re.fullmatch(re.escape(want) + rb"\d+", got):
        break
    print("NOTE   60 KB run damaged:", len(got), "bytes received, about", len(want) + 3, "expected")
check("60 KB of printf arrives complete", got.startswith(want), got)
print("       took", got[len(want):].decode("ascii", "replace"), "ms")

s.write(b"q")
got = read_case()
us = int(got.split(b"\n")[-1] or b"999999")
check("a 71-character printf does not wait for the wire (under 500 us)", us < 500, got)
print("       took", us, "us; sending it takes about 780 us")

data = bytes(33 + i % 90 for i in range(600))
s.write(b"w")
got = read_case(end=b"go")
s.write(data)
got = read_case()
check("600 characters kept while the program is busy", got == b"%d,%d,0" % (600, sum(data)), got)

s.write(b"P")
got = read_case(1)
check("panic text gets out with interrupts off", got == b"before\r\n\r\n*** PANIC ***\r\n\r\ntest 42\r\n", got)

print("=== %d passed, %d failed" % (passed, failed))
sys.exit(failed != 0)
