import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { metadataClient } from "./metadataClient";
import { streamingClient } from "./streamingClient";
import { usersClient } from "./usersClient";
import { notifyUnauthorized, request, setHttpToken, setUnauthorizedHandler } from "./httpClient";
import { ApiError } from "../types/api";

const ok = (body: unknown = {}, status = 200) => new Response(status === 204 ? null : JSON.stringify(body), { status });

describe("clientes de API: método, ruta y cuerpo de cada llamada", () => {
  const fetchMock = vi.fn();
  beforeEach(() => { fetchMock.mockReset().mockImplementation(() => Promise.resolve(ok({}))); vi.stubGlobal("fetch", fetchMock); setHttpToken("jwt"); });
  afterEach(() => { vi.unstubAllGlobals(); setHttpToken(null); setUnauthorizedHandler(null); });

  const last = () => ({ url: String(fetchMock.mock.calls.at(-1)?.[0]), init: (fetchMock.mock.calls.at(-1)?.[1] ?? {}) as RequestInit });

  it("metadataClient", async () => {
    await metadataClient.createVideo({ title: "t" } as never);
    expect(last().init.method).toBe("POST");
    expect(last().url).toMatch(/\/videos$/);
    await metadataClient.listVideos({ sortBy: "title", order: "asc", pageSize: 5, q: "x", owner: "me" });
    expect(last().url).toContain("sortBy=title");
    expect(last().url).toContain("owner=me");
    await metadataClient.listVideos();
    expect(last().url).toMatch(/\/videos\?$/);
    await metadataClient.getVideo("v1");
    expect(last().url).toMatch(/\/videos\/v1$/);
    await metadataClient.updateVideo("v1", { title: "n" } as never);
    expect(last().init.method).toBe("PATCH");
    await metadataClient.updateVideoVisibility("v1", "public");
    expect(JSON.parse(String(last().init.body))).toEqual({ visibility: "public" });
    expect(last().url).toMatch(/\/videos\/v1\/visibility$/);
    fetchMock.mockResolvedValueOnce(ok(null, 204));
    await expect(metadataClient.deleteVideo("v1")).resolves.toBeUndefined();
    expect(last().init.method).toBe("DELETE");
  });

  it("usersClient", async () => {
    await usersClient.createUser({ username: "a", email: "a@a.com", password: "x" } as never);
    expect(last().url).toMatch(/\/users$/);
    await usersClient.login({ username: "a", password: "x" } as never);
    expect(last().url).toMatch(/\/auth\/login$/);
    await usersClient.getCurrentUser();
    expect(last().url).toMatch(/\/users\/me$/);
    await usersClient.getMyQuota();
    expect(last().url).toMatch(/\/users\/me\/quota$/);
    fetchMock.mockResolvedValueOnce(ok(null, 204));
    await usersClient.deleteUser("u1");
    expect(last().init.method).toBe("DELETE");
  });

  it("streamingClient", async () => {
    await streamingClient.startUpload("v1", { sizeBytes: 1 } as never);
    expect(last().url).toMatch(/\/videos\/v1\/upload$/);
    const onProgress = vi.fn();
    fetchMock.mockResolvedValueOnce(ok(null, 204));
    await streamingClient.uploadChunk("u1", 0, new Blob(["abc"]), "hash", "bytes 0-2/3", { onProgress });
    expect(onProgress).toHaveBeenCalledWith(3);
    expect(last().url).toMatch(/\/uploads\/u1\/chunks\/0$/);
    await streamingClient.getUpload("u1");
    expect(last().url).toMatch(/\/uploads\/u1$/);
    await streamingClient.completeUpload("u1", { fileChecksum: "h" } as never);
    expect(last().url).toMatch(/\/uploads\/u1\/complete$/);
    fetchMock.mockResolvedValueOnce(ok(null, 204));
    await streamingClient.cancelUpload("u1");
    expect(last().init.method).toBe("DELETE");
    await streamingClient.getProcessing("v1");
    expect(last().url).toMatch(/\/videos\/v1\/processing$/);
    expect(streamingClient.getManifestUrl("v1")).toMatch(/\/videos\/v1\/manifest\.mpd$/);
  });
});

describe("httpClient: errores y sesión", () => {
  afterEach(() => { vi.unstubAllGlobals(); setHttpToken(null); setUnauthorizedHandler(null); });

  it("convierte una respuesta de error sin JSON en un error genérico", async () => {
    vi.stubGlobal("fetch", vi.fn().mockResolvedValue(new Response("<html>", { status: 500 })));
    const error = await request("http://x/y").catch((e: unknown) => e);
    expect(error).toBeInstanceOf(ApiError);
    expect((error as ApiError).body.code).toBe("INTERNAL_ERROR");
  });

  it("avisa cuando el servidor responde 401 y hay manejador", async () => {
    const handler = vi.fn();
    setUnauthorizedHandler(handler);
    setHttpToken("jwt");
    vi.stubGlobal("fetch", vi.fn().mockResolvedValue(new Response(JSON.stringify({ code: "TOKEN_EXPIRED", message: "x", details: null, traceId: "t" }), { status: 401 })));
    await expect(request("http://x/y", { requiresAuth: true }, "/volver")).rejects.toBeInstanceOf(ApiError);
    expect(handler).toHaveBeenCalledWith("/volver");
  });

  it("sin token y con autenticación requerida falla sin llamar al servidor", async () => {
    const handler = vi.fn();
    const fetchMock = vi.fn();
    vi.stubGlobal("fetch", fetchMock);
    setUnauthorizedHandler(handler);
    await expect(request("http://x/y", { requiresAuth: true }, "/ruta")).rejects.toMatchObject({ status: 401 });
    expect(fetchMock).not.toHaveBeenCalled();
    expect(handler).toHaveBeenCalledWith("/ruta");
  });

  it("notifyUnauthorized usa la ruta actual por defecto", () => {
    const handler = vi.fn();
    setUnauthorizedHandler(handler);
    notifyUnauthorized();
    expect(handler).toHaveBeenCalledWith(window.location.pathname + window.location.search);
  });
});
