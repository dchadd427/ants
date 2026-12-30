#!/usr/bin/env python3
"""Check public routes without following redirects or logging credentials."""

import argparse
import base64
import http.client
import json
import math
import os
import time
from urllib.parse import urlsplit

DEFAULT = "https://play.playants.org"
LOGIN = "/hub/login?next=home"
START = "/hub/desktop/start"
CHECKS = ("/", "/play", "/lobbies", "/live", "/hub/config", LOGIN, START, "/hub/ws", "/ws")


def check(base, path, timeout):
    connection = http.client.HTTPSConnection if base.scheme == "https" else http.client.HTTPConnection
    conn = connection(base.hostname, base.port, timeout=timeout)
    headers = {"Host": base.netloc}
    method = "POST" if path == START else "GET"
    expected = 200
    if path.endswith("/ws"):
        expected = 101
        headers.update({
            "Connection": "Upgrade", "Upgrade": "websocket", "Sec-WebSocket-Version": "13",
            "Sec-WebSocket-Key": base64.b64encode(os.urandom(16)).decode("ascii"),
        })
    elif path == LOGIN:
        expected = 302
    elif path == "/hub/config":
        origin = f"{base.scheme}://{base.netloc}"
        headers.update({"Origin": origin, "Referer": origin + "/", "Sec-Fetch-Site": "same-origin"})
    try:
        conn.request(method, path, headers=headers)
        with conn.getresponse() as response:
            code = response.status
            if code != expected:
                return code, False
            if path == LOGIN:
                destination = response.getheader("Location", "")
                return code, destination.partition("?")[0] == "https://discord.com/oauth2/authorize"
            if path in ("/lobbies", "/live", "/hub/config", START):
                try:
                    data = json.loads(response.read())
                except (ValueError, RecursionError):
                    return code, False
                if path == START:
                    return code, isinstance(data, dict) and all(
                        isinstance(data.get(key), str) and data[key].strip() for key in ("login_url", "poll_token")
                    )
            return code, True
    finally:
        conn.close()


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--base-url", default=DEFAULT)
    parser.add_argument("--timeout", type=float, default=10)
    args = parser.parse_args(argv)
    try:
        base = urlsplit(args.base_url)
        if (base.scheme not in ("http", "https") or not base.hostname or base.username is not None
                or base.path not in ("", "/") or base.query or base.fragment or base.port == 0
                or not math.isfinite(args.timeout) or args.timeout <= 0):
            raise ValueError
    except ValueError:
        print("FAIL invalid base URL or timeout")
        return 1

    passed = True
    for path in CHECKS:
        started = time.monotonic()
        try:
            status, ok = check(base, path, args.timeout)
        except (OSError, http.client.HTTPException, ValueError, OverflowError):
            status, ok = "---", False
        elapsed = (time.monotonic() - started) * 1000
        print(f"{'PASS' if ok else 'FAIL'} {path} HTTP {status} {elapsed:.0f} ms", flush=True)
        passed &= ok
    return 0 if passed else 1


if __name__ == "__main__":
    raise SystemExit(main())
