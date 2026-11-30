// Medición de la optimización O4 (SPEC 22.2): plan de ejecución del listado de 7.3.
//
//   mongosh "mongodb://<ip-a>:27017/tecflix?replicaSet=rs-tecflix" docs/rendimiento/explain-listado.js
//
// Ejecutarlo dos veces con los mismos datos (sembrar-metadata.js, 10 000 videos):
//   1. con metadata-api arrancado con INDICES_LISTADO_V2=0 (borra los índices de O4);
//   2. con INDICES_LISTADO_V2=1.
// Guardar la salida de cada uno en docs/rendimiento/<fecha>-explain-listado-<v1|v2>.json.
// Variables opcionales: SOLICITANTE (id de usuario, 1 por defecto), LIMITE (20), PAGINA (1).
const solicitante = Number(process.env.SOLICITANTE || 1);
const limite = Number(process.env.LIMITE || 20);
const pagina = Number(process.env.PAGINA || 1);
const collation = { locale: "es", strength: 1 };
const filtro = { $or: [{ visibilidad: "publico", estado: "listo" }, { autor_id: solicitante }] };

// Etapas del plan ganador, de la raíz a las hojas (SORT = orden en memoria, COLLSCAN = sin índice).
function etapas(plan) {
  const nombres = [];
  const pendientes = [plan];
  while (pendientes.length > 0) {
    const nodo = pendientes.shift();
    nombres.push(nodo.indexName ? `${nodo.stage}(${nodo.indexName})` : nodo.stage);
    if (nodo.inputStage) pendientes.push(nodo.inputStage);
    if (nodo.inputStages) pendientes.push(...nodo.inputStages);
  }
  return nombres;
}

const resultados = [];
for (const campo of ["fecha_carga", "titulo", "autor_nombre"]) {
  for (const direccion of [1, -1]) {
    const explicacion = db.videos
      .find(filtro)
      .sort({ [campo]: direccion, _id: direccion })
      .skip((pagina - 1) * limite)
      .limit(limite)
      .collation(collation)
      .explain("executionStats");
    const stats = explicacion.executionStats;
    resultados.push({
      orden: `${campo} ${direccion === 1 ? "asc" : "desc"}`,
      etapas: etapas(explicacion.queryPlanner.winningPlan),
      nReturned: stats.nReturned,
      totalDocsExamined: stats.totalDocsExamined,
      totalKeysExamined: stats.totalKeysExamined,
      executionTimeMillis: stats.executionTimeMillis,
    });
  }
}
const total = db.videos.countDocuments(filtro, { collation });
printjson({ fecha: new Date(), documentos: db.videos.estimatedDocumentCount(), total, resultados });
