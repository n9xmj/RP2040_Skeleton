"""Test of the skeleton itself, over its console: menu, logging, tick, automation console.

    python skeleton_test.py COM3

Flash RP2040_Skeleton first. Needs pyserial. Works with Debug and Release builds.
"""
import os
import re
import sys
import time

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "scripts", "hil"))
from acon import AutomationConsole

passed = failed = 0


def check(name, ok, got=""):
    global passed, failed
    passed, failed = passed + bool(ok), failed + (not ok)
    print("PASS " if ok else "FAIL ", name, "" if ok else repr(got))


con = AutomationConsole(sys.argv[1]).open()


def keys(text, quiet=0.15):
    """Send keys, return everything printed until the line has been quiet for a while."""
    con.drain()
    con.write_raw(text)
    got, last = b"", time.time()
    while time.time() - last < quiet:
        n = con.ser.in_waiting
        if n:
            got, last = got + con.ser.read(n), time.time()
    return got.decode("ascii", "replace")


keys("\x1b\x1b\x1b\r")                  # to the top menu, whatever state it was in

# Menu
got = keys("\r")
check("Enter prints the menu", "Main Menu" in got and "[s] Status" in got, got)
check("unknown key is reported", "Selection [z] not recognized" in keys("z"))
check("stray bytes from the port are ignored", keys(b"\xc0\xff\x80") == "", got)
got = keys("k")
check("submenu opens", "KEY_LIST_FUNCTION demo" in got, got)
got = keys("20x1F4\r") + keys("\r")
check("submenu edits a value", "Edit test value 2 = 500" in got, got)
got = keys("\x1b")
check("ESC returns to the main menu", "Main Menu" in got, got)


# Tick and jobs: count against the microsecond timer, over three seconds
def status():
    m = re.search(r"Up (\d+) ms, (\d+) periodic ticks, (\d+) jobs run", keys("s"))
    return [int(v) for v in m.groups()] if m else [0, 0, 0]


keys("b"), keys("0"), keys("\x1b")      # blink demo off: it adds jobs too
up1, ticks1, jobs1 = status()
time.sleep(3)
up2, ticks2, jobs2 = status()
check("one tick per millisecond", up2 - up1 > 2900 and abs((up2 - up1) - (ticks2 - ticks1)) <= 1,
      (up2 - up1, ticks2 - ticks1))
