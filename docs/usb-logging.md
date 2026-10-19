# USB diagnostic logging

Normal builds use `INFO`. `ERROR`, `WARN`, and `INFO` remain visible; detailed
controller and device diagnostics are disabled until requested.

Build with `-LogLevel Debug` to include controller capability values, USB
topology details, HID setup steps, and bounded mouse diagnostic snapshots. Build
with `-LogLevel Trace` to also print every xHCI event type and each valid raw HID
keyboard or mouse report to serial. Trace can produce substantial output.

Phase 8B.5 inventory output remains visible at the default level, including USB
enumeration failures, BOT/SCSI discovery results, VPD identity diagnostics,
candidate and identity results, and the final preflight status.
