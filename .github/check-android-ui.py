"""Check the actual installed activity and capture its idle, picker and settings screens."""
from pathlib import Path
import re
import subprocess
import time
import xml.etree.ElementTree as ET

out = Path("ui-captures")
out.mkdir(exist_ok=True)


def adb(*args):
    return subprocess.check_output(["adb", *args])


def find(label):
    for _ in range(5):
        adb("shell", "uiautomator", "dump", "/sdcard/blue-ui.xml")
        root = ET.fromstring(adb("shell", "cat", "/sdcard/blue-ui.xml"))
        for node in root.iter("node"):
            if label in (node.get("text"), node.get("content-desc")):
                return node
        time.sleep(1)
    capture("failed-screen")
    print(ET.tostring(root, encoding="unicode"), flush=True)
    print(adb("logcat", "-b", "crash", "-d").decode(errors="replace"), flush=True)
    raise AssertionError(f"Missing {label!r}")


def tap(label):
    x1, y1, x2, y2 = map(int, re.findall(r"\d+", find(label).get("bounds")))
    adb("shell", "input", "tap", str((x1+x2)//2), str((y1+y2)//2))


def capture(name):
    (out / (name+".png")).write_bytes(adb("exec-out", "screencap", "-p"))


find("BlueDuplex")
find("Listen")
capture("standby")
adb("shell", "pm", "grant", "org.audioplaybackconnector.receiver", "android.permission.BLUETOOTH_CONNECT")
tap("Choose a paired computer")
find("Bluetooth settings")
capture("paired-computers")
adb("shell", "input", "keyevent", "4")
tap("Background settings")
find("Recent-apps lock")
find("Battery optimization")
capture("background-settings")
tap("Done")
find("Listen")
