param(
    [ValidateSet('Auto', 'Local')]
    [string]$Mode = 'Auto',
    [ValidateRange(60, 3600)]
    [int]$RefreshSeconds = 120,
    [string]$CliPath = '',
    [switch]$LocalWorker
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Get-PropertyValue {
    param($Object, [string[]]$Names)

    if ($null -eq $Object) { return $null }
    foreach ($name in $Names) {
        $property = $Object.PSObject.Properties[$name]
        if ($null -ne $property) { return $property.Value }
    }
    return $null
}

function Convert-QuotaWindow {
    param($Window)

    $result = [ordered]@{ Availability = 'NotProvided'; Remaining = $null; ResetAt = $null; ResetAtUnix = 0L; Recognized = $false; Duration = 0 }
    if ($null -eq $Window) { return [pscustomobject]$result }

    $duration = Get-PropertyValue $Window @('windowDurationMins', 'window_duration_mins', 'windowMinutes', 'window_minutes')
    $used = Get-PropertyValue $Window @('usedPercent', 'used_percent')
    $reset = Get-PropertyValue $Window @('resetsAt', 'resets_at', 'resetAt', 'reset_at')
    $durationValue = 0
    $usedValueRaw = 0.0
    if ($null -eq $duration -or $null -eq $used -or
        -not [int]::TryParse([string]$duration, [ref]$durationValue) -or
        -not [double]::TryParse([string]$used, [ref]$usedValueRaw) -or
        $durationValue -le 0 -or $usedValueRaw -lt 0 -or
        [double]::IsNaN($usedValueRaw) -or [double]::IsInfinity($usedValueRaw)) { return [pscustomobject]$result }
    $result.Recognized = $true
    $result.Duration = $durationValue

    $resetUnix = 0L
    if ($null -ne $reset) { [void][long]::TryParse([string]$reset, [ref]$resetUnix) }
    $nowUnix = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
    if ($resetUnix -gt 0 -and $resetUnix -le $nowUnix) { return [pscustomobject]$result }

    $boundedUsed = [math]::Min(100.0, [math]::Max(0.0, $usedValueRaw))
    $usedValue = [int][math]::Round($boundedUsed, [MidpointRounding]::AwayFromZero)
    $result.Availability = 'Available'
    $result.Remaining = 100 - $usedValue
    if ($resetUnix -gt 0) {
        $result.ResetAtUnix = $resetUnix
        try { $result.ResetAt = [DateTimeOffset]::FromUnixTimeSeconds($resetUnix).ToLocalTime().ToString('yyyy-MM-dd HH:mm:ss') } catch {}
    }
    return [pscustomobject]$result
}

function Convert-RateLimits {
    param($RateLimits, [string]$Source, [long]$TimestampUnix, [switch]$ExplicitCodex)

    if ($TimestampUnix -le 0 -or $TimestampUnix -gt ([DateTimeOffset]::UtcNow.ToUnixTimeSeconds() + 60)) { return $null }
    $empty = $false
    foreach ($name in @('limitId', 'limit_id')) {
        $id = Get-PropertyValue $RateLimits @($name)
        if ($null -ne $id -and $id -cne 'codex') {
            if (-not $ExplicitCodex) { return $null }
            $RateLimits = $null
            break
        }
    }
    if ($null -ne $RateLimits) {
        $empty = $null -ne $RateLimits.PSObject.Properties['primary'] -and $null -eq $RateLimits.primary -and
            $null -ne $RateLimits.PSObject.Properties['secondary'] -and $null -eq $RateLimits.secondary
    }
    $fiveHour = [pscustomobject]@{ Availability = 'NotProvided'; Remaining = $null; ResetAt = $null }
    $weekly = [pscustomobject]@{ Availability = 'NotProvided'; Remaining = $null; ResetAt = $null }
    $recognizedWindow = $false
    foreach ($windowName in @('primary', 'secondary')) {
        $window = Get-PropertyValue $RateLimits @($windowName)
        if ($null -eq $window) { continue }
        $duration = Get-PropertyValue $window @('windowDurationMins', 'window_duration_mins', 'windowMinutes', 'window_minutes')
        $converted = Convert-QuotaWindow $window
        if ($converted.Duration -eq 300) { $fiveHour = $converted; $recognizedWindow = $recognizedWindow -or $converted.Recognized }
        if ($converted.Duration -eq 10080) { $weekly = $converted; $recognizedWindow = $recognizedWindow -or $converted.Recognized }
    }

    if (-not $recognizedWindow -and -not $empty -and -not $ExplicitCodex) { return $null }
    return [pscustomobject]@{
        Source = $Source
        TimestampUnix = $TimestampUnix
        FiveHour = $fiveHour
        Weekly = $weekly
    }
}

function Wait-RpcResponse {
    param([System.Diagnostics.Process]$Process, [string]$Id, [datetime]$Deadline)

    while ([datetime]::UtcNow -lt $Deadline) {
        if ($Process.HasExited) { return $null }
        $task = $Process.StandardOutput.ReadLineAsync()
        while (-not $task.IsCompleted -and [datetime]::UtcNow -lt $Deadline) {
            [void]$task.Wait(100)
        }
        if (-not $task.IsCompleted) { return $null }
        $line = $task.Result
        if ($null -eq $line) { return $null }
        try {
            $message = $line | ConvertFrom-Json -ErrorAction Stop
            if ([string](Get-PropertyValue $message @('id')) -eq $Id) { return $message }
        }
        catch {
            # Non-JSON process output is intentionally ignored and never printed.
        }
    }
    return $null
}

function Read-AppServerSnapshot {
    param([string]$CodexCommand)

    $startInfo = [System.Diagnostics.ProcessStartInfo]::new()
    $startInfo.FileName = $CodexCommand
    $startInfo.Arguments = 'app-server --stdio'
    $startInfo.UseShellExecute = $false
    $startInfo.CreateNoWindow = $true
    $startInfo.RedirectStandardInput = $true
    $startInfo.RedirectStandardOutput = $true
    $startInfo.RedirectStandardError = $true

    $process = [System.Diagnostics.Process]::new()
    $process.StartInfo = $startInfo
    $started = $false
    try {
        $started = $process.Start()
        if (-not $started) {
            $script:AppServerStatus = 'start-failed'
            return $null
        }
        $process.BeginErrorReadLine()
        $deadline = [datetime]::UtcNow.AddSeconds(8)
        $process.StandardInput.WriteLine('{"id":"initialize_1","method":"initialize","params":{"clientInfo":{"name":"TokenMonitorDiagnostic","version":"1.0"}}}')
        $process.StandardInput.Flush()
        $initialize = Wait-RpcResponse $process 'initialize_1' $deadline
        if ($null -eq $initialize) {
            $script:AppServerStatus = 'initialize-no-response'
            return $null
        }
        if ($null -ne (Get-PropertyValue $initialize @('error'))) {
            $script:AppServerStatus = 'initialize-rejected'
            return $null
        }

        $script:AppServerInitialized = $true
        $process.StandardInput.WriteLine('{"method":"initialized","params":{}}')
        $process.StandardInput.WriteLine('{"id":"rate_limits_read_1","method":"account/rateLimits/read","params":{}}')
        $process.StandardInput.Flush()
        $response = Wait-RpcResponse $process 'rate_limits_read_1' $deadline
        if ($null -eq $response) {
            $script:AppServerStatus = 'rate-limits-no-response'
            return $null
        }
        if ($null -ne (Get-PropertyValue $response @('error'))) {
            $script:AppServerStatus = 'rate-limits-rejected'
            return $null
        }

        $result = Get-PropertyValue $response @('result')
        $rateLimits = $null
        $byId = Get-PropertyValue $result @('rateLimitsByLimitId')
        $explicit = $null -ne $byId -and $null -ne $byId.PSObject.Properties['codex']
        if ($explicit) { $rateLimits = Get-PropertyValue $byId @('codex') }
        else { $rateLimits = Get-PropertyValue $result @('rateLimits', 'rate_limits') }
        $snapshot = Convert-RateLimits $rateLimits 'app-server' ([DateTimeOffset]::UtcNow.ToUnixTimeSeconds()) -ExplicitCodex:$explicit
        if ($null -eq $snapshot) {
            $script:AppServerStatus = 'no-recognized-windows'
            return $null
        }
        $script:AppServerStatus = 'available'
        return $snapshot
    }
    catch {
        $script:AppServerStatus = 'internal-failure'
        return $null
    }
    finally {
        if ($started) {
            try { $process.StandardInput.Close() } catch {}
            try {
                if (-not $process.HasExited) { $process.Kill() }
            }
            catch {}
        }
        $process.Dispose()
    }
}

function Read-LatestSnapshotFromFiles {
    param([object[]]$Files, [string]$Source)

    $latest = $null
    foreach ($file in ($Files | Sort-Object LastWriteTimeUtc -Descending)) {
        if ([datetime]::UtcNow -ge $script:LocalScanDeadline) { return $latest }
        try {
            $stream = [IO.File]::Open($file.FullName, [IO.FileMode]::Open, [IO.FileAccess]::Read, [IO.FileShare]::ReadWrite)
            try {
                $start = [math]::Max(0L, $stream.Length - 8MB)
                [void]$stream.Seek($start, [IO.SeekOrigin]::Begin)
                $reader = [IO.StreamReader]::new($stream, [Text.Encoding]::UTF8, $true, 4096, $true)
                try { $lines = $reader.ReadToEnd() -split "`r?`n" } finally { $reader.Dispose() }
            }
            finally { $stream.Dispose() }

            for ($index = $lines.Count - 1; $index -ge 0; $index--) {
                if ([datetime]::UtcNow -ge $script:LocalScanDeadline) { return $latest }
                $line = $lines[$index]
                if (-not $line.Contains('"rate_limits"')) { continue }
                try { $event = $line | ConvertFrom-Json -ErrorAction Stop } catch { continue }
                $payload = Get-PropertyValue $event @('payload')
                if ([string](Get-PropertyValue $payload @('type')) -ne 'token_count') { continue }
                $rateLimits = Get-PropertyValue $payload @('rate_limits')
                if ($null -eq $rateLimits) { continue }
                try { $timestamp = [DateTimeOffset]::Parse([string](Get-PropertyValue $event @('timestamp'))).ToUnixTimeSeconds() } catch { continue }
                $candidate = Convert-RateLimits $rateLimits $Source $timestamp
                if ($null -ne $candidate) {
                    if ($null -eq $latest -or $candidate.TimestampUnix -gt $latest.TimestampUnix) { $latest = $candidate }
                }
            }
        }
        catch {
            # File and parse details are intentionally omitted from diagnostic output.
        }
    }
    return $latest
}

function Read-LocalSnapshot {
    $codexHome = if ($env:CODEX_HOME) { $env:CODEX_HOME } else { Join-Path $HOME '.codex' }
    if ([string]::IsNullOrWhiteSpace($codexHome)) { return $null }

    $sessionsDirectory = Join-Path $codexHome 'sessions'
    $activeFiles = if (Test-Path -LiteralPath $sessionsDirectory -ErrorAction SilentlyContinue) {
        @(Get-ChildItem -LiteralPath $sessionsDirectory -Filter '*.jsonl' -File -Recurse -ErrorAction SilentlyContinue)
    } else { @() }
    $snapshot = Read-LatestSnapshotFromFiles $activeFiles 'local-session'

    $archivedDirectory = Join-Path $codexHome 'archived_sessions'
    $archivedFiles = if (Test-Path -LiteralPath $archivedDirectory -ErrorAction SilentlyContinue) {
        @(Get-ChildItem -LiteralPath $archivedDirectory -Filter '*.jsonl' -File -Recurse -ErrorAction SilentlyContinue)
    } else { @() }
    $archived = Read-LatestSnapshotFromFiles $archivedFiles 'local-archived-session'
    if ($null -ne $archived -and ($null -eq $snapshot -or $archived.TimestampUnix -gt $snapshot.TimestampUnix)) {
        return $archived
    }
    return $snapshot
}

function Read-LocalSnapshotWithTimeout {
    $startInfo = [Diagnostics.ProcessStartInfo]::new()
    $startInfo.FileName = (Get-Process -Id $PID).Path
    $escapedPath = $PSCommandPath.Replace('"', '""')
    $startInfo.Arguments = "-NoProfile -ExecutionPolicy Bypass -File `"$escapedPath`" -LocalWorker"
    $startInfo.UseShellExecute = $false
    $startInfo.CreateNoWindow = $true
    $startInfo.RedirectStandardOutput = $true
    $startInfo.RedirectStandardError = $true

    $process = [Diagnostics.Process]::new()
    $process.StartInfo = $startInfo
    $started = $false
    try {
        $started = $process.Start()
        if (-not $started) {
            $script:LocalStatus = 'worker-start-failed'
            return $null
        }
        if (-not $process.WaitForExit(8000)) {
            $script:LocalStatus = 'worker-timeout'
            try { $process.Kill() } catch {}
            return $null
        }
        $safeJson = $process.StandardOutput.ReadToEnd()
        if ($process.ExitCode -ne 0 -or [string]::IsNullOrWhiteSpace($safeJson)) {
            $script:LocalStatus = 'no-valid-snapshot'
            return $null
        }
        try {
            $snapshot = $safeJson | ConvertFrom-Json -ErrorAction Stop
            $script:LocalStatus = 'available'
            return $snapshot
        }
        catch {
            $script:LocalStatus = 'invalid-worker-output'
            return $null
        }
    }
    catch {
        $script:LocalStatus = 'internal-failure'
        return $null
    }
    finally {
        if ($started) { try { if (-not $process.HasExited) { $process.Kill() } } catch {} }
        $process.Dispose()
    }
}

function Write-WindowSummary {
    param([string]$Name, $Window)

    if ($Window.Availability -ne 'Available') {
        Write-Host "$Name`: NotProvided"
        return
    }
    $resetText = if ($Window.ResetAt) { $Window.ResetAt } else { '--' }
    Write-Host "$Name`: Available, remaining $($Window.Remaining)%, reset $resetText"
}

