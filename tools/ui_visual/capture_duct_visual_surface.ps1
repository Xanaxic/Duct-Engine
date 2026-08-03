param(
    [Parameter(Mandatory = $true)]
    [string]$EditorPath,

    [string[]]$LaunchArguments = @("--editor-preview"),

    [Parameter(Mandatory = $true)]
    [string]$Scenario,

    [Parameter(Mandatory = $true)]
    [string]$OutputPath,

    [ValidateSet("maximized", "restored")]
    [string]$WindowState = "maximized",

    [int]$RestoredClientWidth = 1920,
    [int]$RestoredClientHeight = 1080,
    [int]$ExpectedFramebufferWidth = 0,
    [int]$ExpectedFramebufferHeight = 0,
    [int]$ExpectedDpiPercent = 0,
    [string]$WindowTitle = "Duct Engine",
    [int]$StartupTimeoutSeconds = 30,
    [int]$StableFrameCount = 3
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

if (-not $IsWindows) {
    throw "Duct visual capture is Windows-only."
}
if ($WindowState -eq "restored" -and
    ($RestoredClientWidth -le 0 -or $RestoredClientHeight -le 0)) {
    throw "Restored client dimensions must be positive."
}
if (($ExpectedFramebufferWidth -eq 0) -ne ($ExpectedFramebufferHeight -eq 0)) {
    throw "Expected framebuffer width and height must both be zero or both be positive."
}
if ($StableFrameCount -lt 2) {
    throw "StableFrameCount must be at least two."
}

if (-not ("DuctVisualCaptureNative" -as [type])) {
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
using System.Text;

public static class DuctVisualCaptureNative
{
    private delegate bool EnumWindowsProc(IntPtr window, IntPtr parameter);

    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int Left, Top, Right, Bottom; }

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);

    [DllImport("user32.dll")]
    public static extern IntPtr GetThreadDpiAwarenessContext();

    [DllImport("user32.dll")]
    public static extern int GetAwarenessFromDpiAwarenessContext(IntPtr value);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool GetClientRect(IntPtr window, out Rect rect);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool GetWindowRect(IntPtr window, out Rect rect);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool MoveWindow(IntPtr window, int x, int y, int width, int height,
                                         bool repaint);

    [DllImport("user32.dll")]
    public static extern bool ShowWindow(IntPtr window, int command);

    [DllImport("user32.dll")]
    public static extern bool IsZoomed(IntPtr window);

    [DllImport("user32.dll")]
    public static extern uint GetDpiForWindow(IntPtr window);

    [DllImport("user32.dll")]
    public static extern bool SetCursorPos(int x, int y);

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool EnumWindows(EnumWindowsProc callback, IntPtr parameter);

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);

    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(IntPtr window);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowText(IntPtr window, StringBuilder text, int capacity);

    public static IntPtr FindTopLevelWindow(uint processId, string expectedTitle)
    {
        IntPtr found = IntPtr.Zero;
        EnumWindows((window, parameter) => {
            uint owner;
            GetWindowThreadProcessId(window, out owner);
            var title = new StringBuilder(256);
            GetWindowText(window, title, title.Capacity);
            if (owner == processId && IsWindowVisible(window) &&
                String.Equals(title.ToString(), expectedTitle, StringComparison.Ordinal))
            {
                found = window;
                return false;
            }
            return true;
        }, IntPtr.Zero);
        return found;
    }
}
"@
}

$dpiAwareness = [DuctVisualCaptureNative]::GetAwarenessFromDpiAwarenessContext(
    [DuctVisualCaptureNative]::GetThreadDpiAwarenessContext())
if ($dpiAwareness -ne 2 -and
    -not [DuctVisualCaptureNative]::SetProcessDpiAwarenessContext([IntPtr]::new(-4))) {
    $errorCode = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
    throw "Failed to enable per-monitor DPI awareness: Win32 error $errorCode."
}

Add-Type -AssemblyName System.Drawing

function Resolve-RepoPath([string]$RepoRoot, [string]$Path) {
    if ([System.IO.Path]::IsPathRooted($Path)) {
        return [System.IO.Path]::GetFullPath($Path)
    }
    return [System.IO.Path]::GetFullPath((Join-Path $RepoRoot $Path))
}

function Get-ClientSize([IntPtr]$Window) {
    $rect = New-Object DuctVisualCaptureNative+Rect
    if (-not [DuctVisualCaptureNative]::GetClientRect($Window, [ref]$rect)) {
        throw "GetClientRect failed."
    }
    return [pscustomobject]@{
        Width = $rect.Right - $rect.Left
        Height = $rect.Bottom - $rect.Top
    }
}

