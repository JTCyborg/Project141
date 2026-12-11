"""OpenAI-compatible tool execution loop for the Project141 gateway.

The model can inspect and modify a configured workspace and run commands there.
Only expose this endpoint to trusted users: shell tools execute with gateway OS
permissions. Set PROJECT141_TOOL_WORKSPACE to the intended project directory.
"""
from __future__ import annotations

import json
import os
import subprocess
from pathlib import Path
from typing import Any, Callable

MAX_TOOL_OUTPUT = int(os.environ.get("PROJECT141_TOOL_OUTPUT_LIMIT", "24000"))
DEFAULT_MAX_ROUNDS = int(os.environ.get("PROJECT141_TOOL_MAX_ROUNDS", "32"))
DEFAULT_TIMEOUT = int(os.environ.get("PROJECT141_TOOL_TIMEOUT", "120"))


class ToolError(Exception):
    pass


def _root() -> Path:
    raw = os.environ.get("PROJECT141_TOOL_WORKSPACE")
    root = Path(raw or os.getcwd()).expanduser().resolve()
    if not root.is_dir():
        raise ToolError("configured workspace directory does not exist")
    return root


def _path(value: Any) -> Path:
    if not isinstance(value, str) or not value.strip():
        raise ToolError("path must be a non-empty string")
    root = _root()
    candidate = (root / value).resolve()
    try:
        candidate.relative_to(root)
    except ValueError as exc:
        raise ToolError("path escapes configured workspace") from exc
    return candidate


def _limit(text: str) -> str:
    if len(text) > MAX_TOOL_OUTPUT:
        return text[:MAX_TOOL_OUTPUT] + "\n[output truncated]"
    return text


def execute_tool(name: str, arguments: dict[str, Any]) -> str:
    if not isinstance(arguments, dict):
        raise ToolError("tool arguments must be a JSON object")
    if name == "list_files":
        directory = _path(arguments.get("path", "."))
        if not directory.is_dir():
            raise ToolError("not a directory")
        rows = []
        for item in sorted(directory.iterdir(), key=lambda p: p.name.casefold()):
            rows.append(("d " if item.is_dir() else "f ") + item.name)
        return _limit("\n".join(rows) or "(empty directory)")
    if name == "read_file":
        path = _path(arguments.get("path"))
        if not path.is_file():
            raise ToolError("file does not exist")
        return _limit(path.read_text(encoding="utf-8", errors="replace"))
    if name == "write_file":
        path = _path(arguments.get("path"))
        content = arguments.get("content")
        if not isinstance(content, str):
            raise ToolError("content must be a string")
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(content, encoding="utf-8", newline="")
        return "written " + str(path.relative_to(_root())) + " (" + str(len(content.encode("utf-8"))) + " bytes)"
    if name == "search_files":
        query = arguments.get("query")
        if not isinstance(query, str) or not query:
            raise ToolError("query must be a non-empty string")
        base = _path(arguments.get("path", "."))
        if not base.is_dir():
            raise ToolError("search path is not a directory")
        matches = []
        for file in base.rglob("*"):
            if not file.is_file() or any(part in {".git", "build", "__pycache__", "vendor"} for part in file.parts):
                continue
            try:
                for number, line in enumerate(file.read_text(encoding="utf-8").splitlines(), 1):
                    if query.casefold() in line.casefold():
                        matches.append(f"{file.relative_to(_root())}:{number}:{line}")
                        if len(matches) >= 500:
                            return _limit("\n".join(matches) + "\n[match limit reached]")
            except (OSError, UnicodeError):
                continue
        return _limit("\n".join(matches) or "(no matches)")
    if name == "run_command":
        command = arguments.get("command")
        if not isinstance(command, str) or not command.strip():
            raise ToolError("command must be a non-empty string")
        timeout = arguments.get("timeout", DEFAULT_TIMEOUT)
        if not isinstance(timeout, int) or timeout < 1 or timeout > 3600:
            raise ToolError("timeout must be between 1 and 3600 seconds")
        completed = subprocess.run(command, cwd=_root(), shell=True,
            text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            timeout=timeout, check=False)
        return _limit("exit_code=" + str(completed.returncode) + "\n" + completed.stdout)
    raise ToolError("unknown tool: " + name)


