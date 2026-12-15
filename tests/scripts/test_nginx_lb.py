#!/usr/bin/env python3
"""Phase 1 load-balancing readiness checks for nginx, web-log.sh, proxy presets, and Compose scaling.

Covers:
  - /healthz liveness location in docker/nginx.conf and Dockerfile HEALTHCHECK
  - /ws/<shard> strict regex routing parity with /ws and plain-404 rejection of malformed /ws/ paths
  - docker/web-log.sh runtime env overrides (ANTS_DNS_RESOLVER, ANTS_SERVER_HOST, ANTS_HUB_HOST):
    valid substitutions, read-only friendly runtime rendering, and fail-closed injection rejection
  - docker/trusted-proxies-{cloudflare,alb,k8s}.conf real-IP presets
  - docker-compose.scale.yml layered onto docker-compose.stack.yml (no container_name/port collisions)
"""
import ipaddress
import json
import os
import re
import shutil
import signal
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_nginx_clean_urls as clean_urls
import test_nginx_stats as stats
import test_server_user as server_user

REPO = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
WEB_LOG_SH = os.path.join(REPO, "docker", "web-log.sh")
CONF_RAW = stats.read("docker", "nginx.conf")
CONF = stats.strip_comments(CONF_RAW)
DOCKERFILE = stats.read("Dockerfile")

CLOUDFLARE_IPV4 = {
    "173.245.48.0/20", "103.21.244.0/22", "103.22.200.0/22", "103.31.4.0/22",
    "141.101.64.0/18", "108.162.192.0/18", "190.93.240.0/20", "188.114.96.0/20",
    "197.234.240.0/22", "198.41.128.0/17", "162.158.0.0/15", "104.16.0.0/13",
    "104.24.0.0/14", "172.64.0.0/13", "131.0.72.0/22",
}
CLOUDFLARE_IPV6 = {
    "2400:cb00::/32", "2606:4700::/32", "2803:f800::/32", "2405:b500::/32",
    "2405:8100::/32", "2a06:98c0::/29", "2c0f:f248::/32",
}
PRIVATE_CIDRS = {"127.0.0.0/8", "10.0.0.0/8", "172.16.0.0/12", "192.168.0.0/16", "::1", "fc00::/7"}


class HealthzAndDockerfile(unittest.TestCase):
    def test_healthz_location_is_exact_unlogged_json_200(self):
        block = stats.block_of(CONF, "location = /healthz ")
        self.assertTrue(block, "location = /healthz must exist in docker/nginx.conf")
        self.assertIn("access_log off;", block)
        self.assertIn("default_type application/json;", block)
        self.assertIn("return 200 '{\"ok\":true}';", block)
        self.assertNotIn("proxy_pass", block)
        self.assertNotIn("add_header", block)

    def test_dockerfile_healthcheck_probes_healthz(self):
        self.assertIn("http://127.0.0.1/healthz", DOCKERFILE)
        self.assertNotIn("http://127.0.0.1/ ", DOCKERFILE)


class ShardWsRouting(unittest.TestCase):
    def test_shard_ws_location_matches_ws_security_and_timeouts(self):
        exact = stats.block_of(CONF, "location = /ws ")
        shard = stats.block_of(CONF, 'location ~ "^/ws/[a-z0-9_-]{1,32}\\z" ')
        self.assertTrue(exact)
        self.assertTrue(shard)
        self.assertEqual(exact.strip(), shard.strip(), "/ws/<shard> must enforce the exact same directives as /ws")

    def test_shard_ws_regex_accepts_valid_shards_and_rejects_invalid_paths(self):
        shard_loc = ("~", '"^/ws/[a-z0-9_-]{1,32}\\z"')
        deny_loc = ("~", "^/ws/")
        self.assertEqual(clean_urls.chosen("/ws"), ("=", "/ws"))
        for valid in ("/ws/s1", "/ws/us-east_1", "/ws/0", "/ws/" + "a" * 32):
            self.assertEqual(clean_urls.chosen(valid), shard_loc, valid)
        for rejected in (
            "/ws/", "/ws/a/b", "/ws/S1", "/ws/s1/", "/ws/a..b", "/ws/..",
            "/ws/../../etc", "/ws/s1\n", "/ws/a.html", "/ws/a.js",
            "/ws/a.css", "/ws/a.png", "/ws/a.wasm", "/ws/" + "a" * 33,
        ):
            self.assertEqual(clean_urls.chosen(rejected), deny_loc, rejected)
        # /ws/<shard> fallback must not affect /hub/ws or non-/ws/ paths
        self.assertEqual(clean_urls.chosen("/hub/ws"), ("=", "/hub/ws"))


