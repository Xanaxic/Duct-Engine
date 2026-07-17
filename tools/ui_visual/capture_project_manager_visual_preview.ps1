param(
    [Parameter(Mandatory = $true)]
    [ValidateSet(
        "projects",
        "templates-all",
        "templates-built-in",
        "templates-custom",
        "settings",
        "new-project",
        "save-template",
        "remove-project-confirmation",
        "delete-template-confirmation",
        "projects-empty",
        "recent-index-error"
    )]
    [string]$Scenario,

    [ValidateSet(100, 150)]
    [int]$DpiPercent = 100,

    [ValidateSet("restored", "maximized")]
    [string]$WindowState = "restored",

    [string]$Interaction = "none",

    [ValidateSet("none", "hover", "press", "click")]
    [string]$Action = "none",

    [string]$Target = "",
    [int]$LogicalClientWidth = 1360,
    [int]$LogicalClientHeight = 980,

    [string]$EditorPath = "build/debug-msvc-ninja/editor-app/duct_editor.exe",
    [string]$OutputRoot = "build/ui-visual-captures",
    [int]$StartupTimeoutSeconds = 20,
    [int]$StableFrameCount = 3
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

if (-not $IsWindows) {
    throw "Project Manager visual capture is Windows-only."
}

if (-not ("DuctVisualCaptureDpiNative" -as [type])) {
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;

public static class DuctVisualCaptureDpiNative {
    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SetProcessDpiAwarenessContext(IntPtr value);

    [DllImport("user32.dll")]
    public static extern IntPtr GetThreadDpiAwarenessContext();

    [DllImport("user32.dll")]
    public static extern int GetAwarenessFromDpiAwarenessContext(IntPtr value);
}
"@
}

$dpiAwareness = [DuctVisualCaptureDpiNative]::GetAwarenessFromDpiAwarenessContext(
    [DuctVisualCaptureDpiNative]::GetThreadDpiAwarenessContext())
if ($dpiAwareness -ne 2 -and
    -not [DuctVisualCaptureDpiNative]::SetProcessDpiAwarenessContext([IntPtr]::new(-4))) {
    $errorCode = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
    throw "Failed to enable per-monitor DPI awareness for visual capture: Win32 error $errorCode."
}

Add-Type -AssemblyName System.Drawing
if (-not ("DuctVisualCaptureNative" -as [type])) {
$drawingAssemblies = @(
    [System.Drawing.Bitmap].Assembly.Location,
    [System.Drawing.Size].Assembly.Location,
    [System.Security.Cryptography.SHA256].Assembly.Location,
    (Join-Path $PSHOME "System.Private.Windows.Core.dll"),
    (Join-Path $PSHOME "System.Private.Windows.GdiPlus.dll")
)
Add-Type -ReferencedAssemblies $drawingAssemblies -TypeDefinition @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

public static class DuctVisualCaptureNative
{
    private delegate bool EnumWindowsProc(IntPtr window, IntPtr parameter);

    [StructLayout(LayoutKind.Sequential)]
    public struct Rect { public int Left, Top, Right, Bottom; }

    [StructLayout(LayoutKind.Sequential)]
    public struct Point { public int X, Y; }

    [StructLayout(LayoutKind.Sequential)]
    public struct MonitorInfo {
        public uint Size;
        public Rect Monitor;
        public Rect Work;
        public uint Flags;
    }

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool GetClientRect(IntPtr window, out Rect rect);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool GetWindowRect(IntPtr window, out Rect rect);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool ClientToScreen(IntPtr window, ref Point point);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool MoveWindow(IntPtr window, int x, int y, int width, int height,
                                         bool repaint);

    [DllImport("user32.dll")]
    public static extern bool ShowWindow(IntPtr window, int command);

    [DllImport("user32.dll")]
    public static extern bool IsZoomed(IntPtr window);

    [DllImport("user32.dll")]
    public static extern IntPtr MonitorFromWindow(IntPtr window, uint flags);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool GetMonitorInfo(IntPtr monitor, ref MonitorInfo info);

    [DllImport("user32.dll")]
    public static extern uint GetDpiForWindow(IntPtr window);

    [DllImport("user32.dll")]
    public static extern bool SetCursorPos(int x, int y);

    [DllImport("user32.dll", SetLastError = true)]
    public static extern bool SetWindowPos(IntPtr window, IntPtr insertAfter, int x, int y,
                                           int width, int height, uint flags);

    [DllImport("user32.dll")]
    public static extern IntPtr SendMessage(IntPtr window, uint message, UIntPtr wParam,
                                            IntPtr lParam);

    [DllImport("user32.dll")]
    private static extern bool EnumWindows(EnumWindowsProc callback, IntPtr parameter);

    [DllImport("user32.dll")]
    private static extern uint GetWindowThreadProcessId(IntPtr window, out uint processId);

    [DllImport("user32.dll")]
    private static extern bool IsWindowVisible(IntPtr window);

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowText(IntPtr window, StringBuilder text, int capacity);

    [DllImport("dwmapi.dll")]
    private static extern int DwmFlush();

    [DllImport("user32.dll", SetLastError = true)]
    private static extern bool PrintWindow(IntPtr window, IntPtr dc, uint flags);

    private static void FlushDesktopComposition()
    {
        int result = DwmFlush();
        if (result != 0)
            Marshal.ThrowExceptionForHR(result);
    }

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

    public static void CaptureScreenRect(int x, int y, int width, int height, string path)
    {
        FlushDesktopComposition();
        using (var bitmap = new Bitmap(width, height, PixelFormat.Format32bppArgb))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            graphics.CopyFromScreen(x, y, 0, 0, new Size(width, height),
                                    CopyPixelOperation.SourceCopy);
            bitmap.Save(path, ImageFormat.Png);
        }
    }

    public static string CaptureWindowClientAndHash(IntPtr window, int expectedWidth,
                                                     int expectedHeight, string path)
    {
        Rect client;
        if (!GetClientRect(window, out client))
            throw new InvalidOperationException("GetClientRect failed during window capture.");
        int width = client.Right - client.Left;
        int height = client.Bottom - client.Top;
        if (width != expectedWidth || height != expectedHeight)
            throw new InvalidOperationException(String.Format(
                "Window client changed during capture: expected {0}x{1}, actual {2}x{3}.",
                expectedWidth, expectedHeight, width, height));

        FlushDesktopComposition();
        using (var bitmap = new Bitmap(width, height, PixelFormat.Format32bppArgb))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            IntPtr dc = graphics.GetHdc();
            bool captured;
            try
            {
                captured = PrintWindow(window, dc, 3);
            }
            finally
            {
                graphics.ReleaseHdc(dc);
            }
            if (!captured)
                throw new InvalidOperationException(String.Format(
                    "PrintWindow failed with Win32 error {0}.", Marshal.GetLastWin32Error()));

            bitmap.Save(path, ImageFormat.Png);
            var rect = new Rectangle(0, 0, width, height);
            var data = bitmap.LockBits(rect, ImageLockMode.ReadOnly,
                                       PixelFormat.Format32bppArgb);
            try
            {
                int byteCount = Math.Abs(data.Stride) * height;
                var bytes = new byte[byteCount];
                Marshal.Copy(data.Scan0, bytes, 0, byteCount);
                bool containsRenderedPixel = false;
                for (int offset = 0; offset + 3 < bytes.Length; offset += 4)
                {
                    if (bytes[offset] != 0 || bytes[offset + 1] != 0 || bytes[offset + 2] != 0)
                    {
                        containsRenderedPixel = true;
                        break;
                    }
                }
                if (!containsRenderedPixel)
                    throw new InvalidOperationException(
                        "Project Manager client capture is entirely black; refusing invalid visual evidence.");
                using (var sha256 = SHA256.Create())
                {
                    return Convert.ToHexString(sha256.ComputeHash(bytes));
                }
            }
            finally
            {
                bitmap.UnlockBits(data);
            }
        }
    }
}
"@
}

