"""The image converter's door (docs/HUB_IMAGES.md): one small HTTP server that does one thing for one caller, the chat hub, on the stack's private network.

  POST /convert   body = the bytes of an uploaded image (at most 4 MiB, a `Content-Length` and nothing else)
                  200  one line of JSON (`x`, `w`, `h`, `tw`, `th`, `anim`, `still`, `full`, `thumb`: the type and sizes of the two files and their lengths), a newline, the image, the thumbnail
                  4xx  {"error": code}: `type`, `pixels`, `bad`, `frames`, `big` (what imgconv/convert.py says), `length`, `body`
  GET  /health    200, for the container's health check

The server holds no secret, reads no file, writes no file and talks to nobody: it is given bytes and answers with bytes. It runs a ThreadingHTTPServer so GET /health always responds immediately even while a heavy conversion is running, while a bounded semaphore serializes child conversions (one child process at a time, with a small bounded in-flight queue; excess or timed-out conversion requests get 503 busy). Every conversion runs in a child process of its own with a CPU limit, a memory limit and a wall clock limit, so that a crash or a hang inside a decoder is one refused image and never a dead service. SIGTERM and SIGINT trigger a clean shutdown so container stops exit 0 without waiting for SIGKILL. Nothing of the image or of the caller is logged: a line says a code and a size.
"""
import http.server
import json
import multiprocessing
import os
import signal
import sys
import threading
import time

try:
    import resource
except ImportError:
    resource = None

import convert as convertmod

MAX_BODY = 4 * 1024 * 1024
WALL_SECONDS = 10.0                     # the child is killed after this long, whatever it is doing
CPU_SECONDS = 8                         # ... and by the kernel after this much CPU
WORKING_BYTES = 512 * 1024 * 1024       # what a conversion may take on top of the address space that its process has when it starts (a legal 24 megapixel image peaks at about 300 MB). The container has
                                        # 768 MB (docker-compose.stack.yml: a test keeps the two apart), so a conversion that wants more gets a MemoryError and is `bad`, and the kernel's OOM killer is never asked
READ_SECONDS = 15.0                     # a request that is not all there by then is dropped
MAX_CONVERSIONS = 1                     # at most one forked conversion child runs at a time (keeps peak memory within WORKING_BYTES and avoids fork floods under pids_limit=16)
MAX_CONVERT_INFLIGHT = 4                # at most this many POST /convert requests (running + queued) at once; excess are refused immediately with 503 busy before reading their body
QUEUE_SECONDS = WALL_SECONDS            # max seconds a queued POST /convert waits for the conversion slot before returning 503 busy


def address_space():
    """The address space that this process has now, in bytes, or None where it cannot be read (only Linux, where the limit is kept, has /proc)."""
    try:
        with open("/proc/self/statm") as f:
            return int(f.read().split()[0]) * os.sysconf("SC_PAGE_SIZE")
    except (OSError, ValueError, IndexError, AttributeError):
        return None


def child(conn, data):
    """The conversion, in a process of its own: the limits first, then the decoder, then the answer through the pipe (a crash sends nothing, which the parent reads as `bad`)."""
    signal.signal(signal.SIGTERM, signal.SIG_DFL)
    signal.signal(signal.SIGINT, signal.SIG_DFL)
    if resource is not None:
        now = address_space()
        for which, value in ((resource.RLIMIT_CPU, CPU_SECONDS), (resource.RLIMIT_AS, None if now is None else now + WORKING_BYTES)):
            try:
                if value is not None:
                    resource.setrlimit(which, (value, value))
            except (ValueError, OSError):
                pass                                    # (a platform without that limit: the container's own are what hold)
    try:
        r = convertmod.convert(data)
        conn.send(("ok", tuple(r)))
    except convertmod.ConvertError as e:
        conn.send(("error", e.code))
    except BaseException:
        conn.send(("error", "bad"))
    finally:
        conn.close()


def run_child(data, wall=WALL_SECONDS):
    """(`ok`, Result) or (`error`, code): the conversion in a forked child, killed when it takes too long."""
    ctx = multiprocessing.get_context("fork")
    parent, kid = ctx.Pipe(duplex=False)
    process = ctx.Process(target=child, args=(kid, data), daemon=True)
    process.start()
    kid.close()
    try:
        if parent.poll(wall):
            try:
                kind, value = parent.recv()
            except (EOFError, OSError):
                return "error", "bad"
            return kind, convertmod.Result(*value) if kind == "ok" else value
        return "error", "bad"                           # (too slow: it is killed below, and the answer is the same as for a file that cannot be read)
    finally:
        parent.close()
        if process.is_alive():
            process.kill()
        process.join(2)


