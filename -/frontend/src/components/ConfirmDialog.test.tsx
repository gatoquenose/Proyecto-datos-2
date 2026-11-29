import { fireEvent, render, screen } from "@testing-library/react";
import { describe, expect, it, vi } from "vitest";
import { ConfirmDialog } from "./ConfirmDialog";

const setup = (props: { confirmDisabled?: boolean } = {}) => {
  const onConfirm = vi.fn();
  const onCancel = vi.fn();
  render(<ConfirmDialog title="Eliminar" confirmLabel="Sí, eliminar" onConfirm={onConfirm} onCancel={onCancel} {...props}><p>¿Seguro?</p></ConfirmDialog>);
  return { onConfirm, onCancel };
};

describe("ConfirmDialog", () => {
  it("enfoca Cancelar y confirma o cancela con los botones", () => {
    const { onConfirm, onCancel } = setup();
    expect(screen.getByRole("button", { name: "Cancelar" })).toHaveFocus();
    fireEvent.click(screen.getByRole("button", { name: "Sí, eliminar" }));
    expect(onConfirm).toHaveBeenCalledTimes(1);
    fireEvent.click(screen.getByRole("button", { name: "Cancelar" }));
    expect(onCancel).toHaveBeenCalledTimes(1);
  });

  it("Escape cancela", () => {
    const { onCancel } = setup();
    fireEvent.keyDown(document, { key: "Escape" });
    expect(onCancel).toHaveBeenCalled();
  });

  it("Tab no sale del diálogo", () => {
    setup();
    const confirm = screen.getByRole("button", { name: "Sí, eliminar" });
    confirm.focus();
    fireEvent.keyDown(document, { key: "Tab" });
    expect(screen.getByRole("button", { name: "Cancelar" })).toHaveFocus();
    fireEvent.keyDown(document, { key: "Tab", shiftKey: true });
    expect(confirm).toHaveFocus();
  });

  it("el botón de confirmar puede estar deshabilitado", () => {
    setup({ confirmDisabled: true });
    expect(screen.getByRole("button", { name: "Sí, eliminar" })).toBeDisabled();
  });
});
