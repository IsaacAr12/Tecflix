import { describe, expect, it } from "vitest";
import { formatearBytes, formatearDuracion, formatearFecha, porcentajeUsado } from "../utilidades/formato";
import {
  extensionDe, parsearEtiquetas, validarArchivo, validarClave, validarDatosVideo, validarDescripcion, validarEmail,
  validarEtiquetas, validarNombreUsuario, validarTema, validarTitulo,
} from "../utilidades/validaciones";

describe("formato", () => {
  it("formatea bytes", () => {
    expect(formatearBytes(0)).toBe("0 B");
    expect(formatearBytes(1536)).toBe("1.5 KB");
    expect(formatearBytes(1073741824)).toBe("1.0 GB");
    expect(formatearBytes(200 * 1024 * 1024)).toBe("200 MB");
    expect(formatearBytes(-1)).toBe("—");
    expect(formatearBytes(Number.NaN)).toBe("—");
    expect(formatearBytes(1024 ** 6)).toBe("1048576 TB");
  });
  it("formatea duración", () => {
    expect(formatearDuracion(65)).toBe("1:05");
    expect(formatearDuracion(3725)).toBe("1:02:05");
    expect(formatearDuracion(0)).toBe("—");
    expect(formatearDuracion(Number.NaN)).toBe("—");
  });
  it("formatea fecha", () => {
    expect(formatearFecha("2026-01-02T12:00:00Z")).toContain("2026");
    expect(formatearFecha("no es fecha")).toBe("—");
  });
  it("calcula porcentaje", () => {
    expect(porcentajeUsado(250, 1000)).toBe(25);
    expect(porcentajeUsado(2000, 1000)).toBe(100);
    expect(porcentajeUsado(-5, 1000)).toBe(0);
    expect(porcentajeUsado(1, 0)).toBe(100);
  });
});

describe("validaciones", () => {
  it("nombre de usuario", () => {
    expect(validarNombreUsuario("ana")).toBeNull();
    expect(validarNombreUsuario("an")).not.toBeNull();
    expect(validarNombreUsuario("a".repeat(32))).not.toBeNull();
    expect(validarNombreUsuario("ana pérez")).not.toBeNull();
  });
  it("email", () => {
    expect(validarEmail("ana@correo.com")).toBeNull();
    expect(validarEmail("")).not.toBeNull();
    expect(validarEmail("a@b@c.com")).not.toBeNull();
    expect(validarEmail("sin-arroba.com")).not.toBeNull();
    expect(validarEmail("@correo.com")).not.toBeNull();
    expect(validarEmail("a b@correo.com")).not.toBeNull();
    expect(validarEmail("ana@correo")).not.toBeNull();
    expect(validarEmail("ana@.com")).not.toBeNull();
    expect(validarEmail("ana@correo.")).not.toBeNull();
  });
  it("clave", () => {
    expect(validarClave("12345678")).toBeNull();
    expect(validarClave("1234567")).not.toBeNull();
    expect(validarClave("x".repeat(129))).not.toBeNull();
  });
  it("campos de video", () => {
    expect(validarTitulo("Hola")).toBeNull();
    expect(validarTitulo("   ")).not.toBeNull();
    expect(validarTitulo("x".repeat(201))).not.toBeNull();
    expect(validarDescripcion("x".repeat(5001))).not.toBeNull();
    expect(validarDescripcion("ok")).toBeNull();
    expect(validarTema("x".repeat(101))).not.toBeNull();
    expect(validarTema("ok")).toBeNull();
  });
  it("etiquetas", () => {
    expect(parsearEtiquetas(" a, b,,a ,c ")).toEqual(["a", "b", "c"]);
    expect(parsearEtiquetas("")).toEqual([]);
    expect(validarEtiquetas(["a"])).toBeNull();
    expect(validarEtiquetas(Array.from({ length: 21 }, (_, i) => `e${i}`))).not.toBeNull();
    expect(validarEtiquetas(["x".repeat(51)])).not.toBeNull();
  });
  it("archivo", () => {
    expect(extensionDe("Video.MP4")).toBe("mp4");
    expect(extensionDe("sinextension")).toBe("");
    expect(validarArchivo(null)).not.toBeNull();
    expect(validarArchivo({ name: "a.txt", size: 5 })).toContain("Formato");
    expect(validarArchivo({ name: "a.mp4", size: 0 })).toContain("vacío");
    expect(validarArchivo({ name: "a.mp4", size: 500 }, 100)).toContain("cuota");
    expect(validarArchivo({ name: "a.mp4", size: 50 }, 100)).toBeNull();
    expect(validarArchivo({ name: "a.mkv", size: 50 })).toBeNull();
  });
  it("datos de video completos", () => {
    const ok = { titulo: "t", descripcion: "", tema: "", etiquetas: [], visibilidad: "publico" as const };
    expect(validarDatosVideo(ok)).toBeNull();
    expect(validarDatosVideo({ ...ok, titulo: "" })).not.toBeNull();
  });
});
