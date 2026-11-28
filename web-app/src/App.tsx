import { Route, Routes } from "react-router-dom";
import { Encabezado } from "./componentes/Encabezado";
import { RutaProtegida } from "./componentes/RutaProtegida";
import { PaginaIngreso } from "./paginas/PaginaIngreso";
import { PaginaSubida } from "./paginas/PaginaSubida";
import { PaginaVideo } from "./paginas/PaginaVideo";
import { PaginaVideos } from "./paginas/PaginaVideos";

export function App() {
  return (
    <>
      <Encabezado />
      <Routes>
        <Route path="/ingresar" element={<PaginaIngreso />} />
        <Route element={<RutaProtegida />}>
          <Route path="/" element={<PaginaVideos />} />
          <Route path="/subir" element={<PaginaSubida />} />
          <Route path="/videos/:id" element={<PaginaVideo />} />
        </Route>
        <Route path="*" element={<main className="pagina"><h1>Página no encontrada</h1></main>} />
      </Routes>
    </>
  );
}
