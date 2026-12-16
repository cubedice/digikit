import { readFileSync } from 'node:fs';
import path from 'node:path';
import { expect, it } from 'vitest';
import { RawRig, f2w } from '@digi/sharc-rig-kit';

const root = path.resolve(import.meta.dirname, '../../../../..');
const headers = path.join(root, 'sdk/dsp/contract');
const base = 0x20110000;
const command = base + 512;
const status = command + 256;
const request = (status + 256) / 4;
const response = (status + 512) / 4;

function statusWord(word: number | null): number {
  if (word === null) throw new Error('Unreadable RELAY status or reply word');
  return word;
}

function openRecorder() {
  const source = 'runtime/platform/relay-track/src/dsp';
  const files = [
    'runtime/platform/relay-storage/src/dsp/storage.s',
    'runtime/platform/relay-storage/src/dsp/pool.s',
    source + '/audio.s',
    source + '/engine.s',
  ];
  return RawRig.open({
    objects: files.map((file, i) => ({
      text: readFileSync(path.join(root, file), 'utf8').replaceAll('\r\n', '\n'),
      includes: [headers, path.join(root, source)],
      base: 0xb90000 + i * 0x2000,
    })),
    externs: {
      _relay_external: base,
      _relay_main: base + 10240,
      _rtm_command: command,
      _relay_status: status,
      _relay_request: 4 * request,
      _relay_response: 4 * response,
      _relay_timing: status + 768,
      _pattern_position_info: status + 1024,
      _rtm_bus: base + 4096,
      _rtm_mod_frame: base + 12288,
      _tk_pool_head_owner: 0,
      _mi_envelope_records: 0,
    },
    returnSw: 0xb9f100,
  });
}

