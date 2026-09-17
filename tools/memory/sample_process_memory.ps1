# sample_process_memory.ps1 - record external process memory/CPU samples as UTF-8 JSONL.
#
# The script runs as its own process and reads the target only through
# Get-Process, so the observed process is never instrumented. wallClockMsUtc is
# Unix epoch milliseconds in UTC and matches the in-engine memory sample clock;
# the default directory is the same build/verification/memory-observation used
# by the in-engine sampler (samples.*.jsonl). -DurationSeconds 0 and
# -SampleCount 0 both mean "no limit", so the run ends when the target exits.
#
# Usage:
#   .\tools\memory\sample_process_memory.ps1 -ProcessId 12345
#   .\tools\memory\sample_process_memory.ps1 -ProcessId 12345 -DurationSeconds 600
#   .\tools\memory\sample_process_memory.ps1 -ProcessId 12345 -SampleCount 120 -IntervalSeconds 0.5
#   .\tools\memory\sample_process_memory.ps1 -ProcessId 12345 `
#       -OutputPath build\verification\memory-observation\editor.jsonl
#
# Output (relative -OutputPath resolves against the repository root; the default
# names the file after the target and the UTC start time):
#   {"type":"sample","wallClockMsUtc":...,"pid":...,"privateBytes":...,"workingSetBytes":...,
#    "handleCount":...,"threadCount":...,"cpuTotalMs":...}
#   {"type":"status","wallClockMsUtc":...,"pid":...,"status":"unavailable|exited","reason":"..."}
#   {"type":"summary","wallClockMsUtc":...,"pid":...,"samples":...,"missingSamples":...,
#    "writeFailures":...,"rotationCount":...,"endReason":"...","intervalSeconds":...,
#    "firstSampleWallClockMsUtc":...,"lastSampleWallClockMsUtc":...,"outputFiles":[...]}
#
# Fields a platform cannot provide are null, never a fabricated zero. The active
# file is capped at -MaxFileBytes (default 8 MiB); when it fills, the previous
# file is kept next to it with a ".1" suffix. That is a 2 x 8 MiB ring: the
# oldest file is dropped when the ring wraps, and no JSONL line is split.
#
# Exit codes: 0 = at least one sample; 2 = target never observed (not found or
# exited before the first sample); 3 = output file not writable.

param(
    [Parameter(Mandatory = $true, Position = 0)]
    [ValidateRange(1, 2147483647)]
    [int]$ProcessId,

    [ValidateRange(0.01, 3600.0)]
    [double]$IntervalSeconds = 1.0,

    [ValidateRange(0.0, 86400.0)]
    [double]$DurationSeconds = 0.0,

    [ValidateRange(0, 1000000)]
    [int]$SampleCount = 0,

    [string]$OutputPath = '',

    [ValidateRange(256, 1073741824)]
    [long]$MaxFileBytes = 8388608
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

function Resolve-RepoPath {
    param([Parameter(Mandatory = $true)][string]$Path)

    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }

    return [System.IO.Path]::GetFullPath((Join-Path $repoRoot $Path))
}

function Get-PositiveProcessValue {
    param(
        [Parameter(Mandatory = $true)][System.Diagnostics.Process]$Process,
        [Parameter(Mandatory = $true)][string]$Property
    )

    try {
        $value = [long]$Process.$Property
    } catch {
        return $null
    }

    if ($value -le 0) {
        return $null
    }

    return $value
}

function Get-ThreadCount {
    param([Parameter(Mandatory = $true)][System.Diagnostics.Process]$Process)

    try {
        $count = [int]$Process.Threads.Count
    } catch {
        return $null
    }

    if ($count -le 0) {
        return $null
    }

    return $count
}

function Get-CpuTotalMilliseconds {
    param([Parameter(Mandatory = $true)][System.Diagnostics.Process]$Process)

    try {
        $total = $Process.TotalProcessorTime
    } catch {
        return $null
    }

    if ($null -eq $total) {
        return $null
    }

    return [Math]::Round($total.TotalMilliseconds, 1)
}

