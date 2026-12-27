import { useCallback, useEffect, useState } from 'react';
import type { CSSProperties } from 'react';

interface Levels { mean: number; p50: number; p95: number; max: number }

interface NoiseEvent {
  start: string;
  end: string;
  duration_seconds: number;
  max_median: number;
  max_peak: number;
  clipped_seconds: number;
}

interface Report {
  night: string;
  from: string;
  to: string;
  complete: boolean;
  threshold: number;
  device_threshold: { min: number; max: number; seconds: number } | null;
  coverage: {
    elapsed_seconds: number;
    measured_seconds: number;
    longest_gap_seconds: number;
    boots: number;
    packets_received: number;
    packets_missing: number;
  };
  median_level: Levels | null;
  clipped_seconds: number;
  event_count: number;
  event_seconds: number;
  events: NoiseEvent[];
  hours: { start: string; measured_seconds: number; loud_seconds: number; median_level: Levels | null }[];
}

interface Props {
  apiBaseUrl: string;
  deviceId: string;
  readKey: string;
  /** Used for seconds in which the device did not report its own threshold. */
  threshold: number;
  matchDevice: boolean;
}

const card: CSSProperties = { backgroundColor: '#fff', padding: '20px', borderRadius: '8px', boxShadow: '0 1px 3px rgba(0,0,0,0.1)', marginTop: '24px', textAlign: 'left' };
const cell: CSSProperties = { padding: '4px 32px 4px 0', whiteSpace: 'nowrap' };
const control: CSSProperties = { padding: '5px 8px', border: '1px solid #cbd5e1', borderRadius: '6px', font: 'inherit' };

const clock = (iso: string) => new Date(iso).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' });
const duration = (seconds: number) => {
  if (seconds < 60) return `${seconds} s`;
  const minutes = Math.floor(seconds / 60);
  return minutes < 60 ? `${minutes} min ${seconds % 60} s` : `${Math.floor(minutes / 60)} h ${minutes % 60} min`;
};

