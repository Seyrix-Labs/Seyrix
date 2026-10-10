# Run historical suites without deleting preserved physical acceptance artifacts.
. "$PSScriptRoot/../scripts/Common.ps1"
$directory="$script:Build/verification/phase7f"
New-Item -ItemType Directory -Force $directory | Out-Null
$results=@()
$suites=@(
    @{Name='Phase0-6B1';Script='Phase6B.ps1';Arguments=@{SkipClean=$true}},
    @{Name='Phase6B2';Script='Phase6B2.ps1';Arguments=@{RuntimeOnly=$true}},
    @{Name='Phase6B3';Script='Phase6B3.ps1';Arguments=@{RuntimeOnly=$true}},
    @{Name='Phase6B4';Script='Phase6B4.ps1';Arguments=@{RuntimeOnly=$true}},
    @{Name='Phase7A-7D';Script='Phase7D.ps1';Arguments=@{}},
    @{Name='Phase7E';Script='Phase7E.ps1';Arguments=@{}},
    @{Name='SerialBootHost';Script='SerialBootHost.ps1';Arguments=@{}}
)
foreach($suite in $suites) {
    $started=[DateTime]::UtcNow
    Start-Transcript -Path "$directory/regression-$($suite.Name).log" -Force | Out-Null
    try {
        $arguments=$suite.Arguments
        & "$PSScriptRoot/$($suite.Script)" @arguments
        if (!$?) { throw 'Suite returned failure.' }
        $results+=@{name=$suite.Name;status='PASS';started=$started.ToString('o');finished=[DateTime]::UtcNow.ToString('o')}
    } catch {
        $results+=@{name=$suite.Name;status='FAIL';error=$_.Exception.Message;started=$started.ToString('o');finished=[DateTime]::UtcNow.ToString('o')}
        Write-Host "FAIL: $($suite.Name): $($_.Exception.Message)"
    } finally {
        Stop-Transcript | Out-Null
        $results | ConvertTo-Json -Depth 5 | Set-Content "$directory/historical-results.json"
    }
}
if (@($results | Where-Object status -eq 'FAIL').Count) { throw 'Historical regression failures; inspect historical-results.json.' }
