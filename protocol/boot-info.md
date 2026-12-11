# Common boot information (draft)

Status: design contract; not yet implemented.

Both UEFI and BIOS loaders must pass equivalent information to the x86-64 kernel. The physical layout and C-compatible definition will be frozen in a later implementation commit.

## Header

- `magic`: fixed Project141 boot-info signature.
- `version`: structure version.
- `total_size`: total byte size, including optional extension records.
- `firmware_type`: `UEFI` or `BIOS`.

## Required descriptors

- Memory map: physical base, page count, type and attributes for each range.
- ACPI: RSDP physical address, or zero if unavailable.
- Framebuffer: physical base, width, height, pitch and pixel format, or absent.
- Boot device: firmware-specific identifier plus a stable bootstrap-generated fingerprint.
- Command line: bounded UTF-8 string.
- Modules: physical base, size, type and SHA-256 digest.

## Validation requirements

The kernel must validate alignment, integer overflow, physical range bounds, descriptor counts, string termination and module hashes before dereferencing any supplied address. Unknown optional extension records are skipped by size. Unknown major versions are rejected.