TOOL_DEFINITIONS = [
    {"type": "function", "function": {"name": "list_files", "description": "List files and directories in the project workspace.",
      "parameters": {"type": "object", "properties": {"path": {"type": "string", "description": "Relative directory, default ."}}, "additionalProperties": False}}},
    {"type": "function", "function": {"name": "read_file", "description": "Read a UTF-8 text file from the project workspace.",
      "parameters": {"type": "object", "properties": {"path": {"type": "string"}}, "required": ["path"], "additionalProperties": False}}},
    {"type": "function", "function": {"name": "write_file", "description": "Create or replace a UTF-8 text file in the project workspace.",
      "parameters": {"type": "object", "properties": {"path": {"type": "string"}, "content": {"type": "string"}}, "required": ["path", "content"], "additionalProperties": False}}},
    {"type": "function", "function": {"name": "search_files", "description": "Search text recursively in project files.",
      "parameters": {"type": "object", "properties": {"query": {"type": "string"}, "path": {"type": "string"}}, "required": ["query"], "additionalProperties": False}}},
    {"type": "function", "function": {"name": "run_command", "description": "Run a shell command with the configured project directory as its working directory. Commands execute with gateway OS permissions.",
      "parameters": {"type": "object", "properties": {"command": {"type": "string"}, "timeout": {"type": "integer"}}, "required": ["command"], "additionalProperties": False}}},
]


def run_tool_chat(goal: str, call_model: Callable[..., dict[str, Any]],
                  max_rounds: int = DEFAULT_MAX_ROUNDS) -> dict[str, Any]:
    """Run standard OpenAI/Ollama tool_calls messages until the model finishes."""
    if not isinstance(goal, str) or not goal.strip():
        raise ToolError("goal must be non-empty")
    if max_rounds < 1 or max_rounds > 256:
        raise ToolError("max_rounds must be between 1 and 256")
    messages: list[dict[str, Any]] = [
        {"role": "system", "content": (
            "You are the Project141 engineering agent. Use tools to inspect and "
            "change the configured project workspace, run builds and tests, and "
            "verify every change. Do not claim an operation succeeded unless its "
            "tool result confirms it. Shell commands run with gateway OS permissions."
        )},
        {"role": "user", "content": goal.strip()},
    ]
    trace: list[dict[str, Any]] = []
    for round_number in range(max_rounds):
        response = call_model({
            "model": None, "temperature": 0.1, "stream": False,
            "messages": messages, "tools": TOOL_DEFINITIONS, "tool_choice": "auto",
        }, timeout=300, max_response_bytes=4 * 1024 * 1024)
        choices = response.get("choices")
        if not isinstance(choices, list) or not choices or not isinstance(choices[0], dict):
            raise ToolError("model response has no choices")
        message = choices[0].get("message")
        if not isinstance(message, dict):
            raise ToolError("model response has no message")
        calls = message.get("tool_calls") or []
        if not isinstance(calls, list):
            raise ToolError("tool_calls must be an array")
        if not calls:
            return {"content": message.get("content") or "", "rounds": round_number + 1,
                    "tool_calls": trace}
        # Preserve the assistant tool-call message verbatim as required by the API.
        messages.append(message)
        for call in calls:
            function = call.get("function") if isinstance(call, dict) else None
            name = function.get("name") if isinstance(function, dict) else None
            raw_args = function.get("arguments", "{}") if isinstance(function, dict) else None
            if not isinstance(name, str) or not isinstance(raw_args, (str, dict)):
                raise ToolError("malformed tool call")
            try:
                args = json.loads(raw_args) if isinstance(raw_args, str) else raw_args
                result = execute_tool(name, args)
                status = "ok"
            except (ValueError, ToolError, OSError, subprocess.SubprocessError) as exc:
                result, status = "ERROR: " + str(exc), "error"
            trace.append({"name": name, "status": status, "result": result})
            messages.append({"role": "tool", "tool_name": name, "content": result})
    raise ToolError("tool loop reached configured round limit without final answer")
