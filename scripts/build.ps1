param(
    [string]$Configuration = 'Release',
    [string]$Platform = 'x64'
)

. (Join-Path $PSScriptRoot 'common.ps1')

$repoRoot = Get-RepositoryRoot
Push-Location $repoRoot
try {
    Invoke-MSBuild -ProjectPath 'TrafficMonitor-TokenMonitor.sln' -Configuration $Configuration -Platform $Platform

    $outputDirectory = Get-OutputDirectory -BaseDirectory (Join-Path $repoRoot 'bin') -Platform $Platform -Configuration $Configuration
    $dllPath = Join-Path $outputDirectory 'TokenMonitor.dll'

    if (-not (Test-Path $dllPath)) {
        throw "Build completed but the plugin output was not found: $dllPath"
    }

    Write-Host "Build succeeded: $dllPath"
}
finally {
    Pop-Location
}
