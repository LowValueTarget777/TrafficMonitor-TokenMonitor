. (Join-Path $PSScriptRoot 'common.ps1')

$repoRoot = Get-RepositoryRoot
Push-Location $repoRoot
try {
    & (Join-Path $PSScriptRoot 'tests\validate-release-version.Tests.ps1')
    & (Join-Path $PSScriptRoot 'test.ps1') -Configuration Debug -Platform x64
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration Release -Platform x64
    $testExe = Join-Path $repoRoot 'bin\tests\x64\Debug\TokenMonitorTests.exe'
    $dll = Join-Path $repoRoot 'bin\x64\Release\TokenMonitor.dll'
    & $testExe --smoke $dll (Get-ProjectVersion)
    if ($LASTEXITCODE -ne 0) { throw "DLL smoke test failed with exit code $LASTEXITCODE." }
    Write-Host 'Verification completed.'
}
finally {
    Pop-Location
}
