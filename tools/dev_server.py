#!/usr/bin/env python3
"""Cross-platform local development server runner for Ants-3D.

Spawns:
  1. `ants_server` (TCP :4001, WS :4002, CTL :4010, Replay/Lobbies :4020)
     using `Community-Maps/` with 64 demo rooms and 150 demo lobbies.
  2. Optionally `hub` (HTTP/WS :4040) when Python >= 3.12 is available.
  3. A lightweight local HTTP reverse-proxy on `127.0.0.1:8080` routing:
       /lobbies, /live, /replays, /history, /maps -> 127.0.0.1:4020
       /stats, /busy                              -> 127.0.0.1:4002
       /hub/*                                     -> 127.0.0.1:4040

Point `electron-client/` at `http://127.0.0.1:8080` for local multiplayer,
50-lobby scaling, and main chat testing.
"""

from __future__ import annotations

import argparse
import http.client
import http.server
import os
import shutil
import signal
import socketserver
import subprocess
import sys
import threading
import time
from pathlib import Path
from typing import Optional

REPO_ROOT = Path(__file__).resolve().parent.parent


def find_server_binary(explicit: Optional[str]) -> Optional[Path]:
    if explicit:
        p = Path(explicit).expanduser().resolve()
        return p if p.is_file() else None
    exe = ".exe" if os.name == "nt" else ""
    candidates = [
        REPO_ROOT / "build" / "src" / "ants_server" / "Release" / f"ants_server{exe}",
        REPO_ROOT / "build" / "src" / "ants_server" / "Debug" / f"ants_server{exe}",
        REPO_ROOT / "build" / "src" / "ants_server" / f"ants_server{exe}",
        REPO_ROOT / "build" / f"ants_server{exe}",
    ]
    for cand in candidates:
        if cand.is_file():
            return cand
    found = shutil.which(f"ants_server{exe}")
    return Path(found) if found else None


def pick_default_map(maps_dir: Path, explicit: Optional[str]) -> str:
    if explicit:
        return explicit
    for entry in sorted(maps_dir.iterdir()):
        if entry.is_file() and entry.suffix.lower() == ".lvl":
            return entry.name
    raise SystemExit(f"[dev_server] No .lvl maps found in {maps_dir}")


def make_proxy_handler(ws_port: int, replay_port: int, hub_port: int):
    class ProxyHandler(http.server.BaseHTTPRequestHandler):
        protocol_version = "HTTP/1.1"

        def log_message(self, fmt: str, *args) -> None:
            sys.stdout.write(f"[proxy] {self.address_string()} - {fmt % args}\n")
            sys.stdout.flush()

        def _target_port(self) -> Optional[int]:
            path = self.path.split("?", 1)[0]
            if path.startswith("/hub/") or path == "/hub":
                return hub_port
            if path in ("/stats", "/busy") or path.startswith("/stats/"):
                return ws_port
            if (
                path in ("/lobbies", "/live", "/replays", "/history", "/maps")
                or path.startswith(("/lobbies/", "/live/", "/replays/", "/history/", "/maps/"))
            ):
                return replay_port
            return None

        def _forward(self) -> None:
            port = self._target_port()
            if port is None:
                body = b'{"error":"not_found"}\n'
                self.send_response(404)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Access-Control-Allow-Origin", "*")
                self.end_headers()
                self.wfile.write(body)
                return

            length = int(self.headers.get("Content-Length", "0") or "0")
            req_body = self.rfile.read(length) if length > 0 else None
            headers = {
                k: v
                for k, v in self.headers.items()
                if k.lower() not in ("host", "connection", "accept-encoding")
            }
            headers["Host"] = f"127.0.0.1:{port}"
            headers["Connection"] = "close"

            try:
                conn = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
                conn.request(self.command, self.path, body=req_body, headers=headers)
                resp = conn.getresponse()
                data = resp.read()
                self.send_response(resp.status, resp.reason)
                for k, v in resp.getheaders():
                    if k.lower() in ("transfer-encoding", "connection", "content-length"):
                        continue
                    self.send_header(k, v)
                self.send_header("Access-Control-Allow-Origin", "*")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                if self.command != "HEAD":
                    self.wfile.write(data)
                conn.close()
            except OSError as exc:
                body = f'{{"error":"upstream_unavailable","detail":"{exc}"}}\n'.encode("utf-8")
                self.send_response(502)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Access-Control-Allow-Origin", "*")
                self.end_headers()
                self.wfile.write(body)

        def do_OPTIONS(self) -> None:
            self.send_response(204)
            self.send_header("Access-Control-Allow-Origin", "*")
            self.send_header("Access-Control-Allow-Methods", "GET, POST, PUT, DELETE, OPTIONS")
            self.send_header("Access-Control-Allow-Headers", "Content-Type, Authorization")
            self.send_header("Content-Length", "0")
            self.end_headers()

        def do_GET(self) -> None:
            self._forward()

        def do_POST(self) -> None:
            self._forward()

        def do_HEAD(self) -> None:
            self._forward()

    return ProxyHandler