if ($LocalWorker) {
    try {
        $script:LocalScanDeadline = [datetime]::UtcNow.AddSeconds(5)
        $workerSnapshot = Read-LocalSnapshot
        if ($null -eq $workerSnapshot) { exit 3 }
        $workerSnapshot | ConvertTo-Json -Compress -Depth 5
        exit 0
    }
    catch { exit 3 }
}

function Resolve-CodexExecutable {
    if ($CliPath) {
        if ($CliPath -match '^[A-Za-z]:[\\/](.*[\\/])?codex\.exe$' -and (Test-Path -LiteralPath $CliPath -PathType Leaf)) {
            return $CliPath
        }
        return $null
    }
    $roots = @()
    foreach ($dir in ($env:PATH -split ';')) {
        $dir = $dir.Trim('"')
        if ($dir -notmatch '^[A-Za-z]:[\\/]') { continue }
        if ([IO.File]::Exists("$dir\codex.exe")) { return "$dir\codex.exe" }
        if ([IO.File]::Exists("$dir\codex.cmd")) { $roots += $dir }
    }
    foreach ($bin in @('.local\bin', '.codex\bin')) {
        $candidate = "$env:USERPROFILE\$bin\codex.exe"
        if ([IO.File]::Exists($candidate)) { return $candidate }
    }
    $arm = $env:PROCESSOR_ARCHITECTURE -eq 'ARM64' -or $env:PROCESSOR_ARCHITEW6432 -eq 'ARM64'
    $arch = if ($arm) { 'arm64' } else { 'x64' }
    $triplet = if ($arm) { 'aarch64-pc-windows-msvc' } else { 'x86_64-pc-windows-msvc' }
    $roots += "$env:APPDATA\npm"
    foreach ($dir in $roots) {
        foreach ($pkg in @("codex\node_modules\@openai\codex-win32-$arch", "codex-win32-$arch", 'codex')) {
            foreach ($bin in @('bin', 'codex')) {
                $candidate = "$dir\node_modules\@openai\$pkg\vendor\$triplet\$bin\codex.exe"
                if ([IO.File]::Exists($candidate)) { return $candidate }
            }
        }
    }
    return $null
}

