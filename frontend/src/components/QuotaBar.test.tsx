import { render, screen } from "@testing-library/react";
import { describe, expect, it } from "vitest";
import { QuotaBar, formatBytes } from "./QuotaBar";

describe("QuotaBar", () => {
  it("muestra MB por debajo de 1 GB y GB desde 1 GB", () => {
    expect(formatBytes(3792362)).toBe("3.62 MB");
    expect(formatBytes(0)).toBe("0.00 MB");
    expect(formatBytes(5368709120)).toBe("5.00 GB");
  });

  it("muestra el porcentaje con dos decimales para un uso pequeño", () => {
    render(<QuotaBar quotaBytes={5368709120} usedBytes={3792362} />);
    expect(screen.getByText("0.07% usado")).toBeInTheDocument();
    expect(screen.getByText("3.62 MB / 5.00 GB")).toBeInTheDocument();
  });

  it("no pasa de 100% ni divide entre cero", () => {
    const { rerender } = render(<QuotaBar quotaBytes={100} usedBytes={500} />);
    expect(screen.getByText("100.00% usado")).toBeInTheDocument();
    rerender(<QuotaBar quotaBytes={0} usedBytes={0} />);
    expect(screen.getByText("0.00% usado")).toBeInTheDocument();
  });
});
