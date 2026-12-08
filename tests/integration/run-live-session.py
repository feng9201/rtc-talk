#!/usr/bin/env python3
"""Explicit development-service check in a unique room, never a product login."""

import argparse
import hashlib
import json
import os
import re
import shlex
import subprocess
import urllib.parse
import urllib.request
import uuid


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--server", required=True)
    parser.add_argument("--client", required=True)
    parser.add_argument("--dev-token", action="store_true", required=True)
    parser.add_argument("--report")
    parser.add_argument("--audio-output", help="explicit qualified output identity; lifecycle only, no test audio")
    parser.add_argument("--board-host")
    parser.add_argument("--board-user", default="root")
    parser.add_argument("--known-hosts")
    parser.add_argument("--password-env", default="RTC_BOARD_PASSWORD")
    args = parser.parse_args()
    origin = urllib.parse.urlsplit(args.server)
    if (origin.scheme not in ("http", "https") or not origin.netloc or
            origin.username or origin.password or origin.query or origin.fragment or
            origin.path not in ("", "/")):
        parser.error("expected an explicit HTTP(S) development origin")
    suffix = uuid.uuid4().hex[:20]
    uid, room = "rk-engine-" + suffix, "rk-engine-" + suffix
    report = {"ok": False, "scope": "session-control-only", "uid": uid, "room": room}
    if args.audio_output:
        report["scope"] = "receive-backend initialization and release across three real-service room cycles; no sound verification"
    try:
        binary = os.path.abspath(args.client)
        with open(binary, "rb") as stream:
            report["client_sha256"] = hashlib.sha256(stream.read()).hexdigest()
        opener = urllib.request.build_opener(urllib.request.ProxyHandler({}))
        query = urllib.parse.urlencode({"uid": uid, "rooms": room})
        with opener.open(args.server.rstrip("/") + "/dev/token?" + query,
                         timeout=5) as response:
            token = json.load(response)["token"]
        if not isinstance(token, str) or not 1 <= len(token) <= 8192:
            raise ValueError("invalid credential response")
        endpoint = ("wss://" if origin.scheme == "https" else "ws://")
        endpoint += origin.netloc + "/talk/v1/ws"
        command = [binary, endpoint, room]
        if args.audio_output:
            command += ["--audio-output", args.audio_output]
        if origin.scheme == "http":
            command.append("--development-allow-ws")
        child_env = None
        if args.board_host:
            if (not re.fullmatch(r"[A-Za-z0-9_.:-]+", args.board_host) or
                    not re.fullmatch(r"[A-Za-z0-9_-]+", args.board_user) or
                    not args.known_hosts or not os.environ.get(args.password_env)):
                parser.error("board address, verified known-hosts and password env required")
            child_env = os.environ.copy()
            child_env["SSHPASS"] = child_env.pop(args.password_env)
            common = ["-o", "ConnectTimeout=5", "-o", "ConnectionAttempts=1",
                      "-o", "ServerAliveInterval=2", "-o", "ServerAliveCountMax=1",
                      "-o", "StrictHostKeyChecking=yes", "-o",
                      "UserKnownHostsFile=" + os.path.abspath(args.known_hosts)]
            target = args.board_user + "@" + args.board_host
            ssh = ["sshpass", "-e", "ssh"] + common + [target]
            created = subprocess.run(ssh + ["mktemp -d /tmp/rtc-engine.XXXXXXXX"],
                                     text=True, capture_output=True, env=child_env,
                                     timeout=12)
            remote = created.stdout.strip() if created.returncode == 0 else ""
            if not re.fullmatch(r"/tmp/rtc-engine\.[A-Za-z0-9]{8}", remote):
                raise ValueError("isolated board directory unavailable")
            report["board_directory"] = remote
            # OpenSSH 8 already uses legacy SCP and does not recognize -O.
            usage = subprocess.run(["scp"], text=True, capture_output=True,
                                   timeout=5).stderr
            legacy = ["-O"] if re.search(r"usage: scp \[[^\]]*O", usage) else []
            root = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
            sdk = os.path.join(root, "third_party/log-cpp/lib/linux-aarch64/"
                              "librtc_log_adapter.so.1.0.0")
            artifacts = [(binary, "rtc_live_session_test"), (sdk, "librtc_log_adapter.so.1")]
            if args.audio_output:
                artifacts.append((os.path.join(os.path.dirname(binary), "librtc_audio_receive.so.1.0.0"),
                                  "librtc_audio_receive.so.1"))
            for source, name in artifacts:
                uploaded = subprocess.run(["sshpass", "-e", "scp"] + legacy + common +
                                          [source, target + ":" + remote + "/" + name],
                                          text=True, capture_output=True, env=child_env,
                                          timeout=15)
                if uploaded.returncode != 0:
                    raise ValueError("board artifact upload failed")
            command[0] = remote + "/rtc_live_session_test"
            command = ssh + ["LD_LIBRARY_PATH=" + shlex.quote(remote) +
                             " timeout -k 2 30 " + shlex.join(command)]
        result = subprocess.run(command, input=token + "\n", text=True,
                                capture_output=True, timeout=40, env=child_env)
        token = ""
        expected = ["connected", "joined", "left", "joined", "left",
                    "joined", "left", "shutdown", "PASS"]
        steps = result.stdout.splitlines()
        report.update({"exit": result.returncode, "completed_steps": steps
                       if all(step in set(expected) for step in steps) else [],
                       "operation_error_codes": [int(code) for code in re.findall(
                           r"^operation failed code=(\d+)$", result.stderr, re.MULTILINE)],
                       "stderr_present": bool(result.stderr),
                       "ok": result.returncode == 0 and steps == expected})
    except (OSError, ValueError, KeyError, TypeError, subprocess.TimeoutExpired):
        report["error"] = "development credential/transport/response/timeout failure"
    encoded = json.dumps(report, ensure_ascii=False, indent=2)
    print(encoded)
    if args.report:
        with open(args.report, "w", encoding="utf-8") as stream:
            stream.write(encoded + "\n")
    return 0 if report["ok"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
