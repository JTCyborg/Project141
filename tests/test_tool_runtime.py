#!/usr/bin/env python3
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "ai-server"))
import tool_runtime


class ToolRuntimeTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)
        self.old = os.environ.get("PROJECT141_TOOL_WORKSPACE")
        os.environ["PROJECT141_TOOL_WORKSPACE"] = str(self.root)

    def tearDown(self):
        if self.old is None:
            os.environ.pop("PROJECT141_TOOL_WORKSPACE", None)
        else:
            os.environ["PROJECT141_TOOL_WORKSPACE"] = self.old
        self.temp.cleanup()

    def test_write_read_list_and_search(self):
        result = tool_runtime.execute_tool("write_file", {
            "path": "src/main.c", "content": "int main(void) { return 0; }\n"})
        self.assertIn("written src/main.c", result)
        self.assertIn("int main", tool_runtime.execute_tool("read_file", {"path": "src/main.c"}))
        self.assertIn("src", tool_runtime.execute_tool("list_files", {"path": "."}))
        self.assertIn("src/main.c:1", tool_runtime.execute_tool("search_files", {
            "query": "return 0"}))

    def test_rejects_path_traversal(self):
        with self.assertRaisesRegex(tool_runtime.ToolError, "escapes"):
            tool_runtime.execute_tool("write_file", {"path": "../outside.txt", "content": "x"})

    def test_run_command_returns_exit_code_and_output(self):
        result = tool_runtime.execute_tool("run_command", {
            "command": "python3 -c \"print('tool-ok')\""})
        self.assertIn("exit_code=0", result)
        self.assertIn("tool-ok", result)

    def test_ollama_tool_call_round_trip(self):
        responses = [
            {"choices": [{"message": {"role": "assistant", "content": None,
                "tool_calls": [{"type": "function", "function": {
                    "name": "write_file", "arguments": json.dumps({
                        "path": "hello.txt", "content": "hello"})}}]}}]},
            {"choices": [{"message": {"role": "assistant",
                "content": "Created and verified hello.txt.", "tool_calls": []}}]},
        ]
        sent = []
        def fake_model(payload, timeout, max_response_bytes):
            sent.append(payload)
            return responses.pop(0)
        result = tool_runtime.run_tool_chat("Create hello.txt", fake_model)
        self.assertEqual(result["rounds"], 2)
        self.assertEqual(result["tool_calls"][0]["status"], "ok")
        self.assertEqual((self.root / "hello.txt").read_text(), "hello")
        self.assertEqual(sent[0]["tools"], tool_runtime.TOOL_DEFINITIONS)
        self.assertEqual(sent[1]["messages"][-1]["role"], "tool")
        self.assertEqual(sent[1]["messages"][-1]["tool_name"], "write_file")
        self.assertEqual(result["content"], "Created and verified hello.txt.")

    def test_tool_error_is_returned_to_model(self):
        responses = [
            {"choices": [{"message": {"tool_calls": [{
                "type": "function", "function": {"name": "read_file",
                    "arguments": '{"path":"missing.txt"}'}}]}}]},
            {"choices": [{"message": {"content": "The file was not found.",
                "tool_calls": []}}]},
        ]
        sent = []
        def fake_model(payload, timeout, max_response_bytes):
            sent.append(payload)
            return responses.pop(0)
        result = tool_runtime.run_tool_chat("Read missing file", fake_model)
        self.assertEqual(result["tool_calls"][0]["status"], "error")
        self.assertIn("ERROR:", sent[1]["messages"][-1]["content"])

    def test_rejects_bad_tool_arguments(self):
        with self.assertRaises(tool_runtime.ToolError):
            tool_runtime.execute_tool("write_file", {"path": "a", "content": 1})


if __name__ == "__main__":
    unittest.main()