export function NightlyReport({ apiBaseUrl, deviceId, readKey, threshold, matchDevice }: Props) {
  const [night, setNight] = useState<string>('');
  const [from, setFrom] = useState<string>('22:00');
  const [until, setUntil] = useState<string>('06:00');
  const [report, setReport] = useState<Report | null>(null);
  const [error, setError] = useState<string | null>(null);

  const load = useCallback(async (signal: AbortSignal) => {
    if (!from || !until) return;
    const params = new URLSearchParams({
      start: from,
      end: until,
      threshold: String(threshold),
      match_device: String(matchDevice),
      tz: Intl.DateTimeFormat().resolvedOptions().timeZone
    });
    if (night) params.set('night', night);
    try {
      const response = await fetch(`${apiBaseUrl}/api/v1/devices/${deviceId}/reports/nightly?${params}`, {
        headers: { 'X-Read-Key': readKey },
        cache: 'no-store',
        signal
      });
      if (!response.ok) throw new Error(`HTTP ${response.status}`);
      const body: Report = await response.json();
      if (signal.aborted) return;
      setReport(body);
      setError(null);
    } catch (err) {
      if (signal.aborted) return;
      setReport(null);
      setError(err instanceof Error ? err.message : 'request failed');
    }
  }, [apiBaseUrl, deviceId, readKey, threshold, matchDevice, night, from, until]);

  useEffect(() => {
    const controller = new AbortController();
    const first = setTimeout(() => void load(controller.signal), 300);
    const timer = setInterval(() => void load(controller.signal), 60000);
    return () => {
      controller.abort();
      clearTimeout(first);
      clearInterval(timer);
    };
  }, [load]);

  const coverage = report?.coverage;
  const measuredShare = coverage && coverage.elapsed_seconds > 0
    ? Math.floor((coverage.measured_seconds / coverage.elapsed_seconds) * 1000) / 10
    : null;
  const top = Math.max(threshold, ...(report?.hours.map((hour) => hour.median_level?.p95 ?? 0) ?? []));
  const device = report?.device_threshold;
  const deviceRange = device && (device.min === device.max ? `${device.min}` : `${device.min} to ${device.max}`);
  const thresholdNote = !report ? '' : !device
    ? `Threshold ${report.threshold}, entered by hand.`
    : device.seconds === report.coverage.measured_seconds
      ? `Threshold ${deviceRange}, as used by the device.`
      : `Threshold ${deviceRange}, as used by the device, and ${report.threshold} where it reported none.`;
  const facts: [string, string][] = report && coverage ? [
    ['Sustained-noise events', `${report.event_count} (${duration(report.event_seconds)} in total)`],
    ['Typical level (median)', report.median_level ? String(report.median_level.p50) : 'No data'],
    ['Loudest 5% of seconds from', report.median_level ? String(report.median_level.p95) : 'No data'],
    ['Time measured', measuredShare === null ? 'Not started' : `${measuredShare}% (longest gap ${duration(coverage.longest_gap_seconds)})`],
    ['Packets', `${coverage.packets_received} received, ${coverage.packets_missing} missing`]
  ] : [];

  return (
    <section style={card} aria-labelledby="nightly-title">
      <div style={{ display: 'flex', flexWrap: 'wrap', justifyContent: 'space-between', alignItems: 'center', gap: '12px' }}>
        <h3 id="nightly-title" style={{ margin: 0 }}>Nightly Report</h3>
        <div style={{ display: 'flex', flexWrap: 'wrap', gap: '12px', color: '#334155' }}>
          <label>Night starting{' '}
            <input type="date" style={control} value={night || report?.night || ''} onChange={(event) => setNight(event.target.value)} />
          </label>
          <label>From{' '}
            <input type="time" style={control} value={from} onChange={(event) => setFrom(event.target.value)} />
          </label>
          <label>to{' '}
            <input type="time" style={control} value={until} onChange={(event) => setUntil(event.target.value)} />
          </label>
        </div>
      </div>

      {error && <p role="alert" style={{ color: '#b91c1c' }}>The report could not be loaded ({error}).</p>}
      {report && (
        <>
          <p style={{ color: '#475569', margin: '8px 0 16px' }}>
            {report.complete ? 'Complete night.' : 'Night still in progress; figures cover the time so far.'}{' '}
            Levels are relative ADC units, not dB. {thresholdNote}
          </p>
          <dl style={{ display: 'grid', gridTemplateColumns: 'repeat(auto-fit, minmax(190px, 1fr))', gap: '16px', margin: '0 0 20px' }}>
            {facts.map(([label, value]) => (
              <div key={label}>
                <dt style={{ color: '#475569', fontSize: '14px' }}>{label}</dt>
                <dd style={{ margin: 0, fontSize: '18px', fontWeight: 600 }}>{value}</dd>
              </div>
            ))}
          </dl>

          <h4 style={{ margin: '0 0 8px' }}>By hour</h4>
          <table style={{ borderCollapse: 'collapse', width: '100%' }}>
            <thead>
              <tr style={{ textAlign: 'left', color: '#475569' }}>
                <th style={cell}>Hour</th><th style={cell}>Typical</th><th style={cell}>95th percentile</th>
                <th style={{ width: '45%' }} aria-hidden="true" /><th style={cell}>Seconds over threshold</th>
              </tr>
            </thead>
            <tbody>
              {report.hours.map((hour) => (
                <tr key={hour.start}>
                  <td style={cell}>{clock(hour.start)}</td>
                  {hour.median_level ? (
                    <>
                      <td style={cell}>{hour.median_level.p50}</td>
                      <td style={cell}>{hour.median_level.p95}</td>
                      <td aria-hidden="true">
                        <div style={{ height: '12px', borderRadius: '3px', width: `${(hour.median_level.p95 / top) * 100}%`, backgroundColor: hour.loud_seconds * 20 >= hour.measured_seconds ? '#b45309' : '#2563eb' }} />
                      </td>
                      <td style={{ ...cell, paddingLeft: '16px' }}>{hour.loud_seconds}</td>
                    </>
                  ) : <td style={{ ...cell, color: '#b91c1c' }} colSpan={4}>No data</td>}
                </tr>
              ))}
            </tbody>
          </table>

          <h4 style={{ margin: '20px 0 8px' }}>Events</h4>
          {report.events.length === 0 ? (
            <div style={{ color: '#475569' }}>
              {coverage?.measured_seconds ? 'No sustained noise in the measured time.' : 'No measurements for this night.'}
            </div>
          ) : (
            <table style={{ borderCollapse: 'collapse' }}>
              <thead>
                <tr style={{ textAlign: 'left', color: '#475569' }}>
                  {['Start', 'Duration', 'Highest median', 'Highest peak'].map((title) => <th key={title} style={cell}>{title}</th>)}
                </tr>
              </thead>
              <tbody>
                {report.events.map((event) => (
                  <tr key={event.start}>
                    <td style={cell}>{new Date(event.start).toLocaleTimeString()}</td>
                    <td style={cell}>{duration(event.duration_seconds)}</td>
                    <td style={cell}>{event.max_median}</td>
                    <td style={cell}>{event.max_peak}{event.clipped_seconds > 0 ? ' (saturated)' : ''}</td>
                  </tr>
                ))}
              </tbody>
            </table>
          )}
        </>
      )}
    </section>
  );
}
