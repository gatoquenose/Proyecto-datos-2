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
