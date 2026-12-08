# Puts the release zip together after scripts\build-3ds.ps1:
#   dist/3ds/ctr64-release.zip = ctr64.cia, ctr64.3dsx, README.md, LICENSE,
#   3ds/ctr64/jit/shipped/*.blk (ctr64/jit-shipped) and an empty 3ds/ctr64/roms/
#   -Dist <folder>: take the files from (and write the zip to) another folder, e.g. dist\3ds-0.9.5
param([string]$Dist = '')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$dist = if ($Dist) { (Resolve-Path $Dist).Path } else { Join-Path $root 'dist\3ds' }
foreach ($f in 'ctr64.cia', 'ctr64.3dsx') {
    if (-not (Test-Path (Join-Path $dist $f))) { throw "$f missing in dist\3ds: run scripts\build-3ds.ps1 (with makerom) first" }
}
$stage = Join-Path ([System.IO.Path]::GetTempPath()) ('ctr64-release-' + [guid]::NewGuid())
New-Item -ItemType Directory -Force (Join-Path $stage '3ds\ctr64\jit\shipped') | Out-Null
New-Item -ItemType Directory -Force (Join-Path $stage '3ds\ctr64\roms') | Out-Null
Copy-Item (Join-Path $dist 'ctr64.cia'), (Join-Path $dist 'ctr64.3dsx') $stage
Copy-Item (Join-Path $root 'README.md'), (Join-Path $root 'LICENSE') $stage
Copy-Item (Join-Path $root 'ctr64\jit-shipped\*.blk') (Join-Path $stage '3ds\ctr64\jit\shipped')
$zip = Join-Path $dist 'ctr64-release.zip'
Remove-Item $zip -ErrorAction SilentlyContinue
# Entries are added one by one with '/' paths: ZipFile.CreateFromDirectory on Windows PowerShell 5.1
# writes '\' paths, which some unzip tools turn into file names instead of folders. Folder entries
# are added too, so the empty roms folder is kept (Compress-Archive drops empty folders).
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$archive = [System.IO.Compression.ZipFile]::Open($zip, [System.IO.Compression.ZipArchiveMode]::Create)
try {
    $base = (Resolve-Path $stage).Path.TrimEnd('\') + '\'
    foreach ($item in Get-ChildItem $stage -Recurse | Sort-Object FullName) {
        $name = $item.FullName.Substring($base.Length).Replace('\', '/')
        if ($item.PSIsContainer) {
            [void]$archive.CreateEntry($name + '/')
        } else {
            [void][System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $item.FullName, $name,
                [System.IO.Compression.CompressionLevel]::Optimal)
        }
    }
} finally {
    $archive.Dispose()
}
Remove-Item -Recurse -Force $stage
Write-Host "Done: $zip"
