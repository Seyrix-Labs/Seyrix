. "$PSScriptRoot/Common.ps1"
$expected = [IO.Path]::GetFullPath((Join-Path $script:Root 'build'))
if ($script:Build -ne $expected -or !(($expected + '\').StartsWith($script:Root + '\', [StringComparison]::OrdinalIgnoreCase))) {
    throw 'Refusing cleanup outside the workspace build directory.'
}
if (Test-Path -LiteralPath $expected) {
    $item = Get-Item -LiteralPath $expected
    if ($item.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Refusing to clean a linked build directory.' }
    # Reject nested junctions/symlinks too.
    foreach ($child in Get-ChildItem -LiteralPath $expected -Force -Recurse) {
        if ($child.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw "Refusing to clean linked path: $($child.FullName)" }
    }
    Remove-Item -LiteralPath $expected -Recurse -Force
}
Write-Host 'Build artifacts removed.'
