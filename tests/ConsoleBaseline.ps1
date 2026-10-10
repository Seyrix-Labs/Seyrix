# Reproduce the pre-console renderer with the current benchmark/shell harness.
# Isolated staging never replaces current source or ordinary build outputs.
param([switch]$Capture)
. "$PSScriptRoot/../scripts/Common.ps1"
$stage=Join-Path $script:Build 'verification/console/baseline-source'
New-Item -ItemType Directory -Force "$stage/build" | Out-Null
foreach ($name in @('kernel','scripts','tests','userland','tools')) { Copy-Item -LiteralPath (Join-Path $script:Root $name) -Destination $stage -Recurse -Force }
$old=& git -C $script:Root show '5b8e3860984e77e31b7c2e2e08b509924b5295c3:kernel/drivers/framebuffer.c'
if ($LASTEXITCODE -ne 0) { throw 'Pinned pre-console source unavailable.' }
$s=$old -join "`n"
$s=$s.Replace('static struct limine_framebuffer screen;', 'static struct console_metrics metrics;'+"`n"+'static struct limine_framebuffer screen;')
$s=$s.Replace('p[i] = (uint8_t)(color >> (i * 8));','p[i] = (uint8_t)(color >> (i * 8)); ++metrics.bytes;')
$s=$s.Replace('    console_column = 0; console_row = 0;','    ++metrics.full_redraws; console_column = 0; console_row = 0;')
$s=$s.Replace('    if (!owned_mapping || screen.width < 12 || screen.height < 16) { return; }','    ++metrics.characters;'+"`n"+'    if (!owned_mapping || screen.width < 12 || screen.height < 16) { return; }')
$s=$s.Replace('pixels[i] = pixels[i+skip];','pixels[i] = pixels[i+skip]; ++metrics.bytes; ++metrics.reads;')
$s=$s.Replace('        uint64_t bytes = (rows-1)', '        ++metrics.full_redraws;'+"`n"+'        uint64_t bytes = (rows-1)')
$s=$s.Replace('        char message[2] = {c,0};', '        ++metrics.cells; ++metrics.rows;'+"`n"+'        char message[2] = {c,0};')
$s+=@'

void framebuffer_console_write(const char *s,size_t n) { for(size_t i=0;i<n;++i) { framebuffer_console_put(s[i]); } }
void framebuffer_console_flush(void) { __asm__ volatile("sfence":::"memory"); }
void framebuffer_console_navigate(enum console_navigation k) { (void)k; }
void framebuffer_console_redraw(void) { framebuffer_console_clear(); }
struct console_metrics framebuffer_console_metrics(bool reset) { struct console_metrics m=metrics; if(reset) { metrics=(struct console_metrics){0}; } return m; }
void framebuffer_console_dimensions(unsigned int *c,unsigned int *r) { *c=owned_mapping ? (unsigned int)(screen.width/12) : 0; *r=owned_mapping ? (unsigned int)(screen.height/16) : 0; }
bool framebuffer_console_retains_history(void) { return false; }
uint64_t framebuffer_console_memory_bytes(void) { return 16; }

'@
[IO.File]::WriteAllText("$stage/kernel/drivers/framebuffer.c",$s)
& "$stage/scripts/Build.ps1" -BootCheckpoint 0
& "$stage/scripts/New-Image.ps1"
Copy-Item -LiteralPath "$stage/build/seyrix.iso" -Destination "$script:Build/verification/console/baseline-final.iso" -Force
if ($Capture) {
    & "$PSScriptRoot/ConsoleQemu.ps1" -Baseline -Tag baseline-bios -Iso "$script:Build/verification/console/baseline-final.iso"
    & "$PSScriptRoot/ConsoleQemu.ps1" -Baseline -Uefi -Tag baseline-uefi -Iso "$script:Build/verification/console/baseline-final.iso"
}
