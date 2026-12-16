#!/usr/bin/env python3
"""Check MCP auto-start config generation without starting a daemon.

Uses a fake daemon binary, a private socket path, and no real sessions.
"""
import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
MCP = os.path.join(ROOT, "bin", "pshell-mcp")

failures = []


def check(name, cond, detail=""):
    print(("PASS: " if cond else "FAIL: ") + name +
          ("" if cond or not detail else "  " + detail))
    if not cond:
        failures.append(name)


def first_config_value(path, wanted_section, wanted_key):
    section = ""
    with open(path) as f:
        for raw in f:
            line = raw.strip()
            if not line or line[0] in "#;":
                continue
            if line.startswith("[") and "]" in line:
                section = line[1:line.index("]")].strip()
                continue
            if "=" in line and section == wanted_section:
                key, value = line.split("=", 1)
                if key.strip() == wanted_key:
                    return value.strip()
    return None


def main():
    tmp = tempfile.mkdtemp(prefix="pshell-mcp-cfg-")
    paths_file = os.path.join(tmp, "config-path")
    copy_file = os.path.join(tmp, "config-copy")
    source_conf = os.path.join(tmp, "source.conf")
    unique_sock = os.path.join(tmp, "private.sock")

    with open(source_conf, "w") as f:
        f.write("[socket]\nenabled = false\nsocket_path = /tmp/unused.sock\n")
        f.write("[auth]\napi_keys = secret-test-key\n")

    fake = os.path.join(tmp, "fake-daemon.sh")
    with open(fake, "w") as f:
        f.write("#!/bin/sh\n")
        f.write('printf "%s\\n" "$2" > "$MCP_TEST_CONFIG_PATH"\n')
        f.write('cp "$2" "$MCP_TEST_CONFIG_COPY"\n')
        f.write("exit 127\n")
    os.chmod(fake, 0o755)

    env = dict(os.environ)
    env["PSHELL_CONFIG"] = source_conf
    env["PSHELL_SOCKET_PATH"] = unique_sock
    env["PSHELL_DAEMON_BIN"] = fake
    env["MCP_TEST_CONFIG_PATH"] = paths_file
    env["MCP_TEST_CONFIG_COPY"] = copy_file

    p = subprocess.Popen([MCP], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                         stderr=subprocess.PIPE, text=True, env=env)
    req = {"jsonrpc": "2.0", "id": 1, "method": "tools/call",
           "params": {"name": "pshell_status", "arguments": {}}}
    p.communicate(json.dumps(req) + "\n", timeout=10)

    config_path = None
    try:
        with open(paths_file) as f:
            config_path = f.read().strip()
        check("MCP wrote a private config", bool(config_path), config_path or "")
        if not config_path:
            return 1

        mode = stat.S_IMODE(os.stat(config_path).st_mode)
        check("private config mode is 0600", mode == 0o600, oct(mode))
        check("socket forced on", first_config_value(copy_file, "socket", "enabled") == "true")
        check("socket path pinned",
              first_config_value(copy_file, "socket", "socket_path") == unique_sock)
        check("user settings preserved",
              first_config_value(copy_file, "auth", "api_keys") == "secret-test-key")
    finally:
        if config_path:
            for suffix in ("", ".pid", ".log"):
                try:
                    os.unlink(config_path + suffix)
                except OSError:
                    pass
        shutil.rmtree(tmp, ignore_errors=True)

    if failures:
        print("FAILED: %d checks: %s" % (len(failures), failures))
        return 1
    print("ALL TESTS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())