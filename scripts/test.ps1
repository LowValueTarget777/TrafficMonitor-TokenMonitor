param(
    [string]$Configuration = 'Debug',
    [string]$Platform = 'x64'
)

. (Join-Path $PSScriptRoot 'common.ps1')

$repoRoot = Get-RepositoryRoot
Push-Location $repoRoot
try {
    Invoke-MSBuild -ProjectPath 'TokenMonitorTests\TokenMonitorTests.vcxproj' -Configuration $Configuration -Platform $Platform

    $outputDirectory = Get-OutputDirectory -BaseDirectory (Join-Path $repoRoot 'bin\tests') -Platform $Platform -Configuration $Configuration
    $testExePath = Join-Path $outputDirectory 'TokenMonitorTests.exe'

    if (-not (Test-Path $testExePath)) {
        throw "Test executable was not found: $testExePath"
    }

    & $testExePath
    if ($LASTEXITCODE -ne 0) {
        throw "Tests failed with exit code $LASTEXITCODE."
    }

    Write-Host "Tests passed: $testExePath"
    & (Join-Path $PSScriptRoot 'test-codex-diagnostics.ps1')
}
finally {
    Pop-Location
}
