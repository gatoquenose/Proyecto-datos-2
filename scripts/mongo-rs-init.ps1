# Inicializa la réplica de MongoDB (rs0): un miembro por nodo y un árbitro (tercer voto).
# Se puede ejecutar de nuevo sin problema: si la réplica ya existe, solo agrega el árbitro que falte.
# Uso (una sola computadora, árbitro junto al nodo A):
#   powershell -ExecutionPolicy Bypass -File scripts\mongo-rs-init.ps1
# Dos computadoras + árbitro en una tercera:
#   -HostA <ip A> -HostB <ip B> -ArbiterHost <ip tercera>
param(
    [string]$HostA = 'host.docker.internal',
    [int]$PortA = 27017,
    [string]$HostB = 'host.docker.internal',
    [int]$PortB = 27018,
    [string]$ArbiterHost = 'host.docker.internal',
    [int]$ArbiterPort = 27019,
    [string]$Proyecto = 'nodo-a'
)
$ErrorActionPreference = 'Stop'

$js = @"
let estado = null;
try { estado = rs.status(); } catch (e) { estado = null; }
if (estado === null || estado.ok !== 1) {
  printjson(rs.initiate({ _id: 'rs0', members: [
    { _id: 0, host: '${HostA}:${PortA}', priority: 2 },
    { _id: 1, host: '${HostB}:${PortB}', priority: 1 },
    { _id: 2, host: '${ArbiterHost}:${ArbiterPort}', arbiterOnly: true }
  ]}));
} else if (!rs.conf().members.some(m => m.arbiterOnly)) {
  // Con árbitro, la confirmación por defecto debe ser w:1 (un árbitro no guarda datos para confirmar 'majority').
  printjson(db.adminCommand({ setDefaultRWConcern: 1, defaultWriteConcern: { w: 1 } }));
  printjson(rs.addArb('${ArbiterHost}:${ArbiterPort}'));
} else {
  print('La réplica ya tiene árbitro.');
}
"@

$contenedor = docker ps --filter "label=com.docker.compose.project=$Proyecto" --filter "label=com.docker.compose.service=mongo" --format "{{.Names}}"
if (-not $contenedor) { throw "No encuentro el contenedor de mongo del proyecto $Proyecto. ¿Levantó el nodo?" }
$js | docker exec -i $contenedor mongosh --quiet
Write-Host 'Esperando al primario...'
Start-Sleep -Seconds 12
'rs.status().members.forEach(m => print(m.name + " -> " + m.stateStr))' | docker exec -i $contenedor mongosh --quiet