class WebLogEnvOverrides(unittest.TestCase):
    def _run_web_log(self, env_overrides, argv, site_conf=True, main_conf=True):
        """Run docker/web-log.sh in an isolated process group and clean up its log-rotation subshell."""
        tmp = tempfile.mkdtemp(prefix="ants_weblog_lb.")
        log_dir = os.path.join(tmp, "logs")
        runtime_dir = os.path.join(tmp, "runtime")
        argv_out = os.path.join(tmp, "argv.json")
        stderr_out = os.path.join(tmp, "stderr.txt")
        site_path = os.path.join(tmp, "default.conf")
        main_path = os.path.join(tmp, "nginx.conf")
        if site_conf:
            shutil.copyfile(os.path.join(REPO, "docker", "nginx.conf"), site_path)
        if main_conf:
            with open(main_path, "w", encoding="utf-8") as f:
                f.write("worker_processes auto;\nhttp {\n    include /etc/nginx/conf.d/*.conf;\n}\n")
        stub = os.path.join(tmp, "nginx")
        with open(stub, "w", encoding="utf-8") as f:
            f.write(
                "#!%s\nimport json, sys\nwith open(%r, 'w', encoding='utf-8') as out:\n    json.dump(sys.argv, out)\n"
                % (sys.executable, argv_out)
            )
        os.chmod(stub, 0o755)
        cmd_argv = [stub if a == "__STUB_NGINX__" else a for a in argv]
        env = {
            "PATH": os.environ.get("PATH", "/usr/bin:/bin"),
            "ANTS_LOG_DIR": log_dir,
            "ANTS_LOG_TICK": "3600",
            "ANTS_NGINX_MAIN_CONF": main_path,
            "ANTS_NGINX_SITE_CONF": site_path,
            "ANTS_NGINX_RUNTIME_DIR": runtime_dir,
        }
        env.update(env_overrides)
        with open(stderr_out, "w", encoding="utf-8") as errf:
            proc = subprocess.Popen(
                ["/bin/sh", WEB_LOG_SH] + cmd_argv,
                env=env,
                stdout=subprocess.DEVNULL,
                stderr=errf,
                start_new_session=True,
            )
            try:
                rc = proc.wait(timeout=10)
            finally:
                try:
                    os.killpg(proc.pid, signal.SIGTERM)
                except ProcessLookupError:
                    pass
        with open(stderr_out, encoding="utf-8") as f:
            stderr = f.read()
        recorded = None
        if os.path.exists(argv_out):
            with open(argv_out, encoding="utf-8") as f:
                recorded = json.loads(f.read())
        rendered_site = None
        if os.path.exists(os.path.join(runtime_dir, "default.conf")):
            with open(os.path.join(runtime_dir, "default.conf"), encoding="utf-8") as f:
                rendered_site = f.read()
        rendered_main = None
        if os.path.exists(os.path.join(runtime_dir, "nginx.conf")):
            with open(os.path.join(runtime_dir, "nginx.conf"), encoding="utf-8") as f:
                rendered_main = f.read()
        shutil.rmtree(tmp, ignore_errors=True)
        return rc, stderr, recorded, rendered_site, rendered_main, runtime_dir

    def test_defaults_and_empty_vars_do_not_rewrite_config_or_argv(self):
        for env in ({}, {"ANTS_DNS_RESOLVER": "", "ANTS_SERVER_HOST": "", "ANTS_HUB_HOST": ""}, {"ANTS_DNS_RESOLVER": "127.0.0.11", "ANTS_SERVER_HOST": "ants-server", "ANTS_HUB_HOST": "ants-hub"}):
            rc, stderr, recorded, rendered_site, rendered_main, _ = self._run_web_log(env, ["__STUB_NGINX__", "-g", "daemon off;"])
            self.assertEqual(rc, 0, stderr)
            self.assertIsNotNone(recorded)
            self.assertEqual(recorded[1:], ["-g", "daemon off;"])
            self.assertIsNone(rendered_site)
            self.assertIsNone(rendered_main)

    def test_valid_overrides_render_all_resolvers_and_upstreams_and_inject_config_flag(self):
        cases = [
            ("10.96.0.10", "ants-server.ants.svc.cluster.local", "ants-hub.ants.svc.cluster.local"),
            ("10.96.0.10:53", "10.0.1.25", "10.0.1.26"),
            ("[fd00::10]", "[fd00::20]", "[fd00::30]"),
            ("[2001:db8::53]:5353", "game-shard-1", "chat-hub-1"),
            ("kube-dns.kube-system.svc.cluster.local", "game.internal", "hub.internal"),
        ]
        for resolver, server_host, hub_host in cases:
            with self.subTest(resolver=resolver, server_host=server_host, hub_host=hub_host):
                rc, stderr, recorded, rendered_site, rendered_main, runtime_dir = self._run_web_log(
                    {"ANTS_DNS_RESOLVER": resolver, "ANTS_SERVER_HOST": server_host, "ANTS_HUB_HOST": hub_host},
                    ["__STUB_NGINX__", "-g", "daemon off;"],
                )
                self.assertEqual(rc, 0, stderr)
                self.assertIsNotNone(recorded)
                self.assertEqual(recorded[1:], ["-c", os.path.join(runtime_dir, "nginx.conf"), "-g", "daemon off;"])
                self.assertIsNotNone(rendered_site)
                self.assertIsNotNone(rendered_main)
                self.assertIn("include %s;" % os.path.join(runtime_dir, "default.conf"), rendered_main)
                code = stats.strip_comments(rendered_site)
                self.assertNotIn("resolver 127.0.0.11 ", code)
                self.assertGreaterEqual(code.count("resolver %s valid=10s ipv6=off;" % resolver), 40)
                self.assertNotRegex(code, r"set \$\w+ ants-server:\d+;")
                self.assertNotRegex(code, r"set \$\w+ ants-hub:\d+;")
                self.assertIn("set $ants_server %s:4002;" % server_host, code)
                self.assertIn("set $ants_replays %s:4020;" % server_host, code)
                self.assertIn("set $ants_submit %s:4030;" % server_host, code)
                self.assertIn("set $ants_test_maps %s:4031;" % server_host, code)
                self.assertIn("set $ants_counts %s:4032;" % server_host, code)
                self.assertIn("set $ants_hub %s:4040;" % hub_host, code)

    def test_existing_c_flag_is_preserved_without_duplication(self):
        rc, stderr, recorded, rendered_site, _, _ = self._run_web_log(
            {"ANTS_SERVER_HOST": "game.internal"},
            ["__STUB_NGINX__", "-c", "/custom/nginx.conf", "-t"],
        )
        self.assertEqual(rc, 0, stderr)
        self.assertEqual(recorded[1:], ["-c", "/custom/nginx.conf", "-t"])
        self.assertIsNotNone(rendered_site)

    def test_invalid_or_injected_values_fail_closed_without_running_nginx(self):
        bad_resolvers = [
            "127.0.0.11; return 200 ok;",
            "127.0.0.11\nadd_header X-Test 1;",
            "127.0.0.11 valid=1s",
            "$(id)",
            "`id`",
            "10.0.0.1&evil",
            "10.0.0.1|evil",
            "10.0.0.1/path",
            "999.999.999.999",
            "1.2.3",
            "01.2.3.4",
            "10.0.0.1:0",
            "10.0.0.1:65536",
            "10.0.0.1:53:53",
            "[1:2:3]",
            "[::1]:",
            "[::1]:70000",
            "-bad.host",
            "bad-.host",
            "a..b",
            "bad_host",
            " ",
        ]
        for bad in bad_resolvers:
            with self.subTest(var="ANTS_DNS_RESOLVER", bad=bad):
                rc, stderr, recorded, rendered_site, _, _ = self._run_web_log({"ANTS_DNS_RESOLVER": bad}, ["__STUB_NGINX__", "-t"])
                self.assertNotEqual(rc, 0)
                self.assertIn("invalid ANTS_DNS_RESOLVER", stderr)
                self.assertIsNone(recorded)
                self.assertIsNone(rendered_site)

        bad_hosts = [
            "ants-server:4002",
            "[::1]:4002",
            "ants-server; return 200 ok;",
            "ants-server\nevil",
            "$(whoami)",
            "http://ants-server",
            "ants-server/ws",
            "ants-server&x",
            "ants-server|x",
            "999.0.0.1",
            "1.2.3",
            "-leading",
            "trailing-",
            "a..b",
            "bad_underscore",
            " ",
        ]
        for var in ("ANTS_SERVER_HOST", "ANTS_HUB_HOST"):
            for bad in bad_hosts:
                with self.subTest(var=var, bad=bad):
                    rc, stderr, recorded, rendered_site, _, _ = self._run_web_log({var: bad}, ["__STUB_NGINX__", "-t"])
                    self.assertNotEqual(rc, 0)
                    self.assertIn("invalid " + var, stderr)
                    self.assertIsNone(recorded)
                    self.assertIsNone(rendered_site)


