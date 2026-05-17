Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Get-RepositoryRoot {
    return (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
}

function Get-MSBuildPath {
    if ($env:MSBUILD_EXE_PATH -and (Test-Path $env:MSBUILD_EXE_PATH)) {
        return $env:MSBUILD_EXE_PATH
    }

    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
    if (Test-Path $vswhere) {
        $paths = & $vswhere -latest -products * -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe'
        if ($LASTEXITCODE -eq 0 -and $paths) {
            return @($paths)[0]
        }
    }

    $fallbacks = @(
        'C:\Program Files\Microsoft Visual Studio\2022\Community\MSBuild\Current\Bin\MSBuild.exe',
        'C:\Program Files\Microsoft Visual Studio\2022\Professional\MSBuild\Current\Bin\MSBuild.exe',
        'C:\Program Files\Microsoft Visual Studio\2022\Enterprise\MSBuild\Current\Bin\MSBuild.exe'
    )

    foreach ($candidate in $fallbacks) {
        if (Test-Path $candidate) {
            return $candidate
        }
    }

    throw 'MSBuild.exe was not found. Install Visual Studio 2022 with Desktop development with C++.'
}

function Normalize-ProcessPathVariables {
    $pathValue = [System.Environment]::GetEnvironmentVariable('Path', 'Process')
    [System.Environment]::SetEnvironmentVariable('PATH', $null, 'Process')
    [System.Environment]::SetEnvironmentVariable('Path', $pathValue, 'Process')
}

function Get-OutputDirectory {
    param(
        [Parameter(Mandatory = $true)]
        [string]$BaseDirectory,

        [Parameter(Mandatory = $true)]
        [string]$Platform,

        [Parameter(Mandatory = $true)]
        [string]$Configuration
    )

    if ($Platform -ieq 'Win32') {
        return Join-Path $BaseDirectory $Configuration
    }

    return Join-Path (Join-Path $BaseDirectory $Platform) $Configuration
}

function Invoke-MSBuild {
    param(
        [Parameter(Mandatory = $true)]
        [string]$ProjectPath,

        [Parameter(Mandatory = $true)]
        [string]$Configuration,

        [Parameter(Mandatory = $true)]
        [string]$Platform,

        [string[]]$ExtraArguments = @()
    )

    Normalize-ProcessPathVariables
    $msbuild = Get-MSBuildPath
    $arguments = @(
        $ProjectPath,
        "/p:Configuration=$Configuration",
        "/p:Platform=$Platform"
    ) + $ExtraArguments

    & $msbuild @arguments
    if ($LASTEXITCODE -ne 0) {
        throw "MSBuild failed for $ProjectPath ($Configuration|$Platform)."
    }
}

function Get-ProjectVersion {
    $sourcePath = Join-Path (Get-RepositoryRoot) 'TokenMonitor\TokenMonitor.cpp'
    $content = Get-Content $sourcePath -Raw
    if ($content -match 'return L"([0-9]+\.[0-9]+\.[0-9]+)"\s*;') {
        return $Matches[1]
    }

    throw 'Unable to resolve the project version from TokenMonitor.cpp.'
}
