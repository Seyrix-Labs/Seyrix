# WSL2 kernel hardening verification — October 13, 2026

Status: **PASS — five native fixture programs and one GCC UBSan program.**

Branch: `fix/kernel-hardening`. Tested checkout: `e77e53212c837599fd192903c5d04aff86dae608`; working tree was clean before this documentation update.

## Environment and procedure

Used the existing `Ubuntu` WSL2 instance: Ubuntu 26.04 LTS, x86_64, user `quake` (uid 1000), kernel `6.18.40.1-microsoft-standard-WSL2`. No distribution was installed or replaced.

Inspected `tests/HardeningHost.ps1`, `tests/Hardening.ps1`, `scripts/Common.ps1` and the fixture entry points. Executed the focused supported runner unchanged. Linux Clang and LLD were explicitly selected because `Get-KernelTools` otherwise resolves Windows executable names. The broader Hardening runner and QEMU regressions were not rerun; their prior records remain unchanged.

Initially only Python was available. GCC, Clang, LLD, PowerShell, libc development files and the GCC UBSan runtime were missing. The user explicitly authorized installation and tests. Installed the native build packages and their package-manager dependencies in this Ubuntu instance. PowerShell was installed from Microsoft's official binary archive following [Microsoft's archive procedure](https://learn.microsoft.com/en-us/powershell/scripting/install/alternate-install-methods?view=powershell-7.6). No additional package repository was configured.

| Tool/runtime | Verified version |
|---|---|
| GCC | 15.2.0 (Ubuntu 15.2.0-16ubuntu1) |
| Clang / LLD | 21.1.8 |
| Python executable | 3.14.4 |
| PowerShell | 7.6.6 |
| libubsan1 | 16-20260322-1ubuntu1 |
| libc6-dev | 2.43-2ubuntu2.4 |
| libicu78 | 78.2-2ubuntu1 |

All five tool `--version` commands exited 0. `ldd` on `acpi-ubsan` exited 0 and resolved `libubsan.so.1` from `/usr/lib/x86_64-linux-gnu/libubsan.so.1`.

## Test matrix

| Supported program | Result | Individual replay exit | Coverage |
|---|---|---|---|
| process-host | PASS | 0 | Capability reset, stack startup/OOM rollback, null diagnostics, wait ownership |
| allocator-host | PASS | 0 | PMM IRQ state restoration, bounded allocation, xHCI DMA32 low RAM selection |
| power-host | PASS | 0 | Administrative denial without side effects, worker interrupt state, OOM/cancellation cleanup |
| capabilities-production-host | PASS | 0 | Spawn noninheritance, terminal independence, cleanup |
| capabilities-fixture-host | PASS | 0 | Fixture vnode identity and forged identity rejection, capability/cleanup cases |
| acpi-ubsan | PASS | 0 | `validate_all()` and `validate_hardening()` with GCC UBSan |
| Supported HardeningHost.ps1 runner | PASS | 0 | Six compilations and six executions completed |
| Physical hardware acceptance | NOT RUN | — | No actual hardware evidence supplied |
| Windows/QEMU regressions in this WSL run | NOT RUN | — | Previously recorded results preserved |

Counts: **5/5 native programs + 1/1 UBSan program**, zero failed programs. All six were then replayed individually to record their exit codes. Program counts do not represent distinct assertion counts. UBSan produced **no diagnostics** in either execution. No assertion, source, safety check or sanitizer recovery flag was changed. Only the ACPI program is instrumented by this supported procedure; no sanitizer coverage is claimed for the other five programs.

## Exact commands and exit codes

From Windows PowerShell, Linux installation commands were dispatched using `wsl.exe -d Ubuntu -u root -- bash -lc '<command>'`:

```sh
apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends gcc clang lld libc6-dev libubsan1
```

Exit **0**. Package manager installed 37 new packages and upgraded four libc/locales prerequisites; no packages removed.

Official metadata retrieval (`wsl.exe -d Ubuntu -- curl -fsSL https://api.github.com/repos/PowerShell/PowerShell/releases/latest -o /tmp/seyrix-powershell-release.json`) exited **0**. The selected asset and installation were:

```sh
set -e
curl -fL https://github.com/PowerShell/PowerShell/releases/download/v7.6.6/powershell-7.6.6-linux-x64.tar.gz -o /tmp/seyrix-powershell.tar.gz
echo ddbc4a2d113bbd46d283cfedcbcd117a70caefd7673f41f2b4e0000badf103bc /tmp/seyrix-powershell.tar.gz | sha256sum -c -
mkdir -p /opt/microsoft/powershell/7
tar zxf /tmp/seyrix-powershell.tar.gz -C /opt/microsoft/powershell/7
chmod +x /opt/microsoft/powershell/7/pwsh
ln -s /opt/microsoft/powershell/7/pwsh /usr/bin/pwsh
pwsh --version
```

Archive download/hash/install succeeded, but this combined command initially exited **1**: PowerShell could not initialize because ICU was missing. Installed its runtime prerequisite:

```sh
DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends libicu78 && pwsh --version
```

Exit **0**, PowerShell 7.6.6. This was an environment dependency failure, not a fixture failure.

Supported test invocation (Windows command):

```powershell
wsl.exe -d Ubuntu -- bash -lc 'cd /mnt/c/Users/quake/Desktop/Coding/Seyrix && SEYRIX_CLANG=/usr/bin/clang SEYRIX_LLD=/usr/bin/ld.lld pwsh -NoProfile -File tests/HardeningHost.ps1'
```

WSL/runner exit **0**. Captured stdout/stderr: `build/verification/wsl-hardening-host.log`; exit record: `build/verification/wsl-hardening-host.exit`.

The runner compiles native fixtures with C17, `-O2 -Wall -Wextra -Werror`, section garbage collection and the existing fixture defines. Its exact sanitizer compilation, with `R=/mnt/c/Users/quake/Desktop/Coding/Seyrix`, is:

```sh
gcc -std=c17 -O1 -fsanitize=undefined -fno-sanitize-recover=all -ffreestanding -fno-builtin '-D__declspec(x)=' -I "$R/kernel/include" "$R/kernel/firmware/acpi.c" "$R/kernel/interrupts/ioapic_model.c" "$R/tests/acpi_host.c" "$R/build/verification/kernel-hardening/acpi-main.c" -o "$R/build/verification/kernel-hardening/acpi-ubsan"
```

The generated driver calls `validate_all() || validate_hardening()`. Successful runner completion establishes that all its compilation/execution commands returned zero; `Invoke-Tool` throws on any nonzero tool result.

Individual exit codes, versions, linkage and installed package versions were captured with:

```powershell
wsl.exe -d Ubuntu -- bash /mnt/c/Users/quake/Desktop/Coding/Seyrix/build/verification/wsl-runtime-results.sh
```

Exit **0**. Exact temporary script and output: `build/verification/wsl-runtime-results.sh` and `build/verification/wsl-runtime-results.log`. It invokes each of the six named binaries under `build/verification/kernel-hardening/`, printing `$?` immediately after each execution. These local evidence files are ignored build outputs.

Dependency inventory evidence: `build/verification/wsl-dependencies.sh` and `.log`. Final inventory before installation exited **0**; its package query exited **1** for missing packages. Initial sandboxed WSL enumeration exited **1**, `E_ACCESSDENIED`; approved access to the existing WSL service resolved it. One temporary inventory script exited **2** due to CRLF at its closing loop; converting only that temporary script to LF resolved it. `sudo -n true` reported interactive authentication required; authorized package installation used WSL's root user instead. None of these failures were hidden or treated as test passes.

## Remaining merge gates

The previously unverified POSIX fixtures and GCC UBSan gap are closed for this checkout and environment. The Windows manifest remains unchanged: 32 supported Windows host entries passed and its POSIX-only entry was unavailable on that platform. Earlier BIOS/UEFI QEMU results remain accurately documented in `kernel-hardening-report.md` and `kernel-hardening-windows-results.json`.

**Not ready to merge:** physical hardware acceptance and required human review remain outstanding. WSL host fixtures do not establish real interrupt/DMA/firmware behavior. Existing single-CPU, limited AML and boot-state qualifications remain. **FPU/SIMD context switching remains explicitly deferred.**

Only documentation changed. No kernel functionality, test assertions, physical disks, boot media, branch merge or GitHub publication was modified by this verification. Recommended next milestone: non-destructive physical acceptance using `kernel-hardening-physical-checklist.md`, followed by required review and a controlled merge.
