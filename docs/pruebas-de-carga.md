# Pruebas de carga (V2)

Mediciones con k6 (`loadtest/`), escalones de 5 a 200 usuarios virtuales, 30 s por escalón, ~3 min por corrida.
Todo corre en un mismo computador con Docker Desktop (dos nodos y k6 comparten CPU). Los JSON completos están en `loadtest/results/`.
Cada corrida es una sola repetición: diferencias de ~10 % entre corridas son ruido.

## 1. Línea base (antes de optimizar)

### Users (un nodo activo)
| Corrida | Peticiones/s | Promedio (ms) | p95 (ms) | p99 (ms) | Máximo (ms) | Fallos |
|---|---|---|---|---|---|---|
| login | 22 | 2774 | 7422 | 7538 | 8244 | 0.00 % |
| me | 444 | 39 | 208 | 334 | 914 | 22.33 % |
| quota | 451 | 36 | 115 | 256 | 2165 | 39.52 % |
| mixed | 159 | 291 | 1640 | 2826 | 4424 | 0.00 % |

### Metadata, 1 nodo contra 2 nodos
| Corrida | Peticiones/s | Promedio (ms) | p95 (ms) | p99 (ms) | Máximo (ms) | Fallos |
|---|---|---|---|---|---|---|
| list, 1 nodo | 210 | 196 | 584 | 625 | 701 | 0.00 % |
| list, 2 nodos | 203 | 207 | 734 | 2038 | 2784 | 0.00 % |
| get, 1 nodo | 220 | 182 | 621 | 711 | 846 | 0.00 % |
| get, 2 nodos | 223 | 177 | 534 | 2020 | 2726 | 0.00 % |
| mixed, 1 nodo | 150 | 314 | 885 | 979 | 1314 | 0.00 % |
| mixed, 2 nodos | 154 | 301 | 1034 | 2100 | 3073 | 0.00 % |

### Streaming (reproducción), 1 nodo contra 2 nodos
| Corrida | Peticiones/s | Promedio (ms) | p95 (ms) | p99 (ms) | Máximo (ms) | Fallos |
|---|---|---|---|---|---|---|
| manifest, 1 nodo | 189 | 235 | 688 | 776 | 852 | 0.00 % |
| manifest, 2 nodos | 123 | 415 | 1898 | 2522 | 7017 | 0.00 % |
| segment, 1 nodo | 190 | 233 | 702 | 848 | 924 | 0.00 % |
| segment, 2 nodos | 155 | 305 | 1054 | 2356 | 5282 | 0.00 % |
| mixed, 1 nodo | 187 | 238 | 686 | 785 | 967 | 0.00 % |
| mixed, 2 nodos | 139 | 348 | 1317 | 2742 | 5181 | 0.00 % |

Con los dos nodos en el mismo computador no hay capacidad extra: el segundo nodo comparte el CPU. Users es activo-pasivo, así que no se reparte.

## 2. Optimizaciones (cada una medida contra la corrida anterior de su escenario)

### Optimización 1: Metadata atiende varias conexiones a la vez (hilos + pool de MongoDB)
Causa: `run_http_service` atendía una conexión y una petición a la vez.
| Corrida | Peticiones/s | Promedio (ms) | p95 (ms) | p99 (ms) | Máximo (ms) | Fallos |
|---|---|---|---|---|---|---|
| mixed, antes | 154 | 301 | 1034 | 2100 | 3073 | 0.00 % |
| mixed, después | 245 | 147 | 515 | 756 | 1201 | 0.00 % |
| list, antes | 203 | 207 | 734 | 2038 | 2784 | 0.00 % |
| list, después | 269 | 128 | 514 | 740 | 1259 | 0.00 % |
| get, antes | 223 | 177 | 534 | 2020 | 2726 | 0.00 % |
| get, después | 332 | 83 | 319 | 442 | 743 | 12.03 % |

