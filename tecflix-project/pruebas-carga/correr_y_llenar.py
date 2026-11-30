#!/usr/bin/env python3
"""Corre mixto.js escalón por escalón y llena docs/rendimiento/resultados.md (SPEC 23.5).

Uso (desde pruebas-carga/, con k6 instalado y las variables URL_* exportadas):
    python correr_y_llenar.py C2                 # escalones de 2 min (lo que pide el SPEC)
    python correr_y_llenar.py C1 --duracion 30s  # rápido
    python correr_y_llenar.py C2 --sembrar       # corre sembrar.js antes

Cada escalón es una corrida de k6 con VUs constantes, así cada fila sale directo de su JSON.
Se detiene cuando un escalón pasa del 10 % de errores (igual que el abortOnFail del SPEC).
"""
import argparse, datetime, json, os, re, subprocess, sys

ESCALONES = [10, 25, 50, 100, 200, 400, 800]
AQUI = os.path.dirname(os.path.abspath(__file__))
DOCS = os.path.join(AQUI, '..', 'docs', 'rendimiento')
RESULTADOS = os.path.join(DOCS, 'resultados.md')


def correr(config, vus, duracion, fecha):
    salida = os.path.join(DOCS, f'{fecha}-mixto-{config}-{vus}vus.json')
    cmd = ['k6', 'run', '-q', '-e', 'PERFIL=humo', '-e', f'VUS={vus}', '-e', f'DURACION={duracion}',
           '--summary-trend-stats', 'med,p(95),p(99),avg,max', '--summary-export', salida, 'mixto.js']
    print(f'>> {config}: {vus} VUs durante {duracion}', flush=True)
    subprocess.run(cmd, cwd=AQUI)  # k6 sale con error si falla un umbral; igual escribe el JSON
    with open(salida, encoding='utf-8') as f:
        m = json.load(f)['metrics']
    total = m['http_reqs']['count'] or 1
    cuenta = lambda k: m.get(k, {}).get('count', 0)
    dur = m['http_req_duration']
    nav = m.get('http_req_duration{tipo:navegacion}', {}).get('p(95)', 0)
    seg = m.get('http_req_duration{operacion:segmento}', {}).get('p(95)', 0)
    errores = m['http_req_failed'].get('value', m['http_req_failed'].get('rate', 0))
    rechazo = (cuenta('http_reqs{status:503}') + cuenta('http_reqs{status:0}')) / total
    return {
        'vus': vus, 'rps': m['http_reqs']['rate'], 'p50': dur['med'], 'p95': dur['p(95)'], 'p99': dur['p(99)'],
        'err': errores * 100, 'r503': rechazo * 100,
        'cumple': nav < 500 and seg < 1000 and errores < 0.01,
    }


def llenar(config, filas):
    base = filas[0]['p95']
    cumplen = [f for f in filas if f['cumple']]
    limite = cumplen[-1] if cumplen else None
    degr = next((f['vus'] for f in filas if f['p95'] > 2 * base), '> ' + str(filas[-1]['vus']))
    rech = next((f['vus'] for f in filas if f['r503'] > 1), '> ' + str(filas[-1]['vus']))
    resumen = (f"| {config} | {limite['vus'] if limite else '< 10'} | {degr} | {rech} | "
               f"{limite['rps']:.1f} |" if limite else f"| {config} | < 10 | {degr} | {rech} | |")

    with open(RESULTADOS, encoding='utf-8') as f:
        texto = f.read()
    texto = re.sub(rf'^\| {config} \|.*$', resumen, texto, count=1, flags=re.M)

    tabla = [f'### `mixto.js` — `{config}`', '',
             '| VUs | Req/s | p50 (ms) | p95 (ms) | p99 (ms) | Errores (%) | 503 HAProxy (%) | CPU A (%) | CPU B (%) | RAM A | RAM B |',
             '|---|---|---|---|---|---|---|---|---|---|---|']
    tabla += [f"| {f['vus']} | {f['rps']:.1f} | {f['p50']:.0f} | {f['p95']:.0f} | {f['p99']:.0f} | "
              f"{f['err']:.2f} | {f['r503']:.2f} | | | | |" for f in filas]
    bloque = '\n'.join(tabla) + '\n\n'
    # Reemplaza la tabla de esta config si ya existe; si no, la agrega antes de la sección 3.
    patron = re.compile(rf'### `mixto\.js` — `{config}`\n.*?(?=\n### |\n## )', re.S)
    if patron.search(texto):
        texto = patron.sub(bloque.rstrip('\n') + '\n', texto)
    else:
        texto = texto.replace('## 3. Optimizaciones', bloque + '## 3. Optimizaciones', 1)
    with open(RESULTADOS, 'w', encoding='utf-8') as f:
        f.write(texto)
    print('\n' + resumen + '\n' + bloque)


def main():
    p = argparse.ArgumentParser()
    p.add_argument('config')  # V1, C1, C2 u otra etiqueta (p. ej. C2-sinopt)
    p.add_argument('--duracion', default='2m')
    p.add_argument('--sembrar', action='store_true')
    a = p.parse_args()
    if a.sembrar:
        subprocess.run(['k6', 'run', 'sembrar.js'], cwd=AQUI, check=True)
    fecha = datetime.date.today().isoformat()
    filas = []
    for vus in ESCALONES:
        filas.append(correr(a.config, vus, a.duracion, fecha))
        if filas[-1]['err'] > 10:
            print('Más de 10 % de errores: se detiene (SPEC 23.4).')
            break
    llenar(a.config, filas)
    print('Listo: docs/rendimiento/resultados.md actualizado. CPU/RAM se copian de Prometheus o docker stats.')


if __name__ == '__main__':
    sys.exit(main())
