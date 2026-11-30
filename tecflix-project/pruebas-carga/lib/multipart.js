// Cuerpo multipart/form-data armado a mano. Streaming exige los campos de texto ANTES del
// archivo (SPEC 6.6) y el objeto que acepta http.post() de k6 no garantiza el orden.

function bytesDeTexto(texto) {
  // UTF-8: los títulos de prueba pueden llevar tildes.
  const codificado = unescape(encodeURIComponent(texto));
  const bytes = new Uint8Array(codificado.length);
  for (let i = 0; i < codificado.length; i++) bytes[i] = codificado.charCodeAt(i);
  return bytes;
}

// campos: [[nombre, valor], ...] en orden. archivo: {nombre, contenido (ArrayBuffer), tipo}.
export function formulario(campos, archivo) {
  const limite = `----tecflix${Math.random().toString(16).slice(2)}`;
  const partes = [];
  for (const [nombre, valor] of campos) {
    partes.push(bytesDeTexto(`--${limite}\r\nContent-Disposition: form-data; name="${nombre}"\r\n\r\n${valor}\r\n`));
  }
  partes.push(
    bytesDeTexto(
      `--${limite}\r\nContent-Disposition: form-data; name="archivo"; filename="${archivo.nombre}"\r\n` +
        `Content-Type: ${archivo.tipo}\r\n\r\n`,
    ),
  );
  partes.push(new Uint8Array(archivo.contenido));
  partes.push(bytesDeTexto(`\r\n--${limite}--\r\n`));

  const total = partes.reduce((suma, parte) => suma + parte.length, 0);
  const cuerpo = new Uint8Array(total);
  let posicion = 0;
  for (const parte of partes) {
    cuerpo.set(parte, posicion);
    posicion += parte.length;
  }
  return { cuerpo: cuerpo.buffer, tipo: `multipart/form-data; boundary=${limite}` };
}
