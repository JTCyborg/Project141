#!/usr/bin/env python3
"""Project141 AI gateway: authenticated agent sessions and model-backed planning."""
from __future__ import annotations
import json, os, re, secrets, time, urllib.error, urllib.request
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from threading import Lock
from contextvars import ContextVar
from typing import Any

try:
    from tool_runtime import run_tool_chat, ToolError
except ImportError:
    from ai_server.tool_runtime import run_tool_chat, ToolError

HOST = os.environ.get("PROJECT141_BIND", "0.0.0.0")
PORT = int(os.environ.get("PROJECT141_PORT", "8787"))

def load_provider_config() -> dict[str, Any]:
    """Load one legacy profile or a named set of provider profiles."""
    config_path = os.environ.get(
        "PROJECT141_PROVIDER_CONFIG",
        os.path.join(os.path.dirname(__file__), "provider.json"))
    try:
        with open(config_path, "r", encoding="utf-8") as stream:
            value = json.load(stream)
    except FileNotFoundError:
        value = {}
    except (OSError, UnicodeError, json.JSONDecodeError) as exc:
        raise RuntimeError(f"cannot load provider config {config_path}: {exc}") from exc
    if not isinstance(value, dict):
        raise RuntimeError("provider config must be a JSON object")
    if "profiles" not in value:
        profiles = {"DEFAULT": value}
        default_profile = "DEFAULT"
    else:
        profiles = value.get("profiles")
        default_profile = value.get("default_profile", "DEFAULT")
        if not isinstance(profiles, dict) or not profiles:
            raise RuntimeError("provider profiles must be a non-empty object")
        if not isinstance(default_profile, str) or default_profile not in profiles:
            raise RuntimeError("default_profile must name a configured profile")
    for profile_id, profile in profiles.items():
        if (not isinstance(profile_id, str) or not profile_id or len(profile_id) > 32
                or not isinstance(profile, dict)):
            raise RuntimeError("provider profile ids and objects are invalid")
        api_type = profile.get("api_type", "openai-compatible")
        if api_type not in ("openai-compatible", "anthropic", "gemini"):
            raise RuntimeError("unsupported api_type in profile " + profile_id)
        if not isinstance(profile.get("base_url", ""), str):
            raise RuntimeError("base_url must be a string in profile " + profile_id)
        if "endpoint" in profile and not isinstance(profile["endpoint"], str):
            raise RuntimeError("endpoint must be a string in profile " + profile_id)
    return {"profiles": profiles, "default_profile": default_profile}


_PROVIDER_CONFIG = load_provider_config()
_PROVIDER_PROFILES = _PROVIDER_CONFIG["profiles"]
_DEFAULT_PROVIDER_ID = _PROVIDER_CONFIG["default_profile"]
ACTIVE_PROVIDER_ID: ContextVar[str | None] = ContextVar("project141_provider_id", default=None)
_PROVIDER = _PROVIDER_PROFILES[_DEFAULT_PROVIDER_ID]
MODEL_API_TYPE = str(_PROVIDER.get("api_type", "openai-compatible"))
_PROVIDER_BASE_URL = str(_PROVIDER.get(
    "base_url",
    "https://api.anthropic.com" if MODEL_API_TYPE == "anthropic" else
    "https://generativelanguage.googleapis.com" if MODEL_API_TYPE == "gemini" else
    "http://ai-server:11434/v1")).rstrip("/")
_PROVIDER_ENDPOINT = _PROVIDER.get("endpoint")
if _PROVIDER_ENDPOINT is not None and not isinstance(_PROVIDER_ENDPOINT, str):
    raise RuntimeError("provider endpoint must be a string")
MODEL_NAME = os.environ.get(
    "PROJECT141_MODEL_NAME", str(_PROVIDER.get("model", "qwen3.5:4b")))
_api_key_env = str(_PROVIDER.get("api_key_env", "PROJECT141_MODEL_API_KEY"))
MODEL_API_KEY = os.environ.get(
    "PROJECT141_MODEL_API_KEY",
    os.environ.get(_api_key_env, str(_PROVIDER.get("api_key", ""))))
if MODEL_API_TYPE == "anthropic":
    _default_endpoint = _PROVIDER_BASE_URL + "/v1/messages"
elif MODEL_API_TYPE == "gemini":
    _default_endpoint = _PROVIDER_BASE_URL + "/v1beta/models/{model}:generateContent"
else:
    _default_endpoint = _PROVIDER_BASE_URL + "/chat/completions"
MODEL_ENDPOINT = os.environ.get(
    "PROJECT141_MODEL_ENDPOINT", _PROVIDER_ENDPOINT or _default_endpoint)


def call_model_provider(payload: dict[str, Any], timeout: int,
                        max_response_bytes: int) -> dict[str, Any]:
    """Call the selected named provider and normalize its response."""
    request_data = dict(payload)
    payload_provider_id = request_data.pop("provider_id", _DEFAULT_PROVIDER_ID)
    provider_id = ACTIVE_PROVIDER_ID.get() or payload_provider_id
    if not isinstance(provider_id, str) or provider_id not in _PROVIDER_PROFILES:
        raise ApiError(400, "unknown_provider_profile:" + str(provider_id)[:32])
    profile = _PROVIDER_PROFILES[provider_id]
    if provider_id == _DEFAULT_PROVIDER_ID:
        api_type, base_url = MODEL_API_TYPE, _PROVIDER_BASE_URL
        endpoint_config, model_name, api_key = (
            _PROVIDER_ENDPOINT, MODEL_NAME, MODEL_API_KEY)
        configured_endpoint = MODEL_ENDPOINT
    else:
        api_type = str(profile.get("api_type", "openai-compatible"))
        base_url = str(profile.get(
            "base_url",
            "https://api.anthropic.com" if api_type == "anthropic" else
            "https://generativelanguage.googleapis.com" if api_type == "gemini" else
            "http://ai-server:11434/v1")).rstrip("/")
        endpoint_config = profile.get("endpoint")
        model_name = str(profile.get("model", ""))
        key_env = str(profile.get("api_key_env", ""))
        api_key = os.environ.get(key_env, str(profile.get("api_key", ""))) if key_env else str(profile.get("api_key", ""))
        if api_type == "anthropic":
            default_endpoint = base_url + "/v1/messages"
        elif api_type == "gemini":
            default_endpoint = base_url + "/v1beta/models/{model}:generateContent"
        else:
            default_endpoint = base_url + "/chat/completions"
        configured_endpoint = endpoint_config or default_endpoint
    if not model_name:
        raise ApiError(500, "provider_model_missing:" + provider_id)
    request_data["model"] = model_name
    headers = {"Content-Type": "application/json"}
    request_payload: dict[str, Any]
    endpoint = configured_endpoint

    if api_type == "openai-compatible":
        if api_key:
            headers["Authorization"] = "Bearer " + api_key
        request_payload = request_data
    elif api_type == "anthropic":
        if api_key:
            headers["x-api-key"] = api_key
        headers["anthropic-version"] = str(profile.get("anthropic_version", "2023-06-01"))
        messages = request_data.get("messages", [])
        system_text = "\n\n".join(
            str(item.get("content", "")) for item in messages
            if isinstance(item, dict) and item.get("role") == "system")
        request_payload = {
            "model": model_name,
            "max_tokens": request_data.get("max_tokens", 4096),
            "messages": [
                {"role": item.get("role"), "content": item.get("content", "")}
                for item in messages
                if isinstance(item, dict) and item.get("role") in ("user", "assistant")
            ],
            "temperature": request_data.get("temperature", 0.0),
        }
        if system_text:
            request_payload["system"] = system_text
    elif api_type == "gemini":
        if api_key:
            headers["x-goog-api-key"] = api_key
        messages = request_data.get("messages", [])
        system_parts = [
            {"text": str(item.get("content", ""))}
            for item in messages
            if isinstance(item, dict) and item.get("role") == "system"]
        contents = []
        for item in messages:
            if not isinstance(item, dict) or item.get("role") == "system":
                continue
            role = item.get("role")
            if role not in ("user", "assistant"):
                continue
            contents.append({
                "role": "model" if role == "assistant" else "user",
                "parts": [{"text": str(item.get("content", ""))}],
            })
        request_payload = {
            "contents": contents,
            "generationConfig": {
                "temperature": request_data.get("temperature", 0.0),
                "maxOutputTokens": request_data.get("max_tokens", 4096),
                "responseMimeType": "application/json",
            },
        }
        if system_parts:
            request_payload["systemInstruction"] = {"parts": system_parts}
        endpoint = endpoint.format(model=model_name)
    else:
        raise ApiError(500, "unsupported_model_provider")

    request = urllib.request.Request(
        endpoint, data=json.dumps(request_payload, ensure_ascii=False).encode("utf-8"),
        headers=headers, method="POST")
    try:
        with urllib.request.urlopen(request, timeout=timeout) as response:
            provider_response = json.loads(
                response.read(max_response_bytes).decode("utf-8"))
    except urllib.error.HTTPError as exc:
        detail = exc.read(2048).decode("utf-8", errors="replace")
        raise ApiError(502, "model_provider_http_error:" +
                       str(exc.code) + ":" + detail[:500]) from exc

    if api_type == "openai-compatible":
        return provider_response
    if api_type == "anthropic":
        blocks = provider_response.get("content", [])
        content = "".join(
            str(block.get("text", "")) for block in blocks
            if isinstance(block, dict) and block.get("type") == "text")
        return {"choices": [{"message": {"content": content},
                             "finish_reason": provider_response.get("stop_reason")}]}
    candidates = provider_response.get("candidates", [])
    if not candidates or not isinstance(candidates[0], dict):
        raise ApiError(502, "gemini_missing_candidates")
    parts = candidates[0].get("content", {}).get("parts", [])
    content = "".join(str(part.get("text", "")) for part in parts
                      if isinstance(part, dict))
    return {"choices": [{"message": {"content": content},
                         "finish_reason": candidates[0].get("finishReason")}]}

