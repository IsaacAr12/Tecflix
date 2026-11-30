// Para la optimización O4 (SPEC 22.2 y 23.2): inserta 10 000 videos directamente en MongoDB
// (sin pasar por los APIs), para medir el listado con muchos datos. Se ejecuta con mongosh:
//   docker exec -i <contenedor-mongo> mongosh "mongodb://localhost:27017/tecflix?replicaSet=rs-tecflix" < sembrar-metadata.js
// Los videos son públicos y "listo", con autores 1 a 500 (los usuarios carga_0001 … de
// sembrar.js). No tienen archivos: sirven para el listado, no para reproducir.
const TOTAL = 10000;
const bd = db.getSiblingDB('tecflix');
const temas = ['Algoritmos', 'Bases de datos', 'Redes', 'Compiladores', 'Sistemas operativos'];
const palabras = ['árbol', 'índice', 'grafo', 'caché', 'réplica', 'Árbol', 'Ñandú', 'zeta', 'alfa', 'búsqueda'];
let lote = [];
for (let i = 1; i <= TOTAL; i++) {
  const autor = 1 + (i % 500);
  lote.push({
    titulo: `${palabras[i % palabras.length]} ${palabras[(i * 7) % palabras.length]} ${i}`,
    descripcion: 'Video sembrado para pruebas de rendimiento',
    autor_id: NumberLong(autor),
    autor_nombre: 'carga_' + String(autor).padStart(4, '0'),
    duracion_seg: 60,
    fecha_carga: new Date(Date.now() - i * 60000),
    tema: temas[i % temas.length],
    etiquetas: ['carga'],
    visibilidad: i % 10 === 0 ? 'privado' : 'publico',
    estado: 'listo',
    mensaje_error: '',
    ruta_manifest: '',
    tamano_original_bytes: NumberLong(5000000),
    tamano_bytes: NumberLong(4000000),
    nodos: ['A', 'B'],
    nodo_procesando: '',
  });
  if (lote.length === 1000) {
    bd.videos.insertMany(lote, { writeConcern: { w: 'majority' } });
    lote = [];
  }
}
if (lote.length > 0) bd.videos.insertMany(lote, { writeConcern: { w: 'majority' } });
print(`videos en total: ${bd.videos.countDocuments()}`);
