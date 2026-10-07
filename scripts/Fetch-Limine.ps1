. "$PSScriptRoot/Common.ps1"
$git = Find-Tool 'git.exe' 'SEYRIX_GIT'
$destination = Join-Path $script:Root 'tools/limine'
if (Test-Path -LiteralPath $destination) {
    $current=& $git -C $destination rev-parse HEAD
    if ($LASTEXITCODE -ne 0) { throw 'Existing Limine directory is not a valid checkout.' }
    if ($current -eq '648e33afd153bdbf780ba123e45997428796395d') {
        $status=& $git -C $destination status --porcelain
        if ($LASTEXITCODE -ne 0 -or $status) { throw 'Cannot upgrade a modified Limine checkout.' }
        Invoke-Tool $git @('-C',$destination,'fetch','--depth','1','origin','tag','v10.8.5-binary')
        Invoke-Tool $git @('-C',$destination,'checkout','--detach',$script:LimineCommit)
    }
    $null = Assert-Limine
    Write-Host 'Pinned Limine already present.'
    return
}
Invoke-Tool $git @('clone', '--depth', '1', '--branch', 'v10.8.5-binary',
    'https://github.com/limine-bootloader/limine.git', $destination)
$null = Assert-Limine
Write-Host "Fetched Limine v10.8.5 at $script:LimineCommit"