$codexCommand = Resolve-CodexExecutable
$version = 'unavailable'
if ($null -ne $codexCommand) {
    try {
        $rawVersion = [Diagnostics.FileVersionInfo]::GetVersionInfo($codexCommand).FileVersion
        if ([string]$rawVersion -match '[0-9]+(?:\.[0-9]+){1,3}') { $version = $Matches[0] } else { $version = 'available' }
    }
    catch { $version = 'available' }
}
Write-Host "Codex version: $version"
Write-Host "Codex executable: $(if ($null -eq $codexCommand) { 'unavailable' } else { 'available' })"

$script:AppServerInitialized = $false
$script:AppServerStatus = if ($Mode -eq 'Local') { 'not-requested' } elseif ($null -eq $codexCommand) { 'cli-unavailable' } else { 'not-attempted' }
$script:LocalStatus = 'not-attempted'
$snapshot = $null
if ($Mode -eq 'Auto' -and $null -ne $codexCommand) { $snapshot = Read-AppServerSnapshot $codexCommand }
Write-Host "App-server initialized: $($script:AppServerInitialized)"
Write-Host "App-server status: $($script:AppServerStatus)"
if ($null -eq $snapshot) { $snapshot = Read-LocalSnapshotWithTimeout }
Write-Host "Local status: $($script:LocalStatus)"

if ($null -eq $snapshot) {
    Write-Host 'Source: unavailable'
    if ($null -eq $codexCommand -and $Mode -eq 'Auto') {
        Write-Host 'Remediation: install the official Codex CLI or retry Local mode after a recent Codex session.'
    }
    else {
        Write-Host 'Remediation: sign in with Codex CLI, run one request, then retry Auto or Local mode.'
    }
    exit 3
}

$nowUnix = [DateTimeOffset]::UtcNow.ToUnixTimeSeconds()
$maxAge = [math]::Max(3 * $RefreshSeconds, 300)
$age = [math]::Max(0, $nowUnix - $snapshot.TimestampUnix)
$fresh = $snapshot.TimestampUnix -gt 0 -and $age -le $maxAge
Write-Host "Source: $($snapshot.Source)"
Write-Host "Freshness: $(if ($fresh) { 'current' } else { 'stale' })"
Write-WindowSummary 'CX5' $snapshot.FiveHour
Write-WindowSummary 'CXWeekly' $snapshot.Weekly

if (-not $fresh) {
    Write-Host 'Remediation: generate a current Codex session event or use Auto mode with a compatible CLI.'
    exit 4
}
exit 0
