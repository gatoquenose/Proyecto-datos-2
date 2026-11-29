// Prueba de carga de metadata-api (k6).
//   BASE        URL base de Metadata   (por defecto http://host.docker.internal:8082/api/v1)
//   USERS_BASE  URL base de Users      (por defecto http://host.docker.internal:8081/api/v1)
//   SCENARIO    list | get | create | mixed   (por defecto list)
//   VIDEOS      videos que se crean antes de empezar, por usuario (por defecto 3)
import http from 'k6/http';
import { check, sleep } from 'k6';
import { JSON_HEADERS, buildOptions, createUsers, authHeaders, pick, summary } from './lib.js';

const BASE = __ENV.BASE || 'http://host.docker.internal:8082/api/v1';
const USERS_BASE = __ENV.USERS_BASE || 'http://host.docker.internal:8081/api/v1';
const SCENARIO = __ENV.SCENARIO || 'list';
const VIDEOS = Number(__ENV.VIDEOS || 3);

export const options = buildOptions();

function videoBody(n) {
  return JSON.stringify({
    title: `Video de carga ${n}`, description: 'prueba de carga', author: 'k6', topic: 'carga',
    tags: ['carga', 'k6'], visibility: 'private', sizeBytes: 1024,
  });
}

export function setup() {
  const users = createUsers(USERS_BASE, 'cmeta');
  for (const user of users) {
    user.videos = [];
    for (let i = 0; i < VIDEOS; i++) {
      const r = http.post(`${BASE}/videos`, videoBody(i), { headers: { ...JSON_HEADERS, Authorization: `Bearer ${user.token}` } });
      if (r.status !== 201) throw new Error(`no se pudo crear el video: ${r.status} ${r.body}`);
      user.videos.push(r.json('id'));
    }
  }
  return { users };
}

const actions = {
  list: (data) => {
    const r = http.get(`${BASE}/videos?pageSize=20&sortBy=uploadedAt&order=desc`, authHeaders(pick(data)));
    check(r, { 'lista 200': (x) => x.status === 200 });
  },
  get: (data) => {
    const user = pick(data);
    const id = user.videos[(__ITER) % user.videos.length];
    const r = http.get(`${BASE}/videos/${id}`, authHeaders(user));
    check(r, { 'detalle 200': (x) => x.status === 200 });
  },
  create: (data) => {
    const user = pick(data);
    const r = http.post(`${BASE}/videos`, videoBody(__ITER), { headers: { ...JSON_HEADERS, Authorization: `Bearer ${user.token}` } });
    check(r, { 'crear 201': (x) => x.status === 201 });
  },
};

actions.mixed = (data) => {
  const dado = Math.random();
  if (dado < 0.6) actions.list(data);
  else if (dado < 0.9) actions.get(data);
  else actions.create(data);
};

export default function (data) {
  if (!actions[SCENARIO]) throw new Error(`SCENARIO desconocido: ${SCENARIO}`);
  actions[SCENARIO](data);
  sleep(0.1);
}

export function handleSummary(data) {
  return summary('metadata', SCENARIO, data);
}
