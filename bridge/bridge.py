"""PC side of the frame: weather, the time, and a coding agent.

  python bridge/bridge.py          run it (leave the window open)
  python bridge/bridge.py sim      the same for the Windows simulator, beside the frame's
  python bridge/bridge.py login    sign Claude Code in, once

The frame connects through the USB cable (adb reverse) to a port that only this
PC can reach. It must first send a random key that is put on the frame over adb,
so web pages and other programs cannot talk to the agent.

The agent may change this whole project, run commands and use the web, so that it can
rebuild the frame's system while you talk to it. docs/AGENT.md tells it how. Your own
Claude Code settings and FORBIDDEN below still hold it back. Settings go in
bridge/config.json: {"place": "Los Angeles"} or {"place": "Portland, Maine"}
"""
import collections
import glob
import json
import os
import queue
import secrets
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
import unicodedata
import urllib.parse
import urllib.request

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
GUIDE = os.path.join(ROOT, "docs", "AGENT.md")
CONFIG = os.path.join(ROOT, "bridge", "config.json")
ADB = os.path.join(os.environ.get("LOCALAPPDATA", ""), "Android", "Sdk", "platform-tools", "adb.exe")
KEY_PATH = "/data/local/tmp/fr/bridge.key"
SIM_KEY = os.path.join(ROOT, "build", "sim", "bridge.key")
PORT, SIM_PORT = 7777, 7778
WEATHER_EVERY = 15 * 60
MAX_ASK = 1000
TOOLS = "Bash,PowerShell,Read,Edit,Write,Glob,Grep,WebSearch,WebFetch"
# What could leave the frame unable to start, or lose the only backup. A safety net, not a wall:
# a program that the agent writes itself is not looked into.
FORBIDDEN = ["%s(%s)" % (tool, what) for tool in ("Bash", "PowerShell") for what in (
    "*xrock*", "*fr.ps1 keep*", "*fr.ps1 install*", "*fr.ps1 logo*", "*fr.ps1 frameo*", "*fr.ps1 stock*", "*/dev/block*", "*reboot bootloader*",
    "*reboot loader*", "*git push*", "*git clean*", "*git reset --hard*")] + [
    "Edit(/firmware-backup/**)", "Write(/firmware-backup/**)"]
QUIET = getattr(subprocess, "CREATE_NO_WINDOW", 0)


def ascii_text(s):
    """The frame's font only has plain ASCII."""
    for a, b in (("\u2018", "'"), ("\u2019", "'"), ("\u201c", '"'), ("\u201d", '"'), ("\u2013", "-"),
                 ("\u2014", "-"), ("\u2026", "..."), ("\u2022", "*"), ("\u2192", "->"), ("\t", "    ")):
        s = s.replace(a, b)
    s = unicodedata.normalize("NFKD", s)
    return "".join(c for c in s if " " <= c <= "~")


# ---- weather -------------------------------------------------------------

def get_json(url, params):
    with urllib.request.urlopen(url + "?" + urllib.parse.urlencode(params), timeout=15) as r:
        return json.load(r)


def config():
    try:
        with open(CONFIG, encoding="utf-8") as f:
            return json.load(f)
    except FileNotFoundError:
        return {}


def find_place():
    name = config().get("place", "Los Angeles")
    name, _, state = (s.strip() for s in name.partition(","))
    hit = get_json("https://geocoding-api.open-meteo.com/v1/search", {"name": name, "count": 20}).get("results") or []
    hit = [h for h in hit if state.lower() in ("", h.get("admin1", "").lower(), h.get("country", "").lower())]
    if not hit:
        raise ValueError("no place called %r" % name)
    return hit[0]["latitude"], hit[0]["longitude"], hit[0]["name"]


