#!/usr/bin/env python3
"""Zero-dependency S3-compatible replay and map archive sync tool (Phase 2B, docs/LOAD_BALANCING.md).

Syncs completed `.antsrep` match replays (or custom `.lvl` maps) between a game shard's local
volume and any S3-compatible object storage bucket (R2, S3, MinIO, etc.) using AWS Signature
Version 4 (HMAC-SHA256) over standard library HTTP/HTTPS.

Environment variables:
  ANTS_S3_ENDPOINT           https://<endpoint-host>[:port] (http:// allowed for local MinIO/tests)
  ANTS_S3_BUCKET             bucket name (3-63 lowercase letters, digits, dots, hyphens)
  ANTS_S3_REGION             signing region (default: auto)
  ANTS_S3_ACCESS_KEY_ID      access key id (never logged)
  ANTS_S3_SECRET_ACCESS_KEY  secret access key (never logged)
  ANTS_S3_PREFIX             optional key prefix (default: replays/)

Examples:
  # Push completed replays from a shard to object storage:
  python3 tools/sync_replays_s3.py --dir /results/replays --mode push

  # Wait for a draining shard to finish all active matches, then archive its final replays:
  python3 tools/sync_replays_s3.py --dir /results/replays --mode push --drain-wait http://127.0.0.1:4002

  # Pull archived replays to a fresh node or history service:
  python3 tools/sync_replays_s3.py --dir /results/replays --mode pull
"""
import argparse
import datetime
import hashlib
import hmac
import http.client
import json
import os
import re
import ssl
import sys
import time
import urllib.parse
import xml.etree.ElementTree as ET

REPLAY_NAME_RE = re.compile(r"^[A-Za-z0-9_.-]{1,120}\.antsrep\Z")
MAP_NAME_RE = re.compile(r"^[A-Za-z0-9_. -]{1,120}\.(?:lvl|LVL)\Z")
BUCKET_RE = re.compile(r"^[a-z0-9][a-z0-9.-]{1,61}[a-z0-9]\Z")
PREFIX_RE = re.compile(r"^[A-Za-z0-9/_.-]{0,128}\Z")
MAX_OBJECT_BYTES = 18 * 1024 * 1024  # 18 MiB (ants_server max replay is 16 MiB + map header)
MIN_FILE_AGE_SECONDS = 2.0


def valid_filename(name, kind="replays"):
    """Return True if `name` is a safe flat filename (no traversal, no slashes, expected extension)."""
    if not isinstance(name, str) or "/" in name or "\\" in name or ".." in name or name.startswith("."):
        return False
    if kind == "maps":
        return bool(MAP_NAME_RE.match(name))
    return bool(REPLAY_NAME_RE.match(name))


def normalize_prefix(raw):
    text = (raw or "").strip().lstrip("/")
    if not PREFIX_RE.match(text) or ".." in text or "//" in text:
        raise ValueError("invalid ANTS_S3_PREFIX")
    if text and not text.endswith("/"):
        text += "/"
    return text


def _hmac_sha256(key, msg):
    return hmac.new(key, msg.encode("utf-8"), hashlib.sha256).digest()


def _signing_key(secret_key, date_stamp, region, service="s3"):
    k_date = _hmac_sha256(("AWS4" + secret_key).encode("utf-8"), date_stamp)
    k_region = _hmac_sha256(k_date, region)
    k_service = _hmac_sha256(k_region, service)
    return _hmac_sha256(k_service, "aws4_request")