function Get-ClientGeometry([IntPtr]$Window) {
    $client = New-Object DuctVisualCaptureNative+Rect
    if (-not [DuctVisualCaptureNative]::GetClientRect($Window, [ref]$client)) {
        throw "GetClientRect failed."
    }
    $origin = New-Object DuctVisualCaptureNative+Point
    if (-not [DuctVisualCaptureNative]::ClientToScreen($Window, [ref]$origin)) {
        throw "ClientToScreen failed."
    }
    return [pscustomobject]@{
        X = $origin.X
        Y = $origin.Y
        Width = $client.Right - $client.Left
        Height = $client.Bottom - $client.Top
    }
}

function Set-RestoredLogicalClientSize([IntPtr]$Window, [int]$Dpi,
                                       [int]$LogicalWidth, [int]$LogicalHeight) {
    $targetClientWidth = [Math]::Round($LogicalWidth * $Dpi / 96.0)
    $targetClientHeight = [Math]::Round($LogicalHeight * $Dpi / 96.0)

    for ($attempt = 0; $attempt -lt 4; $attempt++) {
        $client = Get-ClientGeometry $Window
        if ($client.Width -eq $targetClientWidth -and $client.Height -eq $targetClientHeight) {
            return
        }
        $outer = New-Object DuctVisualCaptureNative+Rect
        if (-not [DuctVisualCaptureNative]::GetWindowRect($Window, [ref]$outer)) {
            throw "GetWindowRect failed."
        }
        $outerWidth = ($outer.Right - $outer.Left) + $targetClientWidth - $client.Width
        $outerHeight = ($outer.Bottom - $outer.Top) + $targetClientHeight - $client.Height
        if (-not [DuctVisualCaptureNative]::MoveWindow(
                $Window, $outer.Left, $outer.Top, $outerWidth, $outerHeight, $true)) {
            throw "MoveWindow failed."
        }
    }
}

