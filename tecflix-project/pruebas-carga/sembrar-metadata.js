// Siembra para medir la optimización O4 (SPEC 22 y 23.2): inserta CANTIDAD documentos (10 000
// por defecto) directamente en MongoDB, con el mismo formato que RepositorioMongo. Son públicos
// y "listo" para que el listado tenga que ordenarlos y paginarlos, y tienen fecha de 2020 para
// que no aparezcan primero en el listado por fecha (reproduccion.js usa los más recientes).
// No tienen paquete DASH: sirven solo para medir el listado.
//
// Se ejecuta con mongosh en el primario del replica set:
//   mongosh "mongodb://<ip-a>:27017/tecflix?replicaSet=rs-tecflix" sembrar-metadata.js
//   CANTIDAD=20000 mongosh ... sembrar-metadata.js
// Para borrarlos después:
//   mongosh "mongodb://<ip-a>:27017/tecflix?replicaSet=rs-tecflix" --eval 'db.videos.deleteMany({tema: "siembra-o4"})'
const cantidad = parseInt(process.env.CANTIDAD || "10000", 10);
const base = db.getSiblingDB("tecflix");
const palabras = ["Árboles", "Grafos", "Hashing", "Montículos", "Colas", "Pilas", "Ordenamiento", "Búsqueda", "Tries", "Listas"];

let lote = [];
for (let i = 0; i < cantidad; i++) {
  const autor = 1000 + (i % 200);
  const fecha = new Date(Date.UTC(2020, 0, 1) + i * 60000);
  lote.push({
    titulo: `${palabras[i % palabras.length]} ${i}`,
    descripcion: "Documento sembrado para medir el listado (O4)",
    tema: "siembra-o4",
    etiquetas: ["o4"],
    visibilidad: i % 4 === 0 ? "privado" : "publico",
    estado: "listo",
    duracion_seg: 60.0,
    ruta_manifest: "",
    tamano_bytes: NumberLong(1000000),
    mensaje_error: "",
    autor_id: NumberLong(autor),
    autor_nombre: `autor_${String(autor).padStart(4, "0")}`,
    fecha_carga: fecha,
    tamano_original_bytes: NumberLong(1000000),
    nodos: ["A", "B"],
    nodo_procesando: "",
    latido_procesamiento: fecha,
  });
  if (lote.length === 1000) {
    base.videos.insertMany(lote, { writeConcern: { w: "majority" } });
    lote = [];
  }
}
if (lote.length > 0) base.videos.insertMany(lote, { writeConcern: { w: "majority" } });
print(`Insertados ${cantidad} documentos. Total en videos: ${base.videos.countDocuments()}`);
