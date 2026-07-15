. (Join-Path $PSScriptRoot 'common.ps1')

$repoRoot = Get-RepositoryRoot
Push-Location $repoRoot
try {
    & (Join-Path $PSScriptRoot 'tests\validate-release-version.Tests.ps1')
    & (Join-Path $PSScriptRoot 'test.ps1') -Configuration Debug -Platform x64
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration Release -Platform x64
    Write-Host 'Verification completed.'
}
finally {
    Pop-Location
}
