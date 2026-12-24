#!/usr/bin/env python3
"""HTTP regressions: split request bodies and JSON-safe expect results.

Starts a private daemon on a temporary Unix socket and an ephemeral loopback
HTTP port. It never uses the default pshell socket or an existing daemon.
"""
import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
PSHELL = os.path.join(ROOT, "bin", "pshell")
CLIENT = os.path.join(ROOT, "bin", "pshell-client")

failures = []


def check(name, cond, detail=""):
    print(("PASS: " if cond else "FAIL: ") + name +
          ("" if cond or not detail else "  " + detail))
    if not cond:
        failures.append(name)


def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def request(port, method, path, obj=None, split_body=False):
    body = b"" if obj is None else json.dumps(obj).encode()
    headers = (
        f"{method} {path} HTTP/1.1\r\n"
        f"Host: 127.0.0.1\r\n"
        f"Connection: close\r\n"
    ).encode()
    if obj is not None:
        headers += b"Content-Type: application/json\r\n"
    headers += f"Content-Length: {len(body)}\r\n\r\n".encode()

    s = socket.create_connection(("127.0.0.1", port), timeout=5)
    if split_body:
        s.sendall(headers)
        time.sleep(0.3)
        if body:
            s.sendall(body)
    else:
        s.sendall(headers + body)
    data = b""
    while True:
        chunk = s.recv(65536)
        if not chunk:
            break
        data += chunk
    s.close()

    head, _, response_body = data.partition(b"\r\n\r\n")
    status = int(head.split(b" ")[1]) if head else 0
    return status, response_body


def main():
    tmp = tempfile.mkdtemp(prefix="pshell-http-")
    port = free_port()
    conf = os.path.join(tmp, "p.conf")
    daemon_out = open(os.path.join(tmp, "daemon.out"), "w+")
    with open(conf, "w") as f:
        f.write(f"""[daemon]
pid_file = {tmp}/p.pid
log_file = {tmp}/p.log
log_level = error
use_syslog = false

[http]
enabled = true
port = {port}
bind_address = 127.0.0.1
static_dir = {tmp}

[socket]
enabled = true
socket_path = {tmp}/p.sock
socket_permissions = 0600

[sessions]
max_sessions = 10
""")

    daemon = subprocess.Popen([PSHELL, "-f", "-c", conf],
                              stdout=daemon_out, stderr=subprocess.STDOUT)
    sid = None
    try:
        end = time.time() + 5
        while time.time() < end:
            try:
                s = socket.create_connection(("127.0.0.1", port), timeout=0.1)
                s.close()
                break
            except OSError:
                time.sleep(0.05)
        else:
            check("private HTTP daemon starts", False)
            return 1
        check("private HTTP daemon starts", True)

        status, body = request(port, "POST", "/api/sessions",
                               {"command": "bash"}, split_body=True)
        check("split headers/body create", status == 201, repr(body))
        try:
            sid = json.loads(body)["id"]
        except Exception as exc:
            check("split create returns JSON", False, str(exc))
            return 1

        # Produce a match containing a newline, then verify the REST response
        # is valid JSON and preserves the matched text. Wait for the shell to
        # finish starting before typing into its PTY.
        time.sleep(0.5)
        status, _ = request(port, "POST", f"/api/sessions/{sid}/send",
                            {"text": "printf 'A\\nB\\n'"})
        check("send command text", status == 200)
        time.sleep(0.2)
        status, _ = request(port, "POST", f"/api/sessions/{sid}/send",
                            {"text": "\r"})
        check("send Enter", status == 200)
        time.sleep(1.0)

        status, body = request(port, "POST", f"/api/sessions/{sid}/expect",
                               {"pattern": "A\nB", "timeout": 2000})
        try:
            parsed = json.loads(body)
            check("expect response is valid JSON", True)
            check("expect preserves control characters",
                  parsed.get("matched_text") == "A\nB", repr(parsed))
        except Exception as exc:
            check("expect response is valid JSON", False, "%s: %r" % (exc, body))

        # pshell-client CLI must JSON-escape commands and text (quotes, newlines)
        r = subprocess.run([CLIENT, "--port", str(port), "create", "--command",
                            'bash --norc --noprofile -c "echo CLIQQ$((1+1)); exec bash --norc --noprofile"'],
                           capture_output=True, text=True, timeout=10)
        sid2 = r.stdout.strip()
        check("pshell-client create with quoted command",
              r.returncode == 0 and len(sid2) == 36, r.stdout + r.stderr)
        if sid2:
            time.sleep(0.6)  # REST expect is synchronous: output must be read first
            status, body = request(port, "POST", f"/api/sessions/{sid2}/expect",
                                   {"pattern": "CLIQQ2", "timeout": 4000})
            try:
                parsed = json.loads(body)
            except Exception:
                parsed = {}
            check("pshell-client quoted create ran", parsed.get("status") == "matched", repr(body))
            r = subprocess.run([CLIENT, "--port", str(port), "send", sid2,
                                'echo "CLITXT$((2+2))"\n'],
                               capture_output=True, text=True, timeout=10)
            check("pshell-client send with quotes accepted", r.returncode == 0,
                  r.stdout + r.stderr)
            time.sleep(0.6)
            status, body = request(port, "POST", f"/api/sessions/{sid2}/expect",
                                   {"pattern": "CLITXT4", "timeout": 4000})
            try:
                parsed = json.loads(body)
            except Exception:
                parsed = {}
            check("pshell-client quoted send ran", parsed.get("status") == "matched", repr(body))
            request(port, "DELETE", f"/api/sessions/{sid2}")

        request(port, "DELETE", f"/api/sessions/{sid}")
        sid = None
    finally:
        if sid:
            try:
                request(port, "DELETE", f"/api/sessions/{sid}")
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