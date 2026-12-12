param(
    [string]$Version = '',
    [ValidateSet('x64', 'Win32')]
    [string]$Platform = 'x64',
    [ValidateSet('Release')]
    [string]$Configuration = 'Release'
)

. (Join-Path $PSScriptRoot 'common.ps1')

if ([string]::IsNullOrWhiteSpace($Version)) {
    $Version = Get-ProjectVersion
}

$Version = & (Join-Path $PSScriptRoot 'validate-release-version.ps1') -Version $Version
$repoRoot = Get-RepositoryRoot
$packageName = "TrafficMonitor-TokenMonitor-v$Version-$Platform"
$distRoot = Join-Path $repoRoot 'dist'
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

    if ((Get-Item -LiteralPath $dllPath).VersionInfo.FileVersion -ne "$Version.0") {
        throw 'The compiled DLL version does not match the requested release.'
    }
    New-Item -ItemType Directory -Path $distRoot -Force | Out-Null
    $packageFiles = @(
        $dllPath
        (Join-Path $repoRoot 'README.md')
        (Join-Path $repoRoot 'LICENSE')
        (Join-Path $repoRoot 'CHANGELOG.md')
    )
    Compress-Archive -LiteralPath $packageFiles -DestinationPath $zipPath -Force

    $hash = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
    "$hash  $([System.IO.Path]::GetFileName($zipPath))" | Set-Content -LiteralPath $hashPath -Encoding ascii

    Write-Host "Package created: $zipPath"
    Write-Host "Checksum written: $hashPath"
}
finally {
    Pop-Location
}
