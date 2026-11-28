import { StrictMode } from "react";
import { createRoot } from "react-dom/client";
import { BrowserRouter } from "react-router-dom";
import { App } from "./App";
import { ErrorConfiguracion, leerConfiguracion } from "./config";
import { ProveedorSesion } from "./sesion/ContextoSesion";
import "./estilos.css";

const raiz = document.getElementById("raiz");
if (raiz === null) throw new Error("Falta el elemento #raiz");

try {
  leerConfiguracion();
  createRoot(raiz).render(
    <StrictMode>
      <BrowserRouter>
        <ProveedorSesion>
          <App />
        </ProveedorSesion>
      </BrowserRouter>
    </StrictMode>,
  );
} catch (error) {
  if (!(error instanceof ErrorConfiguracion)) throw error;
  // textContent y no innerHTML: el mensaje incluye valores de config.js.
  raiz.textContent = `Configuración inválida: ${error.message}`;
}
