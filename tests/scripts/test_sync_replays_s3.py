#!/usr/bin/env python3
"""Unit and loopback integration tests for tools/sync_replays_s3.py (Phase 2B S3 replay sync)."""
import datetime
import http.server
import json
import os
import sys
import tempfile
import threading
import unittest
import urllib.parse

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
sys.path.insert(0, os.path.dirname(__file__))
sys.path.insert(0, os.path.join(REPO, "tools"))

import quick_http  # noqa: E402
import sync_replays_s3 as s3sync  # noqa: E402


class FakeS3Server:
    """Minimal in-memory path-style S3 HTTP server supporting HEAD, PUT, GET, and ListObjectsV2."""

    def __init__(self, bucket="ants-replays"):
        self.bucket = bucket
        self.objects = {}
        self.auth_headers = []
        outer = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, fmt, *args):
                pass

            def _split_target(self):
                parsed = urllib.parse.urlsplit(self.path)
                parts = parsed.path.lstrip("/").split("/", 1)
                bkt = parts[0] if parts else ""
                key = urllib.parse.unquote(parts[1]) if len(parts) == 2 else ""
                qs = urllib.parse.parse_qs(parsed.query)
                return bkt, key, qs

            def _record_auth(self):
                auth = self.headers.get("Authorization", "")
                outer.auth_headers.append(auth)
                return auth.startswith("AWS4-HMAC-SHA256 ")

            def do_HEAD(self):
                if not self._record_auth():
                    self.send_response(403)
                    self.end_headers()
                    return
                bkt, key, _ = self._split_target()
                if bkt == outer.bucket and key in outer.objects:
                    self.send_response(200)
                    self.send_header("Content-Length", str(len(outer.objects[key])))
                    self.end_headers()
                else:
                    self.send_response(404)
                    self.end_headers()

            def do_PUT(self):
                if not self._record_auth():
                    self.send_response(403)
                    self.end_headers()
                    return
                bkt, key, _ = self._split_target()
                length = int(self.headers.get("Content-Length", "0"))
                body = self.rfile.read(length)
                if bkt != outer.bucket or not key:
                    self.send_response(400)
                    self.end_headers()
                    return
                outer.objects[key] = body
                self.send_response(200)
                self.send_header("Content-Length", "0")
                self.end_headers()

            def do_GET(self):
                if not self._record_auth():
                    self.send_response(403)
                    self.end_headers()
                    return
                bkt, key, qs = self._split_target()
                if bkt != outer.bucket:
                    self.send_response(404)
                    self.end_headers()
                    return
                if not key and qs.get("list-type") == ["2"]:
                    prefix = qs.get("prefix", [""])[0]
                    matched = sorted(k for k in outer.objects if k.startswith(prefix))
                    items = "".join("<Contents><Key>%s</Key></Contents>" % k for k in matched)
                    xml = (
                        '<?xml version="1.0" encoding="UTF-8"?>'
                        '<ListBucketResult xmlns="http://s3.amazonaws.com/doc/2006-03-01/">'
                        "<IsTruncated>false</IsTruncated>%s</ListBucketResult>" % items
                    ).encode("utf-8")
                    self.send_response(200)
                    self.send_header("Content-Type", "application/xml")
                    self.send_header("Content-Length", str(len(xml)))
                    self.end_headers()
                    self.wfile.write(xml)
                    return
                if key in outer.objects:
                    data = outer.objects[key]
                    self.send_response(200)
                    self.send_header("Content-Type", "application/octet-stream")
                    self.send_header("Content-Length", str(len(data)))
                    self.end_headers()
                    self.wfile.write(data)
                    return
                self.send_response(404)
                self.end_headers()

        self._srv = quick_http.QuickThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self._srv.server_address[1]
        self._thread = threading.Thread(target=self._srv.serve_forever, daemon=True)
        self._thread.start()

    def close(self):
        self._srv.shutdown()
        self._srv.server_close()
        self._thread.join(timeout=3.0)


class FakeDrainShard:
    """Loopback HTTP server mimicking a shard draining from 2 matches -> 0 matches."""

    def __init__(self):
        self.calls = 0
        outer = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, fmt, *args):
                pass

            def do_GET(self):
                if self.path == "/readyz":
                    outer.calls += 1
                    body = json.dumps({"ok": False, "draining": True, "restoring": 0}).encode("utf-8")
                    self.send_response(503)
                elif self.path == "/busy":
                    matches = 1 if outer.calls < 2 else 0
                    body = json.dumps({"matches": matches, "players": matches * 2}).encode("utf-8")
                    self.send_response(200)
                else:
                    body = b"{}"
                    self.send_response(404)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

        self._srv = quick_http.QuickThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.port = self._srv.server_address[1]
        self._thread = threading.Thread(target=self._srv.serve_forever, daemon=True)
        self._thread.start()

    def close(self):
        self._srv.shutdown()
        self._srv.server_close()
        self._thread.join(timeout=3.0)