class TrustedProxyPresets(unittest.TestCase):
    PRESETS = (
        "docker/trusted-proxies-cloudflare.conf",
        "docker/trusted-proxies-alb.conf",
        "docker/trusted-proxies-k8s.conf",
    )

    def test_presets_are_valid_ascii_nginx_realip_files(self):
        for rel in self.PRESETS:
            text = stats.read(*rel.split("/"))
            self.assertTrue(all(ord(c) < 128 for c in text), rel)
            self.assertNotIn("server {", text, rel)
            directives = [l.strip() for l in stats.strip_comments(text).splitlines() if l.strip()]
            self.assertIn("real_ip_header X-Forwarded-For;", directives, rel)
            self.assertIn("real_ip_recursive on;", directives, rel)
            cidrs = set()
            for line in directives:
                if line.startswith("set_real_ip_from "):
                    raw = line[len("set_real_ip_from "):].rstrip(";").strip()
                    net = ipaddress.ip_network(raw, strict=True)
                    cidrs.add(raw)
                    self.assertIsNotNone(net)
                else:
                    self.assertIn(line, ("real_ip_header X-Forwarded-For;", "real_ip_recursive on;"), (rel, line))
            self.assertTrue(PRIVATE_CIDRS <= cidrs, (rel, PRIVATE_CIDRS - cidrs))

    def test_cloudflare_preset_includes_published_ranges_and_header_guidance(self):
        text = stats.read("docker", "trusted-proxies-cloudflare.conf")
        self.assertIn("CF-Connecting-IP", text)
        self.assertIn("X-Forwarded-For", text)
        self.assertIn("https://www.cloudflare.com/ips-v4", text)
        self.assertIn("https://www.cloudflare.com/ips-v6", text)
        cidrs = set(re.findall(r"^\s*set_real_ip_from\s+(\S+);", stats.strip_comments(text), re.M))
        self.assertTrue(CLOUDFLARE_IPV4 <= cidrs, CLOUDFLARE_IPV4 - cidrs)
        self.assertTrue(CLOUDFLARE_IPV6 <= cidrs, CLOUDFLARE_IPV6 - cidrs)


