param(
    [ValidateRange(1, 86400)]
    [int]$TimeoutSeconds = 900,

    [ValidateRange(1, 86400)]
    [int]$IdleTimeoutSeconds = 90,

    [ValidateRange(1, 3600)]
    [int]$HeartbeatSeconds = 15,

    [ValidateRange(1, 1000)]
    [int]$TailLines = 80,

    [string]$LogDirectory = '',

    [Parameter(Mandatory = $true, Position = 0, ValueFromRemainingArguments = $true)]
    [string[]]$Command
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

function Format-Elapsed {
    param([TimeSpan]$Elapsed)

    if ($Elapsed.TotalHours -ge 1) {
        return '{0:00}:{1:00}:{2:00}' -f [int]$Elapsed.TotalHours, $Elapsed.Minutes, $Elapsed.Seconds
    }

    return '{0:00}:{1:00}' -f [int]$Elapsed.TotalMinutes, $Elapsed.Seconds
}

function Write-NewOutput {
    param(
        [string]$Text,
        [string]$Prefix
    )

    if ([string]::IsNullOrEmpty($Text)) {
        return
    }

    $lines = $Text -split "`r?`n"
    foreach ($line in $lines) {
        if ($line.Length -eq 0) {
            continue
        }

        if ([string]::IsNullOrEmpty($Prefix)) {
            Write-Output $line
        } else {
            Write-Output "$Prefix$line"
        }
        $script:lastOutputAt = Get-Date
        $script:lastHeartbeatAt = $script:lastOutputAt
    }
}

function Receive-StreamChunk {
    param(
        [System.Threading.Tasks.Task[int]]$ReadTask,
        [System.IO.Stream]$Stream,
        [byte[]]$Buffer,
        [System.Text.Encoding]$Encoding,
        [System.IO.StreamWriter]$Writer,
        [ref]$Done,
        [ref]$NewText
    )

    if ($Done.Value -or $null -eq $ReadTask -or -not $ReadTask.IsCompleted) {
        return $ReadTask
    }

    $bytesRead = $ReadTask.GetAwaiter().GetResult()
    if ($bytesRead -le 0) {
        $Done.Value = $true
        return $null
    }

    $text = $Encoding.GetString($Buffer, 0, $bytesRead)
    $Writer.Write($text)
    $Writer.Flush()
    $NewText.Value = $text

    return $Stream.ReadAsync($Buffer, 0, $Buffer.Length)
}

function Stop-ProcessTree {
    param([int]$ProcessId)

    $taskkill = Get-Command taskkill.exe -ErrorAction SilentlyContinue
    if ($null -ne $taskkill) {
        $taskkillOutput = & $taskkill.Source /PID $ProcessId /T /F 2>&1
        if ($LASTEXITCODE -eq 0) {
            return
        }

        foreach ($line in $taskkillOutput) {
            Write-Output "[watchdog] taskkill: $line"
        }
    }

    Stop-Process -Id $ProcessId -Force -ErrorAction SilentlyContinue
}

function Write-ProcessSnapshot {
    $names = @('cmake', 'ctest', 'ninja', 'cl', 'link', 'lib', 'cmd', 'powershell', 'pwsh', 'mspdbsrv')
    $processes = Get-Process -ErrorAction SilentlyContinue |
        Where-Object { $names -contains $_.ProcessName } |
        Sort-Object ProcessName, Id

    if ($null -eq $processes -or $processes.Count -eq 0) {
        Write-Output '[watchdog] process snapshot: no build-related processes found'
        return
    }

    Write-Output '[watchdog] process snapshot:'
    foreach ($item in $processes) {
        $cpu = if ($null -eq $item.CPU) { 'n/a' } else { '{0:n2}' -f $item.CPU }
        $path = if ([string]::IsNullOrWhiteSpace($item.Path)) { '<unknown>' } else { $item.Path }
        Write-Output ('[watchdog]   {0} pid={1} cpu={2} path={3}' -f `
                $item.ProcessName, $item.Id, $cpu, $path)
    }
}

function Get-PowerShellHostPath {
    $currentProcess = Get-Process -Id $PID -ErrorAction SilentlyContinue
    if ($null -ne $currentProcess -and -not [string]::IsNullOrWhiteSpace($currentProcess.Path)) {
        return $currentProcess.Path
    }

    $pwsh = Get-Command pwsh.exe -ErrorAction SilentlyContinue
    if ($null -ne $pwsh) {
        return $pwsh.Source
    }

    return (Get-Command powershell.exe -ErrorAction Stop).Source
}

function Remove-CommandPrefix {
    param(
        [Parameter(Mandatory = $true)][string[]]$Items,
        [Parameter(Mandatory = $true)][int]$Count
    )

    if ($Items.Count -le $Count) {
        return @()
    }

    return $Items[$Count..($Items.Count - 1)]
}

while ($Command.Count -gt 0) {
    $consumed = $false
    switch ($Command[0]) {
        '-TimeoutSeconds' {
            if ($Command.Count -lt 2) {
                throw 'Missing value for -TimeoutSeconds.'
            }
            $TimeoutSeconds = [int]$Command[1]
            $Command = Remove-CommandPrefix -Items $Command -Count 2
            $consumed = $true
        }
        '-IdleTimeoutSeconds' {
            if ($Command.Count -lt 2) {
                throw 'Missing value for -IdleTimeoutSeconds.'
            }
            $IdleTimeoutSeconds = [int]$Command[1]
            $Command = Remove-CommandPrefix -Items $Command -Count 2
            $consumed = $true
        }
        '-HeartbeatSeconds' {
            if ($Command.Count -lt 2) {
                throw 'Missing value for -HeartbeatSeconds.'
            }
            $HeartbeatSeconds = [int]$Command[1]
            $Command = Remove-CommandPrefix -Items $Command -Count 2
            $consumed = $true
        }
        '-TailLines' {
            if ($Command.Count -lt 2) {
                throw 'Missing value for -TailLines.'
            }
            $TailLines = [int]$Command[1]
            $Command = Remove-CommandPrefix -Items $Command -Count 2
            $consumed = $true
        }
        '-LogDirectory' {
            if ($Command.Count -lt 2) {
                throw 'Missing value for -LogDirectory.'
            }
            $LogDirectory = $Command[1]
            $Command = Remove-CommandPrefix -Items $Command -Count 2
            $consumed = $true
        }
    }

    if (-not $consumed) {
        break
    }
}

if ($Command.Count -gt 0 -and $Command[0] -eq '--') {
    $Command = $Command[1..($Command.Count - 1)]
}

if ($Command.Count -eq 0) {
    throw 'Missing command to run.'
}

if ($IdleTimeoutSeconds -gt $TimeoutSeconds) {
    throw 'IdleTimeoutSeconds must be less than or equal to TimeoutSeconds.'
}

$repoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($LogDirectory)) {
    $LogDirectory = Join-Path $repoRoot 'build\watchdog-logs'
}

# PowerShell's location can differ from the process directory used by .NET APIs.
$LogDirectory = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($LogDirectory)
New-Item -ItemType Directory -Path $LogDirectory -Force | Out-Null

$commandPath = $Command[0]
$commandArgs = @()
if ($Command.Count -gt 1) {
    $commandArgs = $Command[1..($Command.Count - 1)]
}

$stamp = Get-Date -Format 'yyyyMMdd-HHmmss'
$safeName = [System.IO.Path]::GetFileNameWithoutExtension($commandPath)
if ([string]::IsNullOrWhiteSpace($safeName)) {
    $safeName = 'command'
}
$safeName = $safeName -replace '[^A-Za-z0-9_.-]', '_'
$stdoutLog = Join-Path $LogDirectory "$stamp-$safeName.out.log"
$stderrLog = Join-Path $LogDirectory "$stamp-$safeName.err.log"
$stdinFile = Join-Path $LogDirectory "$stamp-$safeName.stdin.txt"
$commandArgsJson = Join-Path $LogDirectory "$stamp-$safeName.args.json"
Set-Content -LiteralPath $stdinFile -Value '' -NoNewline

if ($commandPath.EndsWith('.ps1', [System.StringComparison]::OrdinalIgnoreCase)) {
    $scriptPath = $commandPath
    if (-not [System.IO.Path]::IsPathRooted($scriptPath)) {
        $scriptPath = Join-Path (Get-Location) $scriptPath
    }

    $filePath = Get-PowerShellHostPath
    if ([System.IO.Path]::GetFileName($scriptPath) -ieq 'with_msvc_env.ps1') {
        ConvertTo-Json -InputObject $commandArgs -Compress |
            Set-Content -LiteralPath $commandArgsJson -NoNewline
        $processArgs = @(
            '-NoProfile',
            '-ExecutionPolicy',
            'Bypass',
            '-File',
            $scriptPath,
            '-CommandArgsJson',
            $commandArgsJson)
    } else {
        $processArgs = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', $scriptPath) + $commandArgs
    }
} else {
    $filePath = $commandPath
    $processArgs = $commandArgs
}

$displayCommand = @($filePath) + $processArgs
Write-Output ('[watchdog] start: {0}' -f ($displayCommand -join ' '))
Write-Output ('[watchdog] timeout={0}s idle-timeout={1}s heartbeat={2}s' -f `
        $TimeoutSeconds, $IdleTimeoutSeconds, $HeartbeatSeconds)
Write-Output ('[watchdog] stdout: {0}' -f $stdoutLog)
Write-Output ('[watchdog] stderr: {0}' -f $stderrLog)

$startedAt = Get-Date
$script:lastOutputAt = $startedAt
$script:lastHeartbeatAt = $startedAt
$watchdogExitCode = $null
$stdoutWriter = [System.IO.StreamWriter]::new($stdoutLog, $false, [System.Text.UTF8Encoding]::new($false))
$stderrWriter = [System.IO.StreamWriter]::new($stderrLog, $false, [System.Text.UTF8Encoding]::new($false))
$stdoutWriter.AutoFlush = $true
$stderrWriter.AutoFlush = $true

$processInfo = [System.Diagnostics.ProcessStartInfo]::new()
$processInfo.FileName = $filePath
$processInfo.WorkingDirectory = (Get-Location).ProviderPath
foreach ($argument in $processArgs) {
    [void]$processInfo.ArgumentList.Add($argument)
}
$processInfo.UseShellExecute = $false
$processInfo.RedirectStandardInput = $true
$processInfo.RedirectStandardOutput = $true
$processInfo.RedirectStandardError = $true
$processInfo.CreateNoWindow = $true

$process = [System.Diagnostics.Process]::new()
$process.StartInfo = $processInfo

[void]$process.Start()
$process.StandardInput.Close()
$outputEncoding = [System.Text.Encoding]::Default
$stdoutBuffer = [byte[]]::new(8192)
$stderrBuffer = [byte[]]::new(8192)
$stdoutDone = $false
$stderrDone = $false
$stdoutReadTask = $process.StandardOutput.BaseStream.ReadAsync($stdoutBuffer, 0, $stdoutBuffer.Length)
$stderrReadTask = $process.StandardError.BaseStream.ReadAsync($stderrBuffer, 0, $stderrBuffer.Length)

while (-not $process.HasExited) {
    Start-Sleep -Milliseconds 250
    $now = Get-Date

    $newStdout = ''
    $newStderr = ''
    $stdoutReadTask = Receive-StreamChunk `
        -ReadTask $stdoutReadTask `
        -Stream $process.StandardOutput.BaseStream `
        -Buffer $stdoutBuffer `
        -Encoding $outputEncoding `
        -Writer $stdoutWriter `
        -Done ([ref]$stdoutDone) `
        -NewText ([ref]$newStdout)
    $stderrReadTask = Receive-StreamChunk `
        -ReadTask $stderrReadTask `
        -Stream $process.StandardError.BaseStream `
        -Buffer $stderrBuffer `
        -Encoding $outputEncoding `
        -Writer $stderrWriter `
        -Done ([ref]$stderrDone) `
        -NewText ([ref]$newStderr)
    Write-NewOutput -Text $newStdout -Prefix ''
    Write-NewOutput -Text $newStderr -Prefix '[stderr] '

    $elapsedSeconds = ($now - $startedAt).TotalSeconds
    $idleSeconds = ($now - $script:lastOutputAt).TotalSeconds

    if ($elapsedSeconds -ge $TimeoutSeconds) {
        Write-Output ('[watchdog] timeout after {0}; stopping process tree pid={1}' -f `
                (Format-Elapsed ($now - $startedAt)), $process.Id)
        Write-ProcessSnapshot
        Stop-ProcessTree -ProcessId $process.Id
        if (-not $process.WaitForExit(5000)) {
            Write-Output ('[watchdog] process still alive after termination request pid={0}' -f $process.Id)
        }
        $watchdogExitCode = 124
        break
    }

    if ($idleSeconds -ge $IdleTimeoutSeconds) {
        Write-Output ('[watchdog] no output for {0}; stopping process tree pid={1}' -f `
                (Format-Elapsed ($now - $script:lastOutputAt)), $process.Id)
        Write-ProcessSnapshot
        Stop-ProcessTree -ProcessId $process.Id
        if (-not $process.WaitForExit(5000)) {
            Write-Output ('[watchdog] process still alive after termination request pid={0}' -f $process.Id)
        }
        $watchdogExitCode = 125
        break
    }

    if (($now - $script:lastHeartbeatAt).TotalSeconds -ge $HeartbeatSeconds) {
        Write-Output ('[watchdog] still running elapsed={0} idle={1} pid={2}' -f `
                (Format-Elapsed ($now - $startedAt)),
                (Format-Elapsed ($now - $script:lastOutputAt)),
                $process.Id)
        $script:lastHeartbeatAt = $now
    }
}

$process.WaitForExit()
while (-not $stdoutDone -or -not $stderrDone) {
    $newStdout = ''
    $newStderr = ''
    $stdoutReadTask = Receive-StreamChunk `
        -ReadTask $stdoutReadTask `
        -Stream $process.StandardOutput.BaseStream `
        -Buffer $stdoutBuffer `
        -Encoding $outputEncoding `
        -Writer $stdoutWriter `
        -Done ([ref]$stdoutDone) `
        -NewText ([ref]$newStdout)
    $stderrReadTask = Receive-StreamChunk `
        -ReadTask $stderrReadTask `
        -Stream $process.StandardError.BaseStream `
        -Buffer $stderrBuffer `
        -Encoding $outputEncoding `
        -Writer $stderrWriter `
        -Done ([ref]$stderrDone) `
        -NewText ([ref]$newStderr)
    Write-NewOutput -Text $newStdout -Prefix ''
    Write-NewOutput -Text $newStderr -Prefix '[stderr] '
    if (($null -ne $stdoutReadTask -and -not $stdoutReadTask.IsCompleted) -or `
        ($null -ne $stderrReadTask -and -not $stderrReadTask.IsCompleted)) {
        Start-Sleep -Milliseconds 50
    }
}
$stdoutWriter.Dispose()
$stderrWriter.Dispose()

if ($null -ne $watchdogExitCode) {
    $exitCode = $watchdogExitCode
} else {
    $exitCode = $process.ExitCode
}
$elapsed = Get-Date
Write-Output ('[watchdog] exit={0} elapsed={1}' -f $exitCode, (Format-Elapsed ($elapsed - $startedAt)))

if ($exitCode -ne 0) {
    Write-Output ('[watchdog] last {0} stdout lines:' -f $TailLines)
    Get-Content -LiteralPath $stdoutLog -Tail $TailLines -ErrorAction SilentlyContinue
    Write-Output ('[watchdog] last {0} stderr lines:' -f $TailLines)
    Get-Content -LiteralPath $stderrLog -Tail $TailLines -ErrorAction SilentlyContinue
}

exit $exitCode