class Handler(http.server.BaseHTTPRequestHandler):
    server_version = "AntsImg"
    sys_version = ""
    protocol_version = "HTTP/1.1"
    timeout = READ_SECONDS

    def log_message(self, *args):
        pass                                            # (nothing of a request is logged: the server's own lines say a code and a size, below)

    def send(self, status, body, content_type="application/json", headers=None):
        self.close_connection = True
        try:
            self.send_response(status)
            self.send_header("Content-Type", content_type)
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            for name, value in (headers or {}).items():
                self.send_header(name, value)
            self.end_headers()
            self.wfile.write(body)
        except OSError:
            pass

    def error(self, status, code, headers=None):
        self.send(status, json.dumps({"error": code}).encode("ascii"), headers=headers)

    def do_GET(self):
        if self.path == "/health":
            return self.send(200, b'{"ok":true}')
        self.error(404, "not_found")

    def do_POST(self):
        if self.path != "/convert":
            return self.error(404, "not_found")
        length = self.headers.get("Content-Length", "")
        if "Transfer-Encoding" in self.headers or not length.isdigit() or not 1 <= int(length) <= MAX_BODY:
            return self.error(413 if length.isdigit() and int(length) > MAX_BODY else 400, "length")
        if not self.server.convert_queue.acquire(blocking=False):
            return self.error(503, "busy", {"Retry-After": "1"})
        try:
            try:
                data = self.rfile.read(int(length))
            except OSError:
                return
            if len(data) != int(length):
                return self.error(400, "body")
            if not self.server.convert_sem.acquire(timeout=self.server.queue_seconds):
                return self.error(503, "busy", {"Retry-After": "1"})
            try:
                started = time.monotonic()
                kind, value = run_child(data)
                ms = int((time.monotonic() - started) * 1000)
                if kind != "ok":
                    print("convert code=%s bytes=%d ms=%d" % (value, len(data), ms), file=sys.stderr, flush=True)
                else:
                    print("convert code=ok x=%s bytes=%d ms=%d" % (value.x, len(data), ms), file=sys.stderr, flush=True)
            finally:
                self.server.convert_sem.release()
            if kind != "ok":
                return self.error(422, value)
            head = {"x": value.x, "w": value.w, "h": value.h, "tw": value.tw, "th": value.th, "anim": bool(value.anim), "still": bool(value.still), "full": len(value.full), "thumb": len(value.thumb)}
            self.send(200, json.dumps(head, separators=(",", ":")).encode("ascii") + b"\n" + value.full + value.thumb, "application/octet-stream")
        finally:
            self.server.convert_queue.release()


class Server(http.server.ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = True
    request_queue_size = 8

    def __init__(self, address, handler=Handler, *, max_conversions=MAX_CONVERSIONS, max_inflight=MAX_CONVERT_INFLIGHT, queue_seconds=QUEUE_SECONDS):
        super().__init__(address, handler)
        self.convert_sem = threading.Semaphore(max(1, int(max_conversions)))
        self.convert_queue = threading.Semaphore(max(1, int(max_inflight)))
        self.queue_seconds = float(queue_seconds)


def make(host, port, **kw):
    return Server((host, port), Handler, **kw)


def main():
    port = int(os.environ.get("ANTS_IMG_PORT", "4050"))
    server = make(os.environ.get("ANTS_IMG_HOST", "0.0.0.0"), port)
    stopping = threading.Event()

    def stop(_signum, _frame):
        if not stopping.is_set():
            stopping.set()
            threading.Thread(target=server.shutdown, daemon=True).start()

    if threading.current_thread() is threading.main_thread():
        signal.signal(signal.SIGTERM, stop)
        signal.signal(signal.SIGINT, stop)
    print("listening port=%d" % server.server_address[1], file=sys.stderr, flush=True)
    try:
        server.serve_forever()
    finally:
        server.server_close()
    return 0


if __name__ == "__main__":
    sys.exit(main())
