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
        "delete-template-confirmation"
    )]
    [string]$Scenario,

    [ValidateSet(100, 150)]
    [int]$DpiPercent = 100,

    [ValidateSet("restored", "maximized")]
    [string]$WindowState = "restored",

    [string]$Interaction = "none",

    [ValidateSet("none", "hover", "press", "click")]
    [string]$Action = "none",

    [ValidateSet("top-left", "top-right", "center")]
    [string]$Anchor = "top-left",

    [double]$LogicalOffsetX = 0.0,
    [double]$LogicalOffsetY = 0.0,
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
    public static extern uint GetDpiForWindow(IntPtr window);

    [DllImport("user32.dll")]
    public static extern bool SetCursorPos(int x, int y);

    [DllImport("user32.dll")]
    public static extern void mouse_event(uint flags, uint dx, uint dy, uint data,
                                          UIntPtr extraInfo);

    [DllImport("user32.dll")]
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

    public static void CaptureScreenRect(int x, int y, int width, int height, string path)
    {
        using (var bitmap = new Bitmap(width, height, PixelFormat.Format32bppArgb))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            graphics.CopyFromScreen(x, y, 0, 0, new Size(width, height),
                                    CopyPixelOperation.SourceCopy);
            bitmap.Save(path, ImageFormat.Png);
        }
    }

    public static string CaptureScreenRectAndHash(int x, int y, int width, int height,
                                                   string path)
    {
        using (var bitmap = new Bitmap(width, height, PixelFormat.Format32bppArgb))
        using (var graphics = Graphics.FromImage(bitmap))
        {
            graphics.CopyFromScreen(x, y, 0, 0, new Size(width, height),
                                    CopyPixelOperation.SourceCopy);
            bitmap.Save(path, ImageFormat.Png);
            var rect = new Rectangle(0, 0, width, height);
            var data = bitmap.LockBits(rect, ImageLockMode.ReadOnly,
                                       PixelFormat.Format32bppArgb);
            try
            {
                int byteCount = Math.Abs(data.Stride) * height;
                var bytes = new byte[byteCount];
                Marshal.Copy(data.Scan0, bytes, 0, byteCount);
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
    $client = Get-ClientGeometry $Window
    $outer = New-Object DuctVisualCaptureNative+Rect
    if (-not [DuctVisualCaptureNative]::GetWindowRect($Window, [ref]$outer)) {
        throw "GetWindowRect failed."
    }
    $targetClientWidth = [Math]::Round($LogicalWidth * $Dpi / 96.0)
    $targetClientHeight = [Math]::Round($LogicalHeight * $Dpi / 96.0)
    $outerWidth = ($outer.Right - $outer.Left) + $targetClientWidth - $client.Width
    $outerHeight = ($outer.Bottom - $outer.Top) + $targetClientHeight - $client.Height
    if (-not [DuctVisualCaptureNative]::MoveWindow(
            $Window, $outer.Left, $outer.Top, $outerWidth, $outerHeight, $true)) {
        throw "MoveWindow failed."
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
    }
    return $client
}

function Resolve-ClientLogicalPoint([object]$Client, [double]$Scale,
                                    [string]$PointAnchor, [double]$OffsetX,
                                    [double]$OffsetY) {
    $logicalWidth = $Client.Width / $Scale
    $logicalHeight = $Client.Height / $Scale
    switch ($PointAnchor) {
        "top-left" { $baseX = 0.0; $baseY = 0.0 }
        "top-right" { $baseX = $logicalWidth; $baseY = 0.0 }
        "center" { $baseX = $logicalWidth / 2.0; $baseY = $logicalHeight / 2.0 }
        default { throw "Unsupported client-relative anchor: $PointAnchor" }
    }
    $logicalX = $baseX + $OffsetX
    $logicalY = $baseY + $OffsetY
    if ($logicalX -lt 0.0 -or $logicalX -ge $logicalWidth -or
        $logicalY -lt 0.0 -or $logicalY -ge $logicalHeight) {
        throw "Interaction point is outside the client area: ($logicalX, $logicalY) in ${logicalWidth}x${logicalHeight}."
    }
    return [pscustomobject]@{ X = $logicalX; Y = $logicalY }
}

function Set-ClientCursor([IntPtr]$Window, [double]$LogicalX, [double]$LogicalY,
                          [double]$Scale) {
    $client = Get-ClientGeometry $Window
    $screenX = $client.X + [Math]::Round($LogicalX * $Scale)
    $screenY = $client.Y + [Math]::Round($LogicalY * $Scale)
    if (-not [DuctVisualCaptureNative]::SetCursorPos($screenX, $screenY)) {
        throw "SetCursorPos failed."
    }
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
Remove-Item -LiteralPath $stdoutPath, $stderrPath -Force -ErrorAction SilentlyContinue

$process = Start-Process -FilePath $resolvedEditor `
    -ArgumentList @("--pm-visual-preview-scenario", $Scenario,
                    "--pm-visual-preview-capture-sync") `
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
        if ($window.ToInt64() -eq 0) {
            $window = $process.MainWindowHandle
        }
        if ($window.ToInt64() -ne 0) {
            break
        }
        Start-Sleep -Milliseconds 100
    }
    if ($window.ToInt64() -eq 0) {
        throw "Timed out waiting for the Project Manager window."
    }

    $presentedFrame = Wait-PresentedFrame $process $stdoutPath $Scenario 0 `
        $StartupTimeoutSeconds

    $dpi = [DuctVisualCaptureNative]::GetDpiForWindow($window)
    $actualDpiPercent = [Math]::Round($dpi * 100.0 / 96.0)
    if ($actualDpiPercent -ne $DpiPercent) {
        throw "Capture requires ${DpiPercent}% DPI, but the window is on ${actualDpiPercent}% DPI."
    }
    $scale = $dpi / 96.0

    if ($WindowState -eq "maximized") {
        $beforeWindowStateFrame = $presentedFrame
        [DuctVisualCaptureNative]::ShowWindow($window, 3) | Out-Null
        $presentedFrame = Wait-PresentedFrame $process $stdoutPath $Scenario `
            $beforeWindowStateFrame $StartupTimeoutSeconds
    } else {
        $beforeRestoreFrame = $presentedFrame
        [DuctVisualCaptureNative]::ShowWindow($window, 9) | Out-Null
        $presentedFrame = Wait-PresentedFrame $process $stdoutPath $Scenario `
            $beforeRestoreFrame $StartupTimeoutSeconds
        $beforeResizeFrame = $presentedFrame
        Set-RestoredLogicalClientSize $window $dpi $LogicalClientWidth $LogicalClientHeight
        $presentedFrame = Wait-PresentedFrame $process $stdoutPath $Scenario `
            $beforeResizeFrame $StartupTimeoutSeconds
    }

    $client = Assert-CaptureWindowState $window $WindowState $dpi `
        $LogicalClientWidth $LogicalClientHeight
    if ($Action -ne "none") {
        $point = Resolve-ClientLogicalPoint $client $scale $Anchor `
            $LogicalOffsetX $LogicalOffsetY
        $beforeInteractionFrame = $presentedFrame
        Set-ClientCursor $window $point.X $point.Y $scale
        switch ($Action) {
        "hover" {}
        "press" {
            [DuctVisualCaptureNative]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
            $mouseDown = $true
        }
        "click" {
            [DuctVisualCaptureNative]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
            [DuctVisualCaptureNative]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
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
    while ($stableMatches -lt $StableFrameCount) {
        $presentedFrame = Wait-PresentedFrame $process $stdoutPath $Scenario `
            $presentedFrame $StartupTimeoutSeconds
        $client = Assert-CaptureWindowState $window $WindowState $dpi `
            $LogicalClientWidth $LogicalClientHeight
        $candidatePath = Join-Path $resolvedOutput "$stem-stability-$presentedFrame.png"
        $candidatePaths.Add($candidatePath)
        $hash = [DuctVisualCaptureNative]::CaptureScreenRectAndHash(
            $client.X, $client.Y, $client.Width, $client.Height, $candidatePath)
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
        [DuctVisualCaptureNative]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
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
