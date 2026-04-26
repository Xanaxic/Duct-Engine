param(
    [string]$SvgPath = "Duct_Engine_logo.svg",
    [string]$OutputDirectory = "resources/windows"
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $PSScriptRoot
$svgFullPath = Join-Path $repoRoot $SvgPath
$outputFullPath = Join-Path $repoRoot $OutputDirectory
$pngPath = Join-Path $outputFullPath "duct_engine_icon_512.png"
$icoPath = Join-Path $outputFullPath "duct_engine.ico"

[xml]$svgDocument = Get-Content -Path $svgFullPath -Raw
$svgRoot = $svgDocument.DocumentElement

function Get-SvgDimension {
    param(
        [string]$Value,
        [int]$Fallback
    )

    if ([string]::IsNullOrWhiteSpace($Value)) {
        return $Fallback
    }

    if ($Value -match '([0-9]+(?:\.[0-9]+)?)') {
        return [int][Math]::Ceiling([double]$Matches[1])
    }

    return $Fallback
}

function Get-VisibleBounds {
    param(
        [System.Drawing.Bitmap]$Bitmap
    )

    $minX = $Bitmap.Width
    $minY = $Bitmap.Height
    $maxX = -1
    $maxY = -1

    for ($y = 0; $y -lt $Bitmap.Height; $y++) {
        for ($x = 0; $x -lt $Bitmap.Width; $x++) {
            $pixel = $Bitmap.GetPixel($x, $y)
            if ($pixel.A -gt 0) {
                if ($x -lt $minX) { $minX = $x }
                if ($y -lt $minY) { $minY = $y }
                if ($x -gt $maxX) { $maxX = $x }
                if ($y -gt $maxY) { $maxY = $y }
            }
        }
    }

    if ($maxX -lt $minX -or $maxY -lt $minY) {
        throw "Rendered PNG does not contain visible pixels."
    }

    return [System.Drawing.Rectangle]::FromLTRB($minX, $minY, $maxX + 1, $maxY + 1)
}

$svgWidth = Get-SvgDimension -Value $svgRoot.GetAttribute("width") -Fallback 512
$svgHeight = Get-SvgDimension -Value $svgRoot.GetAttribute("height") -Fallback 512

if (($svgWidth -le 0 -or $svgHeight -le 0) -and $svgRoot.HasAttribute("viewBox")) {
    $viewBoxParts = $svgRoot.GetAttribute("viewBox").Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries)
    if ($viewBoxParts.Length -eq 4) {
        $svgWidth = [int][Math]::Ceiling([double]$viewBoxParts[2])
        $svgHeight = [int][Math]::Ceiling([double]$viewBoxParts[3])
    }
}

$renderPadding = 512
$renderWidth = [Math]::Max($svgWidth + $renderPadding, 1024)
$renderHeight = [Math]::Max($svgHeight + $renderPadding, 1024)

if (!(Test-Path $svgFullPath)) {
    throw "SVG not found: $svgFullPath"
}

if (!(Test-Path $outputFullPath)) {
    New-Item -ItemType Directory -Path $outputFullPath | Out-Null
}

$edgeCandidates = @(
    "C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe",
    "C:\Program Files\Microsoft\Edge\Application\msedge.exe",
    "C:\Program Files\Google\Chrome\Application\chrome.exe",
    "C:\Program Files (x86)\Google\Chrome\Application\chrome.exe"
)

$browser = $edgeCandidates | Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $browser) {
    throw "No supported browser found for SVG rendering."
}

$uri = "file:///" + (($svgFullPath -replace '\\', '/') -replace ' ', '%20')
$rawPngPath = Join-Path $env:TEMP ("duct-engine-icon-render-" + [System.Guid]::NewGuid().ToString("N") + ".png")

try {
    & $browser --headless --disable-gpu --hide-scrollbars --force-device-scale-factor=1 --default-background-color=00000000 --window-size=$renderWidth,$renderHeight --screenshot=$rawPngPath $uri | Out-Null
}
finally {
    if ($LASTEXITCODE -ne 0 -and (Test-Path $rawPngPath)) {
        Remove-Item $rawPngPath -Force
    }
}

if (!(Test-Path $rawPngPath)) {
    throw "PNG render failed: $rawPngPath"
}

Add-Type -AssemblyName System.Drawing

$rawBitmap = [System.Drawing.Bitmap]::FromFile($rawPngPath)
$sourceBitmap = New-Object System.Drawing.Bitmap 512, 512
try {
    $visibleBounds = Get-VisibleBounds -Bitmap $rawBitmap
    $croppedBitmap = $rawBitmap.Clone($visibleBounds, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    try {
        $sourceGraphics = [System.Drawing.Graphics]::FromImage($sourceBitmap)
        try {
            $sourceGraphics.Clear([System.Drawing.Color]::Transparent)
            $sourceGraphics.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $sourceGraphics.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
            $sourceGraphics.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
            $sourceGraphics.DrawImage($croppedBitmap, 0, 0, 512, 512)
            $sourceBitmap.Save($pngPath, [System.Drawing.Imaging.ImageFormat]::Png)
        }
        finally {
            $sourceGraphics.Dispose()
        }
    }
    finally {
        $croppedBitmap.Dispose()
    }
}
finally {
    $rawBitmap.Dispose()
    if (Test-Path $rawPngPath) {
        Remove-Item $rawPngPath -Force
    }
}

$sizes = @(16, 24, 32, 48, 64, 128, 256)
$pngEntries = New-Object System.Collections.Generic.List[object]

foreach ($size in $sizes) {
    $bitmap = New-Object System.Drawing.Bitmap $size, $size
    try {
        $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
        try {
            $graphics.Clear([System.Drawing.Color]::Transparent)
            $graphics.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
            $graphics.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
            $graphics.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
            $graphics.DrawImage($sourceBitmap, 0, 0, $size, $size)

            $stream = New-Object System.IO.MemoryStream
            $bitmap.Save($stream, [System.Drawing.Imaging.ImageFormat]::Png)
            $pngEntries.Add([pscustomobject]@{
                Size = $size
                Bytes = $stream.ToArray()
            })
            $stream.Dispose()
        }
        finally {
            $graphics.Dispose()
        }
    }
    finally {
        $bitmap.Dispose()
    }
}

$sourceBitmap.Dispose()

$fileStream = [System.IO.File]::Open($icoPath, [System.IO.FileMode]::Create, [System.IO.FileAccess]::Write)
try {
    $writer = New-Object System.IO.BinaryWriter $fileStream
    try {
        $writer.Write([UInt16]0)
        $writer.Write([UInt16]1)
        $writer.Write([UInt16]$pngEntries.Count)

        $offset = 6 + (16 * $pngEntries.Count)
        foreach ($entry in $pngEntries) {
            if ($entry.Size -ge 256) {
                $dimension = [byte]0
            }
            else {
                $dimension = [byte]$entry.Size
            }
            $writer.Write([byte]$dimension)
            $writer.Write([byte]$dimension)
            $writer.Write([byte]0)
            $writer.Write([byte]0)
            $writer.Write([UInt16]1)
            $writer.Write([UInt16]32)
            $writer.Write([UInt32]$entry.Bytes.Length)
            $writer.Write([UInt32]$offset)
            $offset += $entry.Bytes.Length
        }

        foreach ($entry in $pngEntries) {
            $writer.Write($entry.Bytes)
        }
    }
    finally {
        $writer.Dispose()
    }
}
finally {
    $fileStream.Dispose()
}

Write-Host "Generated icon: $icoPath"