function Read-ProcessSample {
    param(
        [Parameter(Mandatory = $true)][int]$TargetProcessId,
        [Parameter(Mandatory = $true)][bool]$HadPreviousSample
    )

    $process = $null
    try {
        $process = [System.Diagnostics.Process]::GetProcessById($TargetProcessId)
    } catch [System.ArgumentException] {
        $reason = if ($HadPreviousSample) { 'process-exited' } else { 'process-not-found' }
        return [pscustomobject]@{ Kind = 'exited'; Reason = $reason }
    } catch {
        return [pscustomobject]@{ Kind = 'unavailable'; Reason = $_.Exception.Message }
    }

    try {
        try {
            if ($process.HasExited) {
                return [pscustomobject]@{ Kind = 'exited'; Reason = 'process-exited' }
            }
        } catch {
            return [pscustomobject]@{
                Kind = 'unavailable'
                Reason = "process state read failed: $($_.Exception.Message)"
            }
        }

        $privateBytes = Get-PositiveProcessValue -Process $process -Property 'PrivateMemorySize64'
        $workingSetBytes = Get-PositiveProcessValue -Process $process -Property 'WorkingSet64'
        $handleCount = Get-PositiveProcessValue -Process $process -Property 'HandleCount'

        return [pscustomobject]@{
            Kind = 'sample'
            PrivateBytes = $privateBytes
            WorkingSetBytes = $workingSetBytes
            HandleCount = $handleCount
            ThreadCount = Get-ThreadCount -Process $process
            CpuTotalMs = Get-CpuTotalMilliseconds -Process $process
        }
    } finally {
        $process.Dispose()
    }
}

$utcStamp = [DateTime]::UtcNow.ToString(
    'yyyyMMdd-HHmmss-fff',
    [System.Globalization.CultureInfo]::InvariantCulture)
if ([string]::IsNullOrWhiteSpace($OutputPath)) {
    $OutputPath = "build/verification/memory-observation/process-$ProcessId-$utcStamp.jsonl"
}

$script:activePath = Resolve-RepoPath -Path $OutputPath
$outputDirectory = Split-Path -Parent $script:activePath
$script:rotatedPath = [System.IO.Path]::Combine(
    $outputDirectory,
    [System.IO.Path]::GetFileNameWithoutExtension($script:activePath) + '.1' +
        [System.IO.Path]::GetExtension($script:activePath))

$script:outputWriter = $null
$script:rotationCount = 0
$script:writeFailures = 0
$script:writeWarningIssued = $false

function Open-OutputWriter {
    $script:outputWriter = [System.IO.StreamWriter]::new(
        $script:activePath,
        $false,
        [System.Text.UTF8Encoding]::new($false))
    $script:outputWriter.AutoFlush = $true
}

function Rotate-Output {
    $script:outputWriter.Dispose()
    if (Test-Path -LiteralPath $script:rotatedPath) {
        Remove-Item -LiteralPath $script:rotatedPath -Force
    }
    Move-Item -LiteralPath $script:activePath -Destination $script:rotatedPath
    $script:rotationCount += 1
    Open-OutputWriter
}

