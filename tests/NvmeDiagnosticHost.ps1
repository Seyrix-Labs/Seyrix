. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$python=if ($env:SEYRIX_PYTHON) {$env:SEYRIX_PYTHON} else {Join-Path $env:USERPROFILE '.cache/codex-runtimes/codex-primary-runtime/dependencies/python/python.exe'}
# Reuse the unchanged production-driver fault harness; capture framebuffer writes.
$harness=Get-Content -LiteralPath "$PSScriptRoot/nvme_host.c" -Raw
$harness=$harness.Replace('void pci_enumerate(pci_visit v,void *ctx) { (void)v; (void)ctx; }','static unsigned int enumerations; void pci_enumerate(pci_visit v,void *ctx) { ++enumerations; (void)v; (void)ctx; }')
$harness+=@'

static char trace[65536];
static unsigned int trace_length;
void framebuffer_console_put(char c) { if (trace_length+1<sizeof(trace)) { trace[trace_length++]=c; trace[trace_length]=0; } }
static bool contains(const char *needle)
{
    for (unsigned int i=0;i<trace_length;++i) {
        unsigned int j=0; while (needle[j] && trace[i+j] && needle[j]==trace[i+j]) { ++j; }
        if (!needle[j]) { return true; }
    }
    return false;
}
__declspec(dllexport) int diagnostic_validate(void)
{
#if SEYRIX_NVME_DISABLE
    memset(controllers,0,sizeof(controllers)); initialized=false; enumerations=0;
    allocated_pages=0; nvme_init(); nvme_init();
    CHECK(!enumerations && !allocated_pages && !controllers[0].used);
    CHECK(contains("SKIP NVMe disabled at build time"));
#else
    int result=nvme_host_validate(); if (result) { return result; }
    CHECK(contains("inherited controller quiesce - BEGIN"));
    CHECK(contains("BAR mapping - OK"));
    CHECK(contains("CAP/VS validation - OK"));
    CHECK(contains("EN clear/RDY clear - OK"));
    CHECK(contains("admin queue allocation - OK"));
    CHECK(contains("admin queue programming - OK"));
    CHECK(contains("IRQ allocation - OK") && contains("IRQ enable - OK"));
    CHECK(contains("EN set/RDY set - OK"));
    CHECK(contains("Identify Controller - OK"));
    CHECK(contains("namespace discovery - OK") && contains("block registration - OK"));
    CHECK(contains("GPT scan - FAIL"));
    CHECK(contains("storage completion - FAIL completed with errors"));
    CHECK(contains("TIMEOUT RDY") && contains("TIMEOUT command completion"));
    CHECK(contains("FAIL fatal CSTS") && contains("FAIL uncertain DMA quarantined"));
#endif
    return 0;
}
'@
$source="$script:Build/nvme_diagnostic_host.c"
Set-Content -LiteralPath $source -Value $harness -Encoding UTF8
foreach ($disabled in @(0,1)) {
    $objects=@()
    foreach ($inputSource in @("$script:Root/kernel/core/string.c","$script:Root/kernel/drivers/block.c","$script:Root/kernel/drivers/nvme_model.c",$source)) {
        $object=Join-Path $script:Build ('nvme_diag_'+$disabled+'_'+[IO.Path]::GetFileNameWithoutExtension($inputSource)+'.obj')
        Invoke-Tool $tools.Clang @('--target=x86_64-pc-windows-msvc','-ffreestanding','-fno-builtin','-fno-stack-protector','-mno-stack-arg-probe','-std=c17','-O2','-Wall','-Wextra','-Werror','-DSEYRIX_NVME_DIAGNOSTIC=1',"-DSEYRIX_NVME_DISABLE=$disabled",'-I',"$script:Root/kernel/include",'-c',$inputSource,'-o',$object)
        $objects+=$object
    }
    $dll="$script:Build/nvme_diagnostic_$disabled.dll"
    Invoke-Tool $tools.Lld (@('-flavor','link','/dll','/noentry','/nodefaultlib',"/out:$dll")+$objects)
    Invoke-Tool $python @('-c',"import ctypes; d=ctypes.CDLL(r'$dll'); n=d.diagnostic_validate(); assert not n, f'diagnostic harness line:{n}'; print('PASS: NVMe framebuffer diagnostic / disabled=$disabled')")
}
