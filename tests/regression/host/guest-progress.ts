import { MS } from '@digi/test-support';
import { startNoProgressWatchdog } from '@digi/test-support/emulator/watchdog';

/** A running guest at the supplied millisecond of emulated time. */
export function guestStatus(ms = Date.now()) {
  return {
    mode: 'free',
    elapsed: ms * MS,
    cf: { phase: 'ready', ready: true, main_ui_reached: true, pc: 0 },
    heartbeat: { stalled: false, stall_count: 0, stall_ms: 0, mainloop_hits: 1 },
  };
}

export const guestTime = { status: async () => guestStatus() };

/** A blocked socket rejects only when the session watchdog closes it. */
export function blockedRpc(): Promise<never> {
  return new Promise<never>((_, reject) => {
    startNoProgressWatchdog(
      { status: async () => ({ mode: 'free', epoch: 1 }), close: async () => {}, client: { close: reject } },
      { intervalMs: 20, stalledPolls: 2, log: () => {} },
    );
  });
}
