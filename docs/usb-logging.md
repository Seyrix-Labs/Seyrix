# USB diagnostic logging

Normal builds use `INFO`. `ERROR`, `WARN`, and `INFO` remain visible. USB
enumeration rejections produce one concise warning with the VID when known and
a readable reason. Structured `USB_ENUM_REJECT_*` records are DEBUG-level
serial diagnostics and do not expand the framebuffer output.

Build with `-LogLevel Debug` to include controller capability values, USB
topology details, HID setup steps, and bounded mouse diagnostic snapshots. Build
with `-LogLevel Trace` to also print every xHCI event type and each valid raw HID
keyboard or mouse report to serial. Trace can produce substantial output.

Phase 8B.5 inventory output remains visible at the default level, including USB
enumeration warnings, BOT/SCSI discovery results, VPD identity diagnostics,
candidate and identity results, and the final preflight status. To retain the
structured USB enumeration records in a dedicated diagnostic image, run
`.\scripts\New-UsbStoragePhysicalPreflightImage.ps1 -LogLevel Debug`; the
records are written to serial while the framebuffer keeps the concise warning.