SESSION_TTL = int(os.environ.get("PROJECT141_SESSION_TTL", "3600"))
MAX_BODY = 1024 * 1024
SESSIONS: dict[str, dict[str, Any]] = {}
LOCK = Lock()
ALLOWED = {"inspect", "design", "write_source_proposal", "build", "test", "review"}
SYSTEM_PROMPT = """You are the engineering planner for Project141. Project141 is a bootable x86-64 BIOS/UEFI bootstrap operating-system project. Its long-term goal is to boot on a clean x86-64 computer, start a native bootstrap agent, connect that agent to a separately hosted local AI model, and let the agent incrementally develop, build and test the operating system.

IMPORTANT VERIFIED REPOSITORY STATE:
- Limine 12.11.3 is the external bootloader used to load the kernel. Do not propose adding Python to Limine, modifying Limine to run application code, or treating Limine as the Project141 operating system.
- A freestanding x86-64 kernel boots under BIOS and UEFI. The kernel has IDT exception handling, legacy IRQ0/IRQ1, PIT, PS/2 keyboard input, framebuffer console, PMM, VMM, heap, ACPI/MADT and PCI enumeration.
- A transitional VirtIO network driver is integrated. Native DHCP, ARP, IPv4, ICMP, UDP, DNS and a limited TCP implementation have been exercised in QEMU. TCP is deliberately minimal and is not a fully reliable general-purpose TCP stack.
- The kernel can reach the Windows-hosted Project141 gateway through QEMU networking, perform HTTP health/session/plan/task/iteration exchanges, and receive responses from the separately hosted Ollama model.
- The native agent has a bounded plan/task queue and can load an ten-file source workspace from a Limine module into RAM. It can submit that workspace to the gateway. The current native iteration path validates proposed replacements and applies accepted replacements to RAM only.
- The gateway runs on the development host and calls the configured model endpoint. It is not part of the bootloader or kernel.
- The host-side Python worker is a separate development helper. It is not the native boot-time agent.
- The current native workspace has strict limits and contains only selected files. Do not claim that it represents the complete repository.
- No native persistent filesystem, general-purpose storage driver, autonomous shell, arbitrary code execution, or native build/test executor has been established by the facts above. Treat these capabilities as not implemented unless supplied repository evidence proves otherwise.

Plan the next concrete engineering increment toward the actual mission. Prioritize extending the existing native bounded workflow without undoing verified components: trustworthy source inspection, evidence-based task planning, safe bounded source proposals, stronger validation, explicit allow-listed build/test integration, and a bounded volatile audit trail. Keep native kernel work separate from the host gateway and external Limine bootloader.

CURRENT PRIORITY ORDER:
1. Inspect the disk inventory interfaces: os/platform/disk_inventory.h, os/platform/disk_inventory.c, os/platform/ahci.h, and os/platform/virtio_blk.h. Report only APIs and facts visible in the supplied files. Distinguish device capacity and partition-table classification from any claim that sectors are free.
2. Inspect the raw journal interfaces: os/storage/raw_journal.h, os/storage/raw_journal.c, os/storage/ahci_block.h, and os/storage/audit_journal.h. Explain exact caller-supplied extent semantics, read-only mount, explicit formatting, append/flush/commit ordering, record limits, and error handling.
3. Design a versioned persistent agent-state format for audit, workspace checkpoints, task-plan progress, and session-resume metadata. Respect the journal's 480-byte payload limit, encode fields explicitly, and do not serialize native C structs or padding.
4. Propose a small freestanding C codec under os/storage/ with bounded encode/decode, version and length validation, sequence checks, and CRC protection. Do not mount or write any physical device.
5. Inspect the native agent lifecycle in os/agent/agent.h, os/agent/agent.c, os/agent/workspace.h, os/agent/workspace.c, os/agent/audit.h, and os/agent/audit.c. Identify safe checkpoint boundaries from actual control flow.
6. Design crash-consistent checkpoint integration with duplicate-commit prevention and safe recovery. No physical extent may be selected automatically.
7. Propose the smallest integration changes needed to mount a caller-supplied approved journal extent and restore/checkpoint state. If no approved extent exists, persistence must remain unavailable and normal boot must remain read-only.
8. Define and run only allow-listed validation jobs against disposable test images: C unit tests, kernel build, BIOS/UEFI QEMU smoke, journal corruption and interrupted-commit tests.
9. Review all changes for out-of-bounds access, integer overflow, partial-state mutation, replay, and accidental physical writes.

The native kernel currently has no build/test executor. Do not pretend that proposal_only jobs execute inside the kernel. Any interim build/test execution belongs to the trusted host worker, which must use fixed named jobs in an isolated workspace; never accept model-supplied shell text."""


class ApiError(Exception):
    def __init__(self, status: int, message: str):
        super().__init__(message)
        self.status, self.message = status, message


def validate_plan(plan: Any) -> dict[str, Any]:
    if not isinstance(plan, dict):
        raise ApiError(502, "plan_must_be_an_object")
    summary, steps = plan.get("summary"), plan.get("steps")
    if not isinstance(summary, str) or not summary.strip() or len(summary) > 4000:
        raise ApiError(502, "invalid_plan_summary")
    if not isinstance(steps, list) or len(steps) > 12:
        raise ApiError(502, "invalid_plan_steps")
    result, seen = [], set()
    for step in steps:
        if not isinstance(step, dict):
            raise ApiError(502, "invalid_plan_step")
        sid, kind = step.get("id"), step.get("kind")
        desc, inputs = step.get("description"), step.get("inputs", {})
        # Small local models often emit numeric or repeated numeric IDs.
        # Canonicalize numeric IDs by position so every step remains addressable.
        # Booleans are deliberately excluded because bool is an int subclass.
        if isinstance(sid, int) and not isinstance(sid, bool):
            sid = "step-" + str(len(result) + 1)
        if not isinstance(sid, str) or not sid.strip() or len(sid) > 64:
            raise ApiError(502, "invalid_step_id")
        if sid in seen:
            # Preserve the first occurrence; give later repeated IDs a stable,
            # deterministic identifier rather than rejecting the whole plan.
            base = sid
            suffix = 2
            while sid in seen:
                sid = base + "-" + str(suffix)
                suffix += 1
        if kind not in ALLOWED:
            raise ApiError(502, "unsupported_step_kind")
        if not isinstance(desc, str) or len(desc) > 4000 or not isinstance(inputs, dict):
            raise ApiError(502, "invalid_step_fields")
        seen.add(sid)
        result.append({"id": sid, "kind": kind, "description": desc, "inputs": inputs})

    # Older local-model plans may repeat the already completed TCP/volatile-audit
    # workflow. Replace that stale plan with the current storage roadmap, whose
    # source files are explicitly included in the native workspace manifest.
    has_inventory_step = any(
        "os/platform/disk_inventory.h" in step["description"]
        for step in result
    )
    has_journal_step = any(
        "os/storage/raw_journal.h" in step["description"]
        for step in result
    )
    if not (has_inventory_step and has_journal_step):
        summary = (
            "Storage roadmap: inspect disk inventory and raw journal interfaces, "
            "design bounded persistent agent state, then propose and validate "
            "crash-consistent checkpoint integration without selecting or writing "
            "any physical disk extent automatically."
        )
        result = [
            {"id": "step_1", "kind": "inspect",
             "description": "Inspect os/platform/disk_inventory.h, os/platform/disk_inventory.c, os/platform/ahci.h, and os/platform/virtio_blk.h. Identify the read-only inventory API, device identity/capacity fields, LBA ranges read, MBR/GPT classification limits, and what cannot be inferred about free space.",
             "inputs": {"read_only": True}},
            {"id": "step_2", "kind": "inspect",
             "description": "Inspect os/storage/raw_journal.h, os/storage/raw_journal.c, os/storage/ahci_block.h, and os/storage/audit_journal.h. Identify caller-supplied extent rules, read-only mount, explicit format, append/flush ordering, payload bounds, and recovery/error behavior.",
             "inputs": {"read_only": True}},
            {"id": "step_3", "kind": "design",
             "description": "Design a versioned persistent agent-state schema for audit records, workspace checkpoints, task-plan progress, and session-resume metadata using bounded raw-journal records. No physical disk writes.",
             "inputs": {"max_record_payload": 480, "physical_disk_writes": False}},
            {"id": "step_4", "kind": "write_source_proposal",
             "description": "Propose a freestanding C state codec under os/storage/ with explicit little-endian serialization, schema versioning, bounded lengths, sequence validation, and CRC checks. Do not mount or write a physical device.",
             "inputs": {"proposal_only": True, "physical_disk_writes": False}},
            {"id": "step_5", "kind": "inspect",
             "description": "Inspect os/agent/agent.h, os/agent/agent.c, os/agent/workspace.h, os/agent/workspace.c, os/agent/audit.h, and os/agent/audit.c. Trace task selection, workspace mutation, audit append, and plan advancement to identify safe checkpoint boundaries.",
             "inputs": {"read_only": True}},
            {"id": "step_6", "kind": "design",
             "description": "Design crash-consistent agent checkpoint integration, including commit ordering, duplicate-result prevention, and reboot recovery. Persistence must remain disabled without an explicitly approved exact disk extent.",
             "inputs": {"physical_disk_writes": False}},
            {"id": "step_7", "kind": "write_source_proposal",
             "description": "Propose the smallest native integration changes to restore and checkpoint agent state through an already-mounted journal supplied with an explicit approved extent. Never select or format a physical extent automatically.",
             "inputs": {"proposal_only": True, "physical_disk_writes": False}},
            {"id": "step_8", "kind": "test",
             "description": "Validate the state codec and journal integration with bounded C unit tests and disposable in-memory or generated QEMU disk images. Include invalid versions, lengths, CRCs, interrupted commits, and duplicate recovery.",
             "inputs": {"disposable_media_only": True}},
            {"id": "step_9", "kind": "review",
             "description": "Review persistent-state changes for integer overflow, bounds errors, partial mutation, duplicate replay, unsafe extent selection, and any write path reachable during ordinary boot.",
             "inputs": {"physical_disk_writes": False}}
        ]
    return {"summary": summary, "steps": result}