class SyncReplaysS3Tests(unittest.TestCase):
    def test_filename_and_prefix_validation(self):
        self.assertTrue(s3sync.valid_filename("ants-TREASURE-20261215-120000Z.antsrep", "replays"))
        self.assertFalse(s3sync.valid_filename("ants-TREASURE-20261215-120000Z.antsrep.tmp", "replays"))
        self.assertFalse(s3sync.valid_filename("../escape.antsrep", "replays"))
        self.assertFalse(s3sync.valid_filename(".hidden.antsrep", "replays"))
        self.assertFalse(s3sync.valid_filename("sub/file.antsrep", "replays"))
        self.assertTrue(s3sync.valid_filename("Fight Island.lvl", "maps"))
        self.assertTrue(s3sync.valid_filename("TINY.LVL", "maps"))
        self.assertFalse(s3sync.valid_filename("evil.exe", "maps"))

        self.assertEqual(s3sync.normalize_prefix("replays"), "replays/")
        self.assertEqual(s3sync.normalize_prefix("/replays/s1/"), "replays/s1/")
        self.assertEqual(s3sync.normalize_prefix(""), "")
        with self.assertRaises(ValueError):
            s3sync.normalize_prefix("../bad")

    def test_sigv4_deterministic_signature(self):
        dt = datetime.datetime(2026, 12, 15, 12, 0, 0, tzinfo=datetime.timezone.utc)
        h1, q1 = s3sync.sign_v4("GET", "s3.example.test", "/ants-replays", {"list-type": "2", "prefix": "replays/"}, b"", "AKIAEXAMPLE", "SECRETEXAMPLE", region="auto", now_utc=dt)
        h2, q2 = s3sync.sign_v4("GET", "s3.example.test", "/ants-replays", {"prefix": "replays/", "list-type": "2"}, b"", "AKIAEXAMPLE", "SECRETEXAMPLE", region="auto", now_utc=dt)
        self.assertEqual(h1["Authorization"], h2["Authorization"])
        self.assertEqual(q1, "list-type=2&prefix=replays%2F")
        self.assertEqual(q1, q2)
        self.assertNotIn("SECRETEXAMPLE", h1["Authorization"])

    def test_push_pull_dry_run_and_drain_wait(self):
        s3 = FakeS3Server("ants-replays")
        drain = FakeDrainShard()
        try:
            client = s3sync.S3Client(
                endpoint="http://127.0.0.1:%d" % s3.port,
                bucket="ants-replays",
                access_key="test-key",
                secret_key="test-secret",
                region="auto",
            )
            with tempfile.TemporaryDirectory() as src, tempfile.TemporaryDirectory() as dst:
                r1 = os.path.join(src, "ants-TREASURE-20261215-010000Z.antsrep")
                r2 = os.path.join(src, "ants-SMALL-20261215-020000Z.antsrep")
                tmp = os.path.join(src, "ants-TINY-20261215-030000Z.antsrep.tmp")
                with open(r1, "wb") as f:
                    f.write(b"ANTSREP-ONE")
                with open(r2, "wb") as f:
                    f.write(b"ANTSREP-TWO")
                with open(tmp, "wb") as f:
                    f.write(b"IN-FLIGHT")
                # Age r1 & r2 past MIN_FILE_AGE_SECONDS; leave r2 fresh on first pass
                old_ts = 1000.0
                os.utime(r1, (old_ts, old_ts))
                os.utime(r2, (1009.5, 1009.5))

                # Dry-run writes nothing
                dry = s3sync.sync_push(client, src, prefix="replays/", dry_run=True, now_fn=lambda: 1010.0)
                self.assertEqual(dry, {"uploaded": 1, "skipped": 0, "ignored": 2})
                self.assertEqual(s3.objects, {})

                # Real push uploads r1, ignores fresh r2 and .tmp
                res1 = s3sync.sync_push(client, src, prefix="replays/", now_fn=lambda: 1010.0)
                self.assertEqual(res1, {"uploaded": 1, "skipped": 0, "ignored": 2})
                self.assertEqual(s3.objects["replays/ants-TREASURE-20261215-010000Z.antsrep"], b"ANTSREP-ONE")

                # Once r2 ages, second push skips r1 and uploads r2
                res2 = s3sync.sync_push(client, src, prefix="replays/", now_fn=lambda: 1020.0)
                self.assertEqual(res2, {"uploaded": 1, "skipped": 1, "ignored": 1})
                self.assertEqual(s3.objects["replays/ants-SMALL-20261215-020000Z.antsrep"], b"ANTSREP-TWO")

                # Inject an unsafe remote key to verify pull ignores traversal keys
                s3.objects["replays/../escape.antsrep"] = b"BAD"

                # Pull into empty dst downloads both valid replays and skips unsafe key
                pulled = s3sync.sync_pull(client, dst, prefix="replays/")
                self.assertEqual(pulled, {"downloaded": 2, "skipped": 0, "ignored": 1})
                with open(os.path.join(dst, "ants-TREASURE-20261215-010000Z.antsrep"), "rb") as f:
                    self.assertEqual(f.read(), b"ANTSREP-ONE")
                with open(os.path.join(dst, "ants-SMALL-20261215-020000Z.antsrep"), "rb") as f:
                    self.assertEqual(f.read(), b"ANTSREP-TWO")

                # Second pull is idempotent
                pulled2 = s3sync.sync_pull(client, dst, prefix="replays/")
                self.assertEqual(pulled2, {"downloaded": 0, "skipped": 2, "ignored": 1})

                # Drain wait polls fake shard until matches == 0
                drained = s3sync.wait_for_shard_drain("http://127.0.0.1:%d" % drain.port, poll_seconds=0.05, timeout_seconds=5.0)
                self.assertTrue(drained)
                self.assertGreaterEqual(drain.calls, 2)
        finally:
            s3.close()
            drain.close()


if __name__ == "__main__":
    unittest.main()
