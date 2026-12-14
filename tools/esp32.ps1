param(
    [ValidateSet('Setup','Build','Ports','Upload','Monitor')]
    [string]$Action = 'Build',
    [string]$Port = '',
    [string]$CliPath = 'arduino-cli',
    [string]$ConfigPath = ''
)
$ErrorActionPreference = 'Stop'
$projectRoot = Split-Path -Parent $PSScriptRoot
if (-not $ConfigPath) { $ConfigPath = Join-Path $projectRoot 'arduino-cli.yaml' }
$settings = Get-Content (Join-Path $projectRoot 'project.json') -Raw | ConvertFrom-Json
$sketchPath = Join-Path $projectRoot $settings.sketch
$buildPath = Join-Path $projectRoot 'build'
$cachePath = Join-Path $projectRoot '.build-cache'
if (-not (Get-Command $CliPath -ErrorAction SilentlyContinue)) {
    throw 'Install Arduino CLI and add it to PATH, or pass -CliPath with its full path. See README.md.'
}
function Invoke-Arduino {
    param([string[]]$CliArguments)
    & $CliPath --config-file $ConfigPath @CliArguments
    if ($LASTEXITCODE -ne 0) { throw "Arduino CLI failed (exit $LASTEXITCODE)." }
}
function Build-Firmware {
    Invoke-Arduino -CliArguments @('compile','--fqbn',$settings.fqbn,'--jobs','4','--build-path',$cachePath,'--output-dir',$buildPath,$sketchPath)
}
if ($Action -in @('Upload','Monitor') -and [string]::IsNullOrWhiteSpace($Port)) {
    throw 'Pass -Port, for example COM5 or /dev/ttyUSB0. Use -Action Ports first.'
}
switch ($Action) {
    'Setup' {
        Invoke-Arduino -CliArguments @('core','update-index')
        Invoke-Arduino -CliArguments @('core','install',"esp32:esp32@$($settings.esp32_core)")
        Invoke-Arduino -CliArguments @('lib','update-index')
        foreach ($lib in $settings.libraries) {
            Invoke-Arduino -CliArguments @('lib','install',"$($lib.name)@$($lib.version)")
        }
    }
    'Build' { Build-Firmware }
    'Ports' { Invoke-Arduino -CliArguments @('board','list') }
    'Upload' {
        Build-Firmware
        Invoke-Arduino -CliArguments @('upload','--fqbn',$settings.fqbn,'--port',$Port,'--input-dir',$buildPath,$sketchPath)
    }
    'Monitor' { Invoke-Arduino -CliArguments @('monitor','--port',$Port,'--config','baudrate=115200') }
}
