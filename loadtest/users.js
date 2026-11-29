// Prueba de carga de users-api (k6). Sube los usuarios virtuales (VU) por escalones y mide latencia y errores.
//   BASE      URL base de Users                       (por defecto http://host.docker.internal:8081/api/v1)
//   SCENARIO  me | quota | login | register | mixed   (por defecto me)
//   STEPS, STEP_S, USERS, TAG: ver lib.js
import http from 'k6/http';
import { check, sleep } from 'k6';
import { JSON_HEADERS, PASSWORD, buildOptions, createUsers, authHeaders, pick, summary } from './lib.js';

const BASE = __ENV.BASE || 'http://host.docker.internal:8081/api/v1';
const SCENARIO = __ENV.SCENARIO || 'me';

export const options = buildOptions();

export function setup() {
  return { users: createUsers(BASE, 'carga') };
}

const actions = {
  me: (data) => {
    const r = http.get(`${BASE}/users/me`, authHeaders(pick(data)));
    check(r, { 'me 200': (x) => x.status === 200 });
  },
  quota: (data) => {
    const r = http.get(`${BASE}/users/me/quota`, authHeaders(pick(data)));
    check(r, { 'quota 200': (x) => x.status === 200 });
  },
  login: (data) => {
    const user = pick(data);
    const r = http.post(`${BASE}/auth/login`, JSON.stringify({ username: user.username, password: PASSWORD }), { headers: JSON_HEADERS });
    check(r, { 'login 200': (x) => x.status === 200 });
  },
  register: () => {
    const username = `reg${Date.now()}v${__VU}i${__ITER}`;
    const body = JSON.stringify({ username, email: `${username}@example.test`, password: PASSWORD });
    const r = http.post(`${BASE}/users`, body, { headers: JSON_HEADERS });
    check(r, { 'registro 201': (x) => x.status === 201 });
  },
};

// Mezcla parecida al uso real: casi todo lecturas, algo de inicios de sesion.
actions.mixed = (data) => {
  const dado = Math.random();
  if (dado < 0.7) actions.me(data);
  else if (dado < 0.9) actions.quota(data);
  else actions.login(data);
};

export default function (data) {
  if (!actions[SCENARIO]) throw new Error(`SCENARIO desconocido: ${SCENARIO}`);
  actions[SCENARIO](data);
  sleep(0.1);
}

export function handleSummary(data) {
  return summary('users', SCENARIO, data);
}
