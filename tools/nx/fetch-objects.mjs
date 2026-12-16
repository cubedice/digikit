// Before a fork's first publish there is no objects branch. Only a successful remote query with no matching ref
// (ls-remote --exit-code returns 2) proves this. A failed fetch alone can also mean a network or permission error.
import { spawnSync } from 'node:child_process';

export function fetchObjectsBranch(root, remote) {
  const git = (...args) =>
    spawnSync('git', args, { cwd: root, encoding: 'utf8', env: { ...process.env, LC_ALL: 'C' } });
  const branch = 'refs/heads/objects';
  const result = git('fetch', '--quiet', remote, `+${branch}:refs/remotes/${remote}/objects`);
  if (result.status === 0) return true;
  if (git('ls-remote', '--exit-code', '--heads', remote, branch).status === 2) return false;
  throw new Error(`cannot fetch the objects store from ${remote}: ${result.error?.message ?? result.stderr.trim()}`);
}
