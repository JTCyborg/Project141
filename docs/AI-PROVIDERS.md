# Native AI provider support

This document describes the native Project141 runtime path. It is not a
claim that cloud providers are already usable from the kernel.

## Runtime boundary

The booted kernel must connect directly to provider endpoints. The Python
reference gateway and host-side helpers are not in the runtime path. API keys
must never be compiled into the kernel, checked into the repository, or
written to serial diagnostics.

Ollama on the user's LAN remains the first working provider. It uses plain
HTTP on a trusted local network and is not evidence that public HTTPS works.

## Provider catalogue

The first cloud providers to support are:

| Provider ID | API | Free access | Model discovery |
| --- | --- | --- | --- |
| GEMINI | Google Gemini generateContent | AI Studio free tier for eligible models; quota is per project/model | GET /v1beta/models |
| GROQ | OpenAI-compatible chat completions | GroqCloud free Developer plan; rate limits depend on account/model | GET /openai/v1/models |
| OPENROUTER | OpenAI-compatible chat completions | Models marked :free; catalogue changes over time | GET /api/v1/models, retain free model IDs |

Free means a provider's current no-cost tier or free model, not unlimited
service. The OS must display provider quota/rate-limit errors as returned,
must not silently switch to a paid model, and must not infer that every model
in a provider catalogue is free. OpenRouter free model IDs must be filtered
by the live catalogue rather than hard-coded.

Paid adapters can follow after the free providers: OpenAI and Anthropic.
Their provider IDs must not be shown as usable until the HTTPS and API adapter
paths pass live tests.

## Required native networking work

The current network code is a small bootstrap stack, not a general-purpose
TCP/IP implementation. It has DHCP, ARP, IPv4, UDP, DNS and a limited TCP
client. It does not yet provide a complete reliable TCP stream implementation
with retransmission, receive-window handling, robust out-of-order reassembly,
or a tested TLS transport. The IPv4 transmit path is limited to one
non-fragmented packet. TLS cannot safely be layered on top and called complete
until these prerequisites are addressed.

### Current TCP baseline

The native packet decoder now rejects TCP segments with non-zero reserved
header bits, while preserving the NS bit, and validates the TCP pseudo-header
checksum and declared data offset. Native regression tests cover a valid
segment, a valid options-length header, malformed reserved bits, undersized
and truncated headers, and payload corruption.

This is packet validation only. It does not add TCP connection reliability,
retransmission, receive-window accounting, duplicate suppression, or
out-of-order reassembly. Those remain explicit prerequisites for TLS.

### TLS implementation decision

Evaluate BearSSL as the first freestanding TLS implementation. It is written
in C and MIT-licensed. It implements TLS 1.0/1.1/1.2, not TLS 1.3. The initial
native profile should explicitly negotiate TLS 1.2 only, with modern cipher
suites, certificate-chain validation, hostname verification, SNI, and a
maintained CA trust bundle. No insecure "skip certificate verification"
fallback is permitted. If a provider requires TLS 1.3, it remains unavailable
until a TLS 1.3 implementation is integrated.

BearSSL is a candidate, not yet vendored or integrated. Before adoption:
- pin an upstream release and verify its source archive checksum;
- retain its MIT copyright and license notices;
- build only the required client and cryptographic modules with the
  freestanding kernel toolchain;
- provide a kernel entropy source suitable for ephemeral keys;
- provide a trustworthy clock or a documented authenticated-time bootstrap;
- implement bounded TLS record I/O over the native TCP stream;
- test malformed records, certificate failures, hostname mismatch, expired
  certificates, truncation, and connection interruption.

References:
- https://www.bearssl.org/
- https://www.bearssl.org/support.html
- https://github.com/julianpas/BearSSL

## Provider adapter contract

Each provider adapter must define:
- endpoint and TLS hostname;
- authentication header/query mechanism (secrets redacted from logs);
- model catalogue request and response parser;
- free/paid classification from provider metadata or an explicit provider
  guarantee, never from a guessed model name;
- chat request encoder and response decoder;
- bounded request/response sizes and timeouts;
- normalized error classes: authentication, quota/rate limit, unavailable
  model, TLS/certificate, network, malformed response.

The provider selection UI must show provider, model, access tier, and current
availability. It must not advertise a provider as ready until a live
connection, certificate verification, model discovery, and one bounded chat
request pass.

## Credential handling

Credentials are entered by the user at runtime. Do not store plaintext keys
in the kernel image, workspace, task results, audit records, or serial log.
Persistent storage of credentials is blocked until Project141 has an explicit
encrypted credential store and a user-controlled unlock mechanism. Until then,
credentials may exist only in volatile protected runtime memory and must be
cleared on reset/provider change where practical.

## Implementation order

1. Strengthen TCP into a bounded reliable stream transport and add tests.
2. Integrate and test TLS 1.2 with certificate and hostname validation.
3. Add a common native provider/credential interface.
4. Implement Gemini, Groq, and OpenRouter adapters and live model discovery.
5. Add provider/model/access-tier selection to the framebuffer UI.
6. Add OpenAI and Anthropic adapters.
7. Test each provider from QEMU; keep untested providers visibly unavailable.

No physical disk writes are needed for any of these steps.
