import { bounded, type Session } from '@digi/test-support';

export * from '@digi/test-support/guest/guest-access';

/** A bounded read of one mapped guest ColdFire word. */
export async function word(session: Session, address: number): Promise<number> {
  const value = await bounded(() => session.client.memPeek(address));
  if (value === null) throw new Error(`unmapped CF word at ${address.toString(16)}`);
  return value >>> 0;
}
