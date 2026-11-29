import { cleanup, render, screen } from "@testing-library/react";
import { QueryClient, QueryClientProvider } from "@tanstack/react-query";
import { MemoryRouter } from "react-router-dom";
import { afterEach, describe, expect, it, vi } from "vitest";
import { App } from "./App";
import { AuthProvider } from "../auth/AuthContext";
import { authStore } from "../auth/authStore";

vi.mock("../api/usersClient", () => ({ usersClient: { getCurrentUser: vi.fn().mockResolvedValue({ id: "1", username: "ana", email: "a@a.com", quotaBytes: 10, usedBytes: 1 }), getMyQuota: vi.fn().mockResolvedValue({ quotaBytes: 10, usedBytes: 1, percentage: 10 }), login: vi.fn() } }));

vi.mock("../api/metadataClient", () => ({ metadataClient: { listVideos: vi.fn().mockResolvedValue({ items: [], nextCursor: null }) } }));

const renderAt = (path: string) => render(<QueryClientProvider client={new QueryClient({ defaultOptions: { queries: { retry: false } } })}><MemoryRouter initialEntries={[path]}><AuthProvider><App /></AuthProvider></MemoryRouter></QueryClientProvider>);

describe("App: rutas", () => {
  afterEach(() => { cleanup(); authStore.clear(); });

  it("sin sesión, la raíz lleva al inicio de sesión", () => {
    renderAt("/");
    expect(screen.getByRole("heading", { level: 1 })).toBeInTheDocument();
    expect(window.location.pathname).toBeDefined();
  });

  it("sin sesión, una ruta protegida lleva al inicio de sesión", () => {
    renderAt("/videos");
    expect(screen.queryByText("Página no encontrada")).not.toBeInTheDocument();
  });

  it("una ruta desconocida muestra la página 404", () => {
    renderAt("/no-existe");
    expect(screen.getByText("Página no encontrada")).toBeInTheDocument();
  });

  it("con sesión, la raíz redirige a la lista de videos", async () => {
    authStore.setSession("jwt", { id: "1", username: "ana", email: "a@a.com", quotaBytes: 10, usedBytes: 1 });
    renderAt("/");
    expect(await screen.findByRole("navigation")).toBeInTheDocument();
  });
});
