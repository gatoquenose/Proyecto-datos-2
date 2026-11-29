// Prueba de carga de la reproduccion de streaming-api (k6): manifiesto, miniatura y segmento inicial.
// Necesita un video ya procesado ("ready"). Se pasa con VIDEO_ID y las credenciales de su dueno.
//   BASE        URL base de Streaming  (por defecto http://host.docker.internal:8083/api/v1)
//   USERS_BASE  URL base de Users      (por defecto http://host.docker.internal:8081/api/v1)
//   VIDEO_ID, VIDEO_USER, VIDEO_PASS   video y dueno
//   SCENARIO    manifest | thumbnail | segment | mixed   (por defecto mixed)
import http from 'k6/http';
import { check, sleep } from 'k6';
import { buildOptions, login, summary } from './lib.js';

const BASE = __ENV.BASE || 'http://host.docker.internal:8083/api/v1';
const USERS_BASE = __ENV.USERS_BASE || 'http://host.docker.internal:8081/api/v1';
const SCENARIO = __ENV.SCENARIO || 'mixed';
const VIDEO_ID = __ENV.VIDEO_ID;
const SEGMENT = __ENV.SEGMENT || 'init-stream0.m4s';

export const options = buildOptions();

export function setup() {
  if (!VIDEO_ID || !__ENV.VIDEO_USER || !__ENV.VIDEO_PASS) {
    throw new Error('Faltan VIDEO_ID, VIDEO_USER y VIDEO_PASS (un video ya procesado)');
  }
  const token = login(USERS_BASE, __ENV.VIDEO_USER, __ENV.VIDEO_PASS);
  const headers = { Authorization: `Bearer ${token}` };
  for (const path of ['manifest.mpd', `dash/${SEGMENT}`]) {
    const r = http.get(`${BASE}/videos/${VIDEO_ID}/${path}`, { headers });
    if (r.status !== 200) throw new Error(`${path} respondio ${r.status}; el video debe estar procesado`);
  }
  return { headers };
}

const paths = {
  manifest: 'manifest.mpd',
  thumbnail: 'thumbnail',
  segment: `dash/${SEGMENT}`,
};

export default function (data) {
  let path = paths[SCENARIO];
  if (SCENARIO === 'mixed') {
    const dado = Math.random();
    path = dado < 0.2 ? paths.manifest : (dado < 0.3 ? paths.thumbnail : paths.segment);
  }
  if (!path) throw new Error(`SCENARIO desconocido: ${SCENARIO}`);
  const r = http.get(`${BASE}/videos/${VIDEO_ID}/${path}`, { headers: data.headers });
  check(r, { 'video 200': (x) => x.status === 200 });
  sleep(0.1);
}

export function handleSummary(data) {
  return summary('streaming', SCENARIO, data);
}
