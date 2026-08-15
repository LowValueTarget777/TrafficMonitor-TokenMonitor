param(
    [string]$ApiKey = ''
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Get-OpenCodeGoApiKey {
    $candidates = @(
        (Join-Path $HOME '.local\share\opencode\auth.json'),
        (Join-Path $HOME '.opencode\auth.json')
    )
    foreach ($path in $candidates) {
        if (-not (Test-Path -LiteralPath $path)) { continue }
        try {
            $auth = Get-Content -LiteralPath $path -Raw | ConvertFrom-Json
            $entry = $auth.PSObject.Properties['opencode-go']
            if ($null -ne $entry) {
                $keyProperty = $entry.Value.PSObject.Properties['key']
                if ($null -ne $keyProperty -and -not [string]::IsNullOrWhiteSpace([string]$keyProperty.Value)) {
                    return [string]$keyProperty.Value
                }
            }
        } catch {
            # auth.json parse failures are intentionally silent.
        }
    }
    return ''
}

function Invoke-UsageProbe {
    param([string]$Url, [string]$Key)

    try {
        $invokeParams = @{
            Uri = $Url
            Headers = @{ 'Authorization' = "Bearer $Key"; 'Accept' = 'application/json' }
            Method = 'Get'
            TimeoutSec = 15
            ErrorAction = 'Stop'
        }
        if ($PSVersionTable.PSVersion.Major -lt 6) { $invokeParams.UseBasicParsing = $true }
        $response = Invoke-WebRequest @invokeParams
        return @{ Url = $Url; Status = [int]$response.StatusCode; Body = [string]$response.Content }
    } catch {
        $status = 'error'
        $body = ''
        if ($null -ne $_.Exception.Response) {
            $status = [int]$_.Exception.Response.StatusCode
            try {
                $stream = $_.Exception.Response.GetResponseStream()
                $reader = [IO.StreamReader]::new($stream)
                $body = $reader.ReadToEnd()
                $reader.Dispose()
            } catch {
                $body = ''
            }
        } else {
            $body = $_.Exception.Message
        }
        return @{ Url = $Url; Status = $status; Body = $body }
    }
}

$key = $ApiKey
if ([string]::IsNullOrWhiteSpace($key)) { $key = Get-OpenCodeGoApiKey }
if ([string]::IsNullOrWhiteSpace($key)) {
    Write-Host 'OpenCode Go API key not found.'
    Write-Host 'Pass -ApiKey "sk-..." or sign in with the OpenCode CLI and retry.'
    exit 2
}

$preview = $key.Substring(0, [math]::Min(6, $key.Length))
Write-Host "API key: $preview... (redacted)"

$endpoints = @(
    'https://opencode.ai/zen/go/v1/usage',
    'https://opencode.ai/zen/v1/usage',
    'https://opencode.ai/api/v1/usage',
    'https://opencode.ai/v1/usage'
)

$anySuccess = $false
foreach ($endpoint in $endpoints) {
    Write-Host ''
    Write-Host "===== $endpoint ====="
    $result = Invoke-UsageProbe $endpoint $key
    Write-Host "Status: $($result.Status)"
    $body = [string]$result.Body
    $body = $body -replace [regex]::Escape($key), '[REDACTED_KEY]'
    if ($body.Length -gt 4000) { $body = $body.Substring(0, 4000) + '...[truncated]' }
    Write-Host "Body: $body"
    if ($result.Status -eq 200) { $anySuccess = $true }
}

if (-not $anySuccess) { exit 3 }
exit 0
