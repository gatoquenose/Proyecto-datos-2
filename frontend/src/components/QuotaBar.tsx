interface QuotaBarProps {
  quotaBytes: number;
  usedBytes: number;
}

const GIB = 1073741824;
const MIB = 1048576;

// Muestra GB desde 1 GB y MB por debajo, para que un uso pequeño no se vea como 0.
export const formatBytes = (bytes: number): string =>
  bytes >= GIB ? `${(bytes / GIB).toFixed(2)} GB` : `${(bytes / MIB).toFixed(2)} MB`;

export function QuotaBar({ quotaBytes, usedBytes }: QuotaBarProps): JSX.Element {
  const percentage = quotaBytes === 0 ? 0 : Math.min(100, (usedBytes / quotaBytes) * 100);
  return <section aria-label="Cuota de almacenamiento" className="quota">
    <div className="quota-label"><span>Cuota</span><span>{formatBytes(usedBytes)} / {formatBytes(quotaBytes)}</span></div>
    <div className="quota-percent">{percentage.toFixed(2)}% usado</div>
    <div className="quota-track"><div className="quota-fill" style={{ width: `${percentage}%` }} /></div>
    <small>{formatBytes(Math.max(0, quotaBytes - usedBytes))} disponibles</small>
  </section>;
}