check("one periodic job per second, none from blink at 0", jobs2 - jobs1 == ticks2 // 1000 - ticks1 // 1000, (jobs2 - jobs1, ticks1, ticks2))

# Blink demo: menu
got = keys("b")
check("blink menu shows it is off", "LED blink demo" in got and "Off\r\n" in got, got)
check("[=] is mentioned but not listed", "[+] or [=] Faster\r\n[-] Slower\r\n[0] Off\r\n" in got, got)
got = keys("+") + keys("+") + keys("=") + keys("-")
check("blink faster, [=] and slower", re.findall(r"every (\d+) ms", got) == ["500", "250", "125", "250"], got)
got = keys("i70000\r") + keys("junk\r") + keys("100\r")
check("blink interval typed in", got.count("Invalid value") == 2 and "Toggling every 100 ms" in got, got)
keys("\x1b")

# Logging
got = keys("q", quiet=0.5)
debug = "LOG_LEVEL = 5" in got
print("       this is a", "Debug" if debug else "Release", "build")
times = [int(a) * 1000 + int(b) for a, b in re.findall(r"\((\d+)\.(\d{3})\) \[SYSTEM\] timestamp check", got)]
check("tagged log line", ("[SYSTEM] LOGCT: tag color, value = 42" in got) == debug, got)
check("log timestamps advance", (len(times) == 2 and 250 <= times[1] - times[0] <= 260) if debug else not times, times)
check("QUIET class prints nothing", "you should NOT see this" not in got, got)
check("RPRINTF in every build", "RPRINTF: unconditional" in got, got)

# Automation console, driven by a host
con.drain()
f = con.enter()
check("script session starts", f.raw == "=~,V1", f)
f = con.command("V")
check("identity", f.ok and "RP2040_Skeleton" in f.fields, f.fields)
f = con.command("@,12,ab,text")
check("arguments", f.raw == "=@,12,ab,text", f)
f = con.command("$hello,100% world")
check("raw line", f.raw == "=$hello,100% world", f)


# Blink demo: automation console. The LED level is read back from the pin.
def blink(cmd="B"):
    return con.command(cmd).tokens


check("blink reads the menu's setting", blink()["I"] == 100)
for ms in (100, 7, 1):
    blink("B,%X" % ms)
    a, ta = blink(), time.time()
    time.sleep(2)
    b, tb = blink(), time.time()
    want, n = (tb - ta) * 1000 / ms, b["C"] - a["C"]
    check("blink every %d ms" % ms, abs(n - want) <= 1 + want * 0.02, (n, want))
    check("LED pin follows the toggles", (a["L"] ^ b["L"]) == (n & 1), (a, b))
f = con.command("B,EA61")
check("blink interval above the limit is refused", f.code == "RNG" and blink()["I"] == 1, f)
check("blink bad argument is refused", con.command("B,xyz").code == "ARG")
a = blink("B,0")
time.sleep(0.3)
b = blink()
check("blink off: LED off, no more toggles", b["L"] == 0 and a["C"] == b["C"], (a, b))
blink("B,1F4")

f = con.command("$" + "x" * 100)
check("100-character line", f.raw == "=$" + "x" * 100, f)
f = con.command("~~~")
check("unknown command is an error", not f.ok, f)
f = con.command("@," + "y" * 600)
check("over-long line is refused", f.code == "OVF", f)
con.write_raw("".join("$%03d\r" % i for i in range(100)))
got = [con.read_frame().raw for _ in range(100)]
check("100 commands sent without waiting", got == ["=$%03d" % i for i in range(100)], got)
f = con.leave()
check("script session ends", f.raw == "=~,BYE", f)
check("menu works afterwards", "Main Menu" in keys("\r"))

# Automation console, typed by a person
got = keys("a") + keys("V\r") + keys("\x03")
check("typed session", "RP2040_Skeleton" in got and "Returned from automation console" in got, got)

# Settings in flash
def param():
    got = keys("n") + keys("\x1b")
    m = re.search(r"Test parameter 1 = 0x([0-9A-F]+)( \(not saved yet\))?", got)
    return (int(m[1], 16), bool(m[2])) if m else got


def write_count():
    m = re.search(r"WriteCnt  : (\d+)", keys("nl") + keys("\x1b"))
    return int(m[1]) if m else -1


got = keys("nl") + keys("\x1b")
check("settings are ours, in 4 copies",
      'Label     : "RP2040_Skeleton"' in got and "Blocks    : 4 (stride 4096" in got, got)
old, count = param(), write_count()
new = (old[0] + 0x1111) & 0xFFFFFFFF
got = keys("nt0x%X\r" % new) + keys("\x1b")
check("setting changed, not saved yet", param() == (new, True) and write_count() == count, got)
ticks1 = status()
time.sleep(5.5)
ticks2 = status()
check("saved by itself after 5 s", param() == (new, False) and write_count() == count + 1, param())
check("no tick lost while saving", abs((ticks2[0] - ticks1[0]) - (ticks2[1] - ticks1[1])) <= 2,
      (ticks1, ticks2))
got = keys("nw") + keys("\x1b")
check("nothing to save", "Nothing to save" in got and write_count() == count + 1, got)
keys("nt0x%X\r" % (new ^ 0xFF)) + keys("\x1b")

# Banner and reset, last because the board starts over
got = keys("#")
check("banner on request", "Product             : RP2040_Skeleton" in got and "Main Menu" not in got, got)
got = keys("!", quiet=1.0)
check("software reset", "Resetting...\r\n" in got and "SOFTWARE REBOOT" in got and "Main Menu" in got, got)
check("time starts over", 0 < status()[0] < 5000)

check("setting saved by the software reset and read back", param() == (new ^ 0xFF, False), param())

con.close()
print("=== %d passed, %d failed" % (passed, failed))
sys.exit(failed != 0)