TASK_PROMPT = """You are the task engineer for Project141. Convert one approved plan step into a precise, bounded task specification for the native bootstrap agent and its trusted development gateway.

Return JSON only with exactly these keys:
{"task_id":"same id","kind":"same kind","objective":"short objective","context":"technical instructions","acceptance_criteria":["..."],"required_inputs":["..."],"risk_level":"low|medium|high","execution_mode":"proposal_only"}

Rules:
- Preserve task_id and kind exactly as supplied.
- Do not claim that any task has been executed.
- Do not request shell commands, arbitrary code execution, credentials, network scanning, physical disk writes, partitioning, formatting, bootloader installation or destructive operations.
- A task may inspect supplied repository text, propose source changes, or specify an allow-listed build/test job. It must not itself execute these.
- Keep context under 3000 characters, criteria and required_inputs to at most 8 short strings each.
- If necessary inputs are absent, state that explicitly; do not invent hardware or repository facts.
- risk_level must reflect the requested work. execution_mode must always be proposal_only."""


def validate_task(value: Any, requested_id: str, requested_kind: str) -> dict[str, Any]:
    if not isinstance(value, dict):
        raise ApiError(502, "task_must_be_an_object")
    task_id, kind = value.get("task_id"), value.get("kind")
    objective, context = value.get("objective"), value.get("context")
    criteria, inputs = value.get("acceptance_criteria"), value.get("required_inputs")
    risk, mode = value.get("risk_level"), value.get("execution_mode")
    if task_id != requested_id or kind != requested_kind:
        raise ApiError(502, "task_identity_mismatch")
    if (not isinstance(objective, str) or not objective.strip() or len(objective) > 500
            or not isinstance(context, str) or not context.strip() or len(context) > 3000):
        raise ApiError(502, "invalid_task_text")
    if (not isinstance(criteria, list) or not 1 <= len(criteria) <= 8
            or any(not isinstance(x, str) or not x.strip() or len(x) > 300 for x in criteria)):
        raise ApiError(502, "invalid_task_acceptance_criteria")
    if (not isinstance(inputs, list) or len(inputs) > 8
            or any(not isinstance(x, str) or not x.strip() or len(x) > 200 for x in inputs)):
        raise ApiError(502, "invalid_task_required_inputs")
    if risk not in ("low", "medium", "high") or mode != "proposal_only":
        raise ApiError(502, "invalid_task_execution_policy")
    return {"task_id": task_id, "kind": kind, "objective": objective,
            "context": context, "acceptance_criteria": criteria,
            "required_inputs": inputs, "risk_level": risk,
            "execution_mode": "proposal_only"}


def model_task(step: dict[str, Any], inventory: dict[str, Any]) -> dict[str, Any]:
    # The audit design is a fixed architecture decision, not an open-ended
    # model-generation task. Keep its acceptance contract deterministic so a
    # malformed model response cannot stop the native agent at this step.
    if step["kind"] == "design" and "audit trail" in step["description"].casefold():
        return {
            "task_id": step["id"],
            "kind": step["kind"],
            "objective": "Define the bounded RAM audit record schema, APIs, validation rules, and lifecycle.",
            "context": (
                "Design only; do not generate or modify source files in this step. "
                "The audit trail is a fixed-capacity, append-only array in kernel RAM. "
                "It records task identity, verified source findings, accepted or rejected "
                "RAM proposals, and bounded build/test outcomes. Each record has a "
                "monotonic sequence, caller timestamp, event type, task ID, subject, "
                "status, exit code, bounded content length, and deterministic content hash. "
                "Reject invalid pointers, enums, unterminated strings, oversized content, "
                "and appends after capacity is reached; never overwrite old records. "
                "No heap, libc, filesystem, network, or hardware access; no disk I/O. Contents are "
                "volatile and are lost on reboot. The next proposal step will implement "
                "the design in complete freestanding C files."
            ),
            "acceptance_criteria": [
                "Specify the fixed record fields and bounded payload size.",
                "Specify reset, append, count, and indexed-read APIs.",
                "Define validation and deterministic content-hash behavior.",
                "Define full-capacity behavior without overwriting existing records.",
                "Explicitly state that the RAM audit is volatile and has no disk I/O."
            ],
            "required_inputs": ["Existing native agent audit and workspace interfaces"],
            "risk_level": "low",
            "execution_mode": "proposal_only"
        }
    # This task is fully specified by the deterministic plan contract. Do not
    # ask a small model to reconstruct a prior design that is not in its context.
    if step["kind"] == "write_source_proposal" and "audit trail" in step["description"].casefold():
        return {
            "task_id": step["id"],
            "kind": step["kind"],
            "objective": "Produce complete os/agent/audit.h and os/agent/audit.c implementing the bounded RAM-only append-only audit log.",
            "context": (
                "Implement exactly two complete freestanding C11 files. Use a fixed "
                "static array of 64 records; reject append when full and never overwrite. "
                "Records contain sequence, caller timestamp, event type, task ID, subject, "
                "status, exit code, content length, deterministic content hash, and up to "
                "a fixed bounded number of content bytes. Provide reset, append, count, "
                "and indexed read APIs. Validate all pointers, enum values, string lengths, "
                "content lengths, and statuses before changing state. Support task identity, "
                "verified source excerpts, accepted/rejected RAM proposals, and bounded "
                "build/test outcomes. Use only <stdint.h>; no libc, heap, filesystem, "
                "network, shell, hardware access, or disk writes. All data is volatile and "
                "lost on reboot. Return complete files, not snippets. Keep each file under "
                "8192 bytes and jobs=[]."
            ),
            "acceptance_criteria": [
                "Return exactly os/agent/audit.h and os/agent/audit.c as complete files.",
                "Use a fixed 64-record RAM array and reject overflow without overwriting.",
                "Validate all inputs before mutation and implement bounded deterministic hashing.",
                "Provide reset, append, count, and indexed-read APIs with matching declarations.",
                "Use only <stdint.h>; no disk, filesystem, heap, libc, or hardware operations."
            ],
            "required_inputs": [],
            "risk_level": "low",
            "execution_mode": "proposal_only"
        }
    messages = [
        {"role": "system", "content": TASK_PROMPT},
        {"role": "user", "content": json.dumps(
            {"approved_plan_step": step, "hardware_inventory": inventory},
            ensure_ascii=False)},
    ]
    headers = {"Content-Type": "application/json"}
    if MODEL_API_KEY:
        headers["Authorization"] = "Bearer " + MODEL_API_KEY
    payload = {"model": MODEL_NAME, "temperature": 0.0, "max_tokens": 2048,
               "reasoning_effort": os.environ.get("PROJECT141_REASONING_EFFORT", "none"),
               "messages": messages, "response_format": {"type": "json_object"}}
    try:
        raw = call_model_provider(payload, timeout=180, max_response_bytes=2 * 1024 * 1024)
        choices = raw.get("choices")
        if not isinstance(choices, list) or not choices or not isinstance(choices[0], dict):
            raise ApiError(502, "model_task_missing_choices")
        message = choices[0].get("message")
        if not isinstance(message, dict):
            raise ApiError(502, "model_task_missing_message")
        value = decode_model_object(message.get("content"), choices[0].get("finish_reason"))
        return validate_task(value, step["id"], step["kind"])
    except ApiError:
        raise
    except (urllib.error.URLError, TimeoutError) as exc:
        raise ApiError(502, "model_backend_unavailable: " + str(exc)) from exc
    except (KeyError, IndexError, TypeError, ValueError) as exc:
        raise ApiError(502, "model_task_invalid_response: " + str(exc)) from exc


