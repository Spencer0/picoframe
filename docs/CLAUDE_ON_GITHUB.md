# Changing the frame from the frame, without a PC

Type a request in the Code app. It becomes an issue in your repository, Claude Code works on it
there with your own subscription, and a few minutes later the frame fetches the new system and
starts it. No API key, and no PC.

    frame: Code app  ->  GitHub issue  ->  Claude Code (.github/workflows/frame.yml)
         ^                                        |  changes os/, builds, commits
         |                                        v
      starts it from memory  <-  kernel.bin on the branch frame-build, and a comment READY

## Once, to connect it

1. **Claude to the repository.** On the PC, `claude setup-token` signs in and prints a token. In the
   repository on GitHub: Settings, Secrets and variables, Actions, New repository secret. Name
   `CLAUDE_TOKEN`, and the token as its value.
2. **Workflows may write.** Settings, Actions, General, Workflow permissions: "Read and write".
3. **The frame to GitHub.** GitHub, your own Settings, Developer settings, Fine-grained tokens, Generate
   new token. Only this repository, with Issues: read and write, Contents: read, and Actions: read and
   write (only for the Stop button). The frame must have it: Code app, Connect, and type it. Or over USB,
   which is easier but leaves it in the shell's history: `adb shell github TOKEN`. An empty one,
   `adb shell github ""`, forgets it, and one that GitHub refuses is forgotten by itself. Another repository: `adb shell repo OWNER/NAME`.

The frame keeps the token in its own storage, unencrypted: someone who takes the frame apart can read
it. It only opens this one repository. Take it back on GitHub at any time.

## In use

- A new system starts from memory and **is stored once it has run for a minute**. From then on the one in
  the startup slot starts it by itself. The slot is never changed, so there is always one to fall back
  on: a stored system that is damaged, or three times did not last a minute, is left alone.
- The same goes after losing power: our system is in the main slot, and Linux only in the spare.
- Settings, Apps: an app that is off is not on the home screen, and stays off in newer versions.
- One that hangs restarts by itself. One with a mistake that still runs, before it is stored: switch the frame
  off and on. After that: switch it off within a minute of starting, three times, and it is left alone.
- While Claude works, the Code app shows each step: the files it reads and changes, the tests, the build.
  tools-src/progress.py keeps one comment, that begins with NOW, up to date for that.
- It restarts into a new system only while the Code app is open, or Settings after a tap on Update.
- Every push to main that changes os/ or tools-src/ is tested and built too (.github/workflows/build.yml).
  tools-src/handover.sh puts kernel.bin and version.txt on frame-build. The version is the number of commits.
  Settings looks there when it opens and offers a higher one than its own. This needs no key.
- Only the owner's requests count, both in the workflow and on the frame. Requests and answers in a
  public repository can be read by everyone.
- The makers' programs for the touch and Wi-Fi chips are not ours to publish. A system built on GitHub
  has empty room for them, and the running system fills it with its own copy (plat_run in kernel.c).

## For Claude

You run on GitHub, not on Spencer's PC: there is no frame here, so `try`, `shot`, `touch`, `log` and
the emulator do not work. Of docs/AGENT.md, "Where things are" and what follows it applies. What works:

    python3 -I tools-src/mkkernel.py public     build. Must succeed, without warnings
    python3 -I tools-src/pctest.py              the tests, and pictures of screens in build/hostout/*.png

- Look at your app before you finish: have os/plat/host.c open it, touch it and `shot()` it, and Read
  the picture. Add a check or two there for what could go wrong. If the home screen's cards move, the
  positions in host.c and in the script in os/kernel/model.c must follow.
- A new app gets a card in os/core/home.c. That also gives it a switch in Settings, which goes by its name
  in app_names, at most 11 letters. After eight cards the home screen gets a second page.
- Leave os/kernel/ alone unless that is what was asked for. Never touch os/kernel/store.c, the updating
  (hub.c, plat_run) or the watchdog in passing: a mistake there needs a PC to repair.
- Write your answer to build/say.txt: plain ASCII, at most five short lines of 80 letters, no markdown.
  The first line says what is new. It becomes the title of the commit, and is what the person reads.
- Only files in os/, docs/ and tools-src/ are kept. If the request is a question, just answer it.
