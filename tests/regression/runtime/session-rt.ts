import { deviceKeys, emulatorClock, Input, MS, readViewStack, viewClassOf, viewStackFacts } from '@digi/test-support';
import type { Session } from '@digi/test-support/device/session';
import type { TestRuntime } from '@digi/test-support/device/test-runtime';
import { emulatorRead } from '@digi/test-support/device/boot-window-emulator';
import { Ui } from './ui.ts';

/**
 * The wait API (`rt.ui`, the clock) over a session a test started itself with `withSession`, for its own waits and for the flows
 * that take `rt` (`flows/menu.ts`, `project-kit.ts`). A test of `runtimeTests` has the full `TestRuntime` and does not need this.
 * The waits are not recorded as timing phases, and there are no runtime events (`rt.listen`): wait on state or with a stated reason.
 * The view stack is read as `withWaitApi` reads it, for the flows' view waits (`until: { view }`).
 */
export function sessionRt(session: Session): Pick<TestRuntime, 'session' | 'ui' | 'clock'> {
  const clock = emulatorClock(session);
  let facts: ReturnType<typeof viewStackFacts> | undefined;
  const views = async () => {
    facts ??= viewStackFacts(session.options.device);
    if (!facts) throw new Error(`no view stack facts for ${session.options.device}`);
    return readViewStack(emulatorRead(session), facts);
  };
  return {
    session,
    clock,
    ui: new Ui(
      Input.panel(session.client, clock, deviceKeys(session.options.device), { instrPerMs: MS }),
      clock,
      () => undefined,
      () => {},
      session,
      views,
      (name) => viewClassOf(session.options.device, name),
    ),
  };
}