it('records track 16, overdubs, undoes, and keeps an independent take with track 3 selected between commands', async () => {
  const rig = await openRecorder();
  let seq=0;
  async function block(op:number, track:number, arg=0, source=0) {
    [0,++seq,op,track,source,5,arg,0].forEach((v,i)=>rig.poke(command/4+i,v));
    const r=await rig.call('_rtm_block',{M6:1,M5:0},{reads:[[status/4,14]]});
    expect(r.halt).toBe('breakpoint');
    const row=r.reads[0]!.map(statusWord);
    expect(row[1]).toBe(seq);
    expect(row[13]! & 255).toBe(0);
    return row;
  }
  try {
    for(let i=0;i<480;++i) rig.poke(base/4+i,0);
    for(let i=0;i<64;++i)rig.poke(base/4+i,f2w(i<32?0.25:-0.5));
    // The same input block feeds both halves of the tape.
    rig.poke(base/4+1,f2w(-1/32768));
    rig.poke(base/4+33,f2w(1/32768));
    rig.poke(base/4+2,f2w(0.375));
    rig.poke(base/4+34,f2w(-0.75));
    await block(1,15);
    await block(0,2);
    expect((await block(2,15))[5]).toBe(64);
    // Pin and scan signed extrema from both channels, including one-count samples.
    async function transfer(id:number, op:number, arg:number, length:number) {
      [0x524c5831,id,op,arg,length].forEach((v,i)=>rig.poke((status+256)/4+i,v));
      const r=await rig.call('_rtm_block',{M6:1,M5:0},{reads:[[(status+512)/4,14]]});
      expect(r.halt).toBe('breakpoint');
      expect(r.reads[0]!.slice(0,2)).toEqual([0x524c5832,id]);
      const reply=r.reads[0]!.map(statusWord);
      const checksum=reply.slice(2,13).reduce((acc,v)=>(Math.imul(acc,31)+v)>>>0,id);
      expect(reply[13]).toBe(checksum);
      return reply.slice(0,4);
    }
    expect((await transfer(1,1,15,0))[2]).toBe(64);
    expect((await transfer(2,9,0,64)).slice(2)).toEqual([64,0xb020]);
    expect((await transfer(3,2,0,1)).slice(2)).toEqual([1,0x2000c000]);
    expect((await transfer(99,9,1,1)).slice(2)).toEqual([1,0x817f]);
    // The peak reader works in bounded spans across audio blocks and only publishes a full batch.
    [0x524c5831,100,10,0,3,1,32,64].forEach((v,i)=>rig.poke(request+i,v));
    for(let i=0;i<3;++i) {
      const r=await rig.call('_rtm_block',{M6:1,M5:0},{reads:[[response,6]]});
      expect(r.halt).toBe('breakpoint');
      if(i<2) expect(r.reads[0]![1]).toBe(99);
      else expect(r.reads[0]!.slice(1)).toEqual([100,3,0xa040,0xb020,0xb020]);
    }
    rig.poke(request+5,65);
    expect((await transfer(101,10,0,1))[2]).toBe(0xffffffff);
    expect((await transfer(4,3,0,0))[2]).toBe(0);
    // A save pin remains readable through a new recording, but release
    // must never confirm the newer tape as saved.
    const pinned = await transfer(102,rx.PIN!,15,0);
    expect(pinned[2]).toBe(64);
    await block(1,15);
    for(let i=0;i<4;++i)await block(0,15);
    await block(2,15);
    await block(0,15);
    expect((await block(0,15))[9]).not.toBe(pinned[3]);
    expect((await transfer(103,rx.UNPIN!,0,1))[2]).toBe(0);
    expect((await block(0,15))[10]!>>>31).toBe(1);
    expect(((await block(4,15))[10]! & 1)).toBe(1);
    await block(5,15);
    for(let i=0;i<4;++i)await block(0,15);
    expect(((await block(6,15,1))[8]! & 3)).toBe(1);
    expect((await block(7,15))[11]).toBe(0);
    expect((await block(0,2))[5]).toBe(0);
    // Physical report: track 13 records track 12. Give its bus a different
    // signal from EXT so the exported samples prove the routing as well.
    const track12=(base+4096+11*256)/4;
    for(let i=0;i<64;++i) rig.poke(track12+i,f2w(i<32?-0.125:0.75));
    await block(1,12,0,14);
    await block(2,12,0,14);
    expect((await transfer(5,1,12,0))[2]).toBe(32);
    expect((await transfer(6,9,0,32)).slice(2)).toEqual([32,0xe070]);
    expect((await transfer(7,2,0,1)).slice(2)).toEqual([1,0xf0006000]);
    expect((await transfer(8,3,0,0))[2]).toBe(0);
    // An unsaved take stays in word 10 (bit 16 + track) once the transport
    // stops its legacy row, and a clear marks a stopped, empty track as well.
    const unsaved=(row:number[])=>row[10]!>>>16;
    let row=await block(14,12);
    expect([row[5],row[7]!&1]).toEqual([32,0]);
    expect(unsaved(row)&0x9000).toBe(0x9000);
    expect(unsaved(await block(0,12))&0x9000).toBe(0x9000);
    row=await block(9,2);
    expect([row[5],row[7]!&1]).toEqual([0,0]);
    expect(unsaved(row)&0x9004).toBe(0x9004);
    // A saved take may share pool pages with another track. Clearing its owner
    // frees that track's reference while the other track can still read its PCM.
    expect((await transfer(9,1,12,0))[2]).toBe(32);
    expect((await transfer(10,3,0,1))[2]).toBe(rx.UNPIN_SAVED);
    expect((await block(12,2,12))[5]).toBe(32);
    row=await block(9,12);
    expect([row[5],row[7]!&1,row[8]!>>>16]).toEqual([0,0,0x8004]);
    expect((await transfer(11,1,2,0))[2]).toBe(32);
    expect((await transfer(12,2,0,1)).slice(2)).toEqual([1,0xf0006000]);
    expect((await transfer(13,3,0,0))[2]).toBe(0);
  } finally {await rig.close();}
},90000);

function constants(file: string, prefix: string): Record<string, number> {
  const header = readFileSync(path.join(headers, file), 'utf8');
  const defines = new RegExp(`^#define ${prefix}_(\\w+) (0x[0-9a-f]+|[0-9]+)$`, 'gim');
  return Object.fromEntries([...header.matchAll(defines)].map(match => [match[1], Number(match[2])]));
}

