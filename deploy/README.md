# Despliegue de V2.0: dos nodos

Cada máquina corre un **nodo** completo: Users, Metadata, Streaming, MongoDB y un balanceador nginx.

| Componente | Cómo se redunda |
|---|---|
| Metadata | Activo-activo: el balanceador reparte entre los dos nodos. Solo depende de MongoDB. |
| MongoDB | Réplica `rs0` con un miembro por nodo. |
| Users | Activo-pasivo: todo va al nodo A; si no responde, pasa al B. |
| Streaming | Las subidas y el estado de procesamiento van al nodo A (con respaldo en B); la lectura de video se reparte entre los dos nodos. |

Los servicios hablan entre sí por el balanceador de su propio nodo, no por una instancia fija.

## Puertos

| | Nodo A | Nodo B |
|---|---|---|
| Balanceador Users / Metadata / Streaming | 8081 / 8082 / 8083 | 9081 / 9082 / 9083 |
| Instancias Users / Metadata / Streaming | 18081 / 18082 / 18083 | 19081 / 19082 / 19083 |
| MongoDB | 27017 | 27018 |

## En una sola computadora (desarrollo y pruebas)

```powershell
docker compose -p nodo-a --env-file deploy/nodo-a.env -f docker-compose.nodo.yml --profile observabilidad --profile arbitro up -d --build
docker compose -p nodo-b --env-file deploy/nodo-b.env -f docker-compose.nodo.yml up -d --build
powershell -ExecutionPolicy Bypass -File scripts\mongo-rs-init.ps1
```

## En dos computadoras

1. En ambas, `git clone` y `.env` (copia de `.env.example`).
2. En `deploy/nodo-a.env` y `deploy/nodo-b.env`, reemplazar `host.docker.internal` por la IP real de cada máquina
   (`PEER_HOST`, `MONGO_URI` y `OTEL_ENDPOINT`).
3. Abrir en el firewall los puertos de la tabla.
4. Nodo A: el primer comando de arriba. Nodo B: el segundo. Luego, desde el A, `scripts\mongo-rs-init.ps1 -HostA <ip A> -HostB <ip B>`.

## Probar que funciona

```powershell
powershell -ExecutionPolicy Bypass -File scripts\smoke-test.ps1 -UsersUrl http://localhost:8081/api/v1 -MetadataUrl http://localhost:8082/api/v1 -StreamingUrl http://localhost:8083/api/v1 -VideoPath "C:\ruta\video.mp4"
docker compose -p nodo-b stop          # simula la caída del nodo B
# repetir el smoke test: debe seguir pasando
docker compose -p nodo-b --env-file deploy/nodo-b.env -f docker-compose.nodo.yml start
```

## Estado de la replicación de datos

- **Metadata y MongoDB:** replicados.
- **Users:** cada cambio (usuarios y reservas de cuota) se copia al otro nodo en el momento (`USERS_PEER_HOST` / `USERS_PEER_PORT`).
  Si el otro nodo está caído se omite y, al volver, se pone al día pidiendo una copia completa antes de atender. Límites: la copia
  de una petición es de mejor esfuerzo (si falla, el otro nodo se corrige en su próximo arranque) y los usuarios eliminados mientras
  el otro nodo estaba caído no se eliminan en él.
- **Streaming:** cuando un video queda listo, sus archivos reproducibles (`dash/` y la miniatura) se copian al otro nodo
  (`STREAMING_PEER_HOST` / `STREAMING_PEER_PORT`); el original no se copia. Si el otro nodo está caído, la copia queda pendiente
  y se reintenta al reiniciar el nodo que tiene el video. Una subida **en curso** no continúa en el otro nodo si el primero cae.

## MongoDB y el árbitro

Con solo dos miembros de datos, si cae uno el otro pierde la mayoría y deja de escribir. Por eso la réplica lleva un **árbitro**
(un tercer voto que no guarda datos). Para tolerar la caída de *cualquiera* de los dos nodos, el árbitro debe estar en una **tercera
máquina** (`docker run -d -p 27019:27017 mongo:7 mongod --replSet rs0 --bind_ip_all`, y pasar `-ArbiterHost <ip>` al script).
En pruebas locales va junto al nodo A: sobrevive a la caída del nodo B, pero no a la del A.

La confirmación de escritura por defecto queda en `w:1` (un árbitro no confirma escrituras): una escritura reciente podría perderse
si cae el primario antes de replicarla.