function Get-LatestPresentedFrame([string]$Path, [string]$ExpectedScenario) {
    if (-not (Test-Path -LiteralPath $Path)) {
        return [uint64]0
    }
    try {
        $content = Get-Content -LiteralPath $Path -Raw -ErrorAction Stop
    } catch {
        return [uint64]0
    }
    if ([string]::IsNullOrEmpty($content)) {
        return [uint64]0
    }
    $escapedScenario = [Regex]::Escape($ExpectedScenario)
    $pattern = "DUCT_PM_VISUAL_FRAME_READY version=1 frame=(\d+) scenario=${escapedScenario}(?:\r?\n|$)"
    $matches = [Regex]::Matches($content, $pattern)
    if ($matches.Count -eq 0) {
        return [uint64]0
    }
    return [uint64]$matches[$matches.Count - 1].Groups[1].Value
}

function Wait-PresentedFrame([System.Diagnostics.Process]$Process, [string]$Path,
                             [string]$ExpectedScenario, [uint64]$AfterFrame,
                             [int]$TimeoutSeconds) {
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    while ([DateTime]::UtcNow -lt $deadline) {
        if ($Process.HasExited) {
            throw "Duct Editor exited while waiting for a successful Present marker."
        }
        $frame = Get-LatestPresentedFrame $Path $ExpectedScenario
        if ($frame -gt $AfterFrame) {
            return $frame
        }
        Start-Sleep -Milliseconds 50
    }
    throw "Timed out waiting for a successful Present marker after frame $AfterFrame."
}

function Get-LatestVisualTarget([string]$Path, [string]$ExpectedScenario,
                                [string]$ExpectedTarget) {
    if (-not (Test-Path -LiteralPath $Path)) {
        return $null
    }
    try {
        $content = Get-Content -LiteralPath $Path -Raw -ErrorAction Stop
    } catch {
        return $null
    }
    if ([string]::IsNullOrEmpty($content)) {
        return $null
    }
    $escapedScenario = [Regex]::Escape($ExpectedScenario)
    $escapedTarget = [Regex]::Escape($ExpectedTarget)
    $number = "[-+]?(?:\d+(?:\.\d*)?|\.\d+)"
    $pattern = "DUCT_PM_VISUAL_TARGET version=1 frame=(\d+) scenario=${escapedScenario} target=${escapedTarget} kind=([^ ]+) minX=($number) minY=($number) maxX=($number) maxY=($number)(?:\r?\n|$)"
    $matches = [Regex]::Matches($content, $pattern)
    if ($matches.Count -eq 0) {
        return $null
    }
    $match = $matches[$matches.Count - 1]
    return [pscustomobject]@{
        Frame = [uint64]$match.Groups[1].Value
        Kind = $match.Groups[2].Value
        MinX = [double]::Parse($match.Groups[3].Value,
                               [Globalization.CultureInfo]::InvariantCulture)
        MinY = [double]::Parse($match.Groups[4].Value,
                               [Globalization.CultureInfo]::InvariantCulture)
        MaxX = [double]::Parse($match.Groups[5].Value,
                               [Globalization.CultureInfo]::InvariantCulture)
        MaxY = [double]::Parse($match.Groups[6].Value,
                               [Globalization.CultureInfo]::InvariantCulture)
    }
}

