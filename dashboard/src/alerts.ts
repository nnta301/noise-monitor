// Sustained-noise rule over per-second medians in relative ADC units (not dB).
export const WINDOW_SECONDS = 30;
export const MIN_LOUD_SECONDS = 24;

// Provisional: chosen from one close-range phone-speaker test, not a calibration.
export const DEFAULT_THRESHOLD = 65;
export const THRESHOLD_MIN = 1;
export const THRESHOLD_MAX = 4095;

const STORAGE_KEY = 'noise-monitor.threshold';
const MATCH_STORAGE_KEY = 'noise-monitor.match-device';

export interface NoiseEpisode {
  /** Index of the first loud second. */
  start: number;
  /** Index of the last loud second (inclusive). */
  end: number;
  maxMedian: number;
}

export interface NoiseAnalysis {
  /** Loud seconds within the window that ends at the last sample. */
  loudInLastWindow: number;
  /** True while the rule holds for the window that ends at the last sample. */
  isActive: boolean;
  episodes: NoiseEpisode[];
}

/**
 * Evaluate the rule on one value per second, oldest first. Missing seconds are
 * null and never count as loud. Overlapping matches form one episode, trimmed
 * to its first and last loud seconds. There is one threshold per second, because
 * the device can change its own.
 */
export function analyzeNoise(medians: (number | null)[], thresholds: number[]): NoiseAnalysis {
  const isLoud = (index: number) => {
    const value = medians[index];
    return value !== null && value !== undefined && value >= thresholds[index];
  };

  const episodes: NoiseEpisode[] = [];
  let loud = 0;
  for (let i = 0; i < medians.length; i++) {
    if (isLoud(i)) loud++;
    if (i >= WINDOW_SECONDS && isLoud(i - WINDOW_SECONDS)) loud--;
    if (loud < MIN_LOUD_SECONDS) continue;

    let start = Math.max(0, i - WINDOW_SECONDS + 1);
    while (!isLoud(start)) start++;
    let end = i;
    while (!isLoud(end)) end--;

    const previous = episodes[episodes.length - 1];
    if (previous && start <= previous.end + 1) {
      previous.end = end;
    } else {
      episodes.push({ start, end, maxMedian: 0 });
    }
  }

  for (const episode of episodes) {
    for (let i = episode.start; i <= episode.end; i++) {
      episode.maxMedian = Math.max(episode.maxMedian, medians[i] ?? 0);
    }
  }

  return { loudInLastWindow: loud, isActive: loud >= MIN_LOUD_SECONDS, episodes };
}

/** Return a usable threshold, or null when the text is not a valid one. */
export function parseThreshold(text: string | null): number | null {
  if (text === null || !/^\d+$/.test(text.trim())) return null;
  const value = Number(text);
  return value >= THRESHOLD_MIN && value <= THRESHOLD_MAX ? value : null;
}

export function loadThreshold(): number {
  try {
    return parseThreshold(localStorage.getItem(STORAGE_KEY)) ?? DEFAULT_THRESHOLD;
  } catch {
    return DEFAULT_THRESHOLD;
  }
}

export function saveThreshold(value: number): void {
  try {
    localStorage.setItem(STORAGE_KEY, String(value));
  } catch {
    // Storage can be unavailable; the value still applies to this page.
  }
}

/** Whether to apply the threshold the device reports; on until switched off. */
export function loadMatchDevice(): boolean {
  try {
    return localStorage.getItem(MATCH_STORAGE_KEY) !== 'false';
  } catch {
    return true;
  }
}

export function saveMatchDevice(value: boolean): void {
  try {
    localStorage.setItem(MATCH_STORAGE_KEY, String(value));
  } catch {
    // Storage can be unavailable; the choice still applies to this page.
  }
}