class ScaleComposeOverride(unittest.TestCase):
    def test_scale_override_syntax_and_cleared_collisions(self):
        scale_text = stats.read("docker-compose.scale.yml")
        self.assertIn("ants:", scale_text)
        self.assertIn("ants-img:", scale_text)
        self.assertNotIn("user:", scale_text)
        self.assertNotIn("cap_add:", scale_text)
        if not shutil.which("docker"):
            self.skipTest("docker CLI is not installed")
        done = subprocess.run(
            ["docker", "compose", "-f", os.path.join(REPO, "docker-compose.stack.yml"), "-f", os.path.join(REPO, "docker-compose.scale.yml"), "config", "--format", "json"],
            capture_output=True, text=True,
        )
        if done.returncode != 0:
            self.skipTest("docker compose is not available: " + done.stderr[:200])
        services = json.loads(done.stdout)["services"]
        beta = services["ants"]
        img = services["ants-img"]
        self.assertFalse(beta.get("container_name"), "ants container_name must be cleared for --scale")
        self.assertFalse(beta.get("ports"), "ants host ports must be cleared for --scale")
        self.assertEqual(beta.get("expose"), ["80"])
        self.assertTrue(beta.get("read_only"))
        self.assertEqual(beta.get("cap_drop"), ["ALL"])
        for var in ("ANTS_DNS_RESOLVER", "ANTS_SERVER_HOST", "ANTS_HUB_HOST"):
            self.assertIn(var, beta.get("environment", {}))
        self.assertFalse(img.get("container_name"), "ants-img container_name must be cleared for --scale")
        self.assertFalse(img.get("ports"))
        self.assertEqual(img.get("expose"), ["4050"])
        self.assertTrue(img.get("read_only"))
        self.assertEqual(img.get("cap_drop"), ["ALL"])
        # Base stack remains backwards-compatible when rendered standalone
        base = subprocess.run(
            ["docker", "compose", "-f", os.path.join(REPO, "docker-compose.stack.yml"), "config", "--format", "json"],
            capture_output=True, text=True, check=True,
        )
        base_services = json.loads(base.stdout)["services"]
        self.assertEqual(base_services["ants"].get("container_name"), "ants")
        self.assertEqual(base_services["ants-img"].get("container_name"), "ants-img")
        self.assertTrue(base_services["ants"].get("ports"))


