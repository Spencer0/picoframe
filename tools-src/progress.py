"""Tells the frame what Claude is doing, while it works on GitHub (.github/workflows/frame.yml).

  progress.py hook        Claude Code runs this before each tool, with the tool on stdin: notes one line
  progress.py say TEXT    notes a line of our own
  progress.py post ID     in the background: keeps comment ID up to date with the lines
  progress.py end ID      leaves one line in that comment, as the whole list is only of use meanwhile

The comment begins with NOW, which is how the frame (os/core/hub.c) knows it. Only names of files in the
repository and fixed sentences go in it: everyone can read it. Nothing here may stop Claude or the build."""
import json
import os
import subprocess
import sys
import time

FOLDER = os.environ.get("RUNNER_TEMP", "build")
STEPS = os.path.join(FOLDER, "steps.txt")
EVERY = 8  # seconds. GitHub allows 500 changes an hour


def describe(tool, given, root):
    """One line for the frame, or None for what is not worth telling."""
    path = str(given.get("file_path", "")).replace("\\", "/")
    root = root.replace("\\", "/").rstrip("/") + "/"
    inside = path.startswith(root)
    path = path[len(root):] if inside else "a file"
    if path == "build/say.txt":
        return "Writing the answer" if tool in ("Write", "Edit") else None
    if tool == "Read":
        return "Looking at a picture of the screen" if path.endswith(".png") else "Reading " + path
    if tool in ("Glob", "Grep"):
        return "Searching the code"
    if tool in ("Edit", "Write"):
        return ("Changing " if tool == "Edit" else "Writing ") + path
    if tool == "Bash":
        command = str(given.get("command", ""))
        for part, line in (("pctest.py", "Running the tests"), ("mkkernel.py", "Building the system"), ("git ", "Looking over the changes")):
            if part in command:
                return line
    return None


def steps():
    try:
        with open(STEPS, encoding="ascii") as f:
            return f.read().splitlines()
    except FileNotFoundError:
        return []


def note(line):
    line = "".join(c if " " <= c <= "~" else "?" for c in line)[:80]
    if line and steps()[-1:] != [line]:
        with open(STEPS, "a", encoding="ascii") as f:
            f.write(line + "\n")


def summary(lines):
    changed = len({s.split(" ", 1)[1] for s in lines if s.startswith(("Changing ", "Writing ")) and s != "Writing the answer"})
    tests = lines.count("Running the tests")
    parts = ["Read %d files" % len({s for s in lines if s.startswith("Reading ")}), "changed %d" % changed]
    if tests:
        parts.append("ran the tests " + ("once" if tests == 1 else "%d times" % tests))
    return ", ".join(parts)


def put(comment, lines):
    return subprocess.run(["gh", "api", "-X", "PATCH", "repos/%s/issues/comments/%s" % (os.environ["REPO"], comment),
                           "-f", "body=NOW\n" + "\n".join(lines), "--silent"], timeout=30).returncode == 0


def post(comment):
    told = None
    until = time.time() + 3600
    while time.time() < until:
        now = steps()
        if now[-1:] == ["END"]:
            return
        if now and now != told:
            try:
                if put(comment, now[-150:]):
                    told = now
            except subprocess.TimeoutExpired:
                pass
        time.sleep(EVERY)


def main(what, *rest):
    if what == "hook":
        d = json.load(sys.stdin)
        line = describe(d.get("tool_name", ""), d.get("tool_input") or {}, os.environ.get("GITHUB_WORKSPACE") or d.get("cwd", ""))
        if line:
            note(line)
    elif what == "say":
        note(rest[0])
    elif what == "post":
        post(rest[0])
    elif what == "end":
        lines = steps()
        note("END")
        time.sleep(2)  # one that is on its way
        put(rest[0], [summary(lines)])


if __name__ == "__main__":
    try:
        main(*sys.argv[1:])
    except Exception as e:
        print("progress:", e, file=sys.stderr)
