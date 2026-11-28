import { execFile } from 'node:child_process';
import path from 'node:path';
import { promisify } from 'node:util';
import { ROOT } from '../../../../../../packages/sharc-rig-kit/src/rig.ts';
import type { RigCase, Trace } from '../../../../../../packages/sharc-rig-kit/src/soundcheck.ts';
import type { Device } from '../../../../../../packages/sharc-rig-kit/src/spec.ts';

const run = promisify(execFile);

export async function runQualityCase(_device: Device, c: RigCase, assembler: string): Promise<Trace> {
  const script = path.join(import.meta.dirname, '../quality_driver.py');
  const pythonPath = [ROOT, path.join(ROOT, 'tests'), process.env.PYTHONPATH].filter(Boolean).join(path.delimiter);
  const child = run('uv', ['run', '--locked', '--group', 'dev', 'python', script], {
    cwd: ROOT,
    env: {
      ...process.env,
      PYTHONPATH: pythonPath,
      PATCHKIT_BIN: assembler,
      PK_SHARC_BACKEND: process.env.PK_SHARC_BACKEND ?? 'native',
    },
    encoding: 'utf8',
    timeout: 180_000,
    maxBuffer: 8 << 20,
  });
  child.child.stdin?.end(JSON.stringify(c));
  try {
    return JSON.parse((await child).stdout) as Trace;
  } catch (error) {
    const failure = error as Error & { stderr?: string };
    throw new Error(`CANOPY instrument rig: ${failure.stderr?.trim() || failure.message}`, { cause: error });
  }
}