function Set-RestoredClientSize([IntPtr]$Window, [int]$Width, [int]$Height) {
    [DuctVisualCaptureNative]::ShowWindow($Window, 9) | Out-Null
    for ($attempt = 0; $attempt -lt 6; ++$attempt) {
        $client = Get-ClientSize $Window
        if ($client.Width -eq $Width -and $client.Height -eq $Height) {
            return
        }
        $outer = New-Object DuctVisualCaptureNative+Rect
        if (-not [DuctVisualCaptureNative]::GetWindowRect($Window, [ref]$outer)) {
            throw "GetWindowRect failed."
        }
        $outerWidth = ($outer.Right - $outer.Left) + $Width - $client.Width
        $outerHeight = ($outer.Bottom - $outer.Top) + $Height - $client.Height
        if (-not [DuctVisualCaptureNative]::MoveWindow(
                $Window, $outer.Left, $outer.Top, $outerWidth, $outerHeight, $true)) {
            throw "MoveWindow failed."
        }
        Start-Sleep -Milliseconds 50
    }
    throw "Unable to establish the requested restored client size."
}

function Wait-StableWindow([System.Diagnostics.Process]$Process, [IntPtr]$Window,
                           [string]$State, [int]$TimeoutSeconds) {
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    $previousWidth = -1
    $previousHeight = -1
    $stableSamples = 0
    while ([DateTime]::UtcNow -lt $deadline) {
        if ($Process.HasExited) {
            throw "Duct Editor exited while configuring its capture window."
        }
        if ($State -eq "maximized" -and
            -not [DuctVisualCaptureNative]::IsZoomed($Window)) {
            $stableSamples = 0
            Start-Sleep -Milliseconds 50
            continue
        }
        $client = Get-ClientSize $Window
        if ($client.Width -gt 0 -and $client.Height -gt 0 -and
            $client.Width -eq $previousWidth -and $client.Height -eq $previousHeight) {
            ++$stableSamples
        } else {
            $previousWidth = $client.Width
            $previousHeight = $client.Height
            $stableSamples = 1
        }
        if ($stableSamples -ge 6) {
            return $client
        }
        Start-Sleep -Milliseconds 50
    }
    throw "Timed out waiting for a stable $State capture window."
}

function Wait-CaptureRecord([System.Diagnostics.Process]$Process, [string]$StdoutPath,
                            [string]$ExpectedScenario, [int]$TimeoutSeconds) {
    $escapedScenario = [Regex]::Escape($ExpectedScenario)
    $pattern = "DUCT_EDITOR_VISUAL_CAPTURE_READY version=1 frame=(\d+) " +
        "scenario=${escapedScenario} width=(\d+) height=(\d+) rowTexels=(\d+) " +
        "format=([a-z0-9-]+)(?:\r?\n|$)"
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    while ([DateTime]::UtcNow -lt $deadline) {
        if (Test-Path -LiteralPath $StdoutPath) {
            try {
                $content = Get-Content -LiteralPath $StdoutPath -Raw -ErrorAction Stop
                $match = [Regex]::Match($content, $pattern)
                if ($match.Success) {
                    return [pscustomobject]@{
                        Frame = [uint64]$match.Groups[1].Value
                        Width = [int]$match.Groups[2].Value
                        Height = [int]$match.Groups[3].Value
                        RowTexels = [int]$match.Groups[4].Value
                        Format = $match.Groups[5].Value
                    }
                }
            } catch {
                # The app may be flushing the file while it is read. Retry.
            }
        }
        if ($Process.HasExited) {
            throw "Duct Editor exited before emitting a GPU capture record."
        }
        Start-Sleep -Milliseconds 50
    }
    throw "Timed out waiting for the Editor UI GPU capture record."
}

