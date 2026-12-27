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


up1, ticks1, jobs1 = status()
time.sleep(3)
up2, ticks2, jobs2 = status()
check("one tick per millisecond", up2 - up1 > 2900 and abs((up2 - up1) - (ticks2 - ticks1)) <= 1,
      (up2 - up1, ticks2 - ticks1))
check("one periodic job per second", jobs2 - jobs1 in (3, 4) and jobs2 == ticks2 // 1000, (jobs2, ticks2))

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

# Banner and reset, last because the board starts over
got = keys("#")
check("banner on request", "Product             : RP2040_Skeleton" in got and "Main Menu" not in got, got)
got = keys("!", quiet=1.0)
check("software reset", "Resetting...\r\n" in got and "SOFTWARE REBOOT" in got and "Main Menu" in got, got)
check("time starts over", 0 < status()[0] < 5000)

con.close()
print("=== %d passed, %d failed" % (passed, failed))
sys.exit(failed != 0)
