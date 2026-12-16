import { freeClock, pollUntil } from '@digi/test-support';
import type { Session } from '@digi/test-support/device/session';

export interface InstrumentLoadProgress {
  file: number[];
  link: number[];
}

// File phase, request identity, acknowledged chunks, END frames remaining.
function progress({ file, link }: InstrumentLoadProgress): string {
  return JSON.stringify([file[0], link[18], link[8], link[15]]);
}

/** Allow one emulated hang window for each transport advance. A stalled RPC
 * is closed by the session watchdog, independently of the firmware deadline. */
export async function waitInstrumentReady(
  session: Pick<Session, 'status'>,
  word: (symbol: string, index: number) => Promise<number>,
  { hangMs = 30_000, pollMs = 250 } = {},
): Promise<InstrumentLoadProgress> {
  const clock = freeClock(session);
  let last: InstrumentLoadProgress | undefined;
  async function read(): Promise<InstrumentLoadProgress> {
    try {
      const [file, link] = await Promise.all([
        Promise.all(Array.from({ length: 4 }, (_, i) => word('DKRT_INSTRUMENT_FILE', i))),
        Promise.all(Array.from({ length: 24 }, (_, i) => word('dl_link', i))),
      ]);
      last = { file, link };
    } catch (cause) {
      throw new Error(`Instrument load progress read failed: ${JSON.stringify(last)}`, { cause });
    }
    if (last.file[0] === 9 || (last.file[0] === 6 && (last.file[2]! | 0) < 0)) {
      throw new Error(`Instrument load failed: ${JSON.stringify(last)}`);
    }
    return last;
  }
  let current = await read();
  while (current.file[0] !== 3) {
    const marker = progress(current);
    // Start the next poll from this snapshot, without reading all 28 words twice.
    let first = true;
    current = await pollUntil(
      clock,
      async () => {
        if (!first) return read();
        first = false;
        return current;
      },
      (sample) => progress(sample) !== marker,
      {
        withinMs: hangMs,
        intervalMs: pollMs,
        message: () => `Instrument load made no progress for ${hangMs} ms: ${JSON.stringify(last)}`,
      },
    );
  }
  return current;
}
