# Phase 8H security audit — BLOCKED

Phase 8H remains **PENDING**. The Deep Security Scan failed before starting.
There is no completed scan, finding register, coverage result, or security
conclusion. Independent baseline tests do not substitute for that scan.

## Exact blocker

> Deep Scan cannot safely start a read-only worker: the parent must provide a managed filesystem permission profile.

No retry, replacement scan, permission downgrade, or configuration change has
been made. Scan-related work stops at this configuration handoff.

## Supported configuration and required user action

On 2026-10-12 the local CLI reports `codex-cli 0.153.4`.
`C:\Users\quake\.codex\config.toml` contains `approval_policy = "never"`
(line 4), `sandbox_mode = "danger-full-access"` (line 20), and
`[windows] sandbox = "elevated"` (lines 176–177). This chat also explicitly
receives an unrestricted/disabled filesystem profile from its host.

The supported permission-profile setting is:

```toml
default_permissions = ":read-only"
```

User action: replace the legacy `sandbox_mode` selection in the loaded
configuration with this top-level setting. Remove conflicting legacy sandbox
settings from other loaded layers or launch overrides. Do not pass `--sandbox`
or full-access overrides. Official documentation states that legacy settings
take precedence over `default_permissions`; adding the new key alone is not
enough. Keep the Windows sandbox enabled. See
[permission profiles](https://learn.chatgpt.com/docs/permissions) and
[configuration basics](https://learn.chatgpt.com/docs/config-file/config-basic).

Reload the Codex runtime with that profile and verify the effective permissions
before requesting scan continuation. For a CLI session, `/status` and
`/debug-config` expose effective configuration. If Windows elevated-sandbox
setup is required, it needs the user's administrator/UAC approval; no such setup
was attempted here. See
[Windows sandbox](https://learn.chatgpt.com/docs/windows/windows-sandbox).

The configuration syntax is documented; successful delivery of the required
managed profile to this plugin is **not verified**. A user setting cannot change
this already-running chat's host-provided permissions retroactively. If the host
still supplies a disabled profile after reload, the host/plugin integration must
be corrected before scanning. Do not weaken permissions to bypass the refusal.

## Independent preparation boundary

Permitted continuation covers tool inventory, architecture/invariant planning,
existing test coverage, and unchanged non-destructive baseline tests in a fresh
source copy. It excludes vulnerability discovery, replacement scan workers,
kernel fixes, new attack reproducers, and security acceptance claims.
