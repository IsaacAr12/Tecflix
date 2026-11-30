import "@testing-library/jest-dom/vitest";
import { afterEach, beforeEach } from "vitest";
import { cleanup } from "@testing-library/react";
import { reiniciarFailover } from "../api/failover";

beforeEach(() => {
  window.TECFLIX_CONFIG = {
    URL_API_USUARIOS: "http://usuarios.test",
    URL_API_METADATA: "http://metadata.test",
    URL_API_STREAMING: "http://streaming.test",
  };
  window.localStorage.clear();
  reiniciarFailover();
});

afterEach(() => {
  cleanup();
});
