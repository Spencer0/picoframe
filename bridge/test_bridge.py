"""Tests the bridge with a stand-in agent. No frame, network or sign-in needed."""
import json
import os
import socket
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import bridge as b  # noqa: E402

FAKE = r'''
import json, sys, time, os
p = sys.stdin.read()
def out(m): print(json.dumps(m), flush=True)
def say(*c): out({"type": "assistant", "message": {"content": list(c)}})
if p == "slow": time.sleep(30)
if p == "crash": sys.exit("boom")
if p == "login": out({"type": "result", "is_error": True, "result": "Not logged in"}); sys.exit(1)
if p == "junk": print("not json"); out({"type": "assistant"})
say({"type": "text", "text": "Hi \u2014 " + p + "\nresumed " + str("--resume" in sys.argv)})
say({"type": "tool_use", "name": "Write", "input": {"file_path": "C:/x/game.html"}})
leak = [k for k in os.environ if k.upper().startswith(("CLAUDE", "ANTHROPIC"))]
say({"type": "text", "text": "leak %d guided %s" % (len(leak), any("Guide for Claude" in a for a in sys.argv) and "Bash(*xrock*)" in sys.argv)})
out({"type": "result", "is_error": False, "session_id": "s1"})
'''


def check(name, ok):
    print("%s %s" % ("ok  " if ok else "FAIL", name))
    check.bad += not ok


check.bad = 0


def main():
    os.environ["CLAUDE_TEST_LEAK"] = "1"
    d = tempfile.mkdtemp()
    fake = os.path.join(d, "fake.py")
    with open(fake, "w") as f:
        f.write(FAKE)
    state = {"client": None, "weather": "WX test"}
    state["send"] = lambda line: state["client"] and state["client"].put(line)
    agent = b.Agent(state["send"], [sys.executable, "-I", fake])
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        port = s.getsockname()[1]
    threading.Thread(target=b.serve, args=(port, "secret", agent, state), daemon=True).start()
    time.sleep(0.3)

    def connect(first):
        c = socket.create_connection(("127.0.0.1", port), timeout=10)
        c.sendall(first)
        return c, c.makefile("r")

    _, f = connect(b"POST / HTTP/1.1\r\nHost: x\r\n\r\nASK hello\n")
    check("a web page is turned away", f.read() == "")
    _, f = connect(b"KEY wrong\nASK hello\n")
    check("a wrong key is turned away", f.read() == "" and agent.proc is None)

    c, f = connect(b"KEY secret\n")
    hello = [f.readline().strip() for _ in range(4)]
    check("greeting", hello[0] == "OK" and len(hello[1].split()) == 3 and hello[2:] == ["WX test", "AI Ready"])

    def ask(s):
        c.sendall(s.encode() + b"\n")
        got = []
        while not got or got[-1] != "AI Ready":
            got.append(f.readline().strip())
        return got
    r = ask("ASK build it")
    check("reply, tool and status", "AT Hi - build it" in r and "AK Write game.html" in r and "AB Writing" in r)
    check("session settings do not leak", "AT leak 0 guided True" in r)
    check("first ask starts fresh", "AT resumed False" in r)
    check("second ask continues", "AT resumed True" in ask("ASK more"))
    check("bad agent output is skipped", "AT Hi - junk" in ask("ASK junk"))
    check("a crash is reported", "AE boom" in ask("ASK crash"))
    check("sign-in problem is explained", any("not signed in" in x for x in ask("ASK login")))
    threading.Timer(1, lambda: c.sendall(b"STOP\n")).start()
    t = time.time()
    check("stop works", "AE Stopped." in ask("ASK slow") and time.time() - t < 6)
    c.sendall(b"HIST\n")
    back = [f.readline().strip()]
    while back[-1] != "AE Stopped.":
        back.append(f.readline().strip())
    check("a restarted frame gets the chat back", back[:3] == ["AC", "AU build it", "AT Hi - build it"] and "AU more" in back)
    c.sendall(b"NEW\n")
    check("new chat forgets the old one", "AT resumed False" in ask("ASK again"))

    hours = [1798444800 + 3600 * i for i in range(144)]
    line = b.weather_line({
        "utc_offset_seconds": -28800,
        "current": {"time": hours[14] + 900, "temperature_2m": 70.4, "apparent_temperature": 64.1,
                    "relative_humidity_2m": 24, "wind_speed_10m": 5.8, "weather_code": 3, "is_day": 1},
        "hourly": {"time": hours, "temperature_2m": [-1.6] * 144, "weather_code": [0] * 144, "is_day": [1] * 144},
        "daily": {"time": hours[::24], "temperature_2m_max": [70] * 6, "temperature_2m_min": [50] * 6,
                  "weather_code": [61] * 6, "precipitation_probability_max": [None] * 6}}, "S\u00e3o Paulo").split(" ")
    check("weather line", len(line) == 1 + 85 + 2 and line[8:12] == ["14", "-2", "0", "1"] and line[56] == "1"
          and line[-2:] == ["Sao", "Paulo"])
    print("%d failed" % check.bad)
    sys.stdout.flush()
    os._exit(check.bad != 0)  # do not wait for the server threads


main()