def model_plan(goal: str, inventory: dict[str, Any]) -> dict[str, Any]:
    headers = {"Content-Type": "application/json"}
    if MODEL_API_KEY:
        headers["Authorization"] = "Bearer " + MODEL_API_KEY
    messages = [
        {"role": "system", "content": SYSTEM_PROMPT +
            "\nThe summary field is mandatory and must be a non-empty plain string. " +
            "Return summary and steps at the top level; do not put them inside another object."},
        {"role": "user", "content": json.dumps(
            {"goal": goal, "hardware_inventory": inventory}, ensure_ascii=False)},
    ]
    last_error = "unknown"
    last_preview = ""
    for attempt in range(2):
        payload = {"model": MODEL_NAME, "temperature": 0.1, "max_tokens": 4096,
            "reasoning_effort": os.environ.get("PROJECT141_REASONING_EFFORT", "none"),
            "messages": messages, "response_format": {"type": "json_object"}}
        try:
            raw = call_model_provider(payload, timeout=180, max_response_bytes=2 * 1024 * 1024)
            choices = raw.get("choices")
            if not isinstance(choices, list) or not choices or not isinstance(choices[0], dict):
                raise ApiError(502, "model_plan_missing_choices")
            choice = choices[0]
            message = choice.get("message")
            if not isinstance(message, dict):
                raise ApiError(502, "model_plan_missing_message")
            model_content = message.get("content")
            last_preview = str(model_content)[:700].replace("\n", " ")
            value = decode_model_object(model_content, choice.get("finish_reason")
            )
            try:
                return validate_plan(value)
            except ApiError as exc:
                last_error = exc.message
                summary = value.get("summary") if isinstance(value, dict) else None
                summary_type = type(summary).__name__
                if attempt == 0:
                    messages.append({"role": "assistant", "content": json.dumps(value, ensure_ascii=False)})
                    messages.append({"role": "user", "content":
                        "Your previous JSON was rejected: " + last_error +
                        " (summary type: " + summary_type + "). Correct the schema. " +
                        'Return exactly {"summary":"a concise non-empty string","steps":[]} ' +
                        "with summary as a top-level string and steps as a top-level array. " +
                        "Do not omit summary, use null, or nest the object."})
                    continue
                raise ApiError(502, "model_plan_schema_rejected:" + last_error +
                               "; response_preview=" + last_preview) from exc
        except ApiError as exc:
            if attempt == 0 and not str(exc.message).startswith("model_backend_unavailable"):
                last_error = exc.message
                messages.append({"role": "user", "content":
                    "The previous response was invalid (" + last_error +
                    "). Return exactly one JSON object with a top-level string summary and array steps."})
                continue
            raise
        except (urllib.error.URLError, TimeoutError) as exc:
            raise ApiError(502, "model_backend_unavailable: " + str(exc)) from exc
        except (KeyError, IndexError, TypeError, ValueError) as exc:
            raise ApiError(502, "model_returned_invalid_response: " + str(exc)) from exc
    raise ApiError(502, "model_plan_failed:" + last_error + "; response_preview=" + last_preview)


ITERATION_PROMPT = """You are the implementation engineer for Project141. The mission is a bootable x86-64 BIOS/UEFI bootstrap environment with its own native AI agent. The native kernel, VirtIO network path, DHCP, DNS, TCP transport, authenticated gateway session, plan queue, task selection, and bounded RAM source workspace are already implemented. Do not claim these components are missing. Windows is only the development host.

The user message contains:
- PROJECT GOAL: one approved task selected by the native agent. It may be inspect, design, write_source_proposal, build, test, or review.
- HARDWARE INVENTORY: report only facts explicitly supplied; unknown means unknown.
- WORKSPACE FILE INDEX and the complete contents of every listed file.

Treat the task as the sole scope of this iteration. Read the supplied source files and ground every conclusion in them. Never invent files, APIs, functions, hardware, test results, or implementations. Do not repeat a generic implementation plan when the task asks for repository inspection or a concrete source proposal.

Return exactly one JSON object:
{"summary":"findings or proposed change summary","files":[{"path":"existing/repository/path","content":"complete replacement file text"}],"jobs":["python-tests"]}

Rules:
- For inspect, design, and review tasks, normally return files=[] and jobs=[]. Put concrete findings, missing dependencies, and risks in summary.
- For write_source_proposal, return only complete replacement contents for the smallest necessary set of files. Prefer paths already present in the supplied workspace. Never modify files whose contents were not supplied. If the task explicitly requires a new source file, create it only under os/ with a simple relative path; the native kernel accepts at most 5 proposals per iteration, 8 KiB per file, 16 workspace files, and 48 KiB total RAM source data.
- For build or test tasks, request only allow-listed jobs when relevant: python-tests or wsl-build. Do not claim they ran.
- A file entry is a proposal only. The native agent must validate it; this gateway does not apply it to a target disk.
- Keep the total response concise and within the schema. files and jobs must always be arrays. A no-change response is valid.
- Never return shell commands, arbitrary executable actions, credentials, network scanning, physical-disk writes, partitioning, formatting, or installation steps."""


def validate_iteration(value: Any) -> dict[str, Any]:
    if not isinstance(value, dict) or not isinstance(value.get("summary"), str):
        raise ApiError(502, "invalid_iteration_summary")
    files, jobs = value.get("files", []), value.get("jobs", [])
    if not isinstance(files, list) or len(files) > 5 or not isinstance(jobs, list):
        raise ApiError(502, "invalid_iteration_fields")
    total, seen, checked = 0, set(), []
    # Keep gateway proposals inside the native RAM workspace contract.
    allowed_roots = ("os/",)
    allowed_ext = {".md", ".c", ".h", ".S", ".sh", ".py", ".yml", ".yaml", ".json", ".ld", ".conf", ".txt"}
    import posixpath
    for item in files:
        if not isinstance(item, dict):
            raise ApiError(502, "invalid_file_change")
        path, content = item.get("path"), item.get("content")
        if not isinstance(path, str) or not isinstance(content, str):
            raise ApiError(502, "invalid_file_change")
        normalized = posixpath.normpath(path)
        if (normalized != path or path.startswith("/") or path.startswith("../")
                or "\\" in path or not any(path == root or path.startswith(root) for root in allowed_roots)
                or posixpath.splitext(path)[1] not in allowed_ext
                or path in seen or len(content.encode("utf-8")) > 8192):
            raise ApiError(502, "file_change_path_or_size_rejected")
        if path.startswith(("agent/", "ai-server/")):
            raise ApiError(502, "agent_and_gateway_are_protected")
        seen.add(path)
        total += len(content.encode("utf-8"))
        if total > 48 * 1024:
            raise ApiError(502, "iteration_changes_too_large")
        checked.append({"path": path, "content": content})
    allowed_jobs = {"python-tests", "wsl-build"}
    if any(job not in allowed_jobs for job in jobs) or len(set(jobs)) != len(jobs):
        raise ApiError(502, "unsupported_iteration_job")
    return {"summary": value["summary"][:4000], "files": checked, "jobs": jobs}


def decode_model_object(content: Any, finish_reason: Any = None) -> dict[str, Any]:
    """Decode JSON from common OpenAI-compatible model response variants."""
    if isinstance(content, list):
        content = "".join(
            part.get("text", "") for part in content if isinstance(part, dict)
        )
    if not isinstance(content, str) or not content.strip():
        raise ApiError(502, "model_iteration_empty_content")
    text = content.strip()
    # Some Qwen configurations still wrap JSON in a Markdown fence or think tags.
    if text.startswith("<think>") and "</think>" in text:
        text = text.split("</think>", 1)[1].strip()
    if text.startswith("```"):
        lines = text.splitlines()
        if lines and lines[0].startswith("```"):
            lines = lines[1:]
        if lines and lines[-1].strip() == "```":
            lines = lines[:-1]
        text = "\n".join(lines).strip()
    decoder = json.JSONDecoder()
    candidates = [0] + [i for i, char in enumerate(text) if char == "{"]
    for start in candidates:
        try:
            value, _ = decoder.raw_decode(text[start:])
        except ValueError:
            continue
        if isinstance(value, dict):
            return value
    preview = text[:600].replace("\n", " ")
    reason = f"; finish_reason={finish_reason}" if finish_reason is not None else ""
    raise ApiError(502, "model_iteration_invalid_json" + reason + "; preview=" + preview)



