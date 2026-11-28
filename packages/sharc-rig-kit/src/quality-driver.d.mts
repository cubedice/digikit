export function readQualityDriver(
  workspaceRoot: string,
  moduleRoot: string,
):
  | {
      rigDir: string;
      entry: string;
      tap: 'instrument-post-amp' | 'fx-wet-return';
      toolchain?: 'python-sharc';
      inputs: string[];
    }
  | undefined;