def sign_v4(method, host, canonical_uri, query_params, payload, access_key, secret_key, region="auto",
            service="s3", now_utc=None, extra_headers=None):
    """Compute AWS Signature Version 4 headers for an S3-compatible HTTP request."""
    dt = now_utc if now_utc is not None else datetime.datetime.now(datetime.timezone.utc)
    amz_date = dt.strftime("%Y%m%dT%H%M%SZ")
    date_stamp = dt.strftime("%Y%m%d")
    payload_hash = hashlib.sha256(payload).hexdigest()

    headers = {
        "host": host,
        "x-amz-content-sha256": payload_hash,
        "x-amz-date": amz_date,
    }
    if extra_headers:
        for k, v in extra_headers.items():
            headers[k.lower()] = str(v).strip()

    sorted_keys = sorted(headers.keys())
    canonical_headers = "".join("%s:%s\n" % (k, headers[k]) for k in sorted_keys)
    signed_headers = ";".join(sorted_keys)

    if query_params:
        encoded_pairs = sorted(
            (urllib.parse.quote(str(k), safe="-_.~"), urllib.parse.quote(str(v), safe="-_.~"))
            for k, v in query_params.items()
        )
        canonical_query = "&".join("%s=%s" % pair for pair in encoded_pairs)
    else:
        canonical_query = ""

    canonical_request = "\n".join([
        method.upper(),
        canonical_uri,
        canonical_query,
        canonical_headers,
        signed_headers,
        payload_hash,
    ])
    credential_scope = "%s/%s/%s/aws4_request" % (date_stamp, region, service)
    string_to_sign = "\n".join([
        "AWS4-HMAC-SHA256",
        amz_date,
        credential_scope,
        hashlib.sha256(canonical_request.encode("utf-8")).hexdigest(),
    ])
    signature = hmac.new(
        _signing_key(secret_key, date_stamp, region, service),
        string_to_sign.encode("utf-8"),
        hashlib.sha256,
    ).hexdigest()

    out = {
        "Host": host,
        "x-amz-date": amz_date,
        "x-amz-content-sha256": payload_hash,
        "Authorization": "AWS4-HMAC-SHA256 Credential=%s/%s, SignedHeaders=%s, Signature=%s"
        % (access_key, credential_scope, signed_headers, signature),
    }
    if extra_headers:
        for k, v in extra_headers.items():
            out[k] = str(v).strip()
    return out, canonical_query


class S3Client:
    """Minimal path-style S3-compatible HTTP/HTTPS client using AWS SigV4."""

    def __init__(self, endpoint, bucket, access_key, secret_key, region="auto", timeout=30.0):
        parsed = urllib.parse.urlparse((endpoint or "").strip())
        if parsed.scheme not in ("http", "https") or not parsed.hostname or parsed.username or parsed.password:
            raise ValueError("ANTS_S3_ENDPOINT must be a valid http(s)://host[:port] URL without credentials")
        if not BUCKET_RE.match((bucket or "").strip()):
            raise ValueError("invalid ANTS_S3_BUCKET name")
        if not access_key or not secret_key:
            raise ValueError("ANTS_S3_ACCESS_KEY_ID and ANTS_S3_SECRET_ACCESS_KEY are required")
        self.scheme = parsed.scheme
        self.hostname = parsed.hostname
        self.port = parsed.port or (443 if self.scheme == "https" else 80)
        default_port = 443 if self.scheme == "https" else 80
        self.host_header = self.hostname if self.port == default_port else "%s:%d" % (self.hostname, self.port)
        self.bucket = bucket.strip()
        self.access_key = access_key
        self.secret_key = secret_key
        self.region = (region or "auto").strip() or "auto"
        self.timeout = float(timeout)
        self._ssl_ctx = ssl.create_default_context() if self.scheme == "https" else None

    def _request(self, method, key="", query_params=None, payload=b"", extra_headers=None):
        quoted_key = urllib.parse.quote(key.lstrip("/"), safe="/-_.~")
        canonical_uri = "/%s/%s" % (self.bucket, quoted_key) if quoted_key else "/%s" % self.bucket
        headers, canonical_query = sign_v4(
            method,
            self.host_header,
            canonical_uri,
            query_params or {},
            payload,
            self.access_key,
            self.secret_key,
            region=self.region,
            extra_headers=extra_headers,
        )
        target = "%s?%s" % (canonical_uri, canonical_query) if canonical_query else canonical_uri
        if self.scheme == "https":
            conn = http.client.HTTPSConnection(self.hostname, self.port, timeout=self.timeout, context=self._ssl_ctx)
        else:
            conn = http.client.HTTPConnection(self.hostname, self.port, timeout=self.timeout)
        try:
            conn.request(method, target, body=payload if method in ("PUT", "POST") else None, headers=headers)
            resp = conn.getresponse()
            body = resp.read(MAX_OBJECT_BYTES + 1)
            if len(body) > MAX_OBJECT_BYTES:
                raise RuntimeError("object exceeds maximum allowed size")
            return resp.status, body
        finally:
            conn.close()

    def exists(self, key):
        status, _ = self._request("HEAD", key=key)
        if status == 200:
            return True
        if status == 404:
            return False
        raise RuntimeError("HEAD failed with HTTP %d" % status)

    def put_bytes(self, key, data, content_type="application/octet-stream"):
        status, _ = self._request("PUT", key=key, payload=data, extra_headers={"Content-Type": content_type})
        if status not in (200, 201, 204):
            raise RuntimeError("PUT failed with HTTP %d" % status)

    def get_bytes(self, key):
        status, body = self._request("GET", key=key)
        if status != 200:
            raise RuntimeError("GET failed with HTTP %d" % status)
        return body

    def list_keys(self, prefix=""):
        keys = []
        token = None
        while True:
            params = {"list-type": "2", "max-keys": "1000"}
            if prefix:
                params["prefix"] = prefix
            if token:
                params["continuation-token"] = token
            status, body = self._request("GET", key="", query_params=params)
            if status != 200:
                raise RuntimeError("LIST failed with HTTP %d" % status)
            root = ET.fromstring(body)
            ns = ""
            if root.tag.startswith("{"):
                ns = root.tag[:root.tag.index("}") + 1]
            for elem in root.findall(".//%sContents/%sKey" % (ns, ns)):
                if elem.text:
                    keys.append(elem.text)
            trunc = root.find("%sIsTruncated" % ns)
            next_tok = root.find("%sNextContinuationToken" % ns)
            if trunc is not None and (trunc.text or "").strip().lower() == "true" and next_tok is not None and next_tok.text:
                token = next_tok.text
            else:
                break
        return keys


