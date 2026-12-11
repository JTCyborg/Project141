#!/usr/bin/env python3
"""Host-side reference client for Project141 agent API v1; not the native boot agent."""
from __future__ import annotations
import argparse, json, os, platform, secrets, urllib.error, urllib.request
from typing import Any


def request_json(url: str, value: dict[str, Any] | None = None) -> dict[str, Any]:
    data = None if value is None else json.dumps(value).encode("utf-8")
    headers = {"Accept": "application/json"}
    if data is not None:
        headers["Content-Type"] = "application/json"
    req = urllib.request.Request(url, data=data, headers=headers)
    try:
        with urllib.request.urlopen(req, timeout=120) as response:
            result = json.loads(response.read(1024 * 1024).decode("utf-8"))
    except urllib.error.HTTPError as exc:
        detail = exc.read(4096).decode("utf-8", errors="replace")
        raise RuntimeError(f"server returned HTTP {exc.code}: {detail}") from exc
    except (urllib.error.URLError, TimeoutError, ValueError) as exc:
        raise RuntimeError(f"server connection failed: {exc}") from exc
    if not isinstance(result, dict):
        raise RuntimeError("server response must be a JSON object")
    return result


def inventory_from(path: str | None) -> dict[str, Any]:
    if path:
        with open(path, "r", encoding="utf-8") as stream:
            value = json.load(stream)
        if not isinstance(value, dict):
            raise ValueError("inventory file must contain a JSON object")
        return value
    # This is the development PC running the reference client, not the blank
    # target computer. Never present its OS/architecture as target hardware.
    return {
        "agent_type": "host_side_reference_client",
        "target_hardware": {
            "status": "not_probed",
            "architecture": None,
            "firmware": None,
            "memory_bytes": None,
            "storage_devices": None,
            "network_adapters": None,
        },
        "agent_host_environment": {
            "architecture": platform.machine(),
            "platform": platform.platform(),
        },
        "hardware_probe": "not_implemented",
    }


def main() -> int:
    parser = argparse.ArgumentParser(description="Project141 reference bootstrap agent")
    parser.add_argument("--server", default=os.environ.get("PROJECT141_SERVER", "http://127.0.0.1:8787"))
    parser.add_argument("--device-id", default=os.environ.get("PROJECT141_DEVICE_ID", "dev-" + secrets.token_hex(8)))
    parser.add_argument("--inventory", help="JSON file containing target hardware inventory")
    parser.add_argument("--goal", required=True, help="OS-development goal for the AI")
    args = parser.parse_args()
    base = args.server.rstrip("/")
    session = request_json(base + "/v1/sessions",
        {"device_id": args.device_id, "inventory": inventory_from(args.inventory)})
    sid, token = session.get("session_id"), session.get("session_token")
    if not isinstance(sid, str) or not isinstance(token, str):
        raise RuntimeError("server returned incomplete session credentials")
    result = request_json(base + "/v1/agent/plan",
        {"session_id": sid, "session_token": token, "goal": args.goal})
    print(json.dumps(result, ensure_ascii=False, indent=2))
    report = request_json(base + "/v1/agent/report",
        {"session_id": sid, "session_token": token,
         "report": {"event": "plan_received",
                    "step_count": len(result.get("plan", {}).get("steps", []))}})
    print("Report:", json.dumps(report, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
