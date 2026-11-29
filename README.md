# Tecflix

Plataforma de videos (CE 2103, Algoritmos y Estructuras de Datos II). Tres servicios en C++20 y un frontend en React,
desplegados en dos nodos con redundancia (V2).

| Servicio | Puerto | Para qué sirve |
|---|---|---|
| Users API | 8081 | Registro, login (JWT), perfil y cuota. Persistencia propia: archivo de registros fijos + índice en árbol B |
| Metadata API | 8082 | Metadatos de los videos (MongoDB): crear, listar con cursor, buscar, editar, visibilidad, borrar |
| Streaming API | 8083 | Subida por fragmentos, transcodificación con FFmpeg, DASH y miniaturas |
| Frontend | 5173 | React + TypeScript + Vite |

Versiones: `v1.0` (un nodo) y `v2.0` (dos nodos con redundancia, ver `deploy/README.md`).

## Levantar todo (dos nodos en una computadora)

Requisitos: Docker Desktop, Git, Node 22.

```powershell
git clone -b v2-redundancia https://github.com/gatoquenose/Proyecto-datos-2.git
cd Proyecto-datos-2
copy .env.example .env
docker compose -p nodo-a --env-file deploy/nodo-a.env -f docker-compose.nodo.yml --profile observabilidad --profile arbitro up -d --build
docker compose -p nodo-b --env-file deploy/nodo-b.env -f docker-compose.nodo.yml up -d --build
powershell -ExecutionPolicy Bypass -File scripts\mongo-rs-init.ps1
```

Frontend (usa los puertos del nodo A):

```powershell
cd frontend
npm ci
npm run dev
```

Abrir `http://localhost:5173`. Prueba de punta a punta de la API:
`scripts\smoke-test.ps1` (ver `scripts/README.md`).

Puertos del nodo B: 9081 / 9082 / 9083. Más detalle (dos computadoras, MongoDB, árbitro) en `deploy/README.md`.

## Redundancia (SPOF)

- Metadata: activo-activo. Users: activo-pasivo. Streaming: lectura en ambos nodos, escritura en el primario con respaldo.
- Los datos de Users y los archivos de video listos se copian al otro nodo.
- Si un nodo cae, el otro sigue atendiendo: ver `docs/pruebas-failover-privacidad.md`.
- Límites conocidos: `docs/limitaciones.md`.

## Pruebas

| Qué | Cómo |
|---|---|
| Users, Metadata y Streaming (C++, GoogleTest) | CI en GitHub Actions: `users-ci`, `metadata-ci`, `streaming-ci` (cobertura mínima 90 % sobre los módulos probados) |
| Frontend (unitarias) | `cd frontend; npx vitest run --coverage` |
| Frontend (extremo a extremo) | `cd frontend; npx playwright install chromium; npx playwright test` (usa un backend simulado) |
| Carga (k6 en Docker) | `loadtest\run.ps1`, resultados en `docs/pruebas-de-carga.md` |

## Estructura

- `services/users-api`, `services/metadata-api`, `services/streaming-api`: los tres servicios. `services/common`: JWT, HTTP y telemetría compartidos.
- `frontend`: aplicación web. `deploy`: nodos y nginx. `scripts`: utilidades PowerShell. `loadtest`: pruebas de carga.
- `observability`: OpenTelemetry, Prometheus y Grafana (dashboard de métricas).
- `docs`: arquitectura, decisiones, formatos de datos, streaming, observabilidad, OpenAPI.
- `SPEC.md`: enunciado del proyecto.
