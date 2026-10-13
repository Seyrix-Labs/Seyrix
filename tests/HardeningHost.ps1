# Standalone native executables use libc only for assertions and panic capture.
. "$PSScriptRoot/../scripts/Common.ps1"
$tools=Get-KernelTools
$directory="$script:Build/verification/kernel-hardening"
New-Item -ItemType Directory -Force $directory | Out-Null
foreach($name in @('process','allocator','power')) {
    $sources=@("$PSScriptRoot/hardening_${name}_host.c")
    if($name -eq 'process') {$sources+="$script:Root/kernel/process/startup.c"}
    if($IsWindows) {throw 'Hardening native executable fixtures currently require a POSIX host; existing DLL suites remain available on Windows.'}
    $exe="$directory/$name-host"
    Invoke-Tool $tools.Clang (@('-std=c17','-O2','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-DSEYRIX_USB_POLL=0','-DSEYRIX_TEST_MODE=0','-I',"$script:Root/kernel/include",'-I',"$script:Root/kernel/include/third_party")+$sources+@('-Wl,--gc-sections','-o',$exe))
    Invoke-Tool $exe @()
}
# Exercise both production and isolated-fixture authority at the real spawn boundary.
foreach($mode in @('production','fixture')) {
    $exe="$directory/capabilities-$mode-host"
    $flags=@('-std=c17','-O2','-Wall','-Wextra','-Werror','-ffunction-sections','-fdata-sections','-I',"$script:Root/kernel/include",'-I',"$script:Root/kernel/include/third_party")
    if($mode -eq 'fixture') {$flags+='-DSEYRIX_PHASE8A=1'}
    Invoke-Tool $tools.Clang ($flags+@("$PSScriptRoot/hardening_capabilities_host.c",'-Wl,--gc-sections','-o',$exe))
    Invoke-Tool $exe @()
}
# UBSan exercises all invalid GAS encodings through the production parser.
$driver="$directory/acpi-main.c"
'int validate_all(void); int validate_hardening(void); int main(void) { return validate_all() || validate_hardening(); }' | Set-Content $driver
$sanitizerCompiler = (Get-Command gcc -CommandType Application -ErrorAction Stop | Select-Object -First 1).Source
Invoke-Tool $sanitizerCompiler @('-std=c17','-O1','-fsanitize=undefined','-fno-sanitize-recover=all','-ffreestanding','-fno-builtin','-D__declspec(x)=','-I',"$script:Root/kernel/include","$script:Root/kernel/firmware/acpi.c","$script:Root/kernel/interrupts/ioapic_model.c","$PSScriptRoot/acpi_host.c",$driver,'-o',"$directory/acpi-ubsan")
Invoke-Tool "$directory/acpi-ubsan" @()
Write-Host 'PASS: ACPI regression cases under UBSan.'
