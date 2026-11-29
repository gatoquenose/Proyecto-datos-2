// Piezas comunes de las pruebas de carga (k6): escalones de VU, umbrales y resumen.
import http from 'k6/http';

export const JSON_HEADERS = { 'Content-Type': 'application/json' };
export const PASSWORD = 'ClaveDeCarga123';
export const TAG = __ENV.TAG || 'prueba';
export const STEPS = (__ENV.STEPS || '5,10,25,50,100,200').split(',').map(Number);
const STEP_S = Number(__ENV.STEP_S || 30);
const USERS = Number(__ENV.USERS || 20);
const CODES = [0, 400, 401, 403, 404, 409, 429, 500, 502, 503, 504];

// Cada escalon: 5 s para subir a los VU del escalon y el resto manteniendolos.
export function buildOptions() {
  const stages = [];
  for (const target of STEPS) {
    stages.push({ duration: '5s', target });
    stages.push({ duration: `${Math.max(STEP_S - 5, 1)}s`, target });
  }
  stages.push({ duration: '5s', target: 0 });
  return {
    setupTimeout: '300s',
    scenarios: {
      carga: { executor: 'ramping-vus', startVUs: 0, stages, gracefulRampDown: '10s' },
    },
    thresholds: {
      http_req_failed: [{ threshold: 'rate<0.01', abortOnFail: false }],
      http_req_duration: [{ threshold: 'p(95)<500', abortOnFail: false }],
      // Contadores por codigo de respuesta (solo para que aparezcan en el resumen).
      ...Object.fromEntries(CODES.map((c) => [`http_reqs{status:${c}}`, ['count>=0']])),
    },
    summaryTrendStats: ['avg', 'min', 'med', 'p(90)', 'p(95)', 'p(99)', 'max'],
  };
}

// Crea USERS usuarios en Users y devuelve su token. Se usa en setup().
export function createUsers(usersBase, prefix) {
  const run = Date.now();
  const users = [];
  for (let i = 0; i < USERS; i++) {
    const username = `${prefix}${run}x${i}`;
    const body = JSON.stringify({ username, email: `${username}@example.test`, password: PASSWORD });
    const created = http.post(`${usersBase}/users`, body, { headers: JSON_HEADERS });
    if (created.status !== 201) {
      throw new Error(`no se pudo crear ${username}: ${created.status} ${created.body}`);
    }
    users.push({ username, token: login(usersBase, username, PASSWORD) });
  }
  return users;
}

export function login(usersBase, username, password) {
  const r = http.post(`${usersBase}/auth/login`, JSON.stringify({ username, password }), { headers: JSON_HEADERS });
  if (r.status !== 200) throw new Error(`no se pudo iniciar sesion con ${username}: ${r.status} ${r.body}`);
  return r.json('accessToken');
}

export function authHeaders(user) {
  return { headers: { Authorization: `Bearer ${user.token}` } };
}

export function pick(data) {
  return data.users[(__VU + __ITER) % data.users.length];
}

function fmt(n) {
  return n === undefined ? '-' : n.toFixed(1);
}

function errorCodes(data) {
  const out = [];
  for (const c of CODES) {
    const m = data.metrics[`http_reqs{status:${c}}`];
    if (m && m.values.count > 0) out.push(`${c === 0 ? 'sin-respuesta' : c}=${m.values.count}`);
  }
  return out.length ? out.join(' ') : 'ninguno';
}

export function summary(service, scenario, data) {
  const d = data.metrics.http_req_duration.values;
  const reqs = data.metrics.http_reqs.values;
  const failed = data.metrics.http_req_failed ? data.metrics.http_req_failed.values.rate * 100 : 0;
  const lineas = [
    `\n=== ${service} | escenario ${scenario} | corrida ${TAG} ===`,
    `peticiones: ${reqs.count}   por segundo (promedio): ${fmt(reqs.rate)}   VU maximos: ${STEPS[STEPS.length - 1]}`,
    `fallidas: ${failed.toFixed(2)} %   codigos de error: ${errorCodes(data)}`,
    `latencia ms -> promedio ${fmt(d.avg)} | mediana ${fmt(d.med)} | p90 ${fmt(d['p(90)'])} | p95 ${fmt(d['p(95)'])} | p99 ${fmt(d['p(99)'])} | max ${fmt(d.max)}`,
    `resultado completo en loadtest/results/${service}-${scenario}-${TAG}.json\n`,
  ];
  return {
    stdout: lineas.join('\n'),
    [`/loadtest/results/${service}-${scenario}-${TAG}.json`]: JSON.stringify(data, null, 2),
  };
}
