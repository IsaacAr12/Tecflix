// Inicializa el replica set rs-tecflix (SPEC 16). Se ejecuta una sola vez, en A, con mongosh;
// es idempotente: si el replica set ya existe, no cambia nada.
// Variables de entorno: IP_NODO_A, IP_NODO_B, IP_NODO_C (en dos-nodos-local son nombres de host).
// rs.initiate exige que los tres miembros respondan, así que reintenta durante 2 minutos
// mientras se levantan B y C.
const miembros = ["IP_NODO_A", "IP_NODO_B", "IP_NODO_C"].map((variable) => {
  const host = process.env[variable];
  if (!host) throw new Error(`Falta la variable ${variable}`);
  return host.includes(":") ? host : `${host}:27017`;
});

function yaExiste() {
  try {
    const estado = rs.status();
    return estado.ok === 1;
  } catch (e) {
    // NotYetInitialized (94): todavía no hay replica set.
    if (e.code === 94) return false;
    throw e;
  }
}

if (yaExiste()) {
  print("El replica set rs-tecflix ya existe; no se cambia nada.");
} else {
  const configuracion = {
    _id: "rs-tecflix",
    members: [
      { _id: 0, host: miembros[0], priority: 1 },
      { _id: 1, host: miembros[1], priority: 1 },
      // C vota y guarda una copia, pero nunca es primario (SPEC 16).
      { _id: 2, host: miembros[2], priority: 0 },
    ],
  };
  const limite = Date.now() + 120 * 1000;
  for (;;) {
    try {
      printjson(rs.initiate(configuracion));
      break;
    } catch (e) {
      if (Date.now() > limite) throw e;
      print(`Esperando a los otros miembros (${e.message})...`);
      sleep(3000);
    }
  }
}

// Espera a que haya primario para que los APIs puedan escribir.
const limitePrimario = Date.now() + 60 * 1000;
while (!rs.status().members.some((m) => m.stateStr === "PRIMARY")) {
  if (Date.now() > limitePrimario) throw new Error("No se eligió un primario en 60 s");
  sleep(1000);
}
rs.status().members.forEach((m) => print(`${m.name}  ${m.stateStr}`));
