# Project141 tests

## Agent/server API tests

Run from the repository root with Python 3.10+:

    python3 -m unittest discover -s tests -p 'test_*.py'

These tests cover gateway health, temporary session creation, authenticated
model-plan flow (with a deterministic model stub), rejection of invalid session
tokens and rejection of unsupported operation kinds.

The tests do not require a running model server.

## BIOS/UEFI boot smoke tests

Install QEMU x86-64 and OVMF, then run:

    bash tests/run-qemu-smoke.sh

The smoke suite boots the current Limine-based kernel prototype under legacy
BIOS and UEFI and checks serial markers for the existing kernel bring-up
facilities. It does not yet test a native target agent or target-side networking.

## Test interpretation

Host API tests prove only the host-side protocol implementation. They do not
prove that the booted Project141 image can reach the AI server. That requires
the native bootstrap network and agent integration milestone. QEMU success
does not establish physical-PC compatibility.
