# Vendored Mini-SWE-Agent

Project141 vendors the core agent loop, local command environment, LiteLLM
model adapter, tool-call parser, retry helpers, and serialization utilities
from **SWE-agent/mini-swe-agent**, upstream version **2.4.6**.

- Upstream source: https://github.com/SWE-agent/mini-swe-agent
- Upstream revision: `04d809ceab9df28f9adaed044884180159172930`
- License: MIT; the original license is preserved in this directory.
- Upstream implementation files are retained under `agent/vendor/minisweagent/`.
- Project141-specific bootstrap and runner code lives outside the vendored
  source in `agent/minisweagent_runner.py`.

This is a host-side coding agent. It is not the freestanding native kernel
agent under `os/agent/`.
