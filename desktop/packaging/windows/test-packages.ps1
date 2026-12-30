# Installs the setup program for the current user, runs it, updates it and removes it, then
# unpacks and runs the zip.
#   test-packages.ps1 -Packages <folder with both files> -Version <expected version>
param(
    [Parameter(Mandatory)] [string] $Packages,
    [Parameter(Mandatory)] [string] $Version
)
$ErrorActionPreference = 'Stop'

function Invoke-Checked([string] $File, [string[]] $Arguments) {
    # Setup programs do not write to the console; wait for them and look at the exit code.
    $process = Start-Process -FilePath $File -ArgumentList $Arguments -Wait -PassThru
    if ($process.ExitCode -ne 0) { throw "$File $Arguments ended with $($process.ExitCode)" }
}

function Test-Program([string] $Program) {
    # Through a pipe, because PowerShell does not wait for a GUI program otherwise.
    $text = (& $Program --version | Out-String).Trim()
    if ($text -ne "b2op-hub-editor $Version") { throw "--version printed: $text" }
    $doctor = & $Program --doctor | Out-String
    Write-Host $doctor
    if ($LASTEXITCODE -ne 0) { throw "--doctor ended with $LASTEXITCODE" }
    if ($doctor -match 'MISSING') { throw 'Resources are missing' }
}

$setup = Join-Path $Packages "b2op-hub-editor-$Version-windows-x86_64-setup.exe"
$folder = Join-Path $env:LOCALAPPDATA 'Programs\B2OP Hub Editor'
$shortcut = Join-Path $env:APPDATA 'Microsoft\Windows\Start Menu\Programs\B2OP Hub Editor.lnk'
$registry = 'HKCU:\Software\Microsoft\Windows\CurrentVersion\Uninstall\b2op-hub-editor'

Invoke-Checked $setup '/S', '/CurrentUser'
Test-Program (Join-Path $folder 'b2op-hub-editor.exe')
foreach ($path in $shortcut, $registry) {
    if (-not (Test-Path $path)) { throw "Not created: $path" }
}
Invoke-Checked $setup '/S', '/CurrentUser' # an update

Invoke-Checked (Join-Path $folder 'Uninstall.exe') '/S', '/CurrentUser'
# The uninstaller continues as a copy of itself, which Start-Process does not wait for.
for ($i = 0; $i -lt 60 -and (Test-Path $folder); $i++) { Start-Sleep -Milliseconds 500 }
foreach ($path in $folder, $shortcut, $registry) {
    if (Test-Path $path) { throw "Left behind: $path" }
}

$unpacked = Join-Path ([IO.Path]::GetTempPath()) 'b2op-zip-test'
if (Test-Path $unpacked) { Remove-Item -Recurse -Force $unpacked }
Expand-Archive (Join-Path $Packages "b2op-hub-editor-$Version-windows-x86_64.zip") $unpacked
Test-Program (Join-Path $unpacked "b2op-hub-editor-$Version-windows-x86_64\b2op-hub-editor.exe")
Remove-Item -Recurse -Force $unpacked
Write-Host 'All packages passed.'
