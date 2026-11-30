// Llamadas a los APIs de Tecflix con las etiquetas que usan los umbrales y los reportes.
import http from 'k6/http';
import { check, fail, sleep } from 'k6';
import { CLAVE, url, usuarioDelVu } from './config.js';

const JSON_HEADERS = { 'Content-Type': 'application/json' };

function cabecerasUsuario(usuario) {
  return { 'X-Usuario-Id': String(usuario.id) };
}

export function registrar(nombre, clave = CLAVE) {
  return http.post(
    `${url('usuarios')}/usuarios`,
    JSON.stringify({ nombre_usuario: nombre, email: `${nombre}@carga.tecflix`, clave }),
    { headers: JSON_HEADERS, tags: { operacion: 'registro' } },
  );
}

export function login(nombre = usuarioDelVu(), clave = CLAVE) {
  const res = http.post(`${url('usuarios')}/usuarios/login`, JSON.stringify({ nombre_usuario: nombre, clave }), {
    headers: JSON_HEADERS,
    tags: { operacion: 'login' }, // fuera del umbral de navegación: PBKDF2 es lento a propósito
  });
  if (!check(res, { 'login 200': (r) => r.status === 200 })) {
    fail(`No se pudo iniciar sesión como ${nombre} (${res.status}). ¿Se ejecutó sembrar.js?`);
  }
  return res.json();
}

export function listar(usuario, { pagina = 1, limite = 20, ordenar = 'fecha', orden = 'desc' } = {}) {
  const res = http.get(`${url('metadata')}/videos?pagina=${pagina}&limite=${limite}&ordenar=${ordenar}&orden=${orden}`, {
    headers: cabecerasUsuario(usuario),
    tags: { operacion: 'listado', tipo: 'navegacion' },
  });
  check(res, { 'listado 200': (r) => r.status === 200 });
  return res;
}

export function detalle(usuario, id) {
  const res = http.get(`${url('metadata')}/videos/${id}`, {
    headers: cabecerasUsuario(usuario),
    tags: { operacion: 'detalle', tipo: 'navegacion' },
  });
  check(res, { 'detalle 200': (r) => r.status === 200 });
  return res;
}

export function cuota(usuario) {
  const res = http.get(`${url('usuarios')}/usuarios/${usuario.id}/cuota`, {
    headers: cabecerasUsuario(usuario),
    tags: { operacion: 'cuota', tipo: 'navegacion' },
  });
  check(res, { 'cuota 200': (r) => r.status === 200 });
  return res;
}

// Texto -> bytes UTF-8 (k6 no tiene TextEncoder).
function utf8(texto) {
  const bytes = [];
  for (const caracter of texto) {
    let c = caracter.codePointAt(0);
    if (c < 0x80) {
      bytes.push(c);
    } else if (c < 0x800) {
      bytes.push(0xc0 | (c >> 6), 0x80 | (c & 63));
    } else if (c < 0x10000) {
      bytes.push(0xe0 | (c >> 12), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
    } else {
      bytes.push(0xf0 | (c >> 18), 0x80 | ((c >> 12) & 63), 0x80 | ((c >> 6) & 63), 0x80 | (c & 63));
    }
  }
  return bytes;
}

// Multipart de SPEC 6.6 armado a mano: el API exige los campos de texto ANTES del archivo, y
// http.file() en un objeto no garantiza el orden de las partes.
function multipart(campos, archivo, nombreArchivo) {
  const frontera = `----tecflix-carga-${Math.random().toString(16).slice(2)}`;
  let cabecera = '';
  for (const [nombre, valor] of campos) {
    cabecera += `--${frontera}\r\nContent-Disposition: form-data; name="${nombre}"\r\n\r\n${valor}\r\n`;
  }
  cabecera += `--${frontera}\r\nContent-Disposition: form-data; name="archivo"; filename="${nombreArchivo}"\r\n`;
  cabecera += 'Content-Type: video/mp4\r\n\r\n';
  const inicio = utf8(cabecera);
  const fin = utf8(`\r\n--${frontera}--\r\n`);
  const datos = new Uint8Array(archivo);
  const cuerpo = new Uint8Array(inicio.length + datos.length + fin.length);
  cuerpo.set(inicio, 0);
  cuerpo.set(datos, inicio.length);
  cuerpo.set(fin, inicio.length + datos.length);
  return { cuerpo: cuerpo.buffer, tipo: `multipart/form-data; boundary=${frontera}` };
}

export function subir(usuario, archivo, titulo, { visibilidad = 'publico', baseStreaming = url('streaming') } = {}) {
  const { cuerpo, tipo } = multipart(
    [
      ['titulo', titulo],
      ['tema', 'Pruebas de carga'],
      ['etiquetas', JSON.stringify(['carga'])],
      ['visibilidad', visibilidad],
    ],
    archivo,
    'carga.mp4',
  );
  return http.post(`${baseStreaming}/videos`, cuerpo, {
    headers: Object.assign({ 'Content-Type': tipo }, cabecerasUsuario(usuario)),
    tags: { operacion: 'subida', tipo: 'subida' },
    timeout: '10m',
  });
}

// Consulta cada 3 s hasta que el video deje de estar "procesando" (SPEC 12.4).
export function esperarProcesamiento(usuario, id, limiteSegundos = 600) {
  const inicio = Date.now();
  while ((Date.now() - inicio) / 1000 < limiteSegundos) {
    const res = http.get(`${url('metadata')}/videos/${id}`, {
      headers: cabecerasUsuario(usuario),
      tags: { operacion: 'estado', tipo: 'subida' },
    });
    if (res.status === 200 && res.json('estado') !== 'procesando') return res.json('estado');
    sleep(3);
  }
  return 'procesando';
}

export function eliminar(usuario, id) {
  return http.del(`${url('streaming')}/videos/${id}`, null, {
    headers: cabecerasUsuario(usuario),
    tags: { operacion: 'eliminar', tipo: 'subida' },
  });
}

export function archivoDeVideo(usuario, id, nombre) {
  return http.get(`${url('streaming')}/videos/${id}/${nombre}`, {
    headers: cabecerasUsuario(usuario),
    tags: { operacion: nombre === 'manifest.mpd' ? 'manifiesto' : 'segmento', tipo: 'reproduccion' },
    responseType: 'none', // no se guarda el cuerpo: solo importa el tiempo
  });
}
