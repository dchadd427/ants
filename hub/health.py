"""`python -m hub.health`: exit 0 when the hub of this container answers on its port (the image's HEALTHCHECK; the image has no curl). Pass `--deep` (or ANTS_HUB_HEALTH_DEEP=1) to probe `/hub/healthz?deep=1`."""
import http.client
import os
import sys


def main(argv=None):
    args = sys.argv[1:] if argv is None else list(argv)
    if args not in ([], ["--deep"]):
        return 2
    deep = "--deep" in args or os.environ.get("ANTS_HUB_HEALTH_DEEP", "").strip() == "1"
    path = "/hub/healthz?deep=1" if deep else "/hub/healthz"
    timeout = 3 if deep else 2
    try:
        port = int(os.environ.get("ANTS_HUB_PORT", "4040"))
        conn = http.client.HTTPConnection("127.0.0.1", port, timeout=timeout)
        try:
            conn.request("GET", path)
            resp = conn.getresponse()
            resp.read()
            ok = resp.status == 200
        finally:
            conn.close()
    except (OSError, http.client.HTTPException, ValueError):
        ok = False
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
