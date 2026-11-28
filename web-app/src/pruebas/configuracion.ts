import "@testing-library/jest-dom/vitest";
import { afterEach, beforeEach } from "vitest";
import { cleanup } from "@testing-library/react";

beforeEach(() => {
  window.TECFLIX_CONFIG = {
    URL_API_USUARIOS: "http://usuarios.test",
    URL_API_METADATA: "http://metadata.test",
    URL_API_STREAMING: "http://streaming.test",
  };
  window.localStorage.clear();
});

afterEach(() => {
  cleanup();
});
