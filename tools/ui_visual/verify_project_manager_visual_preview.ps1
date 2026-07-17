param(
    [Parameter(Mandatory = $true)]
    [string]$CapturePath,

    [Parameter(Mandatory = $true)]
    [string]$BaselinePath
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

Add-Type -AssemblyName System.Drawing
if (-not ("DuctExactRgbaVerifier" -as [type])) {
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

public static class DuctExactRgbaVerifier
{
    public static string Compare(string actualPath, string baselinePath)
    {
        using (var actualSource = new Bitmap(actualPath))
        using (var baselineSource = new Bitmap(baselinePath))
        using (var actual = actualSource.Clone(
            new Rectangle(0, 0, actualSource.Width, actualSource.Height),
            PixelFormat.Format32bppArgb))
        using (var baseline = baselineSource.Clone(
            new Rectangle(0, 0, baselineSource.Width, baselineSource.Height),
            PixelFormat.Format32bppArgb))
        {
            if (actual.Width != baseline.Width || actual.Height != baseline.Height)
            {
                return String.Format("size mismatch: actual={0}x{1}, baseline={2}x{3}",
                                     actual.Width, actual.Height,
                                     baseline.Width, baseline.Height);
            }

            var rect = new Rectangle(0, 0, actual.Width, actual.Height);
            var actualData = actual.LockBits(rect, ImageLockMode.ReadOnly,
                                             PixelFormat.Format32bppArgb);
            var baselineData = baseline.LockBits(rect, ImageLockMode.ReadOnly,
                                                 PixelFormat.Format32bppArgb);
            try
            {
                int byteCount = Math.Abs(actualData.Stride) * actual.Height;
                var actualBytes = new byte[byteCount];
                var baselineBytes = new byte[byteCount];
                Marshal.Copy(actualData.Scan0, actualBytes, 0, byteCount);
                Marshal.Copy(baselineData.Scan0, baselineBytes, 0, byteCount);
                long mismatches = 0;
                int first = -1;
                for (int i = 0; i < byteCount; ++i)
                {
                    if (actualBytes[i] == baselineBytes[i]) continue;
                    if (first < 0) first = i;
                    ++mismatches;
                }
                if (mismatches == 0) return String.Empty;
                int pixel = first / 4;
                return String.Format(
                    "RGBA mismatch: differing-bytes={0}, first-pixel=({1},{2})",
                    mismatches, pixel % actual.Width, pixel / actual.Width);
            }
            finally
            {
                actual.UnlockBits(actualData);
                baseline.UnlockBits(baselineData);
            }
        }
    }
}
"@
}

$actual = (Resolve-Path $CapturePath).Path
$baseline = (Resolve-Path $BaselinePath).Path
$difference = [DuctExactRgbaVerifier]::Compare($actual, $baseline)
if ($difference.Length -ne 0) {
    throw "Project Manager visual verification failed: $difference"
}
Write-Output "Exact app-owned client RGBA match: $actual"
