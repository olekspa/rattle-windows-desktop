# Export the unmodified test-window captures from the private desktop tests.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$results = Join-Path (Split-Path -Parent $PSScriptRoot) 'results'
foreach ($name in @('gallery','gallery-light','quick-look','shortlist','matched','settings','apps', 'display-bar', 'sample', 'strip', 'folder-search','explorer','recursive','narrow','explorer-light')) {
    $source = Join-Path $results "$name.bmp"
    $image = [System.Drawing.Image]::FromFile($source)
    try {
        $image.Save((Join-Path $results "$name.png"), [System.Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $image.Dispose()
    }
}
