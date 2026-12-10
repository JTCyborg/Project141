# Project141 development agent

## Host-side autonomous development worker

`client.py` is the reference connectivity client: it enrolls a temporary
session, asks the model for a plan and reports receipt. It does not edit files.

`worker.py` is the first executable development loop. It:

1. Copies the supplied Project141 checkout into a new, separate workspace.
2. Sends a bounded text-file manifest to the authenticated gateway.
3. Receives complete file replacements and an allow-listed job list.
4. Applies only validated text files under `docs/`, `protocol/`,
   `bootstrap/`, `os/`, `tests/` or the root README.
5. Runs only `python-tests` and/or `wsl-build`.
6. Sends the build/test output back through the report API and asks the model
   for another iteration.

The worker never modifies the source checkout. It refuses to overwrite an
existing workspace. It does not access physical disks, install an OS, run
arbitrary shell commands, or modify its own code or the gateway.

Run from PowerShell in the Project141 repository, while the gateway is running:

    py -3 .\agent\worker.py --source C:\Temp\trdos\141 --workspace C:\Temp\trdos\141-agent-work --iterations 3

The workspace path must not already exist. Review its changes manually before
merging them into the source checkout. The worker's current build job uses
WSL2 and `make`; the test job uses Python unittest discovery.

## Current boundary

This is a host-side development worker, not yet the native agent embedded in
the boot ISO. The target hardware inventory remains unknown until the boot
environment implements real hardware discovery. The current report endpoint
acknowledges reports but does not persist them across gateway restarts.

## Native target requirements

- Native x86-64 bootstrap runtime independent of the OS being developed.
- Typed, allow-listed operations only; never expose an unrestricted remote shell.
- Strict schema validation, bounded input sizes and timeouts.
- Device enrollment and short-lived session credentials.
- TLS with certificate validation for production.
- Signed manifests and content-addressed artifact verification.
- Recovery-safe operation journal and redacted audit log.
- Disk writes require one-time authorization bound to exact device identity
  and installation-plan digest.

Fail closed on invalid signatures, expired authorization, mismatched device
identity, unsupported protocol versions or ambiguous storage selection.
Model output is untrusted input and never authority to perform an operation.

## Autonomous tool-calling coding agent

`autonomous.py` is the first actual host-side coding-agent runtime. It uses
an OpenAI Chat Completions-compatible provider with function/tool calling.
The model can inspect repository files, write complete files in an isolated
workspace, run fixed build/test jobs, inspect their output, and continue
repairing failures in subsequent model rounds.

Configure the provider once by copying the example profile:

    Copy-Item .\ai-server\provider.example.json .\ai-server\provider.json

Edit `ai-server/provider.json` with the API base URL and model identifier.
For a provider requiring a key, set the environment variable named by
`api_key_env` before launch. The profile format is shared with the gateway.

Run an autonomous coding task:

    py -3 .\agent\autonomous.py --source C:\Temp\trdos\141 --goal "Inspect the storage code, implement persistent agent checkpoints, build the kernel, fix compilation errors, and report the result."

Optional arguments:

    --workspace C:\Temp\trdos\141-agent-work
    --max-rounds 40
    --provider-config .\ai-server\provider.json

The workspace must be new and separate from the source checkout. The agent
preserves it after completion or a round-limit error. It never writes back to
the source checkout automatically.

Available model tools:
- `list_files`, `read_file`, `write_file`
- `run_job`: `python-tests`, `project141-build`, `cmake-build`,
  `qemu-smoke`

The model cannot supply shell commands. Agent/gateway code, Git metadata,
provider configuration and credential files are protected from model edits.
The runner rejects path traversal and symlinks. Jobs have fixed commands and
timeouts. This is a host-side development agent; it is not the native
freestanding kernel agent and it does not operate on physical disks.

The configured provider must support OpenAI-compatible Chat Completions
tool/function calling. A provider that only supports plain text completion
needs a separate adapter. This is not a full OpenHands distribution; it is a
small Project141 runtime implementing the inspect-edit-execute-feedback loop
without importing OpenHands' Python service stack into the kernel.
