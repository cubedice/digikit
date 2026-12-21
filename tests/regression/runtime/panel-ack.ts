import { forwardMeter } from '@digi/dk-session';
import { button, freeClock, pollUntil } from '@digi/test-support';
import type { Session } from '@digi/test-support/device/session';
import { aggregate } from '../aggregate-error.ts';
import { deviceProfile, portAnchorAddress } from './device-data.ts';

type PanelSession = Pick<Session, 'options' | 'status'> & {
  client: Pick<Session['client'], 'inputButton' | 'inputTurn' | 'memPeek'>;
};

/** The key the daemon presses itself: a load with `auto_no` presses NO once the runtime is ready and releases it 2,000,000
 * instructions later, about 15 ms of emulated time (`fire_due` in packages/emulator/engine/src/engine/schedule.rs). */
const DAEMON_NO = 12;

/** The stock encoder decoder drops a turn for this many panel ticks from the encoder's last click release, and the panel
 * tick wraps at `TICK_WRAP` while the release ticks are kept (a tick is about 8.3 ms; finding 58). */
const DEAF_TICKS = 40;
const TICK_WRAP = 0x1000;

/** Panel edges acknowledged by the guest. Stepped fixtures supply their own clock.
 * The native key decoder queues changed-bit events before publishing its previous
 * mask (DT2 1.17: queue-send 0x4011e4a2, mask store 0x4011e502; finding 58).
 * An empty queue can still have a handler in flight, so wait for the next UI
 * loop too. Daemon input_pending only acknowledges delivery to the UART ISR.
 * Callers still poll their semantic result when DSP work or redraw is deferred.
 * A NO press first waits until the daemon has no press of its own left: a NO sent
 * while the daemon holds NO changes nothing in the decoder, and the daemon's
 * release then clears the previous-mask bit before this press is read back, so the
 * press fails at the decoder (seen when a load restores a ready snapshot and the
 * test presses NO within the daemon's hold). The daemon fires its inputs at the
 * start of a chunk, so once the UI loop has moved and nothing is scheduled it has
 * none left. */