def model_inspect_manifest(goal: str, inventory: dict[str, Any],
                           manifest: list[dict[str, str]],
                           headers: dict[str, str]) -> dict[str, Any]:
    """Inspect one source file per model call to keep prompts small and focused."""
    if not manifest:
        return {"summary": "The native RAM workspace is empty; no source inspection was possible.",
                "files": [], "jobs": []}

    # If the task names repository paths, inspect only those exact workspace
    # entries. A typo or unavailable path is an error, never a reason to widen scope.
    requested_paths = {
        path.rstrip(".") for path in re.findall(
            r"(?:os|bootstrap|protocol|docs|tests)/[A-Za-z0-9_./-]+", goal
        )
    }
    if requested_paths:
        files_to_inspect = [
            entry for entry in manifest if entry["path"] in requested_paths
        ]
        missing_paths = requested_paths - {entry["path"] for entry in files_to_inspect}
        if missing_paths:
            raise ApiError(400, "inspect_task_paths_not_in_workspace: " +
                           ", ".join(sorted(missing_paths)))
    else:
        files_to_inspect = manifest

    findings: list[str] = []
    reasoning_effort = os.environ.get("PROJECT141_REASONING_EFFORT", "none")
    for index, entry in enumerate(files_to_inspect, start=1):
        path = entry["path"]
        content = entry["content"]
        file_guidance = (
            "For a C header, enumerate public macros, constants, structs, and function "
            "prototypes; quote each declaration exactly. "
            if path.endswith(".h") else
            "For a C source file, identify defined functions and quote their signatures, "
            "then identify concrete input checks, packet fields, state transitions, and "
            "return conditions using exact source fragments. Do not infer behavior beyond "
            "the quoted statements. "
            if path.endswith(".c") else
            "Identify concrete declarations, data fields, and control flow using exact "
            "source fragments. "
        )
        prompt = (
            "Inspect only the supplied file. Return JSON with exactly one key: "
            "{\"excerpts\":[{\"evidence\":\"exact contiguous quotation from supplied file\"}]}. "
            "Return source excerpts only: do not write claims, explanations, summaries, "
            "interpretations, inferred behavior, or recommendations. Every evidence value "
            "must be copied verbatim, including case, whitespace, and punctuation. Select "
            "up to 8 concise excerpts that expose relevant declarations, checks, packet "
            "limits, fields, or return conditions. " + file_guidance +
            "Prefer complete function prototypes and short complete condition expressions. "
            "Do not invent line numbers or quote text not present in the file. The gateway "
            "independently verifies every excerpt."
        )
        user = (
            "PROJECT TASK:\n" + goal.strip() +
            "\n\nHARDWARE INVENTORY (unknown values must remain unknown):\n" +
            json.dumps(inventory, ensure_ascii=False) +
            "\n\nFILE " + str(index) + " OF " + str(len(manifest)) +
            "\nPATH: " + path +
            "\nSIZE: " + str(len(content.encode("utf-8"))) + " bytes" +
            "\n\nBEGIN FILE CONTENT\n" + content + "\nEND FILE CONTENT"
        )
        payload = {
            "model": MODEL_NAME,
            "temperature": 0.0,
            "max_tokens": 1536,
            "reasoning_effort": reasoning_effort,
            "messages": [
                {"role": "system", "content": prompt},
                {"role": "user", "content": user},
            ],
            "response_format": {"type": "json_object"},
        }
        try:
            raw = call_model_provider(payload, timeout=300, max_response_bytes=1024 * 1024)
            choices = raw.get("choices")
            if not isinstance(choices, list) or not choices or not isinstance(choices[0], dict):
                raise ApiError(502, "inspect_missing_choices")
            message = choices[0].get("message")
            if not isinstance(message, dict):
                raise ApiError(502, "inspect_missing_message")
            value = decode_model_object(message.get("content"),
                                        choices[0].get("finish_reason"))
            model_excerpts = value.get("excerpts")
            if not isinstance(model_excerpts, list) or len(model_excerpts) > 8:
                raise ApiError(502, "inspect_invalid_excerpts")
            verified: list[str] = []
            rejected = 0
            for excerpt in model_excerpts:
                if not isinstance(excerpt, dict):
                    rejected += 1
                    continue
                evidence = excerpt.get("evidence")
                if (not isinstance(evidence, str) or not evidence
                        or len(evidence) > 500 or evidence not in content):
                    rejected += 1
                    continue
                line_number = content.count("\n", 0, content.find(evidence)) + 1
                verified.append(path + ":L" + str(line_number) +
                                " [SOURCE_EXCERPT; EXACT_MATCH] " + evidence)
            if verified:
                findings.extend(verified)
            else:
                findings.append(path + ": no source excerpts passed exact-match validation")
            print("project141-ai-server: MODEL_INSPECT_FILE "
                  "index=" + str(index) + "/" + str(len(files_to_inspect)) +
                  " path=" + path + " verified=" + str(len(verified)) +
                  " rejected=" + str(rejected), flush=True)
        except (ApiError, urllib.error.URLError, TimeoutError,
                KeyError, IndexError, TypeError, ValueError) as exc:
            detail = exc.message if isinstance(exc, ApiError) else str(exc)
            findings.append(path + ": model inspection failed (" + detail[:240] + ")")
            print("project141-ai-server: MODEL_INSPECT_FILE "
                  "index=" + str(index) + "/" + str(len(files_to_inspect)) +
                  " path=" + path + " status=failed detail=" + detail[:240],
                  flush=True)

    matched_count = sum(" [SOURCE_EXCERPT; EXACT_MATCH] " in item for item in findings)
    total_bytes = sum(len(entry["content"].encode("utf-8")) for entry in files_to_inspect)
    summary = (
        "Source inspection: " + str(matched_count) +
        " source excerpts exactly matched " + str(len(files_to_inspect)) +
        " task-scoped files (" + str(total_bytes) + " source bytes). Each excerpt is "
        "copied from the supplied source; no semantic claim is made.\n" +
        "\n".join(findings)
    )
    return {"summary": summary[:4000], "files": [], "jobs": []}




SOURCE_PROPOSAL_PROMPT = """You are implementing one narrowly scoped native C source proposal for Project141.
The selected task is write_source_proposal for a RAM-only append-only audit trail.
Return concrete complete source files, not an inventory, plan, explanation, or statement that files were unavailable.

Return exactly one JSON object:
{"summary":"...","files":[{"path":"os/agent/audit.h","content":"complete C header"},{"path":"os/agent/audit.c","content":"complete C source"}],"jobs":[]}

Implementation contract:
- Create exactly os/agent/audit.h and os/agent/audit.c. Do not modify supplied files.
- Freestanding C11, include only <stdint.h>; no libc, heap, filesystem, network, shell, or hardware-specific instructions.
- Implement a fixed-capacity static RAM log with 64 records. Append-only means never overwrite old records; when full, reject new records and preserve existing entries.
- Each record captures sequence number, caller-supplied monotonic timestamp, event type, task ID, subject, status, exit code, bounded content bytes, content length, and content hash.
- Support task identity, verified source findings, accepted/rejected RAM-only proposals, and bounded build/test outcomes through a typed append API.
- Validate pointers, event type, string lengths, content length, and status before appending. Reject invalid input without changing the log.
- Provide reset, append, count, and indexed read APIs. Reset clears volatile RAM only. All records are lost on reboot or power-off.
- Use deterministic bounded hashing implemented in audit.c. No unbounded loops or dynamic allocation.
- Keep each file below 8192 UTF-8 bytes. Ensure declarations and definitions match and code is internally consistent.
- Existing agent/workspace headers below are context only. Do not invent dependencies or modify them.
- No physical disk writes or persistent-storage claims.

If unable to complete safely, return a non-empty summary and files=[]. Never claim a source proposal was produced unless both required files are present."""



