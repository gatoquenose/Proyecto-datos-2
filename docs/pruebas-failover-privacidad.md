# Pruebas de failover y de privacidad (V2)

Fecha: 2026-11-29. Dos nodos locales: A (puertos 8081-8083) y B (9081-9083). Usuario `smoke18214`, video privado
`4ffd2c5d-d29f-4105-98de-b28bafa8ecaf` (estado `ready`).

## Failover: se apaga el nodo A

Se detuvieron `nodo-a-nginx-1`, `nodo-a-users-api-1`, `nodo-a-metadata-api-1` y `nodo-a-streaming-api-1`
(MongoDB y su árbitro siguen arriba; el árbitro comparte máquina con el nodo A, ver `limitaciones.md`).

| Petición contra el nodo B | Resultado |
|---|---|
| `POST :9081/api/v1/auth/login` | 200, token válido |
| `GET :9081/api/v1/users/me` | 200, mismos datos que en el nodo A (cuota y uso) |
| `GET :9082/api/v1/videos` | 200, el video `ready` aparece |
| `GET :9083/api/v1/videos/{id}/manifest.mpd` | 200 (archivos DASH replicados) |

Incidente durante la prueba: la primera vez, login y manifest dieron 502 porque el nginx de B tenía en caché la IP
anterior de los contenedores locales. Se resolvió con `docker restart nodo-b-nginx-1`; ver `limitaciones.md`.

## Privacidad: segunda cuenta

Cuenta `otro18214` (no es la dueña del video privado):

| Petición | Resultado esperado | Resultado |
|---|---|---|
| `GET /api/v1/videos` | listado sin el video privado | `items: []` |
| `GET /api/v1/videos/{id}` | no accesible | 404 |
| `GET /api/v1/videos/{id}/manifest.mpd` | no accesible | 404 |