function Write-JsonLine {
    param([Parameter(Mandatory = $true)][System.Collections.IDictionary]$Record)

    $line = ConvertTo-Json -InputObject $Record -Compress -Depth 4
    $lineBytes = [System.Text.Encoding]::UTF8.GetByteCount($line) + 1

    try {
        if ($script:outputWriter.BaseStream.Position -gt 0 -and
            ($script:outputWriter.BaseStream.Position + $lineBytes) -gt $MaxFileBytes) {
            Rotate-Output
        }
        $script:outputWriter.WriteLine($line)
        return $true
    } catch {
        $script:writeFailures += 1
        if (-not $script:writeWarningIssued) {
            $writeWarning = "sample_process_memory: output write failed: {0}" -f `
                $_.Exception.Message
            Write-Warning $writeWarning
            $script:writeWarningIssued = $true
        }
        try {
            if ($null -ne $script:outputWriter) {
                $script:outputWriter.Dispose()
            }
        } catch {
        }
        try {
            Open-OutputWriter
        } catch {
        }
        return $false
    }
}

try {
    New-Item -ItemType Directory -Path $outputDirectory -Force | Out-Null
    Open-OutputWriter
} catch {
    $openFailure = "sample_process_memory: cannot open output file '{0}': {1}" -f `
        $script:activePath, $_.Exception.Message
    [Console]::Error.WriteLine($openFailure)
    exit 3
}

$stopwatch = [System.Diagnostics.Stopwatch]::StartNew()
$sampleTotal = 0
$missingTotal = 0
$firstSampleWallClockMsUtc = $null
$lastSampleWallClockMsUtc = $null
$endReason = 'interrupted'

try {
    while ($true) {
        $wallClockMsUtc = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
        $reading = Read-ProcessSample -TargetProcessId $ProcessId `
            -HadPreviousSample ($sampleTotal -gt 0)

        if ($reading.Kind -eq 'sample') {
            [void](Write-JsonLine -Record ([ordered]@{
                        type = 'sample'
                        wallClockMsUtc = $wallClockMsUtc
                        pid = $ProcessId
                        privateBytes = $reading.PrivateBytes
                        workingSetBytes = $reading.WorkingSetBytes
                        handleCount = $reading.HandleCount
                        threadCount = $reading.ThreadCount
                        cpuTotalMs = $reading.CpuTotalMs
                    }))
            $sampleTotal += 1
            if ($null -eq $firstSampleWallClockMsUtc) {
                $firstSampleWallClockMsUtc = $wallClockMsUtc
            }
            $lastSampleWallClockMsUtc = $wallClockMsUtc

            if ($SampleCount -gt 0 -and $sampleTotal -ge $SampleCount) {
                $endReason = 'sample-count-reached'
                break
            }
        } else {
            $statusText = if ($reading.Kind -eq 'exited') { 'exited' } else { 'unavailable' }
            [void](Write-JsonLine -Record ([ordered]@{
                        type = 'status'
                        wallClockMsUtc = $wallClockMsUtc
                        pid = $ProcessId
                        status = $statusText
                        reason = $reading.Reason
                    }))
            $missingTotal += 1

            if ($reading.Kind -eq 'exited') {
                $endReason = 'process-exited'
                break
            }
        }

        if ($DurationSeconds -gt 0.0 -and $stopwatch.Elapsed.TotalSeconds -ge $DurationSeconds) {
            $endReason = 'duration-reached'
            break
        }

        $sleepMilliseconds = [int][Math]::Round($IntervalSeconds * 1000.0)
        if ($DurationSeconds -gt 0.0) {
            $remainingMilliseconds = [int][Math]::Round(
                ($DurationSeconds - $stopwatch.Elapsed.TotalSeconds) * 1000.0)
            if ($remainingMilliseconds -lt $sleepMilliseconds) {
                $sleepMilliseconds = [Math]::Max(1, $remainingMilliseconds)
            }
        }
        Start-Sleep -Milliseconds $sleepMilliseconds
    }
} finally {
    $outputFiles = @()
    foreach ($candidate in @($script:activePath, $script:rotatedPath)) {
        if (Test-Path -LiteralPath $candidate) {
            $outputFiles += $candidate
        }
    }

    $summary = [ordered]@{
        type = 'summary'
        wallClockMsUtc = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
        pid = $ProcessId
        samples = $sampleTotal
        missingSamples = $missingTotal
        writeFailures = $script:writeFailures
        rotationCount = $script:rotationCount
        endReason = $endReason
        intervalSeconds = $IntervalSeconds
        firstSampleWallClockMsUtc = $firstSampleWallClockMsUtc
        lastSampleWallClockMsUtc = $lastSampleWallClockMsUtc
        outputFiles = $outputFiles
    }

    if (-not (Write-JsonLine -Record $summary)) {
        $summaryFailure = 'sample_process_memory: summary line not written to {0}: {1}' -f `
            $script:activePath, (ConvertTo-Json -InputObject $summary -Compress)
        [Console]::Error.WriteLine($summaryFailure)
    }

    if ($null -ne $script:outputWriter) {
        $script:outputWriter.Dispose()
    }
}

if ($sampleTotal -eq 0) {
    exit 2
}

exit 0
