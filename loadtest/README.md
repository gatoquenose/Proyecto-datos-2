# Pruebas de carga

Miden cuántas peticiones aguantan Users, Metadata y Streaming y en qué punto se degradan. Usan [k6](https://k6.io)
dentro de Docker, así que no hay que instalar nada. Entran por los balanceadores del nodo A (puertos 8081, 8082, 8083).

## Cómo funciona
1. `setup`: crea usuarios (y videos, en Metadata) y guarda sus tokens.
2. Sube los usuarios virtuales (VU) por escalones (`-Steps`, por defecto 5, 10, 25, 50, 100 y 200). Cada escalón dura
   `-StepSeconds` segundos: 5 para subir y el resto sosteniendo la carga.
3. Cada VU repite una acción con una pausa de 0,1 s.
4. Guarda `results/<servicio>-<escenario>-<corrida>.json` y muestra latencia (promedio, mediana, p90, p95, p99) y % de fallos.

Umbrales de referencia: menos de 1 % de fallos y p95 por debajo de 500 ms.

## Escenarios
| Servicio | Escenario | Qué hace |
|---|---|---|
| users | `me` / `quota` | `GET /users/me`, `GET /users/me/quota` (lectura por el árbol B) |
| users | `login` | `POST /auth/login` (Argon2id: la operación más cara) |
| users | `register` | `POST /users` (escritura: WAL, registro e índice) |
| metadata | `list` / `get` | listar videos / detalle de un video |
| metadata | `create` | crear un video (escritura en MongoDB) |
| streaming | `manifest` / `segment` | manifiesto DASH / segmento inicial de un video ya procesado |
| `mixed` | todos | mezcla parecida al uso real |

## Cómo correrla
```powershell
powershell -ExecutionPolicy Bypass -File .\loadtest\run.ps1 -Service users -Scenario all -Tag 2-nodos
powershell -ExecutionPolicy Bypass -File .\loadtest\run.ps1 -Service metadata -Scenario all -Tag 2-nodos
powershell -ExecutionPolicy Bypass -File .\loadtest\run.ps1 -Service streaming -VideoId <id> -VideoUser <usuario> -VideoPass <clave> -Tag 2-nodos
```
Para una prueba corta: `-Steps "2,5,10" -StepSeconds 15`.

## Un nodo contra dos nodos
- **2 nodos:** los dos nodos arriba. Metadata y la lectura de Streaming se reparten entre ambos; Users es activo-pasivo
  (todo va al nodo A y el B solo entra si A cae), así que Users no mejora con el segundo nodo: se mide su capacidad y su conmutación.
- **1 nodo:** `docker compose -p nodo-b -f docker-compose.nodo.yml --env-file deploy/nodo-b.env stop metadata-api streaming-api`
  y repetir las pruebas con `-Tag 1-nodo`. Para volver: mismo comando con `up -d`.

## Para que los resultados sirvan
- Mismo equipo y misma configuración entre corridas que se comparan; cambiar **una sola cosa** a la vez.
- Repetir cada corrida 3 veces y anotar si varían mucho.
- Mientras corre, en otra terminal: `docker stats` para ver CPU y memoria.
- Anotar el equipo (CPU, RAM) y los recursos de Docker Desktop.
- Con los dos nodos en el mismo computador comparten CPU: el segundo nodo no suma capacidad real, solo demuestra el reparto. Dejarlo escrito en el informe.
