# Upstream source import

Project: https://github.com/ducks/llm-tui
License declared by upstream Cargo.toml: MIT
Imported files are verbatim upstream files from the main branch as inspected on 2026-12-10.

The provider and model screens are implemented in src/ui.rs. The application
state, navigation, provider registry and config logic live in upstream src/app.rs,
src/config.rs and src/provider/. Those modules depend on ratatui/crossterm and
the Rust standard library.

Project141 currently boots a freestanding C kernel and has no userspace runtime
or terminal device. The upstream Rust application cannot be linked into the
kernel as-is. The intended native port must preserve the upstream screen
structure, controls and provider/model management behavior; it must not replace
them with a newly designed settings screen.