const rx = constants('dk_relay_transfer.inc', 'RX');
const rly = constants('dk_relay.inc', 'RLY');
const rejected = 0xffffffff;

function transferPeer(rig: RawRig) {
  let nextId = 0;
  return async (
    op: number, a = 0, b = 0, payload: number[] = [], { repeat = false, corrupt = false } = {},
  ) => {
    const id = repeat ? nextId : ++nextId;
    [rx.MAGIC!, id, op, a, b, ...payload].forEach((word, i) => rig.poke(request + i, word));
    if (op === rx.FEED) {
      const marker = [a, b, ...payload].reduce((sum, word) => (Math.imul(sum, 31) + word) >>> 0, id);
      rig.poke(request + rx.FEED_CHECK!, corrupt ? marker ^ 1 : marker);
    }
    rig.poke(request + 15, id);
    const result = await rig.call('_rt_transfer', { M6: 1, M5: 0 }, { reads: [[response, 14]] });
    expect(result.halt).toBe('breakpoint');
    const wire = result.reads[0]!;
    expect(wire.slice(0, 2)).toEqual([rx.REPLY, id]);
    const checksum = wire.slice(2, 13).reduce<number>((sum, word) => (Math.imul(sum, 31) + word!) >>> 0, id);
    expect(wire[13]).toBe(checksum);
    return { count: wire[2], words: wire.slice(3, 13) };
  };
}

function poolPeer(rig: RawRig) {
  return async (op: number, a = 0, frame = 0) => {
    const result = await rig.call('_relay_pool', { R4: op, R8: a, R12: frame, M6: 1 }, { readRegs: ['R0', 'R1'] });
    expect(result.halt).toBe('breakpoint');
    expect(result.regs.R0).not.toBeNull();
    return [result.regs.R0! >>> 0, result.regs.R1! >>> 0] as const;
  };
}

async function startTransfer(rig: RawRig) {
  rig.poke(rig.data._rt_pin! / 4, rejected);
  rig.poke(rig.data._rt_load! / 4, rejected);
  for (let i = 0; i < 14; ++i) rig.poke(response + i, 0);
  expect((await poolPeer(rig)(rly.RESET!))[0]).toBe(0);
}

const packedStereo = (frame: number) => Math.imul(frame + 1, 0x8501ef13) >>> 0;

