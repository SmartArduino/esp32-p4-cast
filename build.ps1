param([Parameter(ValueFromRemainingArguments=$true)] $IdfArgs)
$ErrorActionPreference = 'Stop'
if (-not $IdfArgs) { $IdfArgs = @('build') }
if (-not (Get-Command idf.py -ErrorAction SilentlyContinue)) {
    $env:IDF_TOOLS_PATH = 'C:\Espressif\tools'
    $env:IDF_PATH = $null
    $env:IDF_PYTHON_ENV_PATH = $null
    . C:\Espressif\v5.5.3\esp-idf\export.ps1 | Out-Null
}
Push-Location $PSScriptRoot
try { idf.py @IdfArgs; $result = $LASTEXITCODE }
finally { Pop-Location }
exit $result
