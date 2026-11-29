import { expect, test, type Page } from "@playwright/test";

// Credenciales de la API simulada (src/mocks/data.ts).
const USER = "ana.tec";
const PASSWORD = "CorrectHorseBatteryStaple!";

async function login(page: Page, username = USER, password = PASSWORD): Promise<void> {
  await page.goto("/login");
  await page.getByLabel("Usuario").fill(username);
  await page.getByLabel("Contraseña").fill(password);
  await page.getByRole("button", { name: "Continuar" }).click();
}

test.describe("autenticación", () => {
  test("la raíz sin sesión lleva al inicio de sesión", async ({ page }) => {
    await page.goto("/");
    await expect(page).toHaveURL(/\/login$/);
    await expect(page.getByRole("heading", { name: "Iniciar sesión" })).toBeVisible();
  });

  test("una ruta protegida sin sesión redirige al inicio de sesión", async ({ page }) => {
    await page.goto("/videos/mine");
    await expect(page).toHaveURL(/\/login/);
  });

  test("credenciales incorrectas muestran un error y no entran", async ({ page }) => {
    await login(page, USER, "incorrecta123");
    await expect(page.getByText("Usuario o contraseña incorrectos.")).toBeVisible();
    await expect(page).toHaveURL(/\/login/);
  });

  test("registro: valida contraseñas distintas y luego crea la cuenta", async ({ page }) => {
    await page.goto("/register");
    await page.getByLabel("Usuario").fill("nuevo.usuario");
    await page.getByLabel("Correo").fill("nuevo@example.test");
    await page.getByLabel("Contraseña", { exact: true }).fill("ClaveSegura123");
    await page.getByLabel("Confirmar contraseña").fill("OtraClave12345");
    await page.getByRole("button", { name: "Continuar" }).click();
    await expect(page.getByText("Las contraseñas no coinciden.")).toBeVisible();

    await page.getByLabel("Confirmar contraseña").fill("ClaveSegura123");
    await page.getByRole("button", { name: "Continuar" }).click();
    await expect(page).toHaveURL(/\/login$/);
    await expect(page.getByText("Cuenta creada. Ya puedes iniciar sesión.")).toBeVisible();
  });

  test("registro: un usuario existente se informa en el campo", async ({ page }) => {
    await page.goto("/register");
    await page.getByLabel("Usuario").fill("existente");
    await page.getByLabel("Correo").fill("otro@example.test");
    await page.getByLabel("Contraseña", { exact: true }).fill("ClaveSegura123");
    await page.getByLabel("Confirmar contraseña").fill("ClaveSegura123");
    await page.getByRole("button", { name: "Continuar" }).click();
    await expect(page.locator(".field-error").first()).toBeVisible();
    await expect(page).toHaveURL(/\/register$/);
  });
});

test.describe("con sesión iniciada", () => {
  test.beforeEach(async ({ page }) => {
    await login(page);
    await expect(page).toHaveURL(/\/videos$/);
  });

  test("la lista muestra videos y permite buscar", async ({ page }) => {
    const results = page.getByRole("region", { name: "Resultados de videos" });
    await expect(results.getByRole("article").first()).toBeVisible();
    await expect(results.getByRole("link", { name: "Clase de estructuras 05" })).toBeVisible();

    await page.getByRole("searchbox").or(page.getByPlaceholder(/buscar/i)).first().fill("estructuras 05");
    await expect(results.getByRole("article")).toHaveCount(1);
    await expect(results.getByRole("link", { name: "Clase de estructuras 05" })).toBeVisible();
  });

  test("una búsqueda sin resultados lo indica", async ({ page }) => {
    await page.getByRole("searchbox").or(page.getByPlaceholder(/buscar/i)).first().fill("zzzz-no-existe");
    await expect(page.getByText("No hay videos para mostrar.")).toBeVisible();
  });

  test("'Mis videos' solo muestra los del usuario", async ({ page }) => {
    await page.getByRole("navigation", { name: "Navegación principal" }).getByRole("link", { name: "Mis videos" }).click();
    await expect(page.getByRole("heading", { name: "Mis videos" })).toBeVisible();
    const cards = page.getByRole("region", { name: "Resultados de videos" }).getByRole("article");
    await expect(cards.first()).toBeVisible();
    await expect(cards.filter({ hasText: "autor" })).toHaveCount(0);
  });

  test("abrir un video muestra su detalle", async ({ page }) => {
    await page.getByRole("link", { name: "Clase de estructuras 05" }).click();
    await expect(page).toHaveURL(/\/videos\/[0-9a-f-]{36}$/);
    await expect(page.getByRole("heading", { name: "Clase de estructuras 05" })).toBeVisible();
  });

  test("el perfil muestra la cuota y cerrar sesión vuelve al login", async ({ page }) => {
    await page.getByRole("link", { name: USER }).click();
    await expect(page).toHaveURL(/\/profile$/);
    await expect(page.getByText(/usado/i).first()).toBeVisible();

    await page.getByRole("button", { name: "Cerrar sesión" }).click();
    await expect(page).toHaveURL(/\/login/);
    await page.goto("/videos");
    await expect(page).toHaveURL(/\/login/);
  });

  test("la pantalla de subir video es accesible desde el menú", async ({ page }) => {
    await page.getByRole("link", { name: "Subir video" }).click();
    await expect(page).toHaveURL(/\/videos\/new$/);
  });
});
