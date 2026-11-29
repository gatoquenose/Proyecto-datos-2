# Limitaciones conocidas (V2)

Lo que el sistema **no** garantiza, dicho con claridad.

## Redundancia (nodos A y B)
- **Users:** cada cambio se copia al otro nodo en el momento. Si esa copia falla, el otro nodo se corrige en su próximo arranque.
  Los usuarios eliminados mientras el otro nodo estaba caído **no** se eliminan en él al volver.
- **Streaming:** solo se copian los archivos reproducibles (`dash/` y miniatura) de videos ya procesados. El original no se copia.
  Si el otro nodo está caído, la copia queda pendiente y se reintenta al reiniciar el nodo que tiene el video.
  El borrado de un video en el par es de mejor esfuerzo: si el par está caído, sus archivos quedan huérfanos.
- **Subidas en curso:** si el nodo que recibe una subida cae, la subida no continúa en el otro nodo; hay que volver a subir el video.
- **MongoDB:** réplica de dos nodos con árbitro (sin datos). Escribe con `w:1`: si el primario cae antes de replicar, la escritura más reciente puede perderse.
  Si el árbitro y un nodo de datos caen a la vez, se pierde la mayoría y la base queda de solo lectura.
- **Observabilidad:** el colector, Prometheus, Grafana y Aspire corren una sola vez (un único punto de falla, fuera del alcance de la redundancia).
- **Balanceador:** cada nodo tiene su nginx; el cliente debe conocer ambas direcciones (no hay IP virtual compartida).

## Procesamiento de video
- FFmpeg falla con algunos videos (códecs o contenedores no soportados). Esos videos quedan en estado `failed` y no se muestran en la lista.

## Rendimiento y seguridad de las optimizaciones (V2)
- **Permiso de reproducción en memoria (Streaming):** el permiso para ver un video se recuerda `STREAMING_ACCESS_CACHE_SECONDS` (10 s por defecto).
  Si un video pasa de público a privado, otro usuario puede seguir viéndolo hasta 10 s. `0` apaga la memoria. Al borrar un video se olvida todo.
- **Login (Users):** es lo más costoso (Argon2id). Se limitan a 2-8 los hashes simultáneos (`USERS_HASH_CONCURRENCY`) para no agotar la RAM
  (cada hash usa 64 MiB); con muchos inicios de sesión a la vez esperan su turno y su latencia sube.
- **Metadata:** atiende hasta 64 conexiones a la vez (`METADATA_MAX_CONNECTIONS`); una conexión inactiva libera su hilo a los 30 s.
- **Mediciones:** una sola repetición por corrida y, con dos nodos en el mismo computador, no se mide escalado real. Ver `docs/pruebas-de-carga.md`.

## nginx guarda las IP de los contenedores

nginx resuelve los nombres de los servicios (`users-api`, `streaming-api`, ...) una sola vez, al arrancar.
Si un servicio se recrea después (por ejemplo con `docker compose up --build`), cambia de IP y el nginx del
nodo sigue apuntando a la antigua: la réplica local responde `Connection refused` y el balanceador devuelve 502
aunque el servicio esté sano (`localhost:19081/health` responde 200).

- Cómo se detecta: `docker logs <nodo>-nginx-1` muestra `connect() failed (111: Connection refused)` hacia una IP `172.x`.
- Solución operativa: reiniciar el nginx del nodo (`docker restart <nodo>-nginx-1`) después de recrear servicios.
- Solución definitiva (no implementada): `resolver 127.0.0.11` con variables en `proxy_pass`, o nginx Plus con `resolve`.
