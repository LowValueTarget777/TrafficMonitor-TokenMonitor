[CmdletBinding(DefaultParameterSetName = 'Version')]
param(
    [Parameter(Mandatory = $true, ParameterSetName = 'Version')]
    [string]$Version,

    [Parameter(Mandatory = $true, ParameterSetName = 'Tag')]
    [string]$Tag
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

. (Join-Path $PSScriptRoot 'common.ps1')

if ($PSCmdlet.ParameterSetName -eq 'Tag') {
    if ($Tag -notmatch '^v([0-9]+\.[0-9]+\.[0-9]+)$') {
        throw "Release tag must use vmajor.minor.patch format: $Tag"
    }
    $Version = $Matches[1]
}

if ($Version -notmatch '^[0-9]+\.[0-9]+\.[0-9]+$') {
    throw "Release version must use major.minor.patch format without a leading v: $Version"
}

$projectVersion = Get-ProjectVersion
if ($Version -cne $projectVersion) {
    throw "Release version '$Version' does not match plugin version '$projectVersion'."
}

$resourcePath = Join-Path (Get-RepositoryRoot) 'TokenMonitor\TokenMonitor.rc'
$resourceContent = Get-Content -LiteralPath $resourcePath -Raw -Encoding Unicode
$resourceTuple = $Version.Replace('.', ',') + ',0'
$resourceString = "$Version.0"
$resourceChecks = @(
    "(?m)^FILEVERSION\s+$([regex]::Escape($resourceTuple))\s*$",
    "(?m)^PRODUCTVERSION\s+$([regex]::Escape($resourceTuple))\s*$",
    "VALUE\s+`"FileVersion`",\s+`"$([regex]::Escape($resourceString))`"",
    "VALUE\s+`"ProductVersion`",\s+`"$([regex]::Escape($resourceString))`""
)
foreach ($pattern in $resourceChecks) {
    if ($resourceContent -notmatch $pattern) {
        throw "Windows resource version does not match release version '$Version'."
    }
}

Write-Output $Version
