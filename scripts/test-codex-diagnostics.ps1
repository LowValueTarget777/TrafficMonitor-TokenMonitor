$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ('TokenMonitorDiagnosticTest-' + [guid]::NewGuid().ToString('N'))
$originalHome = $env:CODEX_HOME
$diagnostic = Join-Path $PSScriptRoot 'diagnose-codex.ps1'

function Write-TestEvent([string]$Path, [DateTimeOffset]$Timestamp, [int]$UsedPercent, [string]$Group = 'codex') {
    $event = @{
        timestamp = $Timestamp.ToString('yyyy-MM-ddTHH:mm:ssZ')
        type = 'event_msg'
        payload = @{
            type = 'token_count'
            rate_limits = @{
                limit_id = $Group
                secondary = @{
                    used_percent = $UsedPercent
                    window_minutes = 10080
                    resets_at = [DateTimeOffset]::UtcNow.AddDays(7).ToUnixTimeSeconds()
                }
            }
        }
    }
    [IO.File]::WriteAllText($Path, (($event | ConvertTo-Json -Depth 8 -Compress) + "`n"))
}

try {
    [void][IO.Directory]::CreateDirectory((Join-Path $root 'sessions'))
    [void][IO.Directory]::CreateDirectory((Join-Path $root 'archived_sessions'))
    $env:CODEX_HOME = $root
    $now = [DateTimeOffset]::UtcNow
    Write-TestEvent (Join-Path $root 'sessions\old.jsonl') $now.AddDays(-2) 10
    Write-TestEvent (Join-Path $root 'archived_sessions\new.jsonl') $now 75
    Write-TestEvent (Join-Path $root 'sessions\foreign.jsonl') $now.AddSeconds(3) 5 'other'
    Write-TestEvent (Join-Path $root 'sessions\future.jsonl') $now.AddDays(3) 99
    $output = & powershell -NoProfile -ExecutionPolicy Bypass -File $diagnostic -Mode Local 2>&1
    if ($LASTEXITCODE -ne 0 -or ($output -join "`n") -notmatch 'Source: local-archived-session' -or
        ($output -join "`n") -notmatch 'remaining 25%') {
        throw 'Diagnostics did not select the latest complete local event.'
    }
    Write-TestEvent (Join-Path $root 'archived_sessions\new.jsonl') $now.AddDays(-1) 75
    $output = & powershell -NoProfile -ExecutionPolicy Bypass -File $diagnostic -Mode Local 2>&1
    if ($LASTEXITCODE -ne 4 -or ($output -join "`n") -notmatch 'Freshness: stale') {
        throw 'A future reset must not make stale diagnostic data current.'
    }
    Write-Host 'Codex diagnostic regression tests passed.'
}
finally {
    $env:CODEX_HOME = $originalHome
    $resolved = [IO.Path]::GetFullPath($root)
    $tempParent = [IO.Path]::GetFullPath([IO.Path]::GetTempPath()).TrimEnd('\')
    if ([IO.Path]::GetDirectoryName($resolved) -eq $tempParent -and
        [IO.Path]::GetFileName($resolved) -match '^TokenMonitorDiagnosticTest-[0-9a-f]{32}$') {
        Remove-Item -LiteralPath $resolved -Recurse -Force -ErrorAction SilentlyContinue
    }
}