class WorkerComposeStack(unittest.TestCase):
    def test_worker_compose_services_hardening_and_no_hub(self):
        raw = stats.read("docker-compose.worker.yml")
        code = server_user.code("docker-compose.worker.yml")
        services = server_user.service_blocks(code)

        # Must run ants-server + optional ants (web) + optional ants-img, with NO ants-hub container
        self.assertEqual(set(services.keys()), {"ants-server", "ants", "ants-img"})
        self.assertNotIn("ants-hub", services)
        self.assertNotRegex(code, r"(?m)^\s*user:\s*[\"']?(0|root)\b")
        # Must not require pre-creating an external Docker network on a fresh worker host
        self.assertNotIn("external: true", code)

        # Every service must have full hardening and an explicit healthcheck
        for name, block in services.items():
            self.assertRegex(block, r"(?m)^\s*read_only:\s*true\s*$", name)
            self.assertEqual(server_user.yaml_list_items(block, "cap_drop"), ["ALL"], name)
            self.assertIn("no-new-privileges:true", server_user.yaml_list_items(block, "security_opt"), name)
            self.assertRegex(block, r"(?m)^\s*healthcheck:\s*$", name)
            self.assertRegex(block, r"(?m)^\s*pids_limit:\s*\d+\s*$", name)
            self.assertRegex(block, r"(?m)^\s*mem_limit:\s*\S+\s*$", name)
            self.assertRegex(block, r"(?m)^\s*cpus:\s*\S+\s*$", name)
            self.assertRegex(block, r"(?m)^\s*logging:\s*$", name)

        # Capabilities: ants-server and ants-img get zero cap_add; ants gets only minimal web caps
        self.assertNotIn("cap_add", services["ants-server"])
        self.assertNotIn("cap_add", services["ants-img"])
        self.assertEqual(set(server_user.yaml_list_items(services["ants"], "cap_add")), server_user.WEB_ALLOWED_CAPS)

        # Profiles: ants-server runs by default; ants (`web`) and ants-img (`img`) are optional profiles
        self.assertNotIn("profiles:", services["ants-server"])
        self.assertEqual(server_user.yaml_list_items(services["ants"], "profiles"), ["web"])
        self.assertEqual(server_user.yaml_list_items(services["ants-img"], "profiles"), ["img"])

        # ants-server shard config: isolated results volume, bot matches off by default, loopback-safe bind, graceful drain/stop
        srv = services["ants-server"]
        self.assertIn("stop_grace_period: 15s", srv)
        self.assertIn("${ANTS_BOT_MATCH_EVERY_MIN:-0}", srv)
        self.assertIn("${ANTS_RESULTS_DIR:-ants-worker-results}:/results", srv)
        self.assertNotIn("ants-hub-data", srv)
        self.assertIn("${ANTS_WORKER_BIND_PREFIX-127.0.0.1:}", srv)
        for var in ("ANTS_SERVER_SECRET", "ANTS_ADMIN_GATE_SECRET", "ANTS_TRUSTED_PROXIES", "ANTS_DB_HOST"):
            self.assertIn(var + ":", srv)
        self.assertIn("/healthz", srv)

        # ants web edge config: points at Server 1's hub (ANTS_HUB_HOST), trusts configured proxies, loopback-safe bind
        web = services["ants"]
        for var in ("ANTS_DNS_RESOLVER", "ANTS_SERVER_HOST", "ANTS_HUB_HOST"):
            self.assertIn(var + ":", web)
        self.assertIn("${ANTS_TRUSTED_PROXIES_FILE:-/dev/null}:/etc/nginx/ants-trusted-proxies.d/own.conf:ro", web)
        self.assertIn("${ANTS_WEB_BIND_PREFIX-127.0.0.1:}", web)
        self.assertIn("http://127.0.0.1/healthz", web)

        # ants-img config: loopback-safe bind and healthcheck
        img = services["ants-img"]
        self.assertIn("${ANTS_IMG_BIND_PREFIX-127.0.0.1:}", img)
        self.assertIn("/app/imgconv/health.py", img)

        # Header documents the 1-command spin-up modes
        self.assertIn("docker compose -f docker-compose.worker.yml up -d --build", raw)

    def test_worker_compose_cli_render_default_and_all_profiles(self):
        if not shutil.which("docker"):
            self.skipTest("docker CLI is not installed")
        worker_file = os.path.join(REPO, "docker-compose.worker.yml")
        default_run = subprocess.run(
            ["docker", "compose", "-f", worker_file, "config", "--format", "json"],
            capture_output=True, text=True,
        )
        if default_run.returncode != 0:
            self.skipTest("docker compose is not available: " + default_run.stderr[:200])
        default_services = json.loads(default_run.stdout)["services"]
        self.assertEqual(set(default_services.keys()), {"ants-server"})
        self.assertTrue(default_services["ants-server"].get("read_only"))
        self.assertEqual(default_services["ants-server"].get("cap_drop"), ["ALL"])
        self.assertTrue(default_services["ants-server"].get("healthcheck"))

        full_run = subprocess.run(
            ["docker", "compose", "-f", worker_file, "--profile", "web", "--profile", "img", "config", "--format", "json"],
            capture_output=True, text=True, check=True,
        )
        full_services = json.loads(full_run.stdout)["services"]
        self.assertEqual(set(full_services.keys()), {"ants-server", "ants", "ants-img"})
        self.assertNotIn("ants-hub", full_services)
        for name, svc in full_services.items():
            self.assertTrue(svc.get("read_only"), name)
            self.assertEqual(svc.get("cap_drop"), ["ALL"], name)
            self.assertTrue(svc.get("healthcheck"), name)
        self.assertIn("ANTS_HUB_HOST", full_services["ants"].get("environment", {}))

    def test_ionos_multi_server_playbook_documented(self):
        doc = stats.read("docs", "LOAD_BALANCING.md")
        for needle in (
            "IONOS Multi-Server Scale-Up & Scale-Down Playbook",
            "docker-compose.worker.yml",
            "ANTS_HUB_HOST",
            "ANTS_TRUSTED_PROXIES_FILE",
            "POST /drain",
            "/healthz",
            "/readyz",
            "hub/store/mariadb_ddl.py",
        ):
            self.assertIn(needle, doc)


if __name__ == "__main__":
    unittest.main()
