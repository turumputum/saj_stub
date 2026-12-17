param([string]$IdfProfile = 'C:\Espressif\tools\Microsoft.v5.5.4.PowerShell_profile.ps1')
$ErrorActionPreference = 'Stop'
if (-not $env:IDF_PATH) {
    if (-not (Test-Path -LiteralPath $IdfProfile)) {
        throw 'Run this script from an ESP-IDF 5.5 PowerShell.'
    }
    . $IdfProfile
}
# Work locally so Ninja and Python never need to run in a UNC directory.
$stage = Join-Path $env:TEMP ('saj-s3-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $stage | Out-Null
Write-Host "Local build directory $stage"
foreach ($item in 'CMakeLists.txt','sdkconfig.defaults','main') {
    Copy-Item -LiteralPath (Join-Path $PSScriptRoot $item) -Destination $stage -Recurse
}
Push-Location -LiteralPath $stage
try {
    python "$env:IDF_PATH\tools\idf.py" build
    if ($LASTEXITCODE) { throw 'ESP-IDF build failed' }
    Push-Location build
    try {
        python -m esptool --chip esp32s3 merge_bin -o saj_stub_full.bin '@flash_args'
        if ($LASTEXITCODE) { throw 'Image merge failed' }
        $dest = Join-Path $PSScriptRoot 'firmware'
        New-Item -Path $dest -ItemType Directory -Force | Out-Null
        Copy-Item -LiteralPath saj_stub_full.bin -Destination $dest -Force
        Get-FileHash -LiteralPath (Join-Path $dest 'saj_stub_full.bin') | Format-List
    } finally { Pop-Location }
} finally { Pop-Location }