### Optimización 2: nginx con conexiones persistentes hacia los servicios (`keepalive`)
Causa: nginx abría una conexión nueva por petición; bajo carga aparecían errores 502.
| Corrida | Peticiones/s | Promedio (ms) | p95 (ms) | p99 (ms) | Máximo (ms) | Fallos |
|---|---|---|---|---|---|---|
| get, antes | 332 | 83 | 319 | 442 | 743 | 12.03 % |
| get, después | 381 | 60 | 96 | 163 | 10545 | 0.00 % |
| mixed, antes | 245 | 147 | 515 | 756 | 1201 | 0.00 % |
| mixed, después | 256 | 138 | 260 | 379 | 19848 | 0.00 % |
| Users quota, antes | 524 | 91 | 246 | 302 | 404 | 0.33 % |
| Users quota, después | 361 | 71 | 19 | 66 | 14268 | 0.00 % |

### Optimización 3: Streaming recuerda 10 s el permiso de reproducción
Causa: cada segmento consultaba a Metadata. Misma compilación, con `STREAMING_ACCESS_CACHE_SECONDS=0` (antes) y `10` (después).
| Corrida | Peticiones/s | Promedio (ms) | p95 (ms) | p99 (ms) | Máximo (ms) | Fallos |
|---|---|---|---|---|---|---|
| segment, antes | 217 | 197 | 37 | 7126 | 18028 | 0.02 % |
| segment, después | 420 | 49 | 24 | 51 | 13681 | 0.00 % |

### Optimización 4: nginx usa solo la IPv4 del nodo par
Causa sospechada: intentos a una dirección IPv6 inalcanzable. Mejora Metadata; en Streaming la diferencia está dentro del ruido.
| Corrida | Peticiones/s | Promedio (ms) | p95 (ms) | p99 (ms) | Máximo (ms) | Fallos |
|---|---|---|---|---|---|---|
| Metadata mixed, antes | 256 | 138 | 260 | 379 | 19848 | 0.00 % |
| Metadata mixed, después | 302 | 103 | 178 | 252 | 12896 | 0.00 % |
| Streaming segment, antes | 420 | 49 | 24 | 51 | 13681 | 0.00 % |
| Streaming segment, después | 399 | 57 | 41 | 86 | 13664 | 0.00 % |

### Optimización 5: más hilos y cola de conexiones en Users y Streaming (cpp-httplib)
Causa: el pool por defecto tiene pocos hilos y cada conexión keep-alive inactiva ocupa uno (una petición nueva esperaba hasta 5 s); la cola de conexiones por defecto es 5. Se limita a 2-8 los hashes Argon2 simultáneos para acotar la memoria.
| Corrida | Peticiones/s | Promedio (ms) | p95 (ms) | p99 (ms) | Máximo (ms) | Fallos |
|---|---|---|---|---|---|---|
| Streaming segment, antes | 399 | 57 | 41 | 86 | 13664 | 0.00 % |
| Streaming segment, después | 553 | 13 | 37 | 59 | 872 | 0.00 % |
| Users quota, antes | 361 | 71 | 19 | 66 | 14268 | 0.00 % |
| Users quota, después | 457 | 37 | 13 | 29 | 7779 | 0.00 % |
| Users mixed, antes | 159 | 291 | 1640 | 2826 | 4424 | 0.00 % |
| Users mixed, después | 144 | 344 | 1330 | 6038 | 33858 | 0.00 % |

Users `mixed` no mejora: su límite es el login (Argon2id), que consume CPU a propósito; con más hilos los inicios de sesión esperan su turno y la cola larga afecta la cola de latencia.

## 3. Lo que NO se resolvió
- Users `login` es CPU-bound por diseño (Argon2id interactivo de libsodium); no se bajó el costo para no debilitar las contraseñas.
- Cada corrida se repitió una sola vez; no hay intervalos de confianza.
- Con dos nodos en el mismo computador no se puede medir escalado real.