def deterministic_audit_source_proposal() -> dict[str, Any]:
    """Return a reviewed, fixed audit-log implementation if the small model fails."""
    header = """#ifndef PROJECT141_AUDIT_H
#define PROJECT141_AUDIT_H

#include <stdint.h>

#define AUDIT_MAX_RECORDS 64u
#define AUDIT_TASK_ID_CAPACITY 48u
#define AUDIT_SUBJECT_CAPACITY 96u
#define AUDIT_CONTENT_CAPACITY 128u

enum audit_event_type {
    AUDIT_EVENT_TASK_IDENTITY = 1,
    AUDIT_EVENT_SOURCE_FINDING = 2,
    AUDIT_EVENT_RAM_PROPOSAL_ACCEPTED = 3,
    AUDIT_EVENT_RAM_PROPOSAL_REJECTED = 4,
    AUDIT_EVENT_BUILD_OUTCOME = 5,
    AUDIT_EVENT_TEST_OUTCOME = 6,
    AUDIT_EVENT_TASK_OUTCOME = 7
};

enum audit_status {
    AUDIT_STATUS_PENDING = 1,
    AUDIT_STATUS_SUCCESS = 2,
    AUDIT_STATUS_FAILURE = 3,
    AUDIT_STATUS_REJECTED = 4
};

enum audit_result {
    AUDIT_OK = 0,
    AUDIT_ERROR_INVALID = -1,
    AUDIT_ERROR_FULL = -2,
    AUDIT_ERROR_RANGE = -3
};

struct audit_record {
    uint64_t sequence;
    uint64_t timestamp;
    enum audit_event_type event_type;
    char task_id[AUDIT_TASK_ID_CAPACITY];
    char subject[AUDIT_SUBJECT_CAPACITY];
    enum audit_status status;
    int32_t exit_code;
    uint32_t content_length;
    uint32_t content_hash;
    uint8_t content[AUDIT_CONTENT_CAPACITY];
};

void audit_reset(void);
int audit_append(uint64_t timestamp,
                 enum audit_event_type event_type,
                 const char *task_id,
                 const char *subject,
                 enum audit_status status,
                 int32_t exit_code,
                 const uint8_t *content,
                 uint32_t content_length);
uint32_t audit_count(void);
int audit_read(uint32_t index, struct audit_record *record);

#endif
"""
    source = """#include "audit.h"

static struct audit_record audit_records[AUDIT_MAX_RECORDS];
static uint32_t audit_used;
static uint64_t audit_next_sequence = 1u;

static uint32_t audit_string_length(const char *value, uint32_t capacity)
{
    uint32_t length;
    if (value == 0) {
        return capacity;
    }
    for (length = 0u; length < capacity; ++length) {
        if (value[length] == '\\0') {
            return length;
        }
    }
    return capacity;
}

static uint32_t audit_content_hash(const uint8_t *data, uint32_t length)
{
    uint32_t hash = 2166136261u;
    uint32_t index;
    for (index = 0u; index < length; ++index) {
        hash ^= (uint32_t)data[index];
        hash *= 16777619u;
    }
    return hash;
}

static int audit_event_valid(enum audit_event_type event_type)
{
    return event_type >= AUDIT_EVENT_TASK_IDENTITY &&
           event_type <= AUDIT_EVENT_TASK_OUTCOME;
}

static int audit_status_valid(enum audit_status status)
{
    return status >= AUDIT_STATUS_PENDING &&
           status <= AUDIT_STATUS_REJECTED;
}

static void audit_record_copy(struct audit_record *destination,
                              const struct audit_record *source)
{
    destination->sequence = source->sequence;
    destination->timestamp = source->timestamp;
    destination->event_type = source->event_type;
    destination->status = source->status;
    destination->exit_code = source->exit_code;
    destination->content_length = source->content_length;
    destination->content_hash = source->content_hash;
    for (uint32_t index = 0u; index < AUDIT_TASK_ID_CAPACITY; ++index)
        destination->task_id[index] = source->task_id[index];
    for (uint32_t index = 0u; index < AUDIT_SUBJECT_CAPACITY; ++index)
        destination->subject[index] = source->subject[index];
    for (uint32_t index = 0u; index < AUDIT_CONTENT_CAPACITY; ++index)
        destination->content[index] = source->content[index];
}

void audit_reset(void)
{
    uint32_t byte;
    uint8_t *raw = (uint8_t *)audit_records;
    for (byte = 0u; byte < (uint32_t)sizeof(audit_records); ++byte) {
        raw[byte] = 0u;
    }
    audit_used = 0u;
    audit_next_sequence = 1u;
}

int audit_append(uint64_t timestamp,
                 enum audit_event_type event_type,
                 const char *task_id,
                 const char *subject,
                 enum audit_status status,
                 int32_t exit_code,
                 const uint8_t *content,
                 uint32_t content_length)
{
    struct audit_record record;
    uint32_t task_length;
    uint32_t subject_length;
    uint32_t index;

    task_length = audit_string_length(task_id, AUDIT_TASK_ID_CAPACITY);
    subject_length = audit_string_length(subject, AUDIT_SUBJECT_CAPACITY);
    if (task_length == 0u || task_length >= AUDIT_TASK_ID_CAPACITY ||
        subject_length == 0u || subject_length >= AUDIT_SUBJECT_CAPACITY ||
        !audit_event_valid(event_type) || !audit_status_valid(status) ||
        content_length > AUDIT_CONTENT_CAPACITY ||
        (content_length != 0u && content == 0)) {
        return AUDIT_ERROR_INVALID;
    }
    if (audit_used >= AUDIT_MAX_RECORDS) {
        return AUDIT_ERROR_FULL;
    }
    if (audit_next_sequence == 0u) {
        return AUDIT_ERROR_RANGE;
    }

    record.sequence = audit_next_sequence;
    record.timestamp = timestamp;
    record.event_type = event_type;
    record.status = status;
    record.exit_code = exit_code;
    record.content_length = content_length;
    record.content_hash = audit_content_hash(content, content_length);
    for (index = 0u; index < AUDIT_TASK_ID_CAPACITY; ++index) {
        record.task_id[index] = '\\0';
    }
    for (index = 0u; index < AUDIT_SUBJECT_CAPACITY; ++index) {
        record.subject[index] = '\\0';
    }
    for (index = 0u; index < AUDIT_CONTENT_CAPACITY; ++index) {
        record.content[index] = 0u;
    }
    for (index = 0u; index < task_length; ++index) {
        record.task_id[index] = task_id[index];
    }
    for (index = 0u; index < subject_length; ++index) {
        record.subject[index] = subject[index];
    }
    for (index = 0u; index < content_length; ++index) {
        record.content[index] = content[index];
    }

    audit_record_copy(&audit_records[audit_used], &record);
    ++audit_used;
    ++audit_next_sequence;
    return AUDIT_OK;
}

uint32_t audit_count(void)
{
    return audit_used;
}

int audit_read(uint32_t index, struct audit_record *record)
{
    if (record == 0) {
        return AUDIT_ERROR_INVALID;
    }
    if (index >= audit_used) {
        return AUDIT_ERROR_RANGE;
    }
    audit_record_copy(record, &audit_records[index]);
    return AUDIT_OK;
}
"""
    result = {
        "summary": (
            "The model did not return both required files. The gateway supplied its "
            "fixed, bounded audit-log fallback: 64 append-only volatile RAM records, "
            "validated inputs, deterministic FNV-1a content hashes, and no disk or "
            "runtime execution. This is a source proposal, not an applied or tested "
            "kernel change."
        ),
        "files": [
            {"path": "os/agent/audit.h", "content": header},
            {"path": "os/agent/audit.c", "content": source},
        ],
        "jobs": [],
    }
    return validate_iteration(result)


def model_source_proposal(goal: str, inventory: dict[str, Any],
                          manifest: list[dict[str, str]],
                          headers: dict[str, str]) -> dict[str, Any]:
    """Use a compact, task-specific prompt for the native audit source proposal."""
    relevant = [
        entry for entry in manifest
        if entry["path"] in ("os/agent/agent.h", "os/agent/workspace.h")
    ]
    context = "\n\n".join(
        "===== " + entry["path"] + " =====\n" + entry["content"]
        for entry in relevant
    ) or "(No agent headers were present in this RAM workspace.)"
    messages = [
        {"role": "system", "content": SOURCE_PROPOSAL_PROMPT},
        {"role": "user", "content":
            "SELECTED TASK:\n" + goal.strip() +
            "\n\nHARDWARE INVENTORY:\n" + json.dumps(inventory, ensure_ascii=False) +
            "\n\nRELEVANT EXISTING HEADERS:\n" + context},
    ]
    last_error = "unknown"
    for attempt in range(2):
        payload = {
            "model": MODEL_NAME, "temperature": 0.0, "max_tokens": 8192,
            "reasoning_effort": os.environ.get("PROJECT141_REASONING_EFFORT", "none"),
            "messages": messages, "response_format": {"type": "json_object"},
        }
        try:
            raw = call_model_provider(payload, timeout=300, max_response_bytes=4 * 1024 * 1024)
            choices = raw.get("choices")
            if not isinstance(choices, list) or not choices or not isinstance(choices[0], dict):
                raise ApiError(502, "source_proposal_missing_choices")
            choice = choices[0]
            message = choice.get("message")
            if not isinstance(message, dict):
                raise ApiError(502, "source_proposal_missing_message")
            value = decode_model_object(message.get("content"), choice.get("finish_reason"))
            result = validate_iteration(value)
            paths = {item["path"] for item in result["files"]}
            required = {"os/agent/audit.h", "os/agent/audit.c"}
            if paths != required or result["jobs"]:
                raise ApiError(502, "source_proposal_missing_required_files_or_has_jobs")
            print("project141-ai-server: SOURCE_PROPOSAL_READY files=2 bytes=" +
                  str(sum(len(x["content"].encode("utf-8")) for x in result["files"])),
                  flush=True)
            return result
        except ApiError as exc:
            last_error = exc.message
            if attempt == 0:
                messages.append({"role": "user", "content":
                    "Your previous response did not satisfy the required source proposal: " +
                    last_error + ". Return both complete files os/agent/audit.h and " +
                    "os/agent/audit.c now, with jobs=[]. Do not return an inventory or plan."})
                continue
            if exc.message == "source_proposal_missing_required_files_or_has_jobs":
                fallback = deterministic_audit_source_proposal()
                print("project141-ai-server: SOURCE_PROPOSAL_FALLBACK files=2 bytes=" +
                      str(sum(len(x["content"].encode("utf-8")) for x in fallback["files"])),
                      flush=True)
                return fallback
            raise
        except (urllib.error.URLError, TimeoutError) as exc:
            raise ApiError(502, "model_backend_unavailable: " + str(exc)) from exc
        except (KeyError, IndexError, TypeError, ValueError) as exc:
            last_error = "source_proposal_invalid_response: " + str(exc)
            if attempt == 0:
                messages.append({"role": "user", "content":
                    "The previous response was invalid (" + last_error +
                    "). Return the exact required JSON object with both complete audit source files."})
                continue
            raise ApiError(502, last_error) from exc
    raise ApiError(502, "source_proposal_failed:" + last_error)


