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

    [ValidateSet(
        "none",
        "chrome-minimize-hover",
        "chrome-maximize-hover",
        "chrome-close-hover",
        "chrome-maximize-pressed",
        "language-dropdown-open",
        "modal-scrollbar-hover"
    )]
    [string]$Interaction = "none",

    [string]$EditorPath = "build/debug-msvc-ninja/editor-app/duct_editor.exe",
    [string]$OutputRoot = "build/ui-visual-captures",
    [int]$StartupTimeoutSeconds = 20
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
    (Join-Path $PSHOME "System.Private.Windows.Core.dll"),
    (Join-Path $PSHOME "System.Private.Windows.GdiPlus.dll")
)
Add-Type -ReferencedAssemblies $drawingAssemblies -TypeDefinition @"
using System;
using System.Drawing;
using System.Drawing.Imaging;
using System.Runtime.InteropServices;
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

function Set-RestoredLogicalClientSize([IntPtr]$Window, [int]$Dpi) {
    [DuctVisualCaptureNative]::ShowWindow($Window, 9) | Out-Null
    Start-Sleep -Milliseconds 250
    $client = Get-ClientGeometry $Window
    $outer = New-Object DuctVisualCaptureNative+Rect
    if (-not [DuctVisualCaptureNative]::GetWindowRect($Window, [ref]$outer)) {
        throw "GetWindowRect failed."
    }
    $targetClientWidth = [Math]::Round(1360 * $Dpi / 96.0)
    $targetClientHeight = [Math]::Round(980 * $Dpi / 96.0)
    $outerWidth = ($outer.Right - $outer.Left) + $targetClientWidth - $client.Width
    $outerHeight = ($outer.Bottom - $outer.Top) + $targetClientHeight - $client.Height
    if (-not [DuctVisualCaptureNative]::MoveWindow(
            $Window, $outer.Left, $outer.Top, $outerWidth, $outerHeight, $true)) {
        throw "MoveWindow failed."
    }
    Start-Sleep -Milliseconds 500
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

$process = Start-Process -FilePath $resolvedEditor `
    -ArgumentList @("--pm-visual-preview-scenario", $Scenario) `
    -WorkingDirectory $repoRoot -RedirectStandardOutput $stdoutPath `
    -RedirectStandardError $stderrPath -PassThru

$mouseDown = $false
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

    $dpi = [DuctVisualCaptureNative]::GetDpiForWindow($window)
    $actualDpiPercent = [Math]::Round($dpi * 100.0 / 96.0)
    if ($actualDpiPercent -ne $DpiPercent) {
        throw "Capture requires ${DpiPercent}% DPI, but the window is on ${actualDpiPercent}% DPI."
    }
    $scale = $dpi / 96.0

    if ($WindowState -eq "maximized") {
        [DuctVisualCaptureNative]::ShowWindow($window, 3) | Out-Null
        Start-Sleep -Milliseconds 750
    } else {
        Set-RestoredLogicalClientSize $window $dpi
    }

    $client = Get-ClientGeometry $window
    $logicalWidth = $client.Width / $scale
    $logicalHeight = $client.Height / $scale
    switch ($Interaction) {
        "chrome-minimize-hover" {
            Set-ClientCursor $window ($logicalWidth - 115) 32 $scale
        }
        "chrome-maximize-hover" {
            Set-ClientCursor $window ($logicalWidth - 69) 32 $scale
        }
        "chrome-close-hover" {
            Set-ClientCursor $window ($logicalWidth - 23) 32 $scale
        }
        "chrome-maximize-pressed" {
            Set-ClientCursor $window ($logicalWidth - 69) 32 $scale
            [DuctVisualCaptureNative]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
            $mouseDown = $true
        }
        "language-dropdown-open" {
            Set-ClientCursor $window ($logicalWidth / 2 + 134) ($logicalHeight / 2 - 134) $scale
            [DuctVisualCaptureNative]::mouse_event(0x0002, 0, 0, 0, [UIntPtr]::Zero)
            [DuctVisualCaptureNative]::mouse_event(0x0004, 0, 0, 0, [UIntPtr]::Zero)
        }
        "modal-scrollbar-hover" {
            Set-ClientCursor $window ($logicalWidth / 2 + 350) ($logicalHeight / 2 + 110) $scale
        }
    }
    Start-Sleep -Milliseconds 600

    $clientPath = Join-Path $resolvedOutput "$stem-client.png"
    $fullPath = Join-Path $resolvedOutput "$stem-full-window.png"
    $client = Get-ClientGeometry $window
    [DuctVisualCaptureNative]::CaptureScreenRect(
        $client.X, $client.Y, $client.Width, $client.Height, $clientPath)

    $outer = New-Object DuctVisualCaptureNative+Rect
    if (-not [DuctVisualCaptureNative]::GetWindowRect($window, [ref]$outer)) {
        throw "GetWindowRect failed for full-window evidence."
    }
    [DuctVisualCaptureNative]::CaptureScreenRect(
        $outer.Left, $outer.Top, $outer.Right - $outer.Left, $outer.Bottom - $outer.Top, $fullPath)

    Write-Output "Client capture: $clientPath"
    Write-Output "Full-window evidence: $fullPath"
    Write-Output "Client rect: $($client.Width)x$($client.Height); DPI: $dpi"
} finally {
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
