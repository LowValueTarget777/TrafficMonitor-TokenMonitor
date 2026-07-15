param(
    [string]$Version = '',
    [string]$Platform = 'x64',
    [string]$Configuration = 'Release'
)

. (Join-Path $PSScriptRoot 'common.ps1')

if ([string]::IsNullOrWhiteSpace($Version)) {
    $Version = Get-ProjectVersion
}

$repoRoot = Get-RepositoryRoot
$packageName = "TrafficMonitor-TokenMonitor-v$Version-$Platform"
$artifactRoot = Join-Path $repoRoot 'artifacts'
$distRoot = Join-Path $repoRoot 'dist'
$stagingRoot = Join-Path $artifactRoot $packageName
$zipPath = Join-Path $distRoot "$packageName.zip"
$hashPath = "$zipPath.sha256"

Push-Location $repoRoot
try {
    & (Join-Path $PSScriptRoot 'build.ps1') -Configuration $Configuration -Platform $Platform

    $outputDirectory = Get-OutputDirectory -BaseDirectory (Join-Path $repoRoot 'bin') -Platform $Platform -Configuration $Configuration
    $dllPath = Join-Path $outputDirectory 'TokenMonitor.dll'
    if (-not (Test-Path $dllPath)) {
        throw "Release DLL was not found: $dllPath"
    }

    Remove-Item -LiteralPath $stagingRoot -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $zipPath -Force -ErrorAction SilentlyContinue
    Remove-Item -LiteralPath $hashPath -Force -ErrorAction SilentlyContinue

    New-Item -ItemType Directory -Path $stagingRoot -Force | Out-Null
    New-Item -ItemType Directory -Path $distRoot -Force | Out-Null

    Copy-Item -LiteralPath $dllPath -Destination (Join-Path $stagingRoot 'TokenMonitor.dll')
    Copy-Item -LiteralPath (Join-Path $repoRoot 'README.md') -Destination (Join-Path $stagingRoot 'README.md')
    Copy-Item -LiteralPath (Join-Path $repoRoot 'LICENSE') -Destination (Join-Path $stagingRoot 'LICENSE')
    Copy-Item -LiteralPath (Join-Path $repoRoot 'CHANGELOG.md') -Destination (Join-Path $stagingRoot 'CHANGELOG.md')

    Compress-Archive -Path (Join-Path $stagingRoot '*') -DestinationPath $zipPath

    $hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $([System.IO.Path]::GetFileName($zipPath))" | Set-Content -LiteralPath $hashPath -Encoding ascii

    Write-Host "Package created: $zipPath"
    Write-Host "Checksum written: $hashPath"
}
finally {
    Pop-Location
}
