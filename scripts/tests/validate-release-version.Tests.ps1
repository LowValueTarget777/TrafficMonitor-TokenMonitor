Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$scriptsRoot = Split-Path -Parent $PSScriptRoot
$validatorPath = Join-Path $scriptsRoot 'validate-release-version.ps1'
$commonPath = Join-Path $scriptsRoot 'common.ps1'

if (-not (Test-Path -LiteralPath $validatorPath)) {
    throw "Release version validator was not found: $validatorPath"
}

. $commonPath
$projectVersion = Get-ProjectVersion

function Invoke-Validator {
    param(
        [Parameter(Mandatory = $true)]
        [string]$Value,

        [ValidateSet('Version', 'Tag')]
        [string]$Parameter = 'Version'
    )

    $previousErrorActionPreference = $ErrorActionPreference
    try {
        $ErrorActionPreference = 'Continue'
        $output = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File $validatorPath "-$Parameter" $Value 2>&1
        $exitCode = $LASTEXITCODE
    }
    finally {
        $ErrorActionPreference = $previousErrorActionPreference
    }

    return [PSCustomObject]@{
        ExitCode = $exitCode
        Output = ($output | Out-String).Trim()
    }
}

$valid = Invoke-Validator -Value $projectVersion
if ($valid.ExitCode -ne 0 -or $valid.Output -ne $projectVersion) {
    throw "Expected current project version '$projectVersion' to pass, got exit $($valid.ExitCode): $($valid.Output)"
}

$malformed = Invoke-Validator -Value "v$projectVersion"
if ($malformed.ExitCode -eq 0) {
    throw 'Expected a version with a leading v to be rejected.'
}

$mismatchVersion = if ($projectVersion -eq '9.9.9') { '8.8.8' } else { '9.9.9' }
$mismatch = Invoke-Validator -Value $mismatchVersion
if ($mismatch.ExitCode -eq 0) {
    throw 'Expected a version that differs from the plugin version to be rejected.'
}

$validTag = Invoke-Validator -Parameter Tag -Value "v$projectVersion"
if ($validTag.ExitCode -ne 0 -or $validTag.Output -ne $projectVersion) {
    throw "Expected tag 'v$projectVersion' to resolve to '$projectVersion', got exit $($validTag.ExitCode): $($validTag.Output)"
}

$repeatedPrefix = Invoke-Validator -Parameter Tag -Value "vv$projectVersion"
if ($repeatedPrefix.ExitCode -eq 0) {
    throw 'Expected a tag with repeated v prefixes to be rejected.'
}

$incompleteTag = Invoke-Validator -Parameter Tag -Value 'v1.1'
if ($incompleteTag.ExitCode -eq 0) {
    throw 'Expected a tag without a patch component to be rejected.'
}

Write-Host 'Release version validation tests passed.'
