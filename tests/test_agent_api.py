#!/usr/bin/env python3
import json
import os
import sys
import threading
import unittest
from http.server import ThreadingHTTPServer
from unittest.mock import patch

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "ai-server"))
import server


class AgentApiTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.httpd = ThreadingHTTPServer(("127.0.0.1", 0), server.Handler)
        cls.thread = threading.Thread(target=cls.httpd.serve_forever, daemon=True)
        cls.thread.start()
        cls.base = "http://127.0.0.1:" + str(cls.httpd.server_address[1])

    @classmethod
    def tearDownClass(cls):
        cls.httpd.shutdown()
        cls.httpd.server_close()
        cls.thread.join(timeout=2)

    def post(self, path, value):
        import urllib.request
        req = urllib.request.Request(self.base + path, data=json.dumps(value).encode(),
            headers={"Content-Type": "application/json"}, method="POST")
        try:
            with urllib.request.urlopen(req, timeout=3) as response:
                return response.status, json.loads(response.read())
        except Exception as exc:
            if hasattr(exc, "code"):
                return exc.code, json.loads(exc.read())
            raise

    def test_health(self):
        import urllib.request
        with urllib.request.urlopen(self.base + "/v1/health", timeout=3) as response:
            self.assertEqual(response.status, 200)
            self.assertEqual(json.loads(response.read())["api_version"], "1")

    def test_session_and_model_plan(self):
        status, session = self.post("/v1/sessions",
            {"device_id": "qemu-test", "inventory": {"architecture": "x86_64"}})
        self.assertEqual(status, 201)
        with patch.object(server, "model_plan", return_value={
            "summary": "Test plan",
            "steps": [{"id": "inspect", "kind": "inspect",
                       "description": "Inspect boot info", "inputs": {}}],
        }):
            status, response = self.post("/v1/agent/plan", {
                "session_id": session["session_id"],
                "session_token": session["session_token"],
                "goal": "Inspect the boot contract"})
        self.assertEqual(status, 200)
        self.assertEqual(response["execution_status"], "proposal_only")
        self.assertEqual(response["plan"]["steps"][0]["kind"], "inspect")

    def test_invalid_token_rejected(self):
        status, session = self.post("/v1/sessions", {"device_id": "qemu-test", "inventory": {}})
        self.assertEqual(status, 201)
        status, response = self.post("/v1/agent/plan", {
            "session_id": session["session_id"], "session_token": "wrong-token",
            "goal": "Do something"})
        self.assertEqual(status, 401)
        self.assertEqual(response["error"], "session_invalid_or_expired")

    def test_unsafe_step_kind_rejected(self):
        with self.assertRaises(server.ApiError):
            server.validate_plan({"summary": "bad", "steps": [
                {"id": "x", "kind": "shell", "description": "run shell", "inputs": {}}]})


if __name__ == "__main__":
    unittest.main()