def wait_for_shard_drain(ws_base_url, poll_seconds=2.0, timeout_seconds=1800.0, clock=time.monotonic, sleeper=time.sleep):
    """Poll `/readyz` and `/busy` on a draining shard until `draining=true`, `matches==0`, `restoring==0`."""
    parsed = urllib.parse.urlparse((ws_base_url or "").strip())
    if parsed.scheme not in ("http", "https") or not parsed.hostname:
        raise ValueError("invalid --drain-wait URL")
    port = parsed.port or (443 if parsed.scheme == "https" else 80)
    deadline = clock() + float(timeout_seconds)
    ssl_ctx = ssl.create_default_context() if parsed.scheme == "https" else None

    def _get(path):
        conn = (
            http.client.HTTPSConnection(parsed.hostname, port, timeout=5.0, context=ssl_ctx)
            if parsed.scheme == "https"
            else http.client.HTTPConnection(parsed.hostname, port, timeout=5.0)
        )
        try:
            conn.request("GET", path, headers={"Connection": "close"})
            resp = conn.getresponse()
            raw = resp.read(65536)
            return resp.status, json.loads(raw.decode("utf-8")) if raw else {}
        except (OSError, ValueError, http.client.HTTPException):
            return None, None
        finally:
            conn.close()

    while True:
        r_status, r_data = _get("/readyz")
        b_status, b_data = _get("/busy")
        if r_status in (200, 503) and isinstance(r_data, dict):
            draining = bool(r_data.get("draining", False))
            restoring = int(r_data.get("restoring", 0) or 0)
            matches = int(b_data.get("matches", 0) or 0) if (b_status == 200 and isinstance(b_data, dict)) else 0
            if draining and matches == 0 and restoring == 0:
                return True
        elif r_status is None and b_status is None:
            # Shard has already exited cleanly after drain completed.
            return True
        if clock() >= deadline:
            return False
        sleeper(max(0.05, float(poll_seconds)))