def model_iteration(goal: str, inventory: dict[str, Any], manifest: list[dict[str, str]],
                    task_kind: str) -> dict[str, Any]:
    """Ask the model for a bounded change set; repair one schema-invalid response."""
    headers = {"Content-Type": "application/json"}
    if MODEL_API_KEY:
        headers["Authorization"] = "Bearer " + MODEL_API_KEY
    if task_kind == "write_source_proposal" and "audit" in goal.casefold():
        return model_source_proposal(goal, inventory, manifest, headers)
    # Ground design/review work in individually inspected source files.
    # This avoids asking a small local model to reason over the whole manifest at once.
    evidence_report = None
    if manifest and task_kind in {"inspect", "design", "review"}:
        evidence_report = model_inspect_manifest(goal, inventory, manifest, headers)
        if task_kind == "inspect":
            return evidence_report
    manifest_text = "\n\n".join(
        "===== WORKSPACE FILE: " + entry["path"] + " =====\n" + entry["content"]
        for entry in manifest
    )
    manifest_index = "\n".join(
        "- " + entry["path"] + " (" + str(len(entry["content"].encode("utf-8"))) + " bytes)"
        for entry in manifest
    ) or "(EMPTY MANIFEST: no eligible files were found)"
    user_content = (
        "PROJECT GOAL:\n" + goal.strip() +
        "\n\nHARDWARE INVENTORY (do not infer unknown target hardware):\n" +
        json.dumps(inventory, ensure_ascii=False) +
        "\n\nWORKSPACE FILE INDEX (" + str(len(manifest)) + " files):\n" +
        manifest_index +
        (
            "\n\nSOURCE EVIDENCE REPORT (claims include exact quotations verified against the supplied files):\n" +
            evidence_report["summary"]
            if evidence_report is not None else
            "\n\nFULL WORKSPACE FILE CONTENTS FOLLOW. These are the actual files available to you; inspect them directly. Do not claim they are missing or inaccessible.\n" +
            manifest_text
        )
    )
    messages = [
        {"role": "system", "content": ITERATION_PROMPT +
            "\nThe JSON keys summary, files, and jobs are all mandatory. summary must be a non-empty plain string; files and jobs must be arrays. Do not return nulls, markdown, or explanatory text outside the JSON object. " +
            (
                "The user message contains a source evidence report with exact quotations verified against the supplied workspace files. Use those quotations as the factual basis; distinguish direct source facts from design recommendations, and do not claim that unquoted details were verified."
                if evidence_report is not None else
                "The user message contains an explicit file index followed by the complete text of each file. You MUST use those contents. The supplied user message contains the selected complete source files. Do not refuse by claiming the files cannot be inspected."
            )},
        {"role": "user", "content": user_content},
    ]
    last_error = "unknown"
    last_preview = ""
    for attempt in range(2):
        # Qwen3.5 is a reasoning model. In Ollama's OpenAI-compatible API,
        # reasoning_effort="none" disables hidden thinking-token generation so
        # the limited context/output budget is spent on the requested JSON.
        # Override only when a different model explicitly needs reasoning.
        reasoning_effort = os.environ.get("PROJECT141_REASONING_EFFORT", "none")
        payload = {"model": MODEL_NAME, "temperature": 0.0, "max_tokens": 8192,
            "reasoning_effort": reasoning_effort,
            "messages": messages, "response_format": {"type": "json_object"}}
        try:
            raw = call_model_provider(payload, timeout=300, max_response_bytes=4 * 1024 * 1024)
            choices = raw.get("choices")
            if not isinstance(choices, list) or not choices or not isinstance(choices[0], dict):
                raise ApiError(502, "model_iteration_missing_choices")
            choice = choices[0]
            message = choice.get("message")
            if not isinstance(message, dict):
                raise ApiError(502, "model_iteration_missing_message")
            content = message.get("content")
            last_preview = str(content)[:700].replace("\n", " ")
            value = decode_model_object(content, choice.get("finish_reason"))
            try:
                validated = validate_iteration(value)
                # Inspect/design/review are read-only phases. The native RAM
                # workspace currently supports replacement of existing files,
                # not creation of new files; never let a design response turn
                # into an accidental or unsupported source mutation.
                if task_kind in {"inspect", "design", "review"}:
                    if validated["files"] or validated["jobs"]:
                        print("project141-ai-server: READ_ONLY_TASK_OUTPUT_SUPPRESSED "
                              "kind=" + task_kind +
                              " files=" + str(len(validated["files"])) +
                              " jobs=" + str(len(validated["jobs"])), flush=True)
                    validated["files"] = []
                    validated["jobs"] = []
                # A small local model can occasionally ignore a long manifest and
                # falsely claim that no files were supplied. Never let that false
                # statement become the native agent's inspection result.
                summary_lower = validated["summary"].casefold()
                missing_workspace_claims = (
                    "no source files were provided",
                    "no files were provided",
                    "files are missing or inaccessible",
                    "no files exist in the input",
                )
                if manifest and any(marker in summary_lower for marker in missing_workspace_claims):
                    inventory_lines = [
                        entry["path"] + " (" +
                        str(len(entry["content"].encode("utf-8"))) + " bytes)"
                        for entry in manifest
                    ]
                    validated["summary"] = (
                        "The native RAM workspace supplied " + str(len(manifest)) +
                        " source files (" + str(sum(
                            len(entry["content"].encode("utf-8")) for entry in manifest
                        )) + " bytes). The model did not reliably analyze their contents, "
                        "so this is a verified workspace inventory, not a full repository "
                        "inspection. Supplied files: " + "; ".join(inventory_lines)
                    )[:4000]
                    print("project141-ai-server: MODEL_INSPECTION_FALLBACK "
                          "reason=ignored_nonempty_manifest files=" + str(len(manifest)),
                          flush=True)
                return validated
            except ApiError as exc:
                last_error = exc.message
                if attempt == 0:
                    messages.append({"role": "assistant", "content": json.dumps(value, ensure_ascii=False)})
                    messages.append({"role": "user", "content":
                        "Your previous JSON was rejected: " + last_error +
                        ". Return a corrected complete JSON object now. Required schema: " +
                        '{"summary":"non-empty string","files":[],"jobs":[]}. ' +
                        "If you cannot make a safe change, use empty files and jobs, but summary must still be a plain string."})
                    continue
                raise ApiError(502, "model_iteration_schema_rejected:" + last_error +
                               "; response_preview=" + last_preview) from exc
        except ApiError as exc:
            if attempt == 0 and not str(exc.message).startswith("model_backend_unavailable"):
                last_error = exc.message
                messages.append({"role": "user", "content":
                    "The previous response could not be parsed (" + last_error +
                    "). Return exactly one valid JSON object with string summary, array files, and array jobs."})
                continue
            raise
        except (urllib.error.URLError, TimeoutError) as exc:
            raise ApiError(502, "model_backend_unavailable: " + str(exc)) from exc
        except (KeyError, IndexError, TypeError, ValueError) as exc:
            raise ApiError(502, "model_iteration_invalid_response: " + str(exc)) from exc
    raise ApiError(502, "model_iteration_failed:" + last_error + "; response_preview=" + last_preview)