class ThreadingHTTPServer(socketserver.ThreadingMixIn, http.server.HTTPServer):
    daemon_threads = True
    allow_reuse_address = True


def main() -> int:
    parser = argparse.ArgumentParser(description="Run local Ants-3D dev server stack.")
    parser.add_argument("--server-bin", default=None, help="Path to ants_server executable")
    parser.add_argument("--maps-dir", default=str(REPO_ROOT / "Community-Maps"), help="Maps directory")
    parser.add_argument("--demo-map", default=None, help="Default demo map filename inside --maps-dir")
    parser.add_argument("--results-dir", default=str(REPO_ROOT / ".local-server" / "results"))
    parser.add_argument("--port", type=int, default=4001, help="TCP game port")
    parser.add_argument("--ws-port", type=int, default=4002, help="WebSocket game port")
    parser.add_argument("--ctl-port", type=int, default=4010, help="Control HTTP port")
    parser.add_argument("--replay-port", type=int, default=4020, help="Replay/lobbies HTTP port")
    parser.add_argument("--hub-port", type=int, default=4040, help="Chat hub port")
    parser.add_argument("--proxy-port", type=int, default=8080, help="Unified local HTTP proxy port")
    parser.add_argument("--no-hub", action="store_true", help="Skip starting the Python chat hub")
    args = parser.parse_args()

    server_bin = find_server_binary(args.server_bin)
    if server_bin is None:
        sys.stderr.write(
            "[dev_server] ants_server binary not found. Build it first:\n"
            "  cmake --build build --config Release --target ants_server\n"
        )
        return 1

    maps_dir = Path(args.maps_dir).resolve()
    if not maps_dir.is_dir():
        sys.stderr.write(f"[dev_server] Maps directory not found: {maps_dir}\n")
        return 1

    demo_map = pick_default_map(maps_dir, args.demo_map)
    results_dir = Path(args.results_dir).resolve()
    results_dir.mkdir(parents=True, exist_ok=True)

    server_cmd = [
        str(server_bin),
        "--maps", str(maps_dir),
        "--community-maps", str(maps_dir),
        "--port", str(args.port),
        "--ws-port", str(args.ws_port),
        "--ctl-port", str(args.ctl_port),
        "--replay-port", str(args.replay_port),
        "--demo-rooms", "64",
        "--demo-lobbies", "150",
        "--demo-map", demo_map,
        "--results-dir", str(results_dir),
        "--no-address-limits",
    ]

    procs: list[subprocess.Popen] = []
    print(f"[dev_server] Starting ants_server: {' '.join(server_cmd)}")
    procs.append(subprocess.Popen(server_cmd, cwd=str(REPO_ROOT)))

    if not args.no_hub:
        if sys.version_info >= (3, 12):
            hub_env = os.environ.copy()
            hub_env.setdefault("ANTS_HUB_HOST", "127.0.0.1")
            hub_env.setdefault("ANTS_HUB_PORT", str(args.hub_port))
            hub_env.setdefault("ANTS_HUB_DB", str(results_dir.parent / "hub.db"))
            hub_env.setdefault("ANTS_HUB_PUBLIC_URL", f"http://127.0.0.1:{args.proxy_port}")
            hub_env.setdefault("ANTS_HUB_TEST_LOGIN", "1")
            print(f"[dev_server] Starting chat hub on 127.0.0.1:{args.hub_port}")
            procs.append(subprocess.Popen([sys.executable, "-m", "hub"], cwd=str(REPO_ROOT), env=hub_env))
        else:
            print(
                f"[dev_server] Skipping native hub (Python 3.12+ required, found "
                f"{sys.version_info.major}.{sys.version_info.minor}). "
                f"Use docker-compose.local.yml to run ants-hub."
            )

    handler = make_proxy_handler(args.ws_port, args.replay_port, args.hub_port)
    httpd = ThreadingHTTPServer(("127.0.0.1", args.proxy_port), handler)
    proxy_thread = threading.Thread(target=httpd.serve_forever, daemon=True)
    proxy_thread.start()
    print(f"[dev_server] Local proxy listening on http://127.0.0.1:{args.proxy_port}")
    print(f"[dev_server] Point electron-client serverUrl to http://127.0.0.1:{args.proxy_port}")

    stop_event = threading.Event()

    def handle_signal(_signum, _frame):
        stop_event.set()

    signal.signal(signal.SIGINT, handle_signal)
    if hasattr(signal, "SIGTERM"):
        signal.signal(signal.SIGTERM, handle_signal)

    try:
        while not stop_event.is_set():
            if procs[0].poll() is not None:
                print(f"[dev_server] ants_server exited with code {procs[0].returncode}")
                break
            time.sleep(0.25)
    finally:
        print("[dev_server] Shutting down...")
        httpd.shutdown()
        httpd.server_close()
        for proc in procs:
            if proc.poll() is None:
                proc.terminate()
        for proc in procs:
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
