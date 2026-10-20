# Seyrix Repository Policies

## Documentation

- Maintain exactly one active engineering report at `docs/latest-YYYY-MM-DD-{phase}.md`.
- Use the actual completion date and the most recent development phase verified by repository evidence.
- When creating a new active report, remove the previous active report from the working tree only after its contents are safely preserved in committed Git history. Never overwrite or delete uncommitted user work.
- Do not create separate phase, investigation, acceptance, or performance reports by default. Put implementation details, tests actually run, verification evidence, limitations, and outstanding issues in the active report.
- Update existing permanent technical documentation when architecture or interfaces change. Add permanent documentation only when needed.
- Preserve critical hardware findings, storage safety constraints, and regression evidence. Never rewrite Git history to remove historical reports.

## Build artifacts and storage safety

- Prefer the canonical development disk image `seyrix-dev.img` and ISO `seyrix.iso`; reuse their output paths instead of creating per-phase folders.
- Update disk images in place only when the operation is supported and safe. Rebuild ISO files at the same canonical path.
- A stable filename does not guarantee persistent installed data. Keep destructive storage-test images separate from boot images, preserve test isolation, and retain one known-good recovery image when practical.
- Clean temporary artifacts only after successful verification. Preserve diagnostic artifacts needed to investigate unresolved failures.
- Never overwrite physical disks without explicit authorization.
- These policies do not authorize changes to image-building behavior by themselves.

## Development and verification

- Prioritize correctness and stability over unnecessary features. Do not introduce development phases without a concrete technical objective.
- Preserve regression coverage and test isolation.
- Distinguish QEMU results from physical hardware results. Report only tests that were actually executed as passing.
- Do not perform destructive storage operations without explicit authorization.
- Avoid unnecessary files, folders, and duplicate implementations.
