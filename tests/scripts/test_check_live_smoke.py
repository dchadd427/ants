"""Exercise all probes with mocked connections, including both WebSocket upgrades."""

import base64
import contextlib
import io
import unittest
from unittest.mock import MagicMock, patch

from tools import check_live_smoke as smoke


class LiveSmokeTest(unittest.TestCase):
    def setUp(self):
        self.connections = {}
        for path in smoke.CHECKS:
            conn = self.connections[path] = MagicMock()
            response = conn.getresponse.return_value.__enter__.return_value
            response.status = 101 if path.endswith("/ws") else 302 if path == smoke.LOGIN else 200
            response.getheader.return_value = "https://discord.com/oauth2/authorize?state=SECRET"
            response.read.return_value = b'{"login_url":"SECRET","poll_token":"SECRET"}'

    def response(self, path):
        return self.connections[path].getresponse.return_value.__enter__.return_value

    def run_cli(self, expected):
        output = io.StringIO()
        with patch.object(smoke.http.client, "HTTPSConnection", side_effect=self.connections.values()) as factory, \
                patch.object(smoke.http.client, "HTTPConnection", side_effect=AssertionError), \
                contextlib.redirect_stdout(output):
            self.assertEqual(smoke.main(["--base-url", "https://example.test:9443/", "--timeout", "3"]), expected)
        self.assertEqual(factory.call_count, 9)
        factory.assert_called_with("example.test", 9443, timeout=3)
        self.assertNotIn("SECRET", output.getvalue())
        self.assertEqual(output.getvalue().count("FAIL"), expected)
        for path, conn in self.connections.items():
            conn.close.assert_called_once()
            self.assertEqual(conn.request.call_args.args, ("POST" if path == smoke.START else "GET", path))

    def test_pass_and_headers(self):
        self.run_cli(0)
        for path in ("/ws", "/hub/ws", smoke.START):
            headers = self.connections[path].request.call_args.kwargs["headers"]
            self.assertEqual(headers["Host"], "example.test:9443")
            self.assertTrue({"Origin", "Sec-Fetch-Site", "Cookie"}.isdisjoint(headers))
            if path != smoke.START:
                self.assertEqual(headers["Upgrade"], "websocket")
                self.assertEqual(headers["Connection"], "Upgrade")
                self.assertEqual(headers["Sec-WebSocket-Version"], "13")
                self.assertEqual(len(base64.b64decode(headers["Sec-WebSocket-Key"])), 16)
        config = self.connections["/hub/config"].request.call_args.kwargs["headers"]
        self.assertEqual(config["Origin"], "https://example.test:9443")
        self.assertEqual(config["Referer"], config["Origin"] + "/")
        self.assertEqual(config["Sec-Fetch-Site"], "same-origin")

    def test_challenge_instead_of_redirect(self):
        self.response(smoke.LOGIN).status = 200
        self.run_cli(1)

    def test_wrong_redirect(self):
        self.response(smoke.LOGIN).getheader.return_value = "https://discord.com.evil.test/oauth2/authorize"
        self.run_cli(1)

    def test_bad_json(self):
        self.response("/live").read.return_value = b"<html>SECRET"
        self.run_cli(1)

    def test_missing_poll_token(self):
        self.response(smoke.START).read.return_value = b'{"login_url":"SECRET"}'
        self.run_cli(1)

    def test_failed_upgrade(self):
        self.response("/hub/ws").status = 403
        self.run_cli(1)

    def test_timeout_redacted_and_other_checks_continue(self):
        self.connections["/"].request.side_effect = TimeoutError("SECRET")
        self.run_cli(1)
