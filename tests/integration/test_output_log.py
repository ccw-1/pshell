#!/usr/bin/env python3
"""Regression tests for session output logging and line-range reads.

Starts a private daemon on a temporary Unix socket, so it never touches an
existing pshell daemon or its sessions.
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PSHELL = os.path.join(ROOT, "bin", "pshell")
CTL = os.path.join(ROOT, "bin", "pshellctl")

failures = []


def check(name, cond, detail=""):
    print(("PASS: " if cond else "FAIL: ") + name +
          ("" if cond or not detail else "  " + detail))
    if not cond:
        failures.append(name)


def ctl(sock, *args, timeout=20):
    return subprocess.run([CTL, "-s", sock] + list(args),
                          capture_output=True, text=True, timeout=timeout)


def wait_for(path, timeout=5.0):
    end = time.time() + timeout
    while time.time() < end:
        if os.path.exists(path):
            return True
        time.sleep(0.05)
    return False


def create_session(sock, command, output=None, rotate=None):
    args = ["create", "--command", command]
    if output:
        args += ["--output", output]
    if rotate:
        args += ["--rotate", rotate]
    r = ctl(sock, *args)
    sid = r.stdout.strip().splitlines()[-1] if r.stdout.strip() else ""
    return r, sid


def main():
    tmp = tempfile.mkdtemp(prefix="pshell-log-")
    sock = os.path.join(tmp, "p.sock")
    conf = os.path.join(tmp, "p.conf")
    daemon_out = open(os.path.join(tmp, "daemon.out"), "w+")
    with open(conf, "w") as f:
        f.write(f"""[daemon]
pid_file = {tmp}/p.pid
log_file = {tmp}/p.log
log_level = error
use_syslog = false

[http]
enabled = false

[socket]
enabled = true
socket_path = {sock}
socket_permissions = 0600

[sessions]
max_sessions = 10
""")

    daemon = subprocess.Popen([PSHELL, "-f", "-c", conf],
                              stdout=daemon_out, stderr=subprocess.STDOUT)
    sessions = []
    try:
        if not wait_for(sock):
            check("private daemon starts", False, "socket did not appear")
            return 1
        check("private daemon starts", True)

        # A >4096-byte line must still count as one line.
        long_log = os.path.join(tmp, "long.log")
        cmd = "bash -c 'head -c 5000 /dev/zero | tr \"\\0\" A; echo; echo LINE2; sleep 10'"
        r, sid = create_session(sock, cmd, output=long_log)
        check("long-line session created", r.returncode == 0, r.stdout + r.stderr)
        if sid:
            sessions.append(sid)
        end = time.time() + 5
        while time.time() < end:
            if os.path.exists(long_log) and b"LINE2" in open(long_log, "rb").read():
                break
            time.sleep(0.05)
        r = ctl(sock, "lines", sid, "--start", "2", "--end", "2")
        content = r.stdout.splitlines()
        check("line 2 after a 5000-byte line", content == ["LINE2"],
              repr(r.stdout[:200]))

        # Rotated files must keep their line-to-file mapping.
        rot_log = os.path.join(tmp, "rot.log")
        cmd = ("bash -c 'for i in 1 2 3 4 5 6 7 8; do echo LINE$i; "
               "sleep 0.1; done; sleep 10'")
        r, sid = create_session(sock, cmd, output=rot_log, rotate="4:2")
        check("rotation session created", r.returncode == 0, r.stdout + r.stderr)
        if sid:
            sessions.append(sid)
        end = time.time() + 8
        while time.time() < end:
            if os.path.exists(rot_log + ".3"):
                try:
                    if b"LINE1" in open(rot_log + ".3", "rb").read():
                        break
                except OSError:
                    pass
            time.sleep(0.05)
        for start, end_line, expected in [
            (1, 2, ["LINE1", "LINE2"]),
            (3, 4, ["LINE3", "LINE4"]),
            (5, 6, ["LINE5", "LINE6"]),
            (7, 8, ["LINE7", "LINE8"]),
        ]:
            r = ctl(sock, "lines", sid, "--start", str(start), "--end", str(end_line))
            got = [line for line in r.stdout.splitlines() if line]
            check("rotated lines %d-%d" % (start, end_line), got == expected,
                  "expected %r, got %r" % (expected, got))

        # Rotation count is bounded.
        r, _ = create_session(sock, "sleep 1", output=os.path.join(tmp, "bad.log"),
                              rotate="33:1")
        check("excessive rotate_count rejected", r.returncode != 0,
              r.stdout + r.stderr)

        # A failing output sink must not corrupt or kill the daemon.
        if os.path.exists("/dev/full"):
            r, sid = create_session(sock, "bash -c 'seq 1 10000; sleep 10'",
                                    output="/dev/full")
            check("full-device session created", r.returncode == 0,
                  r.stdout + r.stderr)
            if sid:
                sessions.append(sid)
            time.sleep(1.0)
            check("daemon survives output write failure", daemon.poll() is None)
            r = ctl(sock, "status")
            check("daemon answers after write failure", r.returncode == 0,
                  r.stdout + r.stderr)
    finally:
        for sid in sessions:
            try:
                ctl(sock, "destroy", sid, timeout=5)
            except Exception:
                pass
        daemon.terminate()
        try:
            daemon.wait(timeout=10)
        except subprocess.TimeoutExpired:
            daemon.kill()
            daemon.wait()
        daemon_out.close()
        shutil.rmtree(tmp, ignore_errors=True)

    if failures:
        print("FAILED: %d checks: %s" % (len(failures), failures))
        return 1
    print("ALL TESTS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())