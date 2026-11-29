<#
 Corre una prueba de carga con k6 dentro de Docker (sin instalar nada).
 Requisito: los nodos ya levantados (ver deploy/README.md). Las pruebas entran por los balanceadores
 del nodo A (8081, 8082, 8083) usando host.docker.internal.

 Ejemplos:
   .\loadtest\run.ps1 -Service users -Scenario all -Tag baseline
   .\loadtest\run.ps1 -Service metadata -Scenario all -Tag 2-nodos
   .\loadtest\run.ps1 -Service streaming -VideoId <id> -VideoUser <usuario> -VideoPass <clave> -Tag 2-nodos
   .\loadtest\run.ps1 -Service users -Scenario login -Tag prueba -Steps "2,5,10" -StepSeconds 15
#>
param(
    [Parameter(Mandatory = $true)][ValidateSet('users', 'metadata', 'streaming')][string]$Service,
    [string]$Scenario = 'all',
    [string]$Tag = 'baseline',
    [string]$Steps = '5,10,25,50,100,200',
    [int]$StepSeconds = 30,
    [int]$Users = 20,
    [string]$UsersBase = 'http://host.docker.internal:8081/api/v1',
    [string]$MetadataBase = 'http://host.docker.internal:8082/api/v1',
    [string]$StreamingBase = 'http://host.docker.internal:8083/api/v1',
    [string]$VideoId = '',
    [string]$VideoUser = '',
    [string]$VideoPass = ''
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force -Path (Join-Path $PSScriptRoot 'results') | Out-Null

$all = @{
    users     = @('me', 'quota', 'login', 'mixed')
    metadata  = @('list', 'get', 'mixed')
    streaming = @('manifest', 'segment', 'mixed')
}
$base = @{ users = $UsersBase; metadata = $MetadataBase; streaming = $StreamingBase }
$list = if ($Scenario -eq 'all') { $all[$Service] } else { @($Scenario) }

foreach ($s in $list) {
    Write-Host "=== $Service / $s (corrida $Tag) ===" -ForegroundColor Cyan
    docker run --rm -i `
        -v "${PSScriptRoot}:/loadtest" `
        -e "BASE=$($base[$Service])" -e "USERS_BASE=$UsersBase" -e "SCENARIO=$s" -e "TAG=$Tag" -e "STEPS=$Steps" `
        -e "STEP_S=$StepSeconds" -e "USERS=$Users" `
        -e "VIDEO_ID=$VideoId" -e "VIDEO_USER=$VideoUser" -e "VIDEO_PASS=$VideoPass" `
        grafana/k6:0.54.0 run "/loadtest/$Service.js"
    # 99 = algun umbral no se cumplio (esperado cuando se busca el limite); no es un fallo de la prueba.
    if ($LASTEXITCODE -ne 0 -and $LASTEXITCODE -ne 99) { throw "k6 termino con error ($LASTEXITCODE)" }
}
Write-Host "Resultados en loadtest\results" -ForegroundColor Green