export function acknowledgedPanel(
  session: PanelSession,
  { timeoutMs = 30_000, pollMs = 50, clock = freeClock(session) } = {},
) {
  const { device, firmware } = session.options;
  const profile = deviceProfile(device);
  if (profile.input.backend !== 'panel-uart') throw new Error(`Unsupported panel backend for ${device}`);
  const maskLiteral = portAnchorAddress(device, firmware, 'cf.input.site.key_decoder.prev_mask_lit');
  const queueLiteral = portAnchorAddress(device, firmware, 'cf.view.site.ui_loop.queue_lit');

  // One emulated budget spans the decoder, queue and handler phases of an input.
  async function acknowledgement(kind: string) {
    const elapsed = forwardMeter();
    elapsed(await clock.now());
    let last: unknown;
    async function until<T>(read: () => Promise<T>, done: (value: T) => boolean) {
      await pollUntil(
        clock,
        read,
        (value) => {
          last = value;
          return done(value);
        },
        {
          withinMs: Math.max(0, timeoutMs - elapsed(await clock.now())),
          intervalMs: pollMs,
          message: `${kind} acknowledgement deadline expired`,
        },
      );
    }
    async function word(address: number) {
      const value = await session.client.memPeek(address);
      if (value === null) throw new Error(`Unmapped ${kind.toLowerCase()} memory at ${address.toString(16)}`);
      return value >>> 0;
    }
    return { until, word, last: () => JSON.stringify(last) };
  }

  async function edge(name: string | number, down: boolean): Promise<void> {
    const code = button(name, device);
    const position =
      code >= 1 && code <= profile.panel.linear_channels * 8
        ? [Math.floor((code - 1) / 8), (code - 1) % 8]
        : profile.panel.exceptions[String(code)];
    if (!position || position[0]! >= profile.panel.button_channels)
      throw new Error(`No panel key ${code} on ${device}`);
    const [channel, bit] = position as [number, number];
    const { until, word, last } = await acknowledgement('Panel');
    let phase = 'send';
    const loop = async () => {
      const value = (await session.status()).heartbeat.mainloop_hits;
      if (!Number.isSafeInteger(value) || value < 0) throw new Error('Missing UI mainloop counter');
      return value;
    };
    const daemon = async () => {
      const { heartbeat, scheduled_inputs } = await session.status();
      return { hits: heartbeat.mainloop_hits, scheduled: scheduled_inputs };
    };
    try {
      if (down && code === DAEMON_NO) {
        phase = 'daemon NO';
        const before = await loop();
        await until(daemon, ({ hits, scheduled }) => hits > before && scheduled === 0);
        phase = 'send';
      }
      await session.client.inputButton(code, down);
      const mask = (await word(maskLiteral)) + channel;
      const queue = await word(queueLiteral);
      phase = 'decoder';
      await until(
        async () => ((await word(mask & ~3)) >>> (8 * (3 - (mask & 3)))) & (1 << bit),
        (value) => Boolean(value) === down,
      );
      phase = 'queue';
      await until(
        () => word(queue + 4),
        (count) => count === 0,
      );
      phase = 'handler';
      const before = await loop();
      await until(loop, (value) => value > before);
    } catch (cause) {
      throw new Error(`Panel ${name} ${down ? 'down' : 'up'} failed at ${phase}: ${last()}`, { cause });
    }
  }

  async function tap(name: string | number): Promise<void> {
    let pressFailed = false;
    let pressError: unknown;
    try {
      await edge(name, true);
    } catch (error) {
      pressFailed = true;
      pressError = error;
    }
    try {
      await edge(name, false);
    } catch (error) {
      if (pressFailed) throw aggregate([pressError, error], `Panel ${name} press and release failed`);
      throw error;
    }
    if (pressFailed) throw pressError;
  }

  /** A turn may be filtered without producing a view event (finding 135).
   * Wait for the UART decoder, its pending-count flush, and the UI handler;
   * input_pending alone only acknowledges the UART delivery. The two literals
   * are inside the hashed decoder (finding 58): +0x10 is the encoder map and
   * +0x34 the base of eight-byte {pending delta, timestamp} rows. The pending
   * row uses the mapped one-based encoder, not its zero-based click-key index.
   * This is an input acknowledgement, not a DSP/configuration acknowledgement. */
  async function turn(encoder: number, detents: number): Promise<void> {
    if (!Number.isInteger(encoder) || encoder < 1 || encoder > profile.panel.encoders)
      throw new Error(`No panel encoder ${encoder} on ${device}`);
    if (!Number.isInteger(detents) || !detents || Math.abs(detents) > 30)
      throw new Error('An acknowledged turn requires 1..30 signed detents');
    const { until, word, last } = await acknowledgement('Encoder');
    let phase = 'layout';
    const status = () => session.status();
    const loop = async () => {
      const hits = (await status()).heartbeat.mainloop_hits;
      if (!Number.isSafeInteger(hits) || hits < 0) throw new Error('Missing UI mainloop counter');
      return hits;
    };
    const nextLoop = async () => {
      const before = await loop();
      await until(loop, (hits) => hits > before);
    };
    try {
      const decoder = portAnchorAddress(device, firmware, 'cf.input.fn.enc_decoder');
      if ((await word(decoder + 0x30)) !== 0x2440d5fc) throw new Error('Unexpected encoder pending-count instruction');
      const mapped = await word((await word(decoder + 0x10)) + 4 * (encoder - 1));
      if (mapped < 1 || mapped > profile.panel.encoders) throw new Error(`Invalid mapped encoder ${mapped}`);
      const pending = (await word(decoder + 0x34)) + 8 * mapped;
      const queue = await word(queueLiteral);
      if (
        (await word(decoder + 0x1c)) !== 0xe78841f9 ||
        (await word(decoder + 0x38)) >>> 16 !== 0x2039 ||
        (await word(decoder + 0x42)) !== 0xb2806504
      )
        throw new Error('Unexpected encoder click-release guard');
      const releaseTick = await word((await word(decoder + 0x20)) + 4 * (mapped - 1));
      const tickAddress = await word(decoder + 0x3a);
      // The decoder discards a turn in the first 40 ticks after the mapped
      // click release. Compare unsigned, as it does, including when the tick
      // counter wraps and revisits a retained release timestamp (finding 58).
      phase = 'click-release guard';
      await until(
        async () => ((await word(tickAddress)) - releaseTick) >>> 0,
        (age) => age >= DEAF_TICKS,
      );
      phase = 'send';
      await session.client.inputTurn(encoder, detents);
      phase = 'UART';
      await until(status, (s) => s.cf.input_pending === 0 && s.scheduled_inputs === 0);
      // The final byte can have left the UART while its decoder still executes.
      await nextLoop();
      phase = 'flush';
      await until(
        () => word(pending),
        (delta) => delta === 0,
      );
      phase = 'queue';
      await until(
        () => word(queue + 4),
        (count) => count === 0,
      );
      phase = 'handler';
      await nextLoop();
    } catch (cause) {
      throw new Error(`Encoder ${encoder} turn failed at ${phase}: ${last()}`, { cause });
    }
  }

  /** Wait until the decoder takes turns of `encoder` for the next `ticks` panel ticks: call it before turns that are not
   * sent through `turn`, such as a burst scheduled on the daemon's clock (`scheduledTurns`).
   * The decoder drops a turn while `tick - release < 40`, unsigned, where `release` is the tick of the encoder's last click
   * release (0 if it was never clicked) and the tick runs from 0 to 4095 (finding 58). So every encoder is deaf for 40 ticks
   * in each 4096, a third of a second about every 34 s, whether or not its click was ever pressed. */
  async function turnsOpen(encoder: number, ticks = DEAF_TICKS): Promise<void> {
    if (!Number.isInteger(encoder) || encoder < 1 || encoder > profile.panel.encoders)
      throw new Error(`No panel encoder ${encoder} on ${device}`);
    if (!Number.isInteger(ticks) || ticks < 1 || ticks > TICK_WRAP - 2 * DEAF_TICKS)
      throw new Error(`turnsOpen: 1..${TICK_WRAP - 2 * DEAF_TICKS} ticks`);
    const { until, word, last } = await acknowledgement('Encoder');
    try {
      const decoder = portAnchorAddress(device, firmware, 'cf.input.fn.enc_decoder');
      if (
        (await word(decoder + 0x1c)) !== 0xe78841f9 ||
        (await word(decoder + 0x38)) >>> 16 !== 0x2039 ||
        (await word(decoder + 0x42)) !== 0xb2806504
      )
        throw new Error('Unexpected encoder click-release guard');
      const mapped = await word((await word(decoder + 0x10)) + 4 * (encoder - 1));
      if (mapped < 1 || mapped > profile.panel.encoders) throw new Error(`Invalid mapped encoder ${mapped}`);
      const release = (await word(decoder + 0x20)) + 4 * (mapped - 1);
      const tickAddress = await word(decoder + 0x3a);
      // Ticks until the next deaf window. A larger count means the encoder is deaf now.
      await until(
        async () => ((await word(release)) - (await word(tickAddress))) & (TICK_WRAP - 1),
        (ahead) => ahead > ticks && ahead <= TICK_WRAP - DEAF_TICKS,
      );
    } catch (cause) {
      throw new Error(`Encoder ${encoder} turns stayed closed: ${last()} ticks to the deaf window`, {
        cause,
      });
    }
  }

  return { edge, tap, turn, turnsOpen };
}