function Convert-RawCaptureToPng([string]$RawPath, [string]$PngPath, [int]$Width,
                                [int]$Height, [int]$RowTexels, [string]$Format) {
    if ($Format -notin @("bgra8-unorm", "bgra8-srgb", "rgba8-unorm", "rgba8-srgb")) {
        throw "Unsupported Editor UI capture format '$Format'."
    }
    $source = [System.IO.File]::ReadAllBytes($RawPath)
    $sourceRowBytes = $RowTexels * 4
    $expectedBytes = $sourceRowBytes * $Height
    if ($source.Length -ne $expectedBytes) {
        throw "Raw capture size mismatch: expected $expectedBytes, actual $($source.Length)."
    }

    $tightRowBytes = $Width * 4
    $pixels = [byte[]]::new($tightRowBytes * $Height)
    $rgba = $Format.StartsWith("rgba8", [StringComparison]::Ordinal)
    for ($y = 0; $y -lt $Height; ++$y) {
        $sourceOffset = $y * $sourceRowBytes
        $destinationOffset = $y * $tightRowBytes
        if (-not $rgba) {
            [Array]::Copy($source, $sourceOffset, $pixels, $destinationOffset, $tightRowBytes)
            continue
        }
        for ($x = 0; $x -lt $Width; ++$x) {
            $src = $sourceOffset + $x * 4
            $dst = $destinationOffset + $x * 4
            $pixels[$dst] = $source[$src + 2]
            $pixels[$dst + 1] = $source[$src + 1]
            $pixels[$dst + 2] = $source[$src]
            $pixels[$dst + 3] = $source[$src + 3]
        }
    }

    $containsRenderedPixel = $false
    for ($offset = 0; $offset -lt $pixels.Length; $offset += 4) {
        if ($pixels[$offset] -ne 0 -or $pixels[$offset + 1] -ne 0 -or
            $pixels[$offset + 2] -ne 0) {
            $containsRenderedPixel = $true
            break
        }
    }
    if (-not $containsRenderedPixel) {
        throw "GPU capture is entirely black; refusing invalid visual evidence."
    }

    $bitmap = [System.Drawing.Bitmap]::new(
        $Width, $Height, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    try {
        $rect = [System.Drawing.Rectangle]::new(0, 0, $Width, $Height)
        $data = $bitmap.LockBits(
            $rect, [System.Drawing.Imaging.ImageLockMode]::WriteOnly,
            [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        try {
            if ($data.Stride -ne $tightRowBytes) {
                throw "Unexpected PNG bitmap stride $($data.Stride); expected $tightRowBytes."
            }
            [System.Runtime.InteropServices.Marshal]::Copy(
                $pixels, 0, $data.Scan0, $pixels.Length)
        } finally {
            $bitmap.UnlockBits($data)
        }
        $bitmap.Save($PngPath, [System.Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $bitmap.Dispose()
    }

    $sha = [System.Security.Cryptography.SHA256]::Create()
    try {
        return [Convert]::ToHexString($sha.ComputeHash($pixels))
    } finally {
        $sha.Dispose()
    }
}

function Close-CaptureProcess([System.Diagnostics.Process]$Process) {
    if ($null -eq $Process -or $Process.HasExited) {
        return
    }
    $Process.CloseMainWindow() | Out-Null
    if (-not $Process.WaitForExit(3000)) {
        Stop-Process -Id $Process.Id -Force -ErrorAction SilentlyContinue
        $Process.WaitForExit()
    }
}

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "../..")).Path
$resolvedEditor = Resolve-RepoPath $repoRoot $EditorPath
$resolvedOutput = Resolve-RepoPath $repoRoot $OutputPath
$outputDirectory = Split-Path -Parent $resolvedOutput
New-Item -ItemType Directory -Force -Path $outputDirectory | Out-Null

$stem = [System.IO.Path]::GetFileNameWithoutExtension($resolvedOutput)
$temporaryPaths = [System.Collections.Generic.List[string]]::new()
$stableHash = $null
$lastPng = $null
$lastRecord = $null
$contractWidth = $ExpectedFramebufferWidth
$contractHeight = $ExpectedFramebufferHeight
$contractDpiPercent = $ExpectedDpiPercent

try {
    for ($captureIndex = 1; $captureIndex -le $StableFrameCount; ++$captureIndex) {
        $captureStem = "$stem-stability-$captureIndex"
        $rawPath = Join-Path $outputDirectory "$captureStem.raw"
        $pngPath = Join-Path $outputDirectory "$captureStem.png"
        $armPath = Join-Path $outputDirectory "$captureStem.arm"
        $stdoutPath = Join-Path $outputDirectory "$captureStem.out.log"
        $stderrPath = Join-Path $outputDirectory "$captureStem.err.log"
        foreach ($path in @($rawPath, $pngPath, $armPath, $stdoutPath, $stderrPath)) {
            $temporaryPaths.Add($path)
            Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
        }

        $arguments = [System.Collections.Generic.List[string]]::new()
        foreach ($argument in $LaunchArguments) {
            $arguments.Add($argument)
        }
        $arguments.Add("--editor-preview-capture-output")
        $arguments.Add($rawPath)
        $arguments.Add("--editor-preview-capture-arm-file")
        $arguments.Add($armPath)

        # Normalize hover state before process startup. A previous interactive cursor position can
        # otherwise affect the first frames even though the harness moves it again after the
        # maximized client has stabilized.
        [DuctVisualCaptureNative]::SetCursorPos([int]::MaxValue, [int]::MaxValue) | Out-Null
        $process = Start-Process -FilePath $resolvedEditor -ArgumentList $arguments `
            -WorkingDirectory $repoRoot -RedirectStandardOutput $stdoutPath `
            -RedirectStandardError $stderrPath -WindowStyle Hidden -PassThru
        try {
            $deadline = [DateTime]::UtcNow.AddSeconds($StartupTimeoutSeconds)
            $window = [IntPtr]::Zero
            while ([DateTime]::UtcNow -lt $deadline) {
                if ($process.HasExited) {
                    throw "Duct Editor exited before its capture window became ready."
                }
                $window = [DuctVisualCaptureNative]::FindTopLevelWindow(
                    $process.Id, $WindowTitle)
                if ($window -ne [IntPtr]::Zero) {
                    break
                }
                Start-Sleep -Milliseconds 50
            }
            if ($window -eq [IntPtr]::Zero) {
                throw "Timed out waiting for the Editor UI preview window."
            }

            if ($WindowState -eq "maximized") {
                [DuctVisualCaptureNative]::ShowWindow($window, 3) | Out-Null
            } else {
                Set-RestoredClientSize $window $RestoredClientWidth $RestoredClientHeight
            }
            $client = Wait-StableWindow $process $window $WindowState $StartupTimeoutSeconds
            $dpi = [DuctVisualCaptureNative]::GetDpiForWindow($window)
            $dpiPercent = [Math]::Round($dpi * 100.0 / 96.0)
            if ($contractDpiPercent -eq 0) {
                $contractDpiPercent = $dpiPercent
            } elseif ($dpiPercent -ne $contractDpiPercent) {
                throw "Capture DPI mismatch: expected ${contractDpiPercent}%, actual ${dpiPercent}%."
            }

            $outer = New-Object DuctVisualCaptureNative+Rect
            if ([DuctVisualCaptureNative]::GetWindowRect($window, [ref]$outer)) {
                [DuctVisualCaptureNative]::SetCursorPos(
                    $outer.Right + 8, $outer.Bottom + 8) | Out-Null
            }

            # The arm file is the explicit handoff: no GPU snapshot may be scheduled until the
            # harness has established and observed a stable product window.
            New-Item -ItemType File -Path $armPath -Force | Out-Null
            $record = Wait-CaptureRecord $process $stdoutPath $Scenario $StartupTimeoutSeconds
            if ($record.Width -ne $client.Width -or $record.Height -ne $client.Height) {
                throw "Captured framebuffer $($record.Width)x$($record.Height) does not match " +
                    "the stable client $($client.Width)x$($client.Height)."
            }
            if ($contractWidth -eq 0) {
                $contractWidth = $record.Width
                $contractHeight = $record.Height
            } elseif ($record.Width -ne $contractWidth -or $record.Height -ne $contractHeight) {
                throw "Capture extent mismatch: expected ${contractWidth}x${contractHeight}, " +
                    "actual $($record.Width)x$($record.Height)."
            }
            if (-not (Test-Path -LiteralPath $rawPath)) {
                throw "GPU capture record was emitted without its raw pixel file."
            }
            $hash = Convert-RawCaptureToPng $rawPath $pngPath $record.Width $record.Height `
                $record.RowTexels $record.Format
            if ($null -eq $stableHash) {
                $stableHash = $hash
            } elseif ($hash -ne $stableHash) {
                throw "GPU captures are not deterministic: expected $stableHash, actual $hash."
            }
            $lastPng = $pngPath
            $lastRecord = $record
        } finally {
            Close-CaptureProcess $process
            $process.Dispose()
        }
    }

    Copy-Item -LiteralPath $lastPng -Destination $resolvedOutput -Force
    Write-Output "Stable GPU capture: $resolvedOutput"
    $summaryFormat = "Window: {0}; framebuffer: {1}x{2}; DPI: {3}%; frame: {4}; " +
        "format: {5}; SHA256: {6}"
    Write-Output ($summaryFormat -f $WindowState, $lastRecord.Width, $lastRecord.Height,
        $contractDpiPercent, $lastRecord.Frame, $lastRecord.Format, $stableHash)
} finally {
    foreach ($path in $temporaryPaths) {
        Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
    }
}
