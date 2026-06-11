$base = 'c:\Users\shanj\OneDrive\Desktop\GhostBrower 2.0\ghost-browser'
$dirs = @(
    'src\orchestrator', 'src\renderer', 'src\isolation', 'src\networking',
    'src\fingerprint', 'src\memory', 'src\ai', 'src\storage', 'src\extensions',
    'assets\tor', 'assets\blocklists', 'assets\models', 'assets\ui\icons', 'assets\ui\themes',
    'scripts',
    'tests\ipc', 'tests\networking', 'tests\fingerprint', 'tests\memory', 'tests\ai', 'tests\security',
    'installers\windows', 'installers\linux\debian', 'installers\macos'
)
foreach ($d in $dirs) {
    $path = Join-Path $base $d
    if (-not (Test-Path $path)) {
        New-Item -ItemType Directory -Force -Path $path | Out-Null
        Write-Host "Created: $d"
    }
}

# Create .gitkeep files in asset directories
$assetDirs = @('assets\tor', 'assets\blocklists', 'assets\models', 'assets\ui\icons', 'assets\ui\themes')
foreach ($d in $assetDirs) {
    $gk = Join-Path $base "$d\.gitkeep"
    if (-not (Test-Path $gk)) {
        New-Item -ItemType File -Force -Path $gk | Out-Null
    }
}

Write-Host "`nAll directories created successfully."
