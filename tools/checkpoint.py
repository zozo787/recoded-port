#!/usr/bin/env python3
"""Run tests from a point far into the game without replaying what is before it.

  checkpoint.py start DIR FRAME [NAME=VALUE...]   run to FRAME and stop there
  checkpoint.py run DIR RUN [RUN...]              go on from it, all at once
  checkpoint.py next DIR NEWDIR FRAME NAME=VALUE...   go on to FRAME, stop there
  checkpoint.py stop DIR

`start` takes the variables of the host shell (KH_INPUT, KH_MOVIES...).
A RUN is `name NAME=VALUE...` in one argument, such as
"left KH_INPUT=28100:LEFT,28130: KH_EXIT_FRAME=28400 KH_SHOT_EVERY=20";
its screenshots and log go to DIR/name. See src/console/checkpoint.c.
"""
import concurrent.futures as cf
import os
import re
import signal
import subprocess
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
ELF = ROOT / "build/host32/kh_eu.elf"
ROM = ROOT / "build/recoded.nds"


def start(d, frame, settings):
    d.mkdir(parents=True, exist_ok=True)
    fifo = d / "requests"
    fifo.unlink(missing_ok=True)
    os.mkfifo(fifo)
    # A copy: a build made meanwhile must not change the running program.
    elf = d / "kh_eu.elf"
    elf.unlink(missing_ok=True)
    elf.write_bytes(ELF.read_bytes())
    elf.chmod(0o755)
    save = d / "start.sav"  # the tests never write the player's own save
    save.unlink(missing_ok=True)
    if ROM.with_suffix(".sav").exists():
        save.write_bytes(ROM.with_suffix(".sav").read_bytes())
    env = dict(os.environ, KH_FAST="2", KH_CHECKPOINT="%d:%s" % (frame, fifo), KH_SAVE=str(save))
    env.update(s.split("=", 1) for s in settings)
    log = d / "start.log"
    with open(log, "wb") as f:
        p = subprocess.Popen([str(elf), str(ROM)], env=env, stdout=f, stderr=f, stdin=subprocess.DEVNULL,
                             start_new_session=True)
    (d / "pid").write_text(str(p.pid))
    while p.poll() is None:
        if "waits for requests" in log.read_text(errors="replace"):
            print("ready at frame %d (pid %d)" % (frame, p.pid))
            return 0
        time.sleep(0.2)
    print(log.read_text(errors="replace")[-1500:])
    return 1


def send(d, request):
    """Hand a request to d's program; an error, not a wait, if it is gone."""
    try:
        os.kill(int((d / "pid").read_text()), 0)
        fd = os.open(d / "requests", os.O_WRONLY | os.O_NONBLOCK)
    except (OSError, ValueError):
        raise SystemExit("no checkpoint runs in %s" % d)
    os.write(fd, ("%s\n" % request).encode())
    os.close(fd)


def run_one(d, spec):
    name, *settings = spec.split()
    out = d / name
    out.mkdir(exist_ok=True)
    for old in out.glob("shot_*.png"):
        old.unlink()
    log = out / "log.fifo"
    log.unlink(missing_ok=True)
    os.mkfifo(log)
    request = out / "request"
    request.write_text("\n".join(["KH_LOG=%s" % log, "KH_SHOT_DIR=%s" % out, *settings]) + "\n")
    with open(out / "log", "wb") as f:
        cat = subprocess.Popen(["cat", str(log)], stdout=f)  # ends with the run
        try:
            send(d, request)
        except SystemExit:
            cat.kill()
            raise
        cat.wait()
    lines = [l for l in (out / "log").read_text(errors="replace").splitlines() if not l.startswith("[")]
    return "%s: %s" % (name, " | ".join(l for l in lines if l)[-700:])


def next_point(d, new, frame, settings):
    """A copy of d's program that becomes the checkpoint of `new`."""
    new.mkdir(parents=True, exist_ok=True)
    fifo, log = new / "requests", new / "start.log"
    fifo.unlink(missing_ok=True)
    os.mkfifo(fifo)
    log.write_text("")
    request = new / "request"
    request.write_text("\n".join(["KH_LOG=%s" % log, "KH_SHOT_DIR=%s" % new, "KH_CHECKPOINT=%d:%s" % (frame, fifo),
                                  *settings]) + "\n")
    send(d, request)
    end = time.time() + 300
    while time.time() < end:
        text = log.read_text(errors="replace")
        served = re.search(r"process (\d+) waits", text)
        if served:
            (new / "pid").write_text(served.group(1))
            print("ready at frame %d" % frame)
            return 0
        if "signal" in text or "KH_EXIT_FRAME" in text:
            break
        time.sleep(0.1)
    print(log.read_text(errors="replace")[-1500:])
    return 1


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    what, d = sys.argv[1], Path(sys.argv[2]).resolve()
    if what == "start":
        return start(d, int(sys.argv[3]), sys.argv[4:])
    if what == "run":
        with cf.ThreadPoolExecutor(max(1, (os.cpu_count() or 2) - 1)) as pool:
            for line in pool.map(lambda s: run_one(d, s), sys.argv[3:]):
                print(line)
        return 0
    if what == "next":
        return next_point(d, Path(sys.argv[3]).resolve(), int(sys.argv[4]), sys.argv[5:])
    if what == "stop":
        os.kill(int((d / "pid").read_text()), signal.SIGTERM)
        return 0
    raise SystemExit(__doc__)


if __name__ == "__main__":
    sys.exit(main())