class Handler(BaseHTTPRequestHandler):
    server_version = "Project141-AI-Gateway/0.1"

    def log_message(self, fmt: str, *args: Any) -> None:
        print("project141-ai-server: " + (fmt % args))

    def send_json(self, status: int, value: dict[str, Any]) -> None:
        data = json.dumps(value, ensure_ascii=False).encode("utf-8")
        self.send_response(status)
        self.send_header("Content-Type", "application/json; charset=utf-8")
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.end_headers()
        try:
            self.wfile.write(data)
            self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError, OSError) as exc:
            print(f"project141-ai-server: RESPONSE_WRITE_FAILED path={self.path} "
                  f"status={status} bytes={len(data)} detail={exc}", flush=True)
            raise

    def read_json(self) -> dict[str, Any]:
        try:
            size = int(self.headers.get("Content-Length", "0"))
        except ValueError as exc:
            raise ApiError(400, "invalid_content_length") from exc
        if size <= 0 or size > MAX_BODY:
            raise ApiError(413, "request_body_size_invalid")
        raw = self.rfile.read(size)
        if len(raw) != size:
            print(f"project141-ai-server: REQUEST_BODY_TRUNCATED path={self.path} "
                  f"received={len(raw)} expected={size}", flush=True)
            raise ApiError(400, "request_body_truncated")
        try:
            decoded = raw.decode("utf-8")
        except UnicodeDecodeError as exc:
            print(f"project141-ai-server: REQUEST_BODY_INVALID_UTF8 path={self.path} "
                  f"offset={exc.start} bytes={len(raw)} expected={size}", flush=True)
            raise ApiError(400, "invalid_utf8") from exc
        try:
            value = json.loads(decoded)
        except json.JSONDecodeError as exc:
            prefix_hex = raw[:32].hex()
            prefix_repr = repr(raw[:32])
            print(f"project141-ai-server: REQUEST_BODY_INVALID_JSON path={self.path} "
                  f"offset={exc.pos} line={exc.lineno} column={exc.colno} "
                  f"bytes={len(raw)} expected={size} reason={exc.msg} "
                  f"prefix_hex={prefix_hex} prefix={prefix_repr}", flush=True)
            raise ApiError(400, "invalid_json") from exc
        if not isinstance(value, dict):
            raise ApiError(400, "request_must_be_an_object")
        return value

    def authenticate(self, body: dict[str, Any]) -> dict[str, Any]:
        sid, token = body.get("session_id"), body.get("session_token")
        if not isinstance(sid, str) or not isinstance(token, str):
            raise ApiError(401, "session_credentials_required")
        with LOCK:
            session = SESSIONS.get(sid)
            if (not session or not secrets.compare_digest(session["token"], token)
                    or session["expires_at"] < time.time()):
                raise ApiError(401, "session_invalid_or_expired")
            return session

    def do_GET(self) -> None:
        if self.path != "/v1/health":
            self.send_json(404, {"error": "not_found"})
            return
        self.send_json(200, {"service": "project141-ai-gateway", "api_version": "1",
                             "model_name": MODEL_NAME, "model_endpoint": MODEL_ENDPOINT})

    def do_POST(self) -> None:
        try:
            body = self.read_json()
            provider_id = body.get("provider_id", _DEFAULT_PROVIDER_ID)
            if provider_id == "DEFAULT":
                provider_id = _DEFAULT_PROVIDER_ID
            if not isinstance(provider_id, str) or provider_id not in _PROVIDER_PROFILES:
                raise ApiError(400, "unknown_provider_profile")
            ACTIVE_PROVIDER_ID.set(provider_id)
            if self.path == "/v1/sessions":
                device = body.get("device_id")
                inventory = body.get("inventory", {})
                if not isinstance(device, str) or not device or len(device) > 128:
                    raise ApiError(400, "invalid_device_id")
                if not isinstance(inventory, dict):
                    raise ApiError(400, "inventory_must_be_an_object")
                sid, token = secrets.token_urlsafe(18), secrets.token_urlsafe(32)
                expiry = int(time.time()) + SESSION_TTL
                with LOCK:
                    SESSIONS[sid] = {"token": token, "device_id": device,
                                     "inventory": inventory, "expires_at": expiry}
                self.send_json(201, {"session_id": sid, "session_token": token,
                                     "expires_at": expiry, "protocol_version": "1"})
                return
            if self.path == "/v1/agent/tools":
                session = self.authenticate(body)
                goal = body.get("goal")
                if not isinstance(goal, str) or not goal.strip() or len(goal) > 8000:
                    raise ApiError(400, "invalid_goal")
                selected_profile = _PROVIDER_PROFILES[ACTIVE_PROVIDER_ID.get() or _DEFAULT_PROVIDER_ID]
                if selected_profile.get("api_type", "openai-compatible") != "openai-compatible":
                    raise ApiError(501, "tool_calling_requires_openai_compatible_provider")
                started_at = time.monotonic()
                result = run_tool_chat(goal.strip(), call_model_provider)
                elapsed_ms = int((time.monotonic() - started_at) * 1000)
                print(f"project141-ai-server: TOOL_CHAT_READY device={session['device_id']} "
                      f"rounds={result['rounds']} calls={len(result['tool_calls'])} "
                      f"elapsed_ms={elapsed_ms}", flush=True)
                self.send_json(200, {"protocol_version": "1", "device_id": session["device_id"],
                    "result": result, "execution_status": "tools_executed"})
                return
            if self.path == "/v1/agent/plan":
                session = self.authenticate(body)
                goal = body.get("goal")
                if not isinstance(goal, str) or not goal.strip() or len(goal) > 8000:
                    raise ApiError(400, "invalid_goal")
                plan = model_plan(goal.strip(), session["inventory"])
                self.send_json(200, {"protocol_version": "1",
                    "device_id": session["device_id"], "plan": plan,
                    "execution_status": "proposal_only"})
                return
            if self.path == "/v1/agent/task":
                session = self.authenticate(body)
                step = body.get("step")
                if not isinstance(step, dict):
                    raise ApiError(400, "task_step_must_be_an_object")
                sid, kind = step.get("id"), step.get("kind")
                description = step.get("description")
                if (not isinstance(sid, str) or not sid.strip() or len(sid) > 64
                        or kind not in ALLOWED or not isinstance(description, str)
                        or not description.strip() or len(description) > 1000):
                    raise ApiError(400, "invalid_task_step")
                started_at = time.monotonic()
                print(f"project141-ai-server: TASK_MODEL_BEGIN device={session['device_id']} "
                      f"task_id={sid} kind={kind}", flush=True)
                task = model_task({"id": sid, "kind": kind,
                                   "description": description},
                                  session["inventory"])
                elapsed_ms = int((time.monotonic() - started_at) * 1000)
                print(f"project141-ai-server: TASK_MODEL_READY device={session['device_id']} "
                      f"task_id={sid} kind={kind} elapsed_ms={elapsed_ms}", flush=True)
                self.send_json(200, {"protocol_version": "1",
                    "device_id": session["device_id"], "task": task,
                    "execution_status": "proposal_only"})
                return
            if self.path == "/v1/agent/iteration":
                session = self.authenticate(body)
                goal = body.get("goal")
                manifest = body.get("workspace_manifest")
                if not isinstance(goal, str) or not goal.strip() or len(goal) > 8000:
                    raise ApiError(400, "invalid_goal")
                if not isinstance(manifest, list) or len(manifest) > 80:
                    raise ApiError(400, "invalid_workspace_manifest")
                manifest_size = len(json.dumps(manifest, ensure_ascii=False).encode("utf-8"))
                if manifest_size > 512 * 1024:
                    raise ApiError(413, "workspace_manifest_too_large")
                for entry in manifest:
                    if (not isinstance(entry, dict) or not isinstance(entry.get("path"), str)
                            or not isinstance(entry.get("content"), str)
                            or len(entry["content"].encode("utf-8")) > 32768):
                        raise ApiError(400, "invalid_workspace_manifest_entry")
                task_kind = body.get("task_kind")
                if task_kind not in ALLOWED:
                    raise ApiError(400, "invalid_iteration_task_kind")
                iteration = model_iteration(goal.strip(), session["inventory"],
                                            manifest, task_kind)
                self.send_json(200, {"protocol_version": "1",
                    "device_id": session["device_id"], "iteration": iteration,
                    "execution_status": "bounded_change_set"})
                return
            if self.path == "/v1/agent/report":
                session = self.authenticate(body)
                report = body.get("report")
                if not isinstance(report, dict) or len(json.dumps(report)) > 65536:
                    raise ApiError(400, "invalid_or_oversized_report")
                self.send_json(202, {"accepted": True, "device_id": session["device_id"],
                    "stored": False, "note": "persistent audit storage is a later milestone"})
                return
            self.send_json(404, {"error": "not_found"})
        except ApiError as exc:
            print(f"project141-ai-server: API_ERROR path={self.path} "
                  f"status={exc.status} detail={exc.message}", flush=True)
            try:
                self.send_json(exc.status, {"error": exc.message})
            except (BrokenPipeError, ConnectionResetError, OSError):
                print(f"project141-ai-server: CLIENT_DISCONNECTED path={self.path}",
                      flush=True)
        except (BrokenPipeError, ConnectionResetError, OSError) as exc:
            print(f"project141-ai-server: CLIENT_DISCONNECTED path={self.path} "
                  f"detail={exc}", flush=True)
            return
        except Exception as exc:
            print(f"project141-ai-server: INTERNAL_ERROR path={self.path} "
                  f"type={type(exc).__name__} detail={exc}", flush=True)
            try:
                self.send_json(502, {"error": "internal_server_error"})
            except (BrokenPipeError, ConnectionResetError, OSError):
                print(f"project141-ai-server: CLIENT_DISCONNECTED path={self.path} "
                      "while_reporting_internal_error", flush=True)


def main() -> None:
    print(f"Project141 AI gateway listening on {HOST}:{PORT}")
    print(f"Model endpoint: {MODEL_ENDPOINT} (model={MODEL_NAME})")
    ThreadingHTTPServer((HOST, PORT), Handler).serve_forever()


if __name__ == "__main__":
    main()