def weather_line(d, place):
    """The numbers in the order of the Weather struct in os/core/weather.c."""
    def n(v):
        return int(round(v or 0))
    c, h, day = d["current"], d["hourly"], d["daily"]
    shift = d["utc_offset_seconds"]
    out = [c["time"], n(c["temperature_2m"]), n(c["apparent_temperature"]), n(c["relative_humidity_2m"]),
           n(c["wind_speed_10m"]), n(c["weather_code"]), n(c["is_day"])]
    first = max(i for i, t in enumerate(h["time"]) if t <= c["time"])
    for i in range(first, first + 12):
        out += [(h["time"][i] + shift) // 3600 % 24, n(h["temperature_2m"][i]), n(h["weather_code"][i]), n(h["is_day"][i])]
    for i in range(6):
        wday = ((day["time"][i] + shift) // 86400 + 4) % 7  # 1 Jan 1970 was a Thursday
        out += [wday, n(day["temperature_2m_max"][i]), n(day["temperature_2m_min"][i]),
                n(day["weather_code"][i]), n(day["precipitation_probability_max"][i])]
    return "WX " + " ".join(map(str, out)) + " " + ascii_text(place)


def weather_loop(state):
    place = None
    while True:
        try:
            place = place or find_place()
            d = get_json("https://api.open-meteo.com/v1/forecast", {
                "latitude": place[0], "longitude": place[1], "timezone": "auto", "timeformat": "unixtime",
                "forecast_days": 6, "temperature_unit": "fahrenheit", "wind_speed_unit": "mph",
                "current": "temperature_2m,apparent_temperature,relative_humidity_2m,wind_speed_10m,weather_code,is_day",
                "hourly": "temperature_2m,weather_code,is_day",
                "daily": "weather_code,temperature_2m_max,temperature_2m_min,precipitation_probability_max"})
            state["weather"] = weather_line(d, place[2])
            print("weather updated for", place[2], flush=True)
            state["send"](state["weather"])
            time.sleep(WEATHER_EVERY)
        except Exception as e:  # offline, or a changed reply: keep the old weather and retry
            print("weather failed:", e, flush=True)
            time.sleep(60)


# ---- agent ---------------------------------------------------------------

def find_claude():
    """An installed Claude Code if there is one, else the newest copy inside the desktop app."""
    found = shutil.which("claude.exe")
    if found:
        return found
    inside = glob.glob(os.path.join(os.environ.get("LOCALAPPDATA", ""), "Claude-Data", "*", "claude-code", "*", "*", "claude.exe"))
    return max(inside, key=os.path.getmtime) if inside else None


def clean_env():
    """Drop another Claude session's settings and credentials if we were started from one."""
    return {k: v for k, v in os.environ.items() if not k.upper().startswith(("CLAUDE", "ANTHROPIC"))}


class Agent:
    def __init__(self, send, command=None):
        self.send, self.command = send, command
        self.proc = self.session = None
        self.stopped = False
        self.lock = threading.Lock()
        self.said = collections.deque(maxlen=200)  # for a frame that restarted

    def text(self, kind, s):
        for line in s.split("\n"):
            line = ascii_text(line)
            for i in range(0, max(len(line), 1), 1000):
                self.said.append("A%s %s" % (kind, line[i:i + 1000]))
                self.send(self.said[-1])

    def replay(self, send):
        send("AC")
        for line in list(self.said):
            send(line)

    def ask(self, prompt):
        with self.lock:
            if self.proc:
                return
            exe = self.command or [find_claude()]
            if not exe[0]:
                self.text("E", "Claude Code is not installed on the PC.")
                self.send("AI Ready")
                return
            with open(GUIDE, encoding="utf-8") as f:
                guide = f.read()
            args = exe + ["-p", "--output-format", "stream-json", "--verbose", "--tools", TOOLS, "--allowedTools", TOOLS,
                          "--disallowedTools", *FORBIDDEN, "--permission-mode", "acceptEdits", "--strict-mcp-config",
                          "--setting-sources", "user", "--append-system-prompt", guide]
            if self.session:
                args += ["--resume", self.session]
            self.said.append("AU " + ascii_text(prompt))
            self.stopped = False
            self.errors = tempfile.TemporaryFile()
            self.proc = subprocess.Popen(args, cwd=ROOT, env=clean_env(), stdin=subprocess.PIPE,
                                         stdout=subprocess.PIPE, stderr=self.errors, creationflags=QUIET)
        self.send("AB Thinking")
        threading.Thread(target=self.follow, args=(self.proc, prompt), daemon=True).start()

    def follow(self, proc, prompt):
        finished = False
        try:
            proc.stdin.write(prompt.encode())
            proc.stdin.close()
        except OSError:
            pass  # it exited early; the reason comes out below
        for raw in proc.stdout:
            try:
                finished |= self.event(json.loads(raw))
            except (ValueError, KeyError, TypeError, AttributeError) as e:
                print("skipped an agent message:", repr(e), flush=True)
        code = proc.wait()
        if self.stopped:
            self.text("E", "Stopped.")
        elif not finished:
            self.errors.seek(0)
            why = self.errors.read().decode("utf-8", "replace").strip().split("\n")[-1]
            self.text("E", why or "The agent ended early (code %d)." % code)
        self.errors.close()
        self.proc = None
        self.send("AI Ready")

    def event(self, m):
        """Shows one stream-json message. True when it is the final one."""
        if m.get("type") == "assistant":
            for b in m["message"]["content"]:
                if b["type"] == "text" and b["text"].strip() and not m.get("error"):
                    self.text("T", b["text"].strip())
                elif b["type"] == "tool_use":
                    i = b["input"]
                    what = os.path.basename(str(i.get("file_path") or i.get("path") or ""))
                    what = what or i.get("description") or i.get("command") or i.get("pattern") or i.get("query") or i.get("url") or ""
                    self.text("K", "%s %s" % (b["name"], " ".join(str(what).split())[:120]))
                    self.send("AB %s" % {"Write": "Writing", "Edit": "Editing", "Bash": "Running", "PowerShell": "Running"}.get(b["name"], "Reading"))
        elif m.get("type") == "result":
            if m.get("is_error"):
                why = str(m.get("result") or "The agent hit an error.")
                if "login" in why.lower() or "logged in" in why.lower():
                    why = "Claude is not signed in on the PC. Run: python bridge/bridge.py login"
                self.text("E", why)
            else:
                self.session = m.get("session_id")
            return True
        return False

    def stop(self):
        with self.lock:
            if self.proc:
                self.stopped = True
                self.proc.kill()

    def new(self):
        self.stop()
        self.session = None
        self.said.clear()


# ---- the link to the frame -----------------------------------------------

def adb(*args, **kw):
    return subprocess.run([ADB, *args], capture_output=True, timeout=10, creationflags=QUIET, **kw)


def adb_loop(key, state):
    """Keeps the USB tunnel and the key in place, also after the frame restarts."""
    with tempfile.TemporaryDirectory() as d:
        path = os.path.join(d, "bridge.key")
        with open(path, "w", newline="\n") as f:
            f.write(key + "\n")
        while True:
            try:
                if not state["client"] and adb("get-state").stdout.strip() == b"device":
                    adb("push", path, KEY_PATH)
                    adb("shell", "chmod 600 " + KEY_PATH)
                    adb("reverse", "tcp:%d" % PORT, "tcp:%d" % PORT)
            except (OSError, subprocess.TimeoutExpired) as e:
                print("adb:", e, flush=True)
            time.sleep(4)


def time_line():
    """UTC, and how far this PC's clock is from it in seconds."""
    now = time.time()
    return "TM %d %d" % (now, time.localtime(now).tm_gmtoff)


def time_loop(send):
    """Corrects drift, and carries over daylight saving changes."""
    while True:
        time.sleep(600)
        send(time_line())


def serve(port, key, agent, state):
    s = socket.socket()
    s.setsockopt(socket.SOL_SOCKET, getattr(socket, "SO_EXCLUSIVEADDRUSE", socket.SO_REUSEADDR), 1)
    s.bind(("127.0.0.1", port))
    s.listen(4)
    while True:
        c, _ = s.accept()
        threading.Thread(target=client, args=(c, key, agent, state), daemon=True).start()


def client(c, key, agent, state):
    out = queue.Queue()
    try:
        c.settimeout(5)
        f = c.makefile("rb")
        if not secrets.compare_digest(f.readline(200).strip(), b"KEY " + key.encode()):
            return
        c.settimeout(None)
        old, state["client"] = state["client"], out
        if old:
            old.put(None)

        def writer():
            try:
                while (line := out.get()) is not None:
                    c.sendall(line.encode("ascii", "replace") + b"\n")
            except OSError:
                pass
            try:
                c.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
        threading.Thread(target=writer, daemon=True).start()
        out.put("OK")
        out.put(time_line())
        if state["weather"]:
            out.put(state["weather"])
        out.put("AB Working" if agent.proc else "AI Ready")
        print("frame connected", flush=True)
        while line := f.readline(4096):
            cmd, _, rest = line.decode("ascii", "replace").strip().partition(" ")
            if cmd == "ASK" and rest:
                agent.ask(rest[:MAX_ASK])
            elif cmd == "STOP":
                agent.stop()
            elif cmd == "HIST":
                agent.replay(out.put)
            elif cmd == "NEW":
                agent.new()
    except OSError:
        pass
    finally:
        if state["client"] is out:
            state["client"] = None
            print("frame disconnected", flush=True)
        out.put(None)
        c.close()


def main():
    if sys.argv[1:] == ["login"]:
        exe = find_claude()
        if not exe:
            sys.exit("Claude Code is not installed on this PC.")
        sys.exit(subprocess.call([exe, "auth", "login"], env=clean_env()))
    sim = sys.argv[1:] == ["sim"]
    if sys.argv[1:] and not sim:
        sys.exit(__doc__)
    state = {"client": None, "weather": None}

    def send(line):
        q = state["client"]
        if q:
            q.put(line)
    state["send"] = send
    key = secrets.token_hex(16)
    threading.Thread(target=weather_loop, args=(state,), daemon=True).start()
    threading.Thread(target=time_loop, args=(send,), daemon=True).start()
    if sim:
        os.makedirs(os.path.dirname(SIM_KEY), exist_ok=True)
        with open(SIM_KEY, "w") as f:
            f.write(key + "\n")
    else:
        threading.Thread(target=adb_loop, args=(key, state), daemon=True).start()
    print("bridge running; the agent works in", ROOT, flush=True)
    try:
        serve(SIM_PORT if sim else PORT, key, Agent(send), state)
    except OSError as e:
        sys.exit("Is the bridge already running? %s" % e)
    finally:
        if sim and os.path.exists(SIM_KEY):
            os.remove(SIM_KEY)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        pass
