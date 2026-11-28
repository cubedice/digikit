/** A checkout module can opt into a fixed tests/rig/driver.ts entry point with driver.json. */
import { existsSync, readFileSync, realpathSync } from 'node:fs';
import path from 'node:path';

export function readQualityDriver(workspaceRoot, moduleRoot) {
  const modules = path.resolve(workspaceRoot, 'modules');
  const relative = path.relative(modules, moduleRoot);
  if (!relative || relative === '..' || relative.startsWith(`..${path.sep}`) || path.isAbsolute(relative))
    return undefined;

  const directory = path.join(modules, relative, 'tests', 'rig');
  const declaration = path.join(directory, 'driver.json');
  if (!existsSync(declaration)) return undefined;

  const rigDir = path.join(realpathSync(workspaceRoot), 'modules', relative, 'tests', 'rig');
  const entry = path.join(rigDir, 'driver.ts');
  if (
    realpathSync(directory) !== rigDir ||
    realpathSync(declaration) !== path.join(rigDir, 'driver.json') ||
    realpathSync(entry) !== entry
  )
    throw new Error(`${declaration}: quality driver must be owned by its checkout module`);

  const { tap, toolchain, inputs = [] } = JSON.parse(readFileSync(declaration, 'utf8'));
  if (tap !== 'instrument-post-amp' && tap !== 'fx-wet-return')
    throw new Error(`${declaration}: invalid quality driver tap`);
  if (toolchain !== undefined && toolchain !== 'python-sharc')
    throw new Error(`${declaration}: invalid quality driver toolchain`);
  if (
    !Array.isArray(inputs) ||
    inputs.some(
      (input) =>
        typeof input !== 'string' ||
        !input ||
        /[\\:]/.test(input) ||
        path.posix.isAbsolute(input) ||
        input.split('/').includes('..'),
    )
  )
    throw new Error(`${declaration}: inputs must be workspace-relative paths or globs`);
  return { rigDir, entry, tap, toolchain, inputs };
}