def sync_push(client, local_dir, prefix="replays/", kind="replays", dry_run=False, now_fn=time.time, min_age=MIN_FILE_AGE_SECONDS):
    """Upload completed local files missing from object storage."""
    clean_prefix = normalize_prefix(prefix)
    uploaded = skipped = ignored = 0
    if not os.path.isdir(local_dir):
        raise FileNotFoundError("directory not found: %s" % local_dir)
    now = now_fn()
    for name in sorted(os.listdir(local_dir)):
        if not valid_filename(name, kind=kind):
            ignored += 1
            continue
        full = os.path.join(local_dir, name)
        if os.path.islink(full) or not os.path.isfile(full):
            ignored += 1
            continue
        st = os.stat(full)
        if st.st_size <= 0 or st.st_size > MAX_OBJECT_BYTES or (now - st.st_mtime) < min_age:
            ignored += 1
            continue
        key = clean_prefix + name
        if client.exists(key):
            skipped += 1
            continue
        if not dry_run:
            with open(full, "rb") as f:
                data = f.read(MAX_OBJECT_BYTES + 1)
            if len(data) > MAX_OBJECT_BYTES:
                ignored += 1
                continue
            client.put_bytes(key, data)
        uploaded += 1
    return {"uploaded": uploaded, "skipped": skipped, "ignored": ignored}


def sync_pull(client, local_dir, prefix="replays/", kind="replays", dry_run=False):
    """Download remote files missing locally using atomic `.tmp` + `os.replace` writes."""
    clean_prefix = normalize_prefix(prefix)
    os.makedirs(local_dir, exist_ok=True)
    downloaded = skipped = ignored = 0
    for key in client.list_keys(clean_prefix):
        if clean_prefix and not key.startswith(clean_prefix):
            ignored += 1
            continue
        name = key[len(clean_prefix):]
        if not valid_filename(name, kind=kind):
            ignored += 1
            continue
        dest = os.path.join(local_dir, name)
        if os.path.exists(dest):
            skipped += 1
            continue
        if not dry_run:
            data = client.get_bytes(key)
            tmp = os.path.join(local_dir, ".sync-%d-%s.tmp" % (os.getpid(), name))
            with open(tmp, "wb") as f:
                f.write(data)
            os.replace(tmp, dest)
        downloaded += 1
    return {"downloaded": downloaded, "skipped": skipped, "ignored": ignored}


def main(argv=None, env=None):
    env = os.environ if env is None else env
    ap = argparse.ArgumentParser(description="Sync Ants replays or maps with S3-compatible object storage.")
    ap.add_argument("--dir", required=True, help="Local directory containing .antsrep replays or .lvl maps")
    ap.add_argument("--mode", choices=("push", "pull"), required=True, help="Sync direction")
    ap.add_argument("--kind", choices=("replays", "maps"), default="replays", help="File kind to sync")
    ap.add_argument("--prefix", default=env.get("ANTS_S3_PREFIX", "replays/"), help="Remote key prefix")
    ap.add_argument("--dry-run", action="store_true", help="Report planned transfers without writing")
    ap.add_argument("--drain-wait", default="", help="Optional shard HTTP URL to wait for drain_safe before pushing")
    ap.add_argument("--drain-timeout", type=float, default=1800.0, help="Max seconds to wait for shard drain")
    args = ap.parse_args(argv)

    if args.drain_wait:
        ok = wait_for_shard_drain(args.drain_wait, timeout_seconds=args.drain_timeout)
        if not ok:
            print(json.dumps({"ok": False, "error": "drain_timeout"}))
            return 2

    client = S3Client(
        endpoint=env.get("ANTS_S3_ENDPOINT", ""),
        bucket=env.get("ANTS_S3_BUCKET", ""),
        access_key=env.get("ANTS_S3_ACCESS_KEY_ID", ""),
        secret_key=env.get("ANTS_S3_SECRET_ACCESS_KEY", ""),
        region=env.get("ANTS_S3_REGION", "auto"),
    )
    if args.mode == "push":
        summary = sync_push(client, args.dir, prefix=args.prefix, kind=args.kind, dry_run=args.dry_run)
    else:
        summary = sync_pull(client, args.dir, prefix=args.prefix, kind=args.kind, dry_run=args.dry_run)
    print(json.dumps({"ok": True, "mode": args.mode, "dry_run": args.dry_run, **summary}))
    return 0


if __name__ == "__main__":
    sys.exit(main())