it('transfers packed stereo PCM across RELAY storage page and copy-on-write group boundaries', async () => {
  const rig = await openRecorder();
  const transfer = transferPeer(rig);
  const pool = poolPeer(rig);
  const page = rly.FRAMES_PER_PAGE!;
  const prefix = page - 4;
  const source = 2;
  const copy = 6;
  const frames = page + 7;
  const crossing = Array.from({ length: 10 }, (_, i) => packedStereo(prefix + i));
  const group = Array.from({ length: 4 }, (_, i) => packedStereo(254 + i));
  try {
    await startTransfer(rig);
    expect((await transfer(rx.LOAD!, source, frames)).count).not.toBe(rejected);

    const seeded = 260;
    for (let at = 0; at < seeded; at += crossing.length) {
      const words = crossing.map((_, i) => packedStereo(at + i));
      expect((await transfer(rx.WRITE!, at, words.length, words)).count).toBe(words.length);
    }
    // Skip the unobserved middle by advancing the pool writer. The transfer itself
    // writes both sides of the page boundary and the last short chunk.
    expect((await pool(rly.ACQUIRE!))[1]).toBe(page - seeded);
    expect((await pool(rly.PUBLISH!, prefix - seeded))[0]).toBe(prefix);
    rig.poke(rig.data._re_xpos! / 4, prefix);
    expect((await transfer(rx.WRITE!, prefix + 1, 10, crossing)).count).toBe(rejected);
    expect((await transfer(rx.WRITE!, prefix, crossing.length, crossing)).count).toBe(crossing.length);
    const tail = packedStereo(frames - 1);
    expect((await transfer(rx.WRITE!, frames - 1, 1, [tail])).count).toBe(1);
    expect((await transfer(rx.COMMIT!)).count).toBe(0);

    expect((await transfer(rx.PIN!, source)).count).toBe(frames);
    const pageRead = await transfer(rx.READ!, prefix, crossing.length);
    expect(pageRead.count).toBe(crossing.length);
    expect(pageRead.words).toEqual(crossing);
    expect((await transfer(rx.READ!, frames - 1, 1)).words[0]).toBe(tail);
    expect((await transfer(rx.READ!, frames, 1)).count).toBe(rejected);
    expect((await transfer(rx.UNPIN!)).count).toBe(0);

    expect((await pool(rly.BEGIN!, frames))[0]).toBe(0);
    expect((await pool(rly.TAPE!, rly.TRACK_MAIN! + source))[0]).toBe(0);
    const replacement = 0x7fff8000;
    expect((await pool(rly.REWRITE!, replacement, 257))[0]).toBe(0);
    expect((await pool(rly.COMMIT!, rly.TRACK_MAIN! + copy))[0]).toBe(0);
    expect((await transfer(rx.PIN!, copy)).count).toBe(frames);
    const groupRead = await transfer(rx.READ!, 254, group.length);
    expect(groupRead.count).toBe(group.length);
    expect(groupRead.words.slice(0, group.length)).toEqual([...group.slice(0, 3), replacement]);
    expect((await transfer(rx.UNPIN!)).count).toBe(0);
    expect((await transfer(rx.PIN!, source)).count).toBe(frames);
    expect((await transfer(rx.READ!, 254, group.length)).words.slice(0, group.length)).toEqual(group);
    expect((await transfer(rx.UNPIN!)).count).toBe(0);
  } finally {
    await rig.close();
  }
}, 90000);

it('acknowledges only contiguous recall data and ignores retried or out-of-order PCM', async () => {
  const rig = await openRecorder();
  const transfer = transferPeer(rig);
  const source = 2;
  const chunk = rx.FEED_FRAMES!;
  const body = Array.from({ length: 2 * chunk + 1 }, (_, i) => packedStereo(i));
  const first = body.slice(0, chunk);
  const second = body.slice(chunk, 2 * chunk);
  const tail = body.slice(2 * chunk);
  const replacement = Array<number>(chunk).fill(0x80007fff);
  try {
    await startTransfer(rig);
    expect((await transfer(rx.LOAD!, source, body.length)).count).toBe(rx.FEED_READY);
    expect((await transfer(rx.FEED!, 0, chunk, first)).count).toBe(chunk);
    // The repeated sequence must keep the same response and the accepted content.
    expect((await transfer(rx.FEED!, 0, chunk, replacement, { repeat: true })).count).toBe(chunk);
    expect((await transfer(rx.FEED!, 0, chunk, replacement)).count).toBe(chunk);
    expect((await transfer(rx.FEED!, 2 * chunk, 1, [replacement[0]!])).count).toBe(chunk);
    expect((await transfer(rx.FEED!, chunk, chunk, replacement, { corrupt: true })).count).toBe(chunk);
    expect((await transfer(rx.FEED!, chunk, chunk, second, { repeat: true })).count).toBe(2 * chunk);
    expect((await transfer(rx.FEED!, 2 * chunk, 1, tail)).count).toBe(body.length);
    expect((await transfer(rx.COMMIT!)).count).toBe(0);

    expect((await transfer(rx.PIN!, source)).count).toBe(body.length);
    expect((await transfer(rx.READ!, 0, chunk)).words.slice(0, chunk)).toEqual(first);
    expect((await transfer(rx.READ!, chunk, chunk)).words.slice(0, chunk)).toEqual(second);
    expect((await transfer(rx.READ!, 2 * chunk, 1)).words[0]).toBe(tail[0]);
    expect((await transfer(rx.UNPIN!)).count).toBe(0);
  } finally {
    await rig.close();
  }
}, 90000);
