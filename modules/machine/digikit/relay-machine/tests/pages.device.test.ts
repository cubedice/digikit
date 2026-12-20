import path from 'node:path';
import { expect, test } from 'vitest';
import { settingsValue } from '@digi/dk-session';
import { frameRows, pollUntil } from '@digi/test-support';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { inspectFxBoot, shot, withPreparedFxSession } from '@digi/regression/runtime/fx-session.ts';
import { dspBytes, dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { pickSine, REDRAW } from '@digi/regression/runtime/panel-waits.ts';
import { word } from '@digi/regression/runtime/guest-access.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { loadedServiceSymbols } from '@digi/regression/runtime/loaded-service-symbols.ts';
import { emulatorRead } from '@digi/test-support/device';
import { panelLedIndex, portAnchorAddress } from '@digi/regression/runtime/device-data.ts';
import { loadPanelProject, withSaveStall } from '@digi/regression/runtime/project-menus.ts';
import { diffSlot, slotSectors, soundRecords, typeAt } from '@digi/regression/runtime/project-slot.ts';
import { settingsRecord } from '@digi/regression/runtime/settings-mailbox.ts';

describeOn('dt2','RELAY track SRC pages',()=>{
  const id='digikit/relay-machine';
  const ctx=withPreparedFxSession('dt2','RELAY track SRC controls',{
    image:{name:'relay-track', modules:['core/relay-track','core/health','core/input'],
      inventory:[id],symbols:['DKRT_BOOT','fx.rows','_relay_status','ip_sa_info'],policy:'fx-routes'},
    usedCard:true,initial:'empty',presets:{empty:{seedProject:true,selection:['modules/m0.dkm']}}
  });
  async function selectRelay() {
    const {fixture,plan,artifacts}=ctx, rt=fixture.runtime, session=rt.session;
    const boot=await inspectFxBoot(rt,plan,[id],artifacts,'boot',[0],{afterEpoch:rt.epoch-1});
    const want=boot.modules[0]!.types[0];
    const {device, firmware} = session.options;
    const anchor = (name: string) => portAnchorAddress(device, firmware, name);
    const selectedAddress = await word(session, anchor('cf.track_keys.site.midi_selected_lit'));
    const changeTrack = (track: number) => rt.ui.tap(`TRIG ${track}`, {held: 'TRK', until: {
      state: () => word(session, selectedAddress), done: value => value === track - 1,
      what: `the panel selects track ${track}`, withinMs: 1500,
    }});
    // Keep the seeded 440 Hz reference on T01 and record it on a fresh T13.
    await changeTrack(13);
    const selected=async()=>((await word(session,ctx.profile.track_type_word+12*0x450))>>>8)&255;
    for(const down of [7,8,6]){await pickSine(rt,down,12);if(await selected()===want)break;}
    expect(await selected()).toBe(want);
    const tap=(key:string,ms=200)=>rt.ui.tap(key,{until:{ms,why:REDRAW}});
    // Clear through Grid Recording so the stock sequencer updates its cached
    // events too. Bit 0 of each big-endian step flag is the stock trig bit.
    const read = emulatorRead(session);
    const recordLed = 2 * panelLedIndex(device, 'RECORD');
    const grid = (on: boolean) => rt.ui.tap('RECORD', {until: {
      state: async () => (await session.leds()).leds.slice(recordLed, recordLed + 2),
      done: value => (value !== '01') === on, what: on ? 'enter grid recording' : 'leave grid recording', withinMs: 1500,
    }});
    const trigs = async (track: number) => {
      const pattern = await word(session, anchor('cf.sequencer.value.pattern_ptr'));
      const at = pattern + (track - 1) * anchor('cf.sequencer.value.track_record_size');
      const page = await read(at, 16 * 2);
      return page.reduce((mask, byte, i) => (i & 1) ? mask | ((byte & 1) << (i >> 1)) : mask, 0);
    };
    const clearTrack = (track: number) => rt.ui.tap('PLAY', {held: 'FUNC', until: {
      state: () => trigs(track), done: flags => flags === 0,
      what: `clear track ${track} on the grid`, withinMs: 1500,
    }});
    const step3 = (track: number, enabled: boolean) => rt.ui.tap('TRIG 3', {until: {
      state: () => trigs(track), done: flags => flags === (enabled ? 4 : 0),
      what: `track ${track} has ${enabled ? 'only step 3' : 'no trigs'}`, withinMs: 1500,
    }});
    await grid(true);
    await clearTrack(13);
    await grid(false);
    expect(await selected(), 'clearing the test sequence preserves the RELAY Sound').toBe(want);
    const fourStepMaster = async () => {
      const pattern = (await session.client.memPeek(0x4316501c))!;
      await session.client.call('mem.cf.write', {addr:pattern+0x1db74,hex:'0004'});
      await session.client.call('mem.cf.write', {addr:0x43165130,hex:'0004'});
    };
    // T13's wet block isolates the tape from T01 in the master mix.
    const tape = planSymbol(plan, '_rtm_tapes') + 12 * 512;
    const blockPeak = async (address: number) => {
      const block = await dspBytes(session, address, 64 * 4);
      let peak = 0;
      for (let i = 0; i < block.length; i += 4) peak = Math.max(peak, Math.abs(block.readFloatLE(i)));
      return peak;
    };
    const wetPeak = () => blockPeak(tape + 32 * 4);
    const input = async () => (await dspWords(session, planSymbol(plan, '_rtm_tracks') + 12 * 64 + 14 * 4, 1))[0]!;
    const selectSource = (withinMs = 1000) => rt.ui.tap('TRIG 1', {held: 'PUSH A', until: {
      state: input, done: value => value === 3, what: 'T01 feeds RELAY', withinMs,
    }});
    return {plan,artifacts,session,rt,tap,want,fourStepMaster,tape,wetPeak,blockPeak,
      changeTrack,grid,clearTrack,step3,input,selectSource};
  }
  test('sets RATE on WAVE, edits input gain, tone and trig mode on SETUP, and performs throws', async () => {
    const { plan, session, rt, tap, fourStepMaster, tape, wetPeak, changeTrack, grid, clearTrack, step3,
      input, selectSource } = await selectRelay();
    const status = () => dspWords(session, planSymbol(plan, '_relay_status'), 14);
    // Both tracks fire on step 3, just outside a two-step loop. T13 was
    // cleared by selectRelay. Give T01 only that one reference note.
    const setThrow = async (enabled: boolean) => {
      await grid(true);
      await step3(13, enabled);
      await grid(false);
    };
    await changeTrack(1);
    await grid(true);
    await clearTrack(1);
    await step3(1, true);
    await grid(false);
    await changeTrack(13);
    await tap('AMP');
    await tap('SRC');
    const screenRows = async () => {
      const frame = await session.client.framebufferGet({data: true});
      return frameRows(Buffer.from(frame.data_b64!, 'base64'), 0).match(/.{128}/g)!;
    };
    const waveState = async () => (await screenRows()).slice(15, 20).map(row => row.slice(73, 98)).join('');
    const stopped = await waveState();
    expect(stopped, 'WAVE shows STOP on a new RESET track').toContain('1');
    const rate = async () => (await dspWords(session, tape + 4, 1))[0];
    const fineRate = Math.floor(1001 * 65536 / 1000);
    await session.client.inputButton(session.key('PUSH B'), true);
    try {
      // Fine mode replaces the RATE slider with the signed, three-decimal value.
      await rt.ui.wait({
        state: async () => (await screenRows())[17]!.slice(49, 70),
        done: row => row.includes('1') && row.includes('0'), what: 'holding B replaces the RATE bar with digits', withinMs: 1500,
      });
      await rt.ui.turn('ENC B', 2, {
        until: { state: rate, done: value => value === fineRate, what: 'held RATE moves by 0.001×' },
      });
    } finally {
      await session.client.inputButton(session.key('PUSH B'), false);
    }

    // Round-trip through SETUP. The stock encoder ignores quick turns following a push.
    await tap('SRC');
    await tap('SRC');
    const coarseRate = Math.floor(1011 * 65536 / 1000);
    await rt.ui.turn('ENC B', 2, {
      until: {
        state: rate,
        done: value => value === coarseRate,
        what: 'released RATE retains the fine adjustment and resumes coarse steps',
        withinMs: 1500,
      },
    });
    await rt.ui.tap('PUSH B', {
      until: { state: rate, done: value => value === 65536, what: 'RATE click restores +1×' },
    });

    await tap('SRC');
    const gain = async () => (await dspBytes(session, tape + 4 * 4, 4)).readFloatLE();
    expect(await gain(), 'SETUP starts at unity input gain').toBe(1);
    const setGain = (ticks: number, db: number) => rt.ui.turn('ENC A', ticks, {
      until: {
        state: gain, done: value => Math.abs(value - 10 ** (db / 20)) < 0.002,
        what: `SETUP GAIN reaches ${db} dB at the tape input`, withinMs: 1500,
      },
    });
    await setGain(2, 1);
    await setGain(24, 6);
    await setGain(-12, 0);

    const tone = async () => (await dspWords(session, tape + 98 * 4, 1))[0];
    expect(await tone(), 'OPEN bypasses the feedback filter').toBe(0);
    await rt.ui.turn('ENC D', -12, {
      until: { state: tone, done: value => !!value, what: 'turning D on SETUP engages the feedback filter', withinMs: 1500 },
    });
    const mode = async () => (await dspWords(session, tape + 101 * 4, 1))[0];
    const setMode = (ticks: number, target: number) => rt.ui.turn('ENC B', ticks, {
      until: { state: mode, done: value => value === target, what: target ? 'B selects THROW' : 'B selects RESET', withinMs: 1500 },
    });
    // The arm belongs to the track. Read the SETUP record ring instead of
    // inferring it from ownership of the single shared DSP writer.
    const setupMark = async () => (await screenRows()).slice(17, 24).map(row => row.slice(82, 89)).join('');
    const ring = ['0011100', '0111110', '1100011', '1100011', '1100011', '0111110', '0011100'].join('');
    const markIs = (pixels: string, what: string) => ({
      state: setupMark, done: (value: string) => value === pixels, what, withinMs: 1000,
    });
    expect(await mode(), 'SETUP starts in RESET').toBe(0);
    const square = await setupMark();
    expect(square, 'RESET starts disarmed').not.toBe(ring);
    await setMode(2, 1);
    await rt.ui.wait(markIs(ring, 'selecting THROW arms the track'));
    await setMode(-2, 0);
    await rt.ui.wait(markIs(square, 'leaving THROW restores the unarmed RESET state'));
    await setMode(2, 1);
    await rt.ui.wait(markIs(ring, 'returning to THROW restores its default arm'));
    await tap('SRC');
    const armed = await waveState();
    expect(armed, 'WAVE shows the arm without a WRITE gesture').not.toBe(stopped);
    const waveIs = (pixels: string, what: string) => ({
      state: waveState, done: (value: string) => value === pixels, what, withinMs: 1000,
    });
    await selectSource(500);
    await fourStepMaster();
    await rt.ui.turn('ENC G', -4, {
      until: {
        state: async () => (await dspWords(session, tape + 31 * 4, 1))[0],
        done: length => length === 32768, what: 'LEN selects two steps on blank THROW tape', withinMs: 500,
      },
    });
    // Measure both pointer bases on WAVE without holding SRC or turning a knob.
    // C, the waveform and the track meter can all change while a head is stuck.
    const heads = async () => {
      const rows = await screenRows();
      const column = (y: number) => rows[y]!.slice(23, 124).indexOf('0111110');
      return [column(24), column(55)];
    };
    const expectMotion = async (what: string) => {
      let first: number[] | undefined;
      await pollUntil(rt.clock, heads, pair => {
        if (pair.some(x => x < 0 || x >= 48)) return false;
        first ??= pair;
        return pair.every((x, i) => Math.abs(x - first![i]!) >= 8);
      }, { intervalMs: 25, withinMs: 1200, message: what });
    };
    // Leave T13 empty during preview. An armed track alone cannot start a take.
    await rt.ui.tap('PLAY', {
      until: {state: status, done: s => !!(s[7]! & 2), what: 'run armed THROW without trigs', withinMs: 1000},
    });
    await expectMotion('both empty-tape pointers follow PLAY within LEN');
    const preview = await status();
    expect(preview[5], 'preview allocates no take').toBe(0);
    expect(preview[2]! & 31).toBe(0);
    await rt.ui.tap('STOP', {
      until: {state: heads, done: (pair: number[]) => pair.every(x => x === 0), what: 'STOP restores the two cues', withinMs: 1000},
    });
    await rt.ui.wait(waveIs(armed, 'STOP preserves the default arm on blank tape'));
    await setThrow(true);
    await rt.ui.tap('PLAY', {
      until: {state: status, done: s => !!(s[7]! & 2), what: 'start the programmed pattern', withinMs: 1000},
    });
    expect((await status())[2]! & 31, 'launch waits for step 3 before claiming the writer').toBe(0);
    const inputOpen = async () => ((await status())[11]! & 2) !== 0;
    await rt.ui.wait({state: inputOpen, done: Boolean, what: 'step 3 opens the blank THROW tape', withinMs: 1500});
    await rt.ui.wait({state: inputOpen, done: open => !open, what: 'the first throw closes its input', withinMs: 1500});
    const thrown = await status();
    expect(await input(), 'THROW records T01').toBe(3);
    expect(thrown[2]! & 31, 'the first pass stays open for feedback').toBe(1);
    expect(thrown[11]! >>> 8, 'the full take spans four steps').toBe(4);
    expect(thrown[6]!, 'the writer wraps at LEN during the first throw').toBeLessThan(Math.floor(thrown[5]! / 2));
    await expectMotion('both real tape pointers move with WRITE open');
    await tap('STOP');
    await rt.ui.wait(waveIs(armed, 'STOP keeps the track armed after recording'));
    expect((await status())[2]! & 31, 'STOP closes the first throw').toBe(0);
    await rt.ui.turn('ENC C', -4, {until: waveIs(stopped, 'counterclockwise C on WAVE disarms THROW')});
    const frozen = (await status())[9];
    const gate = planSymbol(plan, '_rtm_note_gate');
    const noteOn = async () => !!((await dspWords(session, gate, 1))[0]! & (1 << 12));
    await rt.ui.tap('PLAY', {
      until: {state: noteOn, done: Boolean, what: 'the programmed T13 trig still fires with C off', withinMs: 1500},
    });
    expect(await inputOpen(), 'the disabled THROW refuses live input').toBe(false);
    await rt.ui.wait({state: noteOn, done: on => !on, what: 'step 3 ends with C off', withinMs: 1500});
    expect((await status())[2]! & 31, 'the disabled trig never claimed the writer').toBe(0);
    await rt.ui.tap('STOP', {until: waveIs(stopped, 'the C override survives PLAY and STOP')});
    expect((await status())[9], 'the captured take is unchanged').toBe(frozen);
    await tap('SRC');
    await rt.ui.wait(markIs(square, 'SETUP also shows WRITE disabled'));
    await rt.ui.turn('ENC C', 2, {until: markIs(ring, 'clockwise C on SETUP arms THROW')});
    await rt.ui.turn('ENC C', -4, {until: markIs(square, 'counterclockwise C on SETUP cancels the arm')});
    await tap('SRC');
    await setThrow(false);
    // Inspect T13's wet block with WRITE closed. Master PCM would also
    // include the live T01 reference even if nothing reached the tape.
    expect((await dspBytes(session, tape + 6 * 4, 4)).readFloatLE(), 'fully wet MIX').toBe(1);
    await rt.ui.tap('PLAY', {
      until: {state: wetPeak, done: peak => peak > 0.001, what: 'the step-3 T01 throw replays inside LEN', withinMs: 1500},
    });
    await expectMotion('both recorded tape pointers move with WRITE closed');
    await rt.ui.turn('ENC C', 4, {until: waveIs(armed, 'C arms a manual throw on the recorded tape')});
    await session.client.inputButton(session.key('TRIG 13'), true);
    try {
      await rt.ui.wait({ state: inputOpen, done: Boolean, what: 'the held RELAY trig admits audio', withinMs: 1500 });
    } finally {
      await session.client.inputButton(session.key('TRIG 13'), false);
    }
    await rt.ui.wait({ state: inputOpen, done: open => !open, what: 'trig release closes the input', withinMs: 1500 });
    expect((await status())[2]! & 15, 'the writer stays open for feedback').toBe(2);
    // Only count the two-step tape inside LEN. Exclude the centre line,
    // boundary flags and both moving pointers from the OLED measurement.
    const waveInk = async () => (await screenRows()).slice(28, 51)
      .map((row, y) => y === 11 ? '' : row.slice(26, 72)).join('').split('1').length - 1;
    await rt.ui.wait({ state: waveInk, done: pixels => pixels > 0,
      what: 'WAVE displays the captured T01 audio', withinMs: 1500 });
    const feedback = async () => (await dspBytes(session, tape + 5 * 4, 4)).readFloatLE();
    for (let n = 0; n < 12; ++n) {
      const before = await feedback();
      if (!before) break;
      await rt.ui.turn('ENC D', -24, { until: {
        state: feedback, done: value => value < before, what: 'lower FDBK on WAVE', withinMs: 500,
      } });
    }
    expect(await feedback()).toBe(0);
    await rt.ui.wait({ state: waveInk, done: pixels => pixels === 0,
      what: 'zero feedback erases the waveform while the writer stays open', withinMs: 1500 });
    expect((await status())[2]! & 15).toBe(2);
    await rt.ui.turn('ENC C', -4, {
      until: {state: status, done: s => (s[2]! & 31) === 0, what: 'C closes WRITE during playback', withinMs: 1000},
    });
    expect((await status())[2]! & 15, 'WRITE keeps the throw').toBe(0);

    await tap('STOP');
    await setThrow(true);
    await rt.ui.tap('PUSH E', {until: waveIs(armed, 'E toggles the disabled arm back on')});
    try {
      await rt.ui.tap('PLAY', {
        until: { state: inputOpen, done: Boolean, what: 'the sequencer trig admits audio', withinMs: 1500 },
      });
      await rt.ui.wait({
        state: inputOpen, done: open => !open, what: 'the sequencer note gate expires', withinMs: 1500,
      });
    } finally {
      await tap('STOP');
    }
    expect((await status())[2]! & 15, 'STOP keeps the sequenced throw and closes the writer').toBe(0);
    await rt.ui.tap('PLAY', {
      until: {state: inputOpen, done: Boolean, what: 'step 3 records again after STOP without rearming', withinMs: 1500},
    });
    await tap('STOP');
    await rt.ui.tap('PUSH E', {until: waveIs(stopped, 'E toggles the preserved arm off')});
  }, 180000);
  test('records on WAVE, follows stock transport, shortens the tape and clears it from SETUP',async()=>{
    const {plan,artifacts,session,rt,tap,fourStepMaster,tape,wetPeak,blockPeak,changeTrack,input,selectSource}=await selectRelay();
    const status=()=>dspWords(session,planSymbol(plan,'_relay_status'),14);
    const trackRow=planSymbol(plan,'_rtm_tracks')+12*64;
    const motor=async()=>(await dspWords(session,trackRow+3*4,1))[0]!;
    const transport=(key: 'PLAY'|'STOP', what: string)=>rt.ui.tap(key,{
      until:{state:motor,done:playing=>playing===(key==='PLAY'?1:0),what,withinMs:1500},
    });
    await tap('AMP');
    await tap('SRC');
    // RELAY's ColdFire state is services/relay.dks's: its names resolve through the file's load address
    const relaySymbol=await loadedServiceSymbols(session,plan,['relay']);
    const fileState=()=>word(session,relaySymbol('relay_files'));
    const initialFileState=await fileState();
    await tap('PUSH C');
    const empty=await status();
    expect(empty[5],'C leaves blank tape empty').toBe(0);
    expect(empty[7]! & 1,'C cannot start a voice').toBe(0);
    expect(empty[13]! & 255,'C does not raise a recorder error').toBe(0);
    expect(await fileState(),'C does not start saving').toBe(initialFileState);
    await selectSource();
    // A four-step master on the disposable emulator pattern exercises the same
    // recording boundary as a long master while keeping the sample transfer short.
    await fourStepMaster();
    const tapeWord=(offset:number)=>async()=>(await dspWords(session,tape+offset*4,1))[0]!;
    const lenWord=tapeWord(31);
    const turnUntil=(enc:string,delta:number,state:()=>Promise<number>,want:number,what:string)=>
      rt.ui.turn(enc,delta,{until:{state,done:(v)=>v===want,withinMs:500,what}});
    const lenTurn=(delta:number,want:number,what:string)=>turnUntil('ENC G',delta,lenWord,want,what);
    await lenTurn(-4,32768,'LEN sets the two-step RESET recording before WRITE');
    await turnUntil('ENC E',2,tapeWord(102),16384,'WRITE can be cued on blank tape');
    await turnUntil('ENC F',2,tapeWord(103),32768,'PLAY can be cued within LEN on blank tape');
    expect((await status())[5], 'setting the heads leaves the tape empty').toBe(0);
    await turnUntil('ENC E',2,tapeWord(102),0,'the blank RESET writer wraps at LEN');
    await rt.ui.tap('PUSH F',{until:{
      state:tapeWord(103),done:v=>v===0,withinMs:500,what:'HOME returns the blank tape playback cue to zero'
    }});
    const { device, firmware } = session.options;
    const muteAddress = await word(session, portAnchorAddress(device, firmware, 'cf.track_sequence.site.audio_mute_lit'));
    const toggleMute = (track: number, muted: boolean) => rt.ui.tap('TRIG ' + track, { held: 'FUNC', until: {
      state: async () => !!((await word(session, muteAddress)) & (1 << (track - 1))), done: value => value === muted,
      what: 'FUNC + TRIG ' + track + (muted ? ' mutes' : ' unmutes') + ' the track', withinMs: 1000,
    } });
    await toggleMute(1, true);
    await rt.ui.tap('PUSH E',{until:{
      state:status,done:v=>(v[2]!&31)===17,withinMs:500,what:'WRITE waits for the stock transport'
    }});
    expect((await status())[5], 'an armed write leaves the tape empty until the transport moves').toBe(0);
    await rt.ui.tap('PLAY',{until:{
      state:status,done:v=>(v[2]!&31)===1,withinMs:1500,what:'stock PLAY starts the cued first pass'
    }});
    const capture = await status();
    const position = planSymbol(plan, '_pattern_position_info');
    const clock = () => dspWords(session, position, 9);
    const start = await clock();
    expect(start[7], 'RESET starts on master step 1').toBe(0);
    expect(await lenWord(), 'capture retains the selected LEN').toBe(32768);
    await lenTurn(2,49152,'LEN can grow during capture');
    await lenTurn(-2,32768,'LEN can shrink during capture');
    expect((await status())[2]! & 15,'LEN leaves the first pass open').toBe(1);
    expect(await lenWord(), 'LEN restores the two-step recording region during capture').toBe(32768);
    const writer=await dspWords(session,planSymbol(plan,'_rtm_tracks')+12*64,16);
    expect(writer[14],'recorder source is track 1').toBe(3);
    // Keep T01 muted through two complete LEN wraps. The first real hit
    // must reach tape without another WRITE gesture or transport restart.
    await pollUntil(rt.clock, clock, now => ((now[3]! - start[3]!) >>> 0) >= 4, {
      intervalMs: 15, withinMs: 1500, message: 'two silent RESET laps on the stock sequencer',
    });
    expect((await status())[2]! & 31, 'RESET stays in REC past the first LEN').toBe(1);
    expect(await wetPeak(), 'the muted input left the tape silent').toBeLessThan(0.0001);
    await toggleMute(1, false);
    await session.client.call('pcm.tap',{action:'start'});
    await tap('TRIG 1',100);
    const source=await session.client.call<{peak:number}>('pcm.tap',{action:'report'});
    expect(source.peak,'T01 reference sounds during recording').toBeGreaterThan(0.001);
    await changeTrack(13);
    expect((await status())[2]! & 31, 'unmuting the source leaves REC active').toBe(1);
    await rt.ui.turn('ENC C',-2,{until:{
      state:status,done:s=>(s[2]!&31)===0,what:'C closes continuous RESET without stopping playback',withinMs:1000,
    }});
    const recorded=await status();
    expect(recorded[2]! & 31,'the completed RESET take stays closed').toBe(0);
    expect(recorded[4]! & 255).toBe(12);
    expect(recorded[11]! >>> 8).toBe(4);
    expect(recorded[5], 'LEN preserves the full backing tape').toBe(capture[5]);
    expect(recorded[5],JSON.stringify(recorded)).toBeGreaterThan(0);
    expect(recorded[6], 'playback comes up with the selected length').toBeLessThan(Math.floor(recorded[5]!/2));
    expect((await dspBytes(session,tape+6*4,4)).readFloatLE(), 'RESET plays only the wet tape').toBe(1);
    await pollUntil(rt.clock, wetPeak, peak => peak > 0.001, {
      intervalMs: 10, withinMs: Math.ceil(recorded[5]! / 96) + 100,
      message: 'the T01 hit replays inside LEN before expanding the tape',
    });
    await rt.ui.turn('ENC G',4,{until:{ms:120,why:REDRAW}});
    expect((await dspWords(session,tape+31*4,1))[0], 'the rest of the recorded take is still available').toBe(0);
    for(let i=0;i<24 && await fileState()!==5;++i) await rt.ui.wait({ms:150,why:REDRAW});
    if (await fileState()!==5) await shot(session,artifacts,'waveform-pending');
    expect(await fileState(),'recorded waveform finished: '+JSON.stringify(await status())).toBe(5);
    const peakBase=relaySymbol('relay_files')+(7+67)*4;
    const pairs=await Promise.all(Array.from({length:60},(_,i)=>word(session,peakBase+4*i)));
    const audible=(envelope:number)=>envelope!==0x8080 && envelope!==0x00ff;
    expect(pairs.some(x=>audible(x>>>16) || audible(x&0xffff)),
      'waveform contains the recorded reference, status '+JSON.stringify(recorded)).toBe(true);
    const roundTrip=async()=>{await changeTrack(1);await changeTrack(13);};
    await transport('STOP','stock STOP parks the recorded tape');
    await tap('PUSH C');
    expect(await motor(),'pressing C on WAVE cannot restart the tape').toBe(0);
    const parked=(await status())[6];
    await roundTrip();
    expect((await status())[6],'track selection preserves a stopped head').toBe(parked);
    expect((await status())[7]! & 1).toBe(0);
    expect(await fileState(),'completed waveform available immediately').toBe(5);
    const stoppedPixels=async()=>{
      const frame=await session.client.framebufferGet({data:true});
      const bytes=Buffer.from(frame.data_b64!, 'base64');
      // Compare the WAVE body; the stock track meter/header may keep animating.
      return bytes.filter((_,i)=>i>=16*8 && i%8<=5);
    };
    const still=await stoppedPixels();
    for(let i=0;i<3;++i) {
      await rt.ui.wait({ms:90,why:'sample the stationary waveform and status row'});
      expect(await stoppedPixels()).toEqual(still);
    }
    const readerOffset=(s:number[])=>(s[2]! >>> 16) | ((s[4]! & 0xff00) << 8);
    const readFrame=(s:number[])=> (s[6]! + readerOffset(s)) % s[5]!;
    const turn=(enc:string,n:number)=>rt.ui.turn(enc,n,{until:{ms:120,why:REDRAW}});
    const screenRows = async () => {
      const frame = await session.client.framebufferGet({ data: true });
      return frameRows(Buffer.from(frame.data_b64!, 'base64'), 0).match(/.{128}/g)!;
    };
    const captionCells = (rows: string[]) => [33, 59, 85, 111].map(x =>
      rows.slice(58).map(row => row.slice(x - 12, x + 13)).join(''));
    const captions = async () => captionCells(await screenRows());
    const labels = await captions();
    expect(labels.every(cell => cell.includes('1')), 'WAVE labels all four bottom-row controls').toBe(true);
    const labelsVisible = (cells: string[]) => cells.every((value, i) => value === labels[i]);
    const withValuesShown = async (inspect: () => Promise<void>) => {
      await session.client.inputButton(session.key('SRC'), true);
      try {
        await rt.ui.wait({
          state: captions, done: (cells: string[]) => cells.every((value, i) => value !== labels[i]),
          what: 'holding SRC displays all four bottom-row values', withinMs: 2000,
        });
        await inspect();
      } finally {
        await session.client.inputButton(session.key('SRC'), false);
      }
      await rt.ui.wait({
        state: captions, done: labelsVisible, what: 'releasing SRC restores the WAVE captions', withinMs: 6500,
      });
    };
    const focusedValue = async (cell: number, name: string) => {
      const shown = await pollUntil(rt.clock, captions, values =>
        values[cell] !== labels[cell] && values[cell]!.includes('1'), {
        withinMs: 1000, intervalMs: 50, message: `${name} displays its value in its own caption`,
      });
      await shot(session, artifacts, `wave-value-${name.toLowerCase()}`);
      return shown[cell]!;
    };
    const expectHeads = async (s: number[], what: string) => {
      // Read the pointer bases above and below the waveform. Their dark edges
      // distinguish a head from a peak or an endpoint at the same position.
      const column = (frame: number) => 26 + Math.floor(frame * 95 / s[5]!);
      const write = column(s[6]!);
      const read = column(readFrame(s));
      await rt.ui.wait({
        state: screenRows,
        done: rows => rows[24]?.slice(write - 3, write + 4) === '0111110' &&
                      rows[55]?.slice(read - 3, read + 4) === '0111110',
        what, withinMs: 1000,
      });
    };
    await expectHeads(await status(), 'both head markers remain visible after pausing and switching tracks');
    await turn('ENC F',2);
    const moved=await status();
    expect(moved[6]).toBe(parked);
    expect(readFrame(moved)).not.toBe(parked);
    await expectHeads(moved, 'turning F moves only the lower pointer');
    const playValue = await focusedValue(1, 'home');
    await turn('ENC E',2);
    const written=await status();
    expect(written[6]).not.toBe(parked);
    expect(readFrame(written)).toBe(readFrame(moved));
    await expectHeads(written, 'turning E moves only the upper pointer');
    const writeValue = await focusedValue(0, 'write');
    // Compare the focused and held-SRC readouts at the same tape length.
    await lenTurn(-2,49152,'LEN shortens the four-step loop by one step');
    const lengthValue = await focusedValue(2, 'len');
    await turn('ENC H',-2);
    const mixValue = await focusedValue(3, 'mix');
    const allValues = [writeValue, playValue, lengthValue, mixValue];
    await rt.ui.wait({
      state: captions, done: labelsVisible,
      what: 'the stock focus timeout restores WRITE, HOME, LEN and MIX', withinMs: 6500,
    });
    await shot(session, artifacts, 'wave-paused');
    await withValuesShown(async () => {
      expect(await captions(), 'all four focused captions match their stock held-SRC values').toEqual(allValues);
      await shot(session, artifacts, 'wave-values');
    });
    await lenTurn(2,0,'LEN restores the full loop');
    await turn('ENC H',2);
    const beforeHome = await status();
    if (readFrame(beforeHome) === 0) await turn('ENC F',2);
    await rt.ui.tap('PUSH F',{
      until:{state:status,done:s=>readFrame(s)===0,what:'one F press homes the paused reader',withinMs:180},
    });
    const homed = await status();
    expect(homed[6], 'HOME leaves the paused writer in place').toBe(beforeHome[6]);
    expect(homed[7]! & 1, 'HOME keeps the tape paused').toBe(0);
    expect(readerOffset(homed), 'the two cues are distinct').toBeGreaterThan(0);
    await session.client.call('pcm.tap',{action:'start'});
    await transport('PLAY','stock PLAY opens the homed tape without a RELAY trig');
    expect(readerOffset(await status()), 'PLAY starts from E and F').toBe(readerOffset(homed));
    await rt.ui.wait({ms:Math.ceil(recorded[5]!/48)+100,why:'listen to a complete tape lap'});
    expect((await status())[2]! & 31,'C off keeps the RESET take in playback').toBe(0);
    const audio=await session.client.call<{peak:number;non_finite:number}>('pcm.tap',{action:'report'});
    expect(audio.non_finite).toBe(0);
    expect(audio.peak,'the recorded reference plays with the source note released').toBeGreaterThan(0.001);
    expect(await motor(),'transport opens a native track voice without a RELAY trig').toBe(1);

    // Home well away from zero, so a natural wrap cannot pass as a seek.
    const frames = recorded[5]!;
    await rt.ui.wait({
      state:status,done:s=>readFrame(s)>=frames/3 && readFrame(s)<2*frames/3,
      what:'reader reaches the middle of the playing tape',withinMs:Math.ceil(frames/48)+200,
    });
    const previousOffset=readerOffset(await status());
    await rt.ui.tap('PUSH F',{
      until:{
        state:status,done:s=>(s[7]! & 1)===1 && readerOffset(s)!==previousOffset && readFrame(s)<frames/4,
        what:'one F press returns the running reader to the start and keeps the motor running',withinMs:180,
      },
    });

    const movingHeads = async () => {
      const phase = (await status())[6]!;
      const rows = await screenRows();
      return {
        phase,
        waveform: rows.slice(24, 56).map(row => row.slice(23, 124)).join(''),
        offsets: captionCells(rows).slice(0, 2),
      };
    };
    await withValuesShown(async () => {
      const before = await movingHeads();
      const afterMotion = await pollUntil(rt.clock, movingHeads, next => {
        const distance = Math.abs(next.phase - before.phase);
        return Math.min(distance, frames - distance) >= frames / 4 && next.waveform !== before.waveform;
      }, {
        intervalMs: 50,
        withinMs: Math.ceil(frames / 48) + 500,
        message: 'the WAVE playhead moves at least a quarter lap',
      });
      expect(afterMotion.offsets, 'the WRITE and HOME numeric offsets stay fixed while tape moves').toEqual(before.offsets);
    });

    const lapPeak=async()=>{
      await session.client.call('pcm.tap',{action:'start'});
      await rt.ui.wait({ms:Math.ceil(recorded[5]!/48)+40,why:'measure a complete tape lap'});
      return (await session.client.call<{peak:number}>('pcm.tap',{action:'report'})).peak;
    };
    const prior=await lapPeak();
    await roundTrip();
    const after=await lapPeak();
    expect(prior).toBeGreaterThan(0.001);
    expect(after,'playback level after track selection').toBeCloseTo(prior,2);
    expect(after).toBeGreaterThan(prior*0.95);

    // Monitor the stock T13 output bus. The master can include other tracks,
    // and the tape's internal wet block can keep running while muted.
    const bus = portAnchorAddress(device, firmware, 'dsp.fx.value.send.track_bus') + 12 * 0x100;
    const lapMs = Math.ceil(frames / 48);
    const waitForOutput = (message: string) => pollUntil(rt.clock, () => blockPeak(bus), peak => peak > 0.001, {
      intervalMs: 20, withinMs: lapMs + 200, message,
    });
    const playingPeak = await waitForOutput('T13 plays the captured note without trigs');
    await toggleMute(13, true);
    await rt.ui.wait({ state: () => blockPeak(bus), done: peak => peak < playingPeak * 0.01,
      what: 'the output ramp and stock filter settle', withinMs: 500 });
    const muteStart = await rt.clock.now();
    const positions = new Set<number>();
    let mutedPeak = 0;
    await pollUntil(rt.clock, async () => {
      mutedPeak = Math.max(mutedPeak, await blockPeak(bus));
      positions.add(readFrame(await status()));
      return (await rt.clock.now()) - muteStart;
    }, elapsed => elapsed >= lapMs, { intervalMs: 20, withinMs: lapMs + 200, message: 'sample T13 through a muted lap' });
    expect(mutedPeak, 'muting T13 silences the loop across the whole lap').toBeLessThan(playingPeak * 0.01);
    expect(positions.size, 'the muted tape keeps moving').toBeGreaterThan(1);
    await toggleMute(13, false);
    await waitForOutput('unmuting T13 restores the loop without a new trig');
    await tap('PUSH E');
    expect((await status())[2]! & 15).toBe(2);
    // The earlier live F press moved the reader to frame zero mid-lap, so
    // the running separation differs from the one at the saved start.
    expect(readerOffset(await status())).not.toBe(readerOffset(homed));
    await rt.ui.tap('TRIG 13', {until: {
      state: status, done: s => readerOffset(s) === readerOffset(homed) && (s[2]! & 31) === 2,
      what: 'RESET restores the two cues during the T13 overdub', withinMs: 500,
    }});
    await roundTrip();
    expect((await status())[2]! & 15,'punch survives track selection').toBe(2);
    await changeTrack(1);
    await transport('STOP','stock STOP parks the tape while another track is selected');
    expect((await status())[6], 'offscreen STOP parks WRITE at E').toBe(homed[6]);
    expect(readFrame(await status()), 'offscreen STOP parks PLAY at F').toBe(0);
    expect((await status())[2]! & 31,'STOP releases the active RESET writer').toBe(0);
    await transport('PLAY','stock PLAY starts the populated track without selecting or trigging it');
    await rt.ui.wait({state:status,done:s=>(s[2]!&31)===2 && ((s[2]!>>>8)&255)===12,
      what:'the manually armed RESET punch resumes on T13 without another press',withinMs:1500});
    await changeTrack(13);
    await tap('PUSH E');
    expect((await status())[2]! & 15,'E finishes the resumed RESET punch').toBe(0);
    await tap('PUSH C');
    expect(await motor(),'C on WAVE cannot stop a running transport').toBe(1);
    await transport('STOP','park the heads for an exact length edit');

    // Compare actual DSP positions while parked so that motion after the edit cannot mask a reset.
    const half=Math.floor(recorded[5]!/2);
    const home=()=>rt.ui.tap('PUSH F',{until:{
      state:status,done:s=>readFrame(s)===0,what:'place the reader at the start of the full take'
    }});
    await home();
    for(let i=0;i<4 && (await status())[6]!<half;++i) await turn('ENC E',2);
    expect((await status())[6],'writer starts outside the new region').toBeGreaterThanOrEqual(half);
    await lenTurn(-4,32768,'length on WAVE trims a four-step take to two');
    const trimRead=(s:number[])=>(s[6]!+readerOffset(s))%half;
    await rt.ui.wait({state:status,done:s=>s[6]===0 && trimRead(s)===0,
      what:'shortening resets the out-of-range writer and leaves the reader at home',withinMs:1000});
    expect((await status())[5], 'length does not change the original take').toBe(recorded[5]);
    await lenTurn(4,0,'restore the full loop to position the other head');
    await home();
    await turn('ENC E',2);
    const keptWriter=(await status())[6]!;
    expect(keptWriter).toBeGreaterThan(0);
    expect(keptWriter).toBeLessThan(half);
    for(let i=0;i<4 && readFrame(await status())<half;++i) await turn('ENC F',-2);
    expect(readFrame(await status()),'reader starts outside the new region').toBeGreaterThanOrEqual(half);
    await lenTurn(-4,32768,'trim the loop with only the reader outside');
    await rt.ui.wait({state:status,done:s=>s[6]===keptWriter && trimRead(s)===0,
      what:'shortening resets only the reader, preserving the writer exactly',withinMs:1000});
    const beforeDetailSeek=(await status())[6];
    await turn('ENC E',2);
    expect((await status())[6], 'WRITE still moves the paused head on the waveform page').not.toBe(beforeDetailSeek);
    await transport('PLAY','the transport runs the shortened loop');
    for(let i=0;i<3;++i) {
      await rt.ui.wait({ms:110,why:'check the active length while the tape plays'});
      expect((await status())[6]).toBeLessThan(Math.floor(recorded[5]!/2));
    }
    await transport('STOP','the transport stops the shortened loop');
    // A native encoder event is limited to 31 detents and input moves one slot per two.
    for(let i=0;i<3 && await input()!==19;++i) await turn('ENC A',16);
    expect(await input(), 'MAIN is selectable on the waveform page').toBe(19);
    await shot(session,artifacts,'wave');
    await tap('SRC');
    await tap('PUSH C');
    expect(await motor(),'C on SETUP cannot start the tape').toBe(0);
    await transport('PLAY','stock PLAY starts the tape on SETUP');
    await tap('PUSH C');
    expect(await motor(),'C on SETUP cannot stop the tape').toBe(1);
    await transport('STOP','stock STOP parks the tape on SETUP');
    await rt.ui.wait({
      state: screenRows, done: (rows: string[]) => rows.slice(35, 40).every(row => !row.slice(57, 82).includes('1')),
      what: 'the second page keeps the space between the knob rows clear', withinMs: 1000,
    });
    await shot(session,artifacts,'setup');
    await tap('SRC');
    await lenTurn(4,0,'cycling from SETUP back to WAVE restores access to LEN');
    expect(await lenWord(), 'length on WAVE restores the full take').toBe(0);
    const revision=(await status())[9];
    await tap('PUSH G');
    expect((await status())[9],'pressing LEN on WAVE preserves the take').toBe(revision);

    await tap('SRC');
    const clearMessage=async()=>(await screenRows()).slice(35,40).some(row=>row.slice(57,82).includes('1'));
    const askToClear=()=>rt.ui.tap('PUSH G',{until:{
      state:clearMessage,done:visible=>visible,what:'SETUP G asks for confirmation before clearing'
    }});
    await askToClear();
    await rt.ui.tap('NO',{until:{state:clearMessage,done:visible=>!visible,what:'NO dismisses Clear'}});
    expect((await status())[5],'cancelling Clear preserves the entire recording').toBe(recorded[5]);
    expect((await status())[9],'cancelling preserves the tape revision').toBe(revision);
    await askToClear();
    await rt.ui.tap('YES',{until:{state:status,
      done:s=>s[5]===0 && (s[8]! & (1<<(16+12)))===0 && s[9]!==revision,
      what:'YES clears the selected track and releases its tape',withinMs:1500}});
    expect(await motor(),'clearing leaves a blank, stopped tape').toBe(0);
  },240000);

  async function projectSave({ session, rt }: Awaited<ReturnType<typeof selectRelay>>) {
    const { device, firmware } = session.options;
    const saveReturn = portAnchorAddress(device, firmware, 'cf.project.site.save_exit') + 8;
    const completedSaves = async (slot = 0x80) => {
      const { probes } = await session.client.call<{
        probes: {label: string; hits: {stack: (string | null)[]}[]}[]
      }>('pc.probe.report');
      const hits = probes.find(p => p.label === 'save-return')?.hits ?? [];
      return hits.filter(hit => hit.stack[2] != null && Number(hit.stack[2]) === slot).length;
    };
    const slot = portAnchorAddress(device, firmware, 'cf.project.value.slot_byte');
    const read = emulatorRead(session);
    const startSave = async () => {
      // An unassigned project needs a slot and a name. Subsequent saves
      // go straight to confirmation, with no extra YES on the main screen.
      const named = (await read(slot, 1))[0]! < 0x80;
      const previous = await completedSaves();
      await rt.ui.tap('SETTINGS', {held: 'FUNC', until: {view: named ? 'confirm' : 'project_list'}});
      if (!named) await rt.ui.tap('YES', {until: {view: 'name_editor'}});
      await withSaveStall(session, () => rt.ui.tap('YES', {until: {
        state: () => completedSaves(), done: count => count > previous,
        what: 'the project save returns from writing Temp', withinMs: 15_000,
      }}));
    };
    const mainView = (await rt.ui.stack())[0]!.view;
    const saveDialogClosed = () => rt.ui.wait({
      state: async () => (await rt.ui.stack())[0]?.view, done: top => top === mainView,
      withinMs: 10_000, what: 'the stock project save returns to the track',
    });
    await session.client.call('pc.probe.set', {
      keep: 16, probes: [{pc: saveReturn, label: 'save-return', stack: 3}],
    });
    const finish = () => session.client.call('pc.probe.set', {probes: []});
    return { startSave, completedSaves, saveDialogClosed, finish };
  }

  test('restores controls after STOP and restart without saving audio or changing project 001', async () => {
    const relay = await selectRelay();
    const {plan, artifacts, session, rt, tap, want, fourStepMaster, tape, changeTrack, input, selectSource} = relay;
    const savedProjects = async (tag: string) => {
      const overlay = path.join(artifacts, `relay-${tag}.overlay.bin`);
      await session.client.call('card.overlay', {path: overlay});
      return slotSectors(overlay);
    };

    // The sole project save assigns RELAY, with no tape or custom settings.
    // Prove 001 was actually written, independently of the Temp mirror.
    const save = await projectSave(relay);
    try {
      await save.startSave();
      await save.saveDialogClosed();
      expect(await save.completedSaves(0), 'the baseline also saved slot 001').toBeGreaterThan(0);
    } finally {
      await save.finish();
    }
    const before = await savedProjects('baseline');
    expect(soundRecords(before, typeAt('dt2')).some(([, type]) => type === want),
      'a named project contains the original RELAY Sound').toBe(true);

    const tapeWord = (offset: number) => async () => (await dspWords(session, tape + offset * 4, 1))[0]!;
    const gain = async () => (await dspBytes(session, tape + 4 * 4, 4)).readFloatLE();
    const rate = tapeWord(1), length = tapeWord(31), writer = tapeWord(102), reader = tapeWord(103);
    const controls = async () => ({
      input: await input(), gain: await gain(), rate: await rate(), length: await length(),
      writer: await writer(), reader: await reader(),
    });
    await tap('AMP');
    await tap('SRC');
    await fourStepMaster();
    await selectSource();
    await rt.ui.turn('ENC B', 12, {until: {
      state: rate, done: v => v > 65536, what: 'raise the playback rate above unity', withinMs: 1000,
    }});
    await rt.ui.turn('ENC G', -4, {until: {
      state: length, done: v => v === 32768, what: 'LEN selects two of four steps', withinMs: 1000,
    }});
    await rt.ui.turn('ENC E', 2, {until: {
      state: writer, done: v => v === 16384, what: 'move WRITE on blank tape', withinMs: 1000,
    }});
    await rt.ui.turn('ENC F', 2, {until: {
      state: reader, done: v => v === 32768, what: 'move PLAY on blank tape', withinMs: 1000,
    }});
    await tap('SRC');
    await rt.ui.turn('ENC A', 12, {until: {
      state: gain, done: v => Math.abs(v - 10 ** (6 / 20)) < 0.002, what: 'raise input gain to +6 dB', withinMs: 1000,
    }});
    const edited = await controls();

    await tap('SRC');
    const report = () => dspWords(session, planSymbol(plan, '_relay_status'), 14);
    await rt.ui.tap('PUSH E', {until: {
      state: report, done: s => (s[2]! & 31) === 17, what: 'arm RESET', withinMs: 1000,
    }});
    await rt.ui.tap('PLAY', {until: {
      state: report, done: s => (s[2]! & 31) === 1, what: 'capture the new take', withinMs: 1500,
    }});
    await tap('TRIG 1', 100);
    await changeTrack(13);
    await rt.ui.tap('STOP', {until: {
      state: report, done: s => !(s[2]! & 15) && !!(s[8]! & s[10]! & (1 << 28)),
      what: 'T13 holds an unsaved take', withinMs: 2500,
    }});

    // Verify T13's latest controls are durable before restart, which would
    // otherwise flush pending settings itself. The working copy is 16 scoped
    // legacy Sound payloads. It must never contain a take reference.
    await session.client.call('run.mode', {mode: 'free'});
    await pollUntil(rt.clock, async () => {
      const rec = await settingsRecord(rt.dk);
      const work = settingsValue(rec.raw, 'relay/work/v1');
      if (!work || work.length !== 4 + 16 * 44) return null;
      const buf = Buffer.from(work);
      const entry = 4 + 12 * 44;
      const t13 = buf.subarray(entry + 4, entry + 44);
      return {
        flags: rec.flags, copy: rec.copy, header: buf.readUInt32BE(0), scope: buf.readUInt32BE(entry),
        take: t13.readUInt16BE(5), input: t13[9],
        length: t13.readUInt16BE(20), gain: t13[26], writer: t13.readUInt16BE(27), reader: t13.readUInt16BE(29),
      };
    }, rec => !!rec && !(rec.flags & 1) && rec.copy < 2 && rec.header === 0x52570110 && !!rec.scope &&
      rec.take === 0 && rec.input === edited.input &&
      rec.length === edited.length && !!rec.gain && rec.writer === edited.writer && rec.reader === edited.reader, {
      withinMs: 12_000, intervalMs: 300, retry: true, message: 'RELAY stores the edited T13 controls on the card',
    });
    const after = await savedProjects('edited');
    expect(diffSlot(before, after, 'dt2')).toMatchObject({equal: true});

    // A normal restart neither serializes the edited project nor writes the
    // firmware boot region. The seeded card can boot its original kit. In
    // that case load the saved, unedited assignment from slot 001.
    const epoch = Number((await session.status()).epoch);
    await rt.dk.restart();
    await rt.dk.waitForBoot();
    await inspectFxBoot(rt, plan, [id], artifacts, 'relay-recovery-boot', [0], {afterEpoch: epoch});
    const machine = async () => ((await word(session, ctx.profile.track_type_word + 12 * 0x450)) >>> 8) & 255;
    if (await machine() !== want) await loadPanelProject(rt);
    expect(await machine(), 'the saved kit assigns RELAY to T13').toBe(want);
    await changeTrack(13);
    await tap('AMP');
    await tap('SRC');
    await pollUntil(rt.clock, controls, c =>
      c.input === edited.input && c.rate === edited.rate && c.gain === edited.gain && c.length === edited.length &&
      c.writer === edited.writer && c.reader === edited.reader,
      {withinMs: 6000, message: 'WAVE and SETUP edits return on T13 without saving the project again'});
    expect((await report())[8]! & (1 << 28), 'the new T13 take stayed in RAM').toBe(0);
    expect(diffSlot(before, await savedProjects('restarted'), 'dt2')).toMatchObject({equal: true});
  }, 360_000);

  test('saves a recorded tape and recalls it through the stock project Temp pattern',async()=>{
    const relay = await selectRelay();
    const {plan,session,rt,tap,fourStepMaster,changeTrack,selectSource}=relay;
    const status=()=>dspWords(session,planSymbol(plan,'_relay_status'),14);
    const trackRow=planSymbol(plan,'_rtm_tracks')+12*64;
    const motor=async()=>(await dspWords(session,trackRow+3*4,1))[0]!;
    const transport=(key: 'PLAY'|'STOP', what: string)=>rt.ui.tap(key,{
      until:{state:motor,done:playing=>playing===(key==='PLAY'?1:0),what,withinMs:1500},
    });
    await tap('AMP');
    await tap('SRC');
    await selectSource();
    // Set the fixture's master length to four steps, as in the WAVE case.
    await fourStepMaster();
    await rt.ui.tap('PUSH E',{until:{
      state:status,done:s=>(s[2]!&31)===17,withinMs:500,what:'arm track 13 before playback',
    }});
    await rt.ui.tap('PLAY',{until:{
      state:status,done:s=>(s[2]!&31)===1,withinMs:1500,what:'transport starts RELAY capture',
    }});
    await tap('TRIG 1',100);
    await changeTrack(13);
    await transport('STOP','stop and keep the new RESET recording before saving');
    const recorded=await pollUntil(rt.clock,status,
      s=>(s[2]!&15)===0 && (s[4]!&255)===12 && s[5]!>0 && (s[11]!>>>8)===4,
      {withinMs:2500,message:'RELAY has a four-step tape to save'});
    const relaySymbol=await loadedServiceSymbols(session,plan,['relay']);
    const fileState=()=>word(session,relaySymbol('relay_files'));
    await pollUntil(rt.clock,fileState,s=>s===5,
      {withinMs:2500,message:'RELAY completed its overview of the new recording'});
    console.info('RELAY project save: recorded tape', recorded[5]);

    // Project Save uses the same stock Sound serializer as preset Save. The first
    // Save starts the tape file job, and the second stores the completed reference.
    const savedReference=()=>word(session,planSymbol(plan,'ip_sa_info')+3*4);
    const dirty=async()=>Boolean((await status())[10]! & (1<<(16+12)));
    expect(await dirty(),'the captured take has not been saved yet').toBe(true);
    const {startSave,completedSaves,saveDialogClosed,finish}=await projectSave(relay);
    try {
      await startSave();
      await pollUntil(rt.clock,
        async () => ({state:await fileState(), dirty:await dirty(), temp:await completedSaves()}),
        s => s.state === 2 && !s.dirty && s.temp > 0,
        {withinMs:15_000, message:'the native save creates the tape file and closes Temp'});
      console.info('RELAY project save: tape file complete');
      await saveDialogClosed();
      const before=await savedReference();
      const previousSaves=await completedSaves();
      await startSave();
      await pollUntil(rt.clock,
        async () => ({references:await savedReference(), temp:await completedSaves()}),
        s => s.references > before && s.temp > previousSaves,
        {withinMs:10_000, message:'the repeated save serializes the tape reference to Temp'});
      console.info('RELAY project save: stock tape reference saved');
      await saveDialogClosed();
    } finally {
      await finish();
    }
    await tap('AMP');
    await tap('SRC');
    await tap('SRC');
    const revision=(await status())[9];
    // The DSP clear and the ColdFire Sound reassociation run at different times.
    const binding=relaySymbol('binding')+12*148; // sizeof(struct TapeBinding)
    const activeTake=()=>word(session,binding+16);
    expect(await activeTake(),'the active Sound references the saved take').toBeGreaterThan(0);
    const clearMessage=async()=>{
      const frame=await session.client.framebufferGet({data:true});
      const rows=frameRows(Buffer.from(frame.data_b64!, 'base64'),0).match(/.{128}/g)!;
      return rows.slice(35,40).some(row=>row.slice(57,82).includes('1'));
    };
    await rt.ui.tap('PUSH G',{until:{
      state:clearMessage,done:visible=>visible,what:'SETUP G opens the tape clear dialog',
    }});
    await rt.ui.tap('YES',{until:{
      state:status,done:s=>s[5]===0 && s[9]!==revision,withinMs:1500,
      what:'remove the RAM copy so the reload has to read the file',
    }});
    await rt.ui.wait({state:activeTake,done:take=>take===0,withinMs:1500,
      what:'the cleared Sound no longer owns the saved take'});
    console.info('RELAY project save: RAM copy cleared');
    const clearedRevision=(await status())[9];
    const loadedReference=()=>word(session,planSymbol(plan,'ip_sa_info')+4*4);
    const beforeReload=await loadedReference();
    try {
      await rt.ui.tap('NO', {held: 'FUNC', until: {
        state: async () => ({row:await status(),references:await loadedReference()}),
        done: ({row,references}) => references>beforeReload && (row[4]! & 255)===12 &&
          row[5]===recorded[5] && row[9]!==clearedRevision && (row[11]!>>>8)===4 &&
          (row[10]! & (1<<(16+12)))===0,
        withinMs:15_000, what:'the native Temp reload restores the complete tape from +Drive',
      }});
    } catch (error) {
      console.info('RELAY recall state',{
        saved:await activeTake(),file:await fileState(),beforeReload,
        pending:await word(session,binding+24),
        received:await dspWords(session,planSymbol(plan,'_relay_response'),5),
      });
      throw error;
    }
    expect((await status())[11]!>>>8,'the recalled tape retains its captured step grid').toBe(4);
    expect(await motor(),'a recalled tape stays parked').toBe(0);
    await session.client.call('pcm.tap',{action:'start'});
    await transport('PLAY','the recalled tape starts with the stock transport');
    await pollUntil(rt.clock,
      ()=>session.client.call<{peak:number}>('pcm.tap',{action:'report'}),
      next=>next.peak>0.001,{
        withinMs:Math.ceil(recorded[5]!/48)+500,intervalMs:50,message:'the recalled recording plays audible audio',
      });
    await transport('STOP','the recalled tape parks again');
  },180000);
  test('routes stock feedback modulation to the tape while preserving SETUP input boost',async()=>{
    const {plan,artifacts,session,rt,tap,want}=await selectRelay();
    const turn=(enc:string,n:number)=>rt.ui.turn(enc,n,{until:{ms:130,why:REDRAW}});
    await tap('AMP');
    await tap('SRC');
    await tap('SRC');
    const tape=planSymbol(plan,'_rtm_tapes')+12*512;
    const boost=10**(6/20);
    await rt.ui.turn('ENC A',12,{
      until:{
        state:async()=>(await dspBytes(session,tape+4*4,4)).readFloatLE(),
        done:gain=>Math.abs(gain-boost)<0.002,what:'SETUP applies +6 dB before selecting an LFO target',withinMs:1500,
      },
    });
    await tap('SRC');
    // Leave headroom in both directions. A high starting feedback and a positive LFO
    // peak can pin the effective control at its 100% ceiling for the whole observation.
    const storedFeedback=async()=>(await dspBytes(session,tape+5*4,4)).readFloatLE();
    for (let step=0; step<12; ++step) {
      const percent=Math.round(100*await storedFeedback());
      if (percent===50) break;
      await turn('ENC D',Math.max(-24,Math.min(24,2*(50-percent))));
    }
    const base=(await dspWords(session,tape+5*4,1))[0]!;
    expect(await storedFeedback(),'feedback is centred before applying the LFO').toBeCloseTo(0.5,3);
    // Use the real stock destination picker and native LFO on T13. Mirror
    // 28 exercises the stock sample-slot conversion bypass as well.
    await tap('MOD');
    await turn('ENC D',1);
    for(let i=0;i<5;++i) await tap('DOWN',45);
    await shot(session,artifacts,'mod-feedback-picker');
    await tap('YES',3500);
    const sound=ctx.profile.track_type_word+12*0x450-0xa0;
    const mirror=async(i:number)=>{
      const addr=sound+0x14+2*i, value=await word(session,addr & ~3);
      return addr & 2 ? value & 65535 : value >>> 16;
    };
    expect(await mirror(4),'stock LFO destination').toBe(28<<8);
    for(let n=0;n<16 && await mirror(8)<0x5000;++n) await turn('ENC H',16);
    expect(await mirror(8),'positive stock LFO depth above the neutral midpoint').toBeGreaterThanOrEqual(0x5000);
    await tap('TRIG 13');
    const feedback=new Set<number>(), carriers=new Set<number>();
    // Completed native frame at the documented dt2-1.17 stock DSP address.
    const frame=0x2558dc;
    const type=(await dspWords(session,frame+(37+6)*4,1))[0]! & 65535;
    const state=await dspWords(session,tape+17*4,2);
    expect([type,...state],'frame owner, configured type and primed flag').toEqual([want,want,1]);
    await pollUntil(rt.clock, async () => {
      feedback.add((await dspWords(session,tape+21*4,1))[0]!);
      carriers.add((await dspWords(session,frame+(24*12+56)*4,1))[0]! & 65535);
      return { effective: [...feedback], native: [...carriers] };
    }, values => values.effective.length > 1 && values.native.length > 1, {
      withinMs: 3000, intervalMs: 80, message: 'the stock LFO varies the tape feedback within its usable range',
    });
    expect((await dspWords(session,tape+5*4,1))[0],'stored feedback stays at its knob value').toBe(base);
    const effectiveGain=(await dspBytes(session,tape+23*4,4)).readFloatLE();
    expect(effectiveGain,'the neutral gain lane keeps the tape input at +6 dB').toBeCloseTo(boost,2);
  },150000);
});