function Wait-VisualTarget([System.Diagnostics.Process]$Process, [string]$Path,
                           [string]$ExpectedScenario, [string]$ExpectedTarget,
                           [uint64]$AfterFrame, [int]$TimeoutSeconds) {
    $deadline = [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
    while ([DateTime]::UtcNow -lt $deadline) {
        if ($Process.HasExited) {
            throw "Duct Editor exited while waiting for a presented visual target."
        }
        $record = Get-LatestVisualTarget $Path $ExpectedScenario $ExpectedTarget
        if ($null -ne $record -and $record.Frame -gt $AfterFrame) {
            return $record
        }
        Start-Sleep -Milliseconds 50
    }
    throw "Timed out waiting for visual target '$ExpectedTarget' after frame $AfterFrame."
}

function Assert-CaptureWindowState([IntPtr]$Window, [string]$ExpectedState,
                                   [int]$Dpi, [int]$LogicalWidth,
                                   [int]$LogicalHeight) {
    $isZoomed = [DuctVisualCaptureNative]::IsZoomed($Window)
    if (($ExpectedState -eq "maximized") -ne $isZoomed) {
        throw "Window state mismatch: expected $ExpectedState; IsZoomed=$isZoomed."
    }
    $client = Get-ClientGeometry $Window
    if ($client.Width -le 0 -or $client.Height -le 0) {
        throw "Project Manager client area is empty."
    }
    if ($ExpectedState -eq "restored") {
        $expectedWidth = [Math]::Round($LogicalWidth * $Dpi / 96.0)
        $expectedHeight = [Math]::Round($LogicalHeight * $Dpi / 96.0)
        if ($client.Width -ne $expectedWidth -or $client.Height -ne $expectedHeight) {
            throw "Restored client size mismatch: expected ${expectedWidth}x${expectedHeight}, actual $($client.Width)x$($client.Height)."
        }
    } else {
        Assert-MaximizedClientWithinWorkArea $Window $client
    }
    return $client
}

function Assert-MaximizedClientWithinWorkArea([IntPtr]$Window, $Client) {
    $monitor = [DuctVisualCaptureNative]::MonitorFromWindow($Window, 2)
    if ($monitor -eq [IntPtr]::Zero) {
        throw "MonitorFromWindow failed for maximized capture."
    }
    $monitorInfo = New-Object DuctVisualCaptureNative+MonitorInfo
    $monitorInfo.Size = [Runtime.InteropServices.Marshal]::SizeOf($monitorInfo)
    if (-not [DuctVisualCaptureNative]::GetMonitorInfo($monitor, [ref]$monitorInfo)) {
        throw "GetMonitorInfo failed for maximized capture."
    }
    $workWidth = $monitorInfo.Work.Right - $monitorInfo.Work.Left
    $workHeight = $monitorInfo.Work.Bottom - $monitorInfo.Work.Top
    if ($Client.X -ne $monitorInfo.Work.Left -or
        $Client.Y -ne $monitorInfo.Work.Top -or
        $Client.Width -ne $workWidth -or $Client.Height -ne $workHeight) {
        throw "Maximized client must equal the monitor work area: expected ($($monitorInfo.Work.Left),$($monitorInfo.Work.Top)) ${workWidth}x${workHeight}, actual ($($Client.X),$($Client.Y)) $($Client.Width)x$($Client.Height)."
    }
}

function Set-ClientCursor([IntPtr]$Window, [double]$ClientX, [double]$ClientY) {
    $client = Get-ClientGeometry $Window
    $screenX = $client.X + [Math]::Round($ClientX)
    $screenY = $client.Y + [Math]::Round($ClientY)
    if (-not [DuctVisualCaptureNative]::SetCursorPos($screenX, $screenY)) {
        throw "SetCursorPos failed."
    }
}

function Set-CaptureWindowTopmost([IntPtr]$Window) {
    $topmost = [IntPtr]::new(-1)
    $noMoveNoSizeNoActivate = 0x0013
    if (-not [DuctVisualCaptureNative]::SetWindowPos(
            $Window, $topmost, 0, 0, 0, 0, $noMoveNoSizeNoActivate)) {
        $errorCode = [Runtime.InteropServices.Marshal]::GetLastWin32Error()
        throw "SetWindowPos(HWND_TOPMOST) failed: Win32 error $errorCode."
    }
}

function Set-NeutralCapturePointer([IntPtr]$Window) {
    $client = Get-ClientGeometry $Window
    $monitor = [DuctVisualCaptureNative]::MonitorFromWindow($Window, 2)
    $monitorInfo = New-Object DuctVisualCaptureNative+MonitorInfo
    $monitorInfo.Size = [Runtime.InteropServices.Marshal]::SizeOf($monitorInfo)
    if ($monitor -eq [IntPtr]::Zero -or
        -not [DuctVisualCaptureNative]::GetMonitorInfo($monitor, [ref]$monitorInfo)) {
        throw "Cannot resolve a neutral pointer location for the capture monitor."
    }
    $candidates = @(
        [pscustomobject]@{ X = $monitorInfo.Monitor.Left; Y = $monitorInfo.Monitor.Top },
        [pscustomobject]@{ X = $monitorInfo.Monitor.Right - 1; Y = $monitorInfo.Monitor.Top },
        [pscustomobject]@{ X = $monitorInfo.Monitor.Left; Y = $monitorInfo.Monitor.Bottom - 1 },
        [pscustomobject]@{ X = $monitorInfo.Monitor.Right - 1; Y = $monitorInfo.Monitor.Bottom - 1 }
    )
    $neutral = $candidates | Where-Object {
        $_.X -lt $client.X -or $_.X -ge ($client.X + $client.Width) -or
        $_.Y -lt $client.Y -or $_.Y -ge ($client.Y + $client.Height)
    } | Select-Object -First 1
    if ($null -eq $neutral) {
        throw "Capture monitor has no pointer parking location outside the client area."
    }
    if (-not [DuctVisualCaptureNative]::SetCursorPos($neutral.X, $neutral.Y)) {
        throw "SetCursorPos failed while neutralizing capture input."
    }
    Send-ClientMouseMove $Window -1 -1
    [DuctVisualCaptureNative]::SendMessage(
        $Window, 0x02A3, [UIntPtr]::Zero, [IntPtr]::Zero) | Out-Null
}

function New-StabilityDeadline([int]$TimeoutSeconds) {
    return [DateTime]::UtcNow.AddSeconds($TimeoutSeconds)
}

function Assert-StabilityDeadline([DateTime]$Deadline, [string]$Phase) {
    if ([DateTime]::UtcNow -ge $Deadline) {
        throw "Timed out waiting for three exact stable frames during $Phase."
    }
}

function Assert-NativeHitTest([IntPtr]$Window, [string]$VisualTarget,
                              [double]$ClientX, [double]$ClientY) {
    $expected = switch ($VisualTarget) {
        "chrome.minimize" { 1 }
        "chrome.maximize" { 9 }
        "chrome.close" { 1 }
        default { return }
    }
    $screenPoint = New-Object DuctVisualCaptureNative+Point
    $screenPoint.X = [int][Math]::Round($ClientX)
    $screenPoint.Y = [int][Math]::Round($ClientY)
    if (-not [DuctVisualCaptureNative]::ClientToScreen($Window, [ref]$screenPoint)) {
        throw "ClientToScreen failed while validating native hit testing."
    }
    $packedPoint = (($screenPoint.Y -band 0xFFFF) -shl 16) -bor
                   ($screenPoint.X -band 0xFFFF)
    $actual = [DuctVisualCaptureNative]::SendMessage(
        $Window, 0x0084, [UIntPtr]::Zero, [IntPtr]::new($packedPoint)).ToInt64()
    if ($actual -ne $expected) {
        throw "Native hit-test mismatch for '$VisualTarget': expected $expected, actual $actual."
    }
}

function Send-ClientMouseButton([IntPtr]$Window, [double]$ClientX, [double]$ClientY,
                                [bool]$Pressed) {
    $x = [int][Math]::Round($ClientX)
    $y = [int][Math]::Round($ClientY)
    $packedPoint = (($y -band 0xFFFF) -shl 16) -bor ($x -band 0xFFFF)
    $message = $Pressed ? 0x0201 : 0x0202
    $buttonState = $Pressed ? [UIntPtr]::new(1) : [UIntPtr]::Zero
    [DuctVisualCaptureNative]::SendMessage(
        $Window, $message, $buttonState, [IntPtr]::new($packedPoint)) | Out-Null
}

function Send-ClientMouseMove([IntPtr]$Window, [double]$ClientX, [double]$ClientY) {
    $x = [int][Math]::Round($ClientX)
    $y = [int][Math]::Round($ClientY)
    $packedPoint = (($y -band 0xFFFF) -shl 16) -bor ($x -band 0xFFFF)
    [DuctVisualCaptureNative]::SendMessage(
        $Window, 0x0200, [UIntPtr]::Zero, [IntPtr]::new($packedPoint)) | Out-Null
}

$repoRoot = (Resolve-Path (Join-Path $PSScriptRoot "../..")).Path
$resolvedEditor = (Resolve-Path (Join-Path $repoRoot $EditorPath)).Path
$resolvedOutput = Join-Path $repoRoot $OutputRoot
New-Item -ItemType Directory -Force -Path $resolvedOutput | Out-Null
$stem = "$Scenario-dpi$DpiPercent-$WindowState-$Interaction"
$stdoutPath = Join-Path $resolvedOutput "$stem-launch.out.log"
$stderrPath = Join-Path $resolvedOutput "$stem-launch.err.log"
if ($StableFrameCount -ne 3) {
    throw "Project Manager capture requires exactly three stable presented frames."
}
if (($Action -eq "none") -ne ($Interaction -eq "none")) {
    throw "Interaction id and action must either both be none or both describe an interaction."
}
if (($Action -eq "none") -ne ([string]::IsNullOrEmpty($Target))) {
    throw "Visual target must be empty only for non-interaction captures."
}
$supportedTargets = @(
    "chrome.minimize",
    "chrome.maximize",
    "chrome.close",
    "settings.language",
    "projects.scrollbar.thumb"
)
if ($Action -ne "none" -and $Target -notin $supportedTargets) {
    throw "Unsupported Project Manager visual target: $Target"
}
Remove-Item -LiteralPath $stdoutPath, $stderrPath -Force -ErrorAction SilentlyContinue

$launchArguments = @("--pm-visual-preview-scenario", $Scenario,
                     "--pm-visual-preview-capture-sync")
if (-not [string]::IsNullOrEmpty($Target)) {
    $launchArguments += @("--pm-visual-preview-target", $Target)
}
$process = Start-Process -FilePath $resolvedEditor `
    -ArgumentList $launchArguments `
    -WorkingDirectory $repoRoot -RedirectStandardOutput $stdoutPath `
    -RedirectStandardError $stderrPath -PassThru

$mouseDown = $false
$candidatePaths = [System.Collections.Generic.List[string]]::new()
try {
    $deadline = [DateTime]::UtcNow.AddSeconds($StartupTimeoutSeconds)
    $window = [IntPtr]::Zero
    while ([DateTime]::UtcNow -lt $deadline) {
        if ($process.HasExited) {
            throw "Duct Editor exited before the visual preview window became ready."
        }
        $process.Refresh()
        $window = [DuctVisualCaptureNative]::FindTopLevelWindow($process.Id, "Duct Engine")
        if ($window.ToInt64() -ne 0) {
            break
        }
        Start-Sleep -Milliseconds 100
    }
    if ($window.ToInt64() -eq 0) {
        throw "Timed out waiting for the Project Manager window."
    }

    $dpi = [DuctVisualCaptureNative]::GetDpiForWindow($window)
    $actualDpiPercent = [Math]::Round($dpi * 100.0 / 96.0)
    if ($actualDpiPercent -ne $DpiPercent) {
        throw "Capture requires ${DpiPercent}% DPI, but the window is on ${actualDpiPercent}% DPI."
    }
    $scale = $dpi / 96.0

    if ($WindowState -eq "maximized") {
        [DuctVisualCaptureNative]::SendMessage(
            $window, 0x0112, [UIntPtr]0xF030, [IntPtr]::Zero) | Out-Null
        [void](Assert-CaptureWindowState $window $WindowState $dpi `
            $LogicalClientWidth $LogicalClientHeight)
        [DuctVisualCaptureNative]::SendMessage(
            $window, 0x0112, [UIntPtr]0xF120, [IntPtr]::Zero) | Out-Null
        if ([DuctVisualCaptureNative]::IsZoomed($window)) {
            throw "Window remained maximized after SC_RESTORE during repeated-maximize validation."
        }
        [DuctVisualCaptureNative]::SendMessage(
            $window, 0x0112, [UIntPtr]0xF030, [IntPtr]::Zero) | Out-Null
    } else {
        [DuctVisualCaptureNative]::ShowWindow($window, 9) | Out-Null
        Set-RestoredLogicalClientSize $window $dpi $LogicalClientWidth $LogicalClientHeight
    }

    $presentedFrame = Wait-PresentedFrame $process $stdoutPath $Scenario 0 `
        $StartupTimeoutSeconds

    $client = Assert-CaptureWindowState $window $WindowState $dpi `
        $LogicalClientWidth $LogicalClientHeight
    Set-CaptureWindowTopmost $window
    Set-NeutralCapturePointer $window
    $settledHash = ""
    $settledMatches = 0
    $settleDeadline = New-StabilityDeadline $StartupTimeoutSeconds
    while ($settledMatches -lt $StableFrameCount) {
        Assert-StabilityDeadline $settleDeadline "initial settling"
        $presentedFrame = Wait-PresentedFrame $process $stdoutPath $Scenario `
            $presentedFrame $StartupTimeoutSeconds
        $client = Assert-CaptureWindowState $window $WindowState $dpi `
            $LogicalClientWidth $LogicalClientHeight
        $settlePath = Join-Path $resolvedOutput "$stem-settle-$presentedFrame.png"
        $candidatePaths.Add($settlePath)
        $hash = [DuctVisualCaptureNative]::CaptureWindowClientAndHash(
            $window, $client.Width, $client.Height, $settlePath)
        if ($hash -eq $settledHash) {
            ++$settledMatches
        } else {
            $settledHash = $hash
            $settledMatches = 1
        }
    }
    foreach ($path in $candidatePaths) {
        Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
    }
    $candidatePaths.Clear()
    if ($Action -ne "none") {
        $targetRecord = Wait-VisualTarget $process $stdoutPath $Scenario $Target `
            $presentedFrame $StartupTimeoutSeconds
        $presentedFrame = $targetRecord.Frame
        $expectedKind = switch ($Target) {
            { $_ -in @("chrome.minimize", "chrome.maximize", "chrome.close") } {
                "window-hit-test"
            }
            "settings.language" { "dgui-hit-target" }
            "projects.scrollbar.thumb" { "dgui-vertical-scrollbar-thumb" }
            default { throw "Unsupported visual target kind mapping: $Target" }
        }
        if ($targetRecord.Kind -ne $expectedKind) {
            throw "Visual target kind mismatch for '$Target': expected $expectedKind, actual $($targetRecord.Kind)."
        }
        if ($targetRecord.MaxX -le $targetRecord.MinX -or
            $targetRecord.MaxY -le $targetRecord.MinY) {
            throw "Visual target '$Target' has an empty client rectangle."
        }
        $clientCenterX = ($targetRecord.MinX + $targetRecord.MaxX) / 2.0
        $clientCenterY = ($targetRecord.MinY + $targetRecord.MaxY) / 2.0
        $point = [pscustomobject]@{
            X = [Math]::Round($clientCenterX)
            Y = [Math]::Round($clientCenterY)
        }
        if ($point.X -lt 0 -or $point.X -ge $client.Width -or
            $point.Y -lt 0 -or $point.Y -ge $client.Height) {
            throw "Visual target '$Target' resolves outside the client area: ($($point.X), $($point.Y)) in $($client.Width)x$($client.Height)."
        }
        Assert-NativeHitTest $window $Target $point.X $point.Y
        $beforeInteractionFrame = $presentedFrame
        Set-ClientCursor $window $point.X $point.Y
        Send-ClientMouseMove $window $point.X $point.Y
        switch ($Action) {
        "hover" {}
        "press" {
            Send-ClientMouseButton $window $point.X $point.Y $true
            $mouseDown = $true
        }
        "click" {
            Send-ClientMouseButton $window $point.X $point.Y $true
            $beforeInteractionFrame = Wait-PresentedFrame $process $stdoutPath $Scenario `
                $beforeInteractionFrame $StartupTimeoutSeconds
            Send-ClientMouseButton $window $point.X $point.Y $false
            Send-ClientMouseMove $window $point.X $point.Y
        }
        default {
            throw "Unsupported interaction action: $Action"
        }
        }
        $presentedFrame = Wait-PresentedFrame $process $stdoutPath $Scenario `
            $beforeInteractionFrame $StartupTimeoutSeconds
    }

    $clientPath = Join-Path $resolvedOutput "$stem-client.png"
    $fullPath = Join-Path $resolvedOutput "$stem-full-window.png"
    $previousHash = ""
    $stableMatches = 0
    $captureDeadline = New-StabilityDeadline $StartupTimeoutSeconds
    while ($stableMatches -lt $StableFrameCount) {
        Assert-StabilityDeadline $captureDeadline "final capture"
        $presentedFrame = Wait-PresentedFrame $process $stdoutPath $Scenario `
            $presentedFrame $StartupTimeoutSeconds
        $client = Assert-CaptureWindowState $window $WindowState $dpi `
            $LogicalClientWidth $LogicalClientHeight
        $candidatePath = Join-Path $resolvedOutput "$stem-stability-$presentedFrame.png"
        $candidatePaths.Add($candidatePath)
        $hash = [DuctVisualCaptureNative]::CaptureWindowClientAndHash(
            $window, $client.Width, $client.Height, $candidatePath)
        if ($hash -eq $previousHash) {
            ++$stableMatches
        } else {
            $previousHash = $hash
            $stableMatches = 1
        }
    }
    Remove-Item -LiteralPath $clientPath -Force -ErrorAction SilentlyContinue
    Move-Item -LiteralPath $candidatePath -Destination $clientPath
    foreach ($path in $candidatePaths) {
        if ($path -ne $candidatePath) {
            Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
        }
    }
    $candidatePaths.Clear()

    $outer = New-Object DuctVisualCaptureNative+Rect
    if (-not [DuctVisualCaptureNative]::GetWindowRect($window, [ref]$outer)) {
        throw "GetWindowRect failed for full-window evidence."
    }
    [DuctVisualCaptureNative]::CaptureScreenRect(
        $outer.Left, $outer.Top, $outer.Right - $outer.Left, $outer.Bottom - $outer.Top, $fullPath)

    Write-Output "Client capture: $clientPath"
    Write-Output "Full-window evidence: $fullPath"
    Write-Output "Client rect: $($client.Width)x$($client.Height); DPI: $dpi; stable through frame $presentedFrame"
} finally {
    foreach ($path in $candidatePaths) {
        Remove-Item -LiteralPath $path -Force -ErrorAction SilentlyContinue
    }
    if ($mouseDown) {
        Send-ClientMouseButton $window $point.X $point.Y $false
    }
    if (-not $process.HasExited) {
        $process.CloseMainWindow() | Out-Null
        if (-not $process.WaitForExit(3000)) {
            $process.Kill()
            $process.WaitForExit()
        }
    }
    $process.Dispose()
}
