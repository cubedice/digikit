import { expect, test } from 'vitest';
import { frameRows, pollUntil } from '@digi/test-support';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { inspectFxBoot, shot, withPreparedFxSession } from '@digi/regression/runtime/fx-session.ts';
import { dspWords } from '@digi/regression/runtime/dsp-state.ts';
import { pickSine, REDRAW } from '@digi/regression/runtime/panel-waits.ts';
import { word } from '@digi/regression/runtime/guest-access.ts';
import { planSymbol } from '@digi/regression/runtime/runtime-plan.ts';
import { loadedServiceSymbols } from '@digi/regression/runtime/loaded-service-symbols.ts';
import { sessionRt } from '@digi/regression/runtime/session-rt.ts';

describeOn('dt2','RELAY track SRC pages',()=>{
  const id='digikit/relay-machine';
  const ctx=withPreparedFxSession('dt2','RELAY track SRC controls',{
    image:{name:'relay-track', modules:['core/relay-track','core/health','core/input'],
      inventory:[id],symbols:['DKRT_BOOT','fx.rows','_relay_status'],policy:'settings'},
    usedCard:true,initial:'empty',presets:{empty:{seedProject:true,selection:['modules/m0.dkm']}}
  });
  async function selectRelay() {
    const {fixture,plan,artifacts}=ctx, runtime=fixture.runtime, session=runtime.session, rt=sessionRt(session);
    const boot=await inspectFxBoot(runtime,plan,[id],artifacts,'boot',[0],{afterEpoch:runtime.epoch-1});
    ctx.rememberEpoch(boot.epoch);
    const want=boot.modules[0]!.types[0];
    // Keep the seeded 440 Hz reference on T01 and record it on a fresh T13.
    await rt.ui.tap('TRIG 13',{held:'TRK',until:{ms:200,why:REDRAW}});
    const selected=async()=>((await word(session,ctx.profile.track_type_word+12*0x450))>>>8)&255;
    for(const down of [7,8,6]){await pickSine(runtime,down,12);if(await selected()===want)break;}
    expect(await selected()).toBe(want);
    const tap=(key:string,ms=200)=>rt.ui.tap(key,{until:{ms,why:REDRAW}});
    return {plan,artifacts,runtime,session,rt,tap,want};
  }
  test('performs fine RATE, feedback TONE and manual or sequenced input throws', async () => {
    const { plan, session, rt, tap } = await selectRelay();
    const status = () => dspWords(session, planSymbol(plan, '_relay_status'), 14);
    await tap('AMP');
    await tap('SRC');
    const tape = planSymbol(plan, '_rtm_tapes') + 12 * 512;
    const rate = async () => (await dspWords(session, tape + 4, 1))[0];
    const fineRate = Math.floor(1001 * 65536 / 1000);
    await session.client.inputButton(session.key('PUSH B'), true);
    try {
      await rt.ui.wait({ drained: true });
      await rt.ui.turn('ENC B', 2, {
        until: { state: rate, done: value => value === fineRate, what: 'held RATE moves by 0.001×' },
      });
    } finally {
      await session.client.inputButton(session.key('PUSH B'), false);
    }

    // The stock encoder ignores quick turns following a push.
    await tap('PUSH D', 400);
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

    const tone = async () => (await dspWords(session, tape + 98 * 4, 1))[0];
    await rt.ui.turn('ENC D', -12, {
      until: { state: tone, done: value => !!value, what: 'TONE changes the feedback filter', withinMs: 1500 },
    });
    await tap('PUSH C');
    expect((await dspWords(session, tape + 101 * 4, 1))[0], 'C selects THROW').toBe(1);
    await tap('PUSH E');
    expect((await status())[2]! & 15, 'THROW arms WRITE on blank tape').toBe(1);
    expect((await status())[11]! & 2, 'the motor launch does not open the input').toBe(0);
    const inputOpen = async () => ((await status())[11]! & 2) !== 0;
    await session.client.inputButton(session.key('TRIG 13'), true);
    try {
      await rt.ui.wait({ state: inputOpen, done: Boolean, what: 'the held RELAY trig admits audio', withinMs: 1500 });
    } finally {
      await session.client.inputButton(session.key('TRIG 13'), false);
    }
    await rt.ui.wait({ state: inputOpen, done: open => !open, what: 'trig release closes the input', withinMs: 1500 });
    expect((await status())[2]! & 15, 'the writer stays open for feedback').toBe(1);
    await tap('PUSH E');
    expect((await status())[2]! & 15, 'WRITE keeps the throw').toBe(0);

    await tap('RECORD');
    await tap('TRIG 3');
    await tap('RECORD');
    await tap('PUSH E');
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
  }, 180000);
  test('records on the first SRC page and shares controls with the larger waveform',async()=>{
    const {plan,artifacts,session,rt,tap}=await selectRelay();
    const status=()=>dspWords(session,planSymbol(plan,'_relay_status'),14);
    await tap('AMP');
    await tap('SRC');
    // RELAY's ColdFire state is services/relay.dks's: its names resolve through the file's load address
    const relaySymbol=await loadedServiceSymbols(session,plan,['relay']);
    const fileState=()=>word(session,relaySymbol('relay_files'));
    const initialFileState=await fileState();
    await tap('PUSH F',320);
    const empty=await status();
    expect(empty[5],'play on blank tape leaves it empty').toBe(0);
    expect(empty[7]! & 1,'play on blank tape does not start a voice').toBe(0);
    expect(empty[13]! & 255,'play on blank tape does not report a recorder error').toBe(0);
    expect(await fileState(),'play on blank tape does not start saving').toBe(initialFileState);
    await rt.ui.tap('TRIG 1',{held:'PUSH A',until:{ms:200,why:REDRAW}});
    // A four-step master on the disposable emulator pattern exercises the same
    // recording boundary as a long master while keeping the sample transfer short.
    const pattern=(await session.client.memPeek(0x4316501c))!;
    await session.client.call('mem.cf.write',{addr:pattern+0x1db74,hex:'0004'});
    await session.client.call('mem.cf.write',{addr:0x43165130,hex:'0004'});
    await tap('PUSH E',35);
    const capture = await status();
    expect(capture[2]! & 15).toBe(1);
    const tape=planSymbol(plan,'_rtm_tapes')+12*512;
    // The tape's region word follows a LEN turn once RELAY's control has taken the turn, which it does at the UI task's next pass (about
    // 37 ms apart; 2 to 36 ms after the turn, by where the turn falls), and the DSP the command within 1 ms: wait for the word, bounded.
    const lenWord=async()=>(await dspWords(session,tape+31*4,1))[0];
    const lenTurn=(delta:number,want:number,what:string)=>
      rt.ui.turn('ENC G',delta,{until:{state:lenWord,done:(v)=>v===want,withinMs:500,what}});
    await lenTurn(-4,32768,'LEN sets the playback region during capture');
    expect((await status())[2]! & 15,'LEN leaves the first pass open').toBe(1);
    expect(await lenWord(), 'LEN sets the playback region during capture').toBe(32768);
    const writer=await dspWords(session,planSymbol(plan,'_rtm_tracks')+12*64,16);
    expect(writer[14],'recorder source is track 1').toBe(3);
    await session.client.call('pcm.tap',{action:'start'});
    await tap('TRIG 1',100);
    const source=await session.client.call<{peak:number}>('pcm.tap',{action:'report'});
    expect(source.peak,'T01 reference sounds during recording').toBeGreaterThan(0.001);
    await rt.ui.tap('TRIG 13',{held:'TRK',until:{ms:55,why:REDRAW}});
    for(let i=0;i<40 && ((await status())[2]! & 15);++i)
      await rt.ui.wait({ms:200,why:'wait for the complete pattern-length tape'});
    const recorded=await status();
    expect(recorded[2]! & 15,'first pass closes after one pattern: '+JSON.stringify(recorded)).toBe(0);
    expect(recorded[4]! & 255).toBe(12);
    expect(recorded[11]! >>> 8).toBe(4);
    expect(recorded[5], 'LEN preserves the full recorded length').toBe(capture[5]);
    expect(recorded[5],JSON.stringify(recorded)).toBeGreaterThan(0);
    expect(recorded[6], 'playback comes up with the selected length').toBeLessThan(Math.floor(recorded[5]!/2));
    await rt.ui.turn('ENC G',4,{until:{ms:120,why:REDRAW}});
    expect((await dspWords(session,tape+31*4,1))[0], 'the rest of the recorded take is still available').toBe(0);
    for(let i=0;i<24 && await fileState()!==5;++i) await rt.ui.wait({ms:150,why:REDRAW});
    if (await fileState()!==5) await shot(session,artifacts,'waveform-pending');
    expect(await fileState(),'LIVE waveform finished: '+JSON.stringify(await status())).toBe(5);
    const peakBase=relaySymbol('relay_files')+(7+67)*4;
    const pairs=await Promise.all(Array.from({length:60},(_,i)=>word(session,peakBase+4*i)));
    const audible=(envelope:number)=>envelope!==0x8080 && envelope!==0x00ff;
    expect(pairs.some(x=>audible(x>>>16) || audible(x&0xffff)),
      'waveform contains the recorded reference, status '+JSON.stringify(recorded)).toBe(true);
    const changeTrack=(n:number)=>rt.ui.tap('TRIG '+n,{held:'TRK',until:{ms:100,why:REDRAW}});
    const roundTrip=async()=>{await changeTrack(1);await changeTrack(13);};
    await tap('PUSH F',320);
    expect((await status())[7]! & 1,'F stops the recorded loop').toBe(0);
    const parked=(await status())[6];
    await roundTrip();
    expect((await status())[6],'track selection preserves a stopped head').toBe(parked);
    expect((await status())[7]! & 1).toBe(0);
    expect(await fileState(),'completed waveform available immediately').toBe(5);
    const stoppedPixels=async()=>{
      const frame=await session.client.framebufferGet({data:true});
      const bytes=Buffer.from(frame.data_b64!, 'base64');
      // Compare the LIVE body; the stock track meter/header may keep animating.
      return bytes.filter((_,i)=>i>=16*8 && i%8<=5);
    };
    const still=await stoppedPixels();
    for(let i=0;i<3;++i) {
      await rt.ui.wait({ms:90,why:'sample the stationary waveform and status row'});
      expect(await stoppedPixels()).toEqual(still);
    }
    const readFrame=(s:number[])=> (s[6]! + (s[2]! >>> 16) + ((s[4]! & 0xff00) << 8)) % s[5]!;
    const turn=(enc:string,n:number)=>rt.ui.turn(enc,n,{until:{ms:120,why:REDRAW}});
    await turn('ENC F',2);
    const moved=await status();
    expect(moved[6]).toBe(parked);
    expect(readFrame(moved)).not.toBe(parked);
    await turn('ENC E',-2);
    const written=await status();
    expect(written[6]).not.toBe(parked);
    expect(readFrame(written)).toBe(readFrame(moved));
    await tap('PUSH F',35);
    await tap('PUSH F',320);
    const homed = await status();
    const slip = (homed[2]! >>> 16) | ((homed[4]! & 0xff00) << 8);
    expect((homed[6]! + slip) % homed[5]!, 'double-click homes only the reader').toBe(0);
    expect(homed[6]).toBe(written[6]);
    expect(homed[7]! & 1).toBe(0);
    await session.client.call('pcm.tap',{action:'start'});
    await tap('PUSH F',320);
    await rt.ui.wait({ms:Math.ceil(recorded[5]!/48)+100,why:'listen to a complete tape lap'});
    const audio=await session.client.call<{peak:number;non_finite:number}>('pcm.tap',{action:'report'});
    expect(audio.non_finite).toBe(0);
    expect(audio.peak,'the recorded reference plays with the source note released').toBeGreaterThan(0.001);
    expect((await status())[7],'F opens a native track voice without a sequencer trig').toBe(1);

    const liveHeads = async () => {
      const phase = (await status())[6]!;
      const frame = await session.client.framebufferGet({ data: true });
      const rows = frameRows(Buffer.from(frame.data_b64!, 'base64'), 35).match(/.{128}/g)!;
      return {
        phase,
        waveform: rows.slice(0, 7).map(row => row.slice(17, 123)).join(''),
        knobs: rows.slice(7).map(row => row.slice(22, 72)).join(''),
      };
    };
    const before = await liveHeads();
    const frames = recorded[5]!;
    const afterMotion = await pollUntil(rt.clock, liveHeads, next => {
      const distance = Math.abs(next.phase - before.phase);
      return Math.min(distance, frames - distance) >= frames / 4 && next.waveform !== before.waveform;
    }, {
      intervalMs: 50,
      withinMs: Math.ceil(frames / 48) + 500,
      message: 'the LIVE waveform cursor moves at least a quarter lap',
    });
    expect(afterMotion.knobs, 'the WRITE and PLAY controls stay fixed as the tape moves').toBe(before.knobs);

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
    await tap('PUSH E');
    expect((await status())[2]! & 15).toBe(2);
    await roundTrip();
    expect((await status())[2]! & 15,'punch survives track selection').toBe(2);
    await tap('PUSH E');
    expect((await status())[2]! & 15).toBe(0);
    await tap('STOP');
    expect((await status())[7]! & 1,'stock STOP also stops manual playback').toBe(0);
    await tap('PLAY');
    expect((await status())[7]! & 1,'stock PLAY launches recorded tape').toBe(1);
    await tap('STOP');
    expect((await status())[7]! & 1).toBe(0);
    await shot(session,artifacts,'live');
    await tap('SRC');
    await lenTurn(-4,32768,'length on page 2 trims a four-step take to two');
    expect(await lenWord(), 'length on page 2 trims a four-step take to two').toBe(32768);
    expect((await status())[5], 'length does not change the original take').toBe(recorded[5]);
    const beforeDetailSeek=(await status())[6];
    await turn('ENC E',2);
    expect((await status())[6], 'WRITE still moves the paused head on the waveform page').not.toBe(beforeDetailSeek);
    await tap('PUSH F',320);
    expect((await status())[7]! & 1, 'PLAY still launches on the waveform page').toBe(1);
    for(let i=0;i<3;++i) {
      await rt.ui.wait({ms:110,why:'check the active length while the tape plays'});
      expect((await status())[6]).toBeLessThan(Math.floor(recorded[5]!/2));
    }
    await tap('PUSH F',320);
    expect((await status())[7]! & 1, 'PLAY still pauses on the waveform page').toBe(0);
    const sourceIndex=async()=> (await dspWords(session,planSymbol(plan,'_rtm_tracks')+12*64+14*4,1))[0];
    // A native encoder event is limited to 31 detents and input moves one slot per two.
    for(let i=0;i<3 && await sourceIndex()!==19;++i) await turn('ENC A',16);
    expect(await sourceIndex(), 'MAIN is selectable on the waveform page').toBe(19);
    await shot(session,artifacts,'detail');
    await tap('SRC');
    await lenTurn(4,0,'length on page 1 restores the full take');
    expect(await lenWord(), 'length on page 1 restores the full take').toBe(0);
  },240000);
  test('routes the stock MOD picker to the RELAY tape',async()=>{
    const {plan,artifacts,session,rt,tap,want}=await selectRelay();
    const turn=(enc:string,n:number)=>rt.ui.turn(enc,n,{until:{ms:130,why:REDRAW}});
    await tap('AMP');
    await tap('SRC');
    await turn('ENC D',-48);
    const tape=planSymbol(plan,'_rtm_tapes')+12*512;
    const base=(await dspWords(session,tape+5*4,1))[0]!;
    expect(base).toBeGreaterThan(0);
    expect(base).toBeLessThan(0x3f800000);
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
    for(let n=0;n<16 && await mirror(8)<0x5000;++n) await turn('ENC H',32);
    expect(await mirror(8)).toBeGreaterThanOrEqual(0x5000);
    await tap('TRIG 13');
    const feedback=new Set<number>(), carriers=new Set<number>();
    // Completed native frame at the documented dt2-1.17 stock DSP address.
    const frame=0x2558dc;
    const type=(await dspWords(session,frame+(37+6)*4,1))[0]! & 65535;
    const state=await dspWords(session,tape+17*4,2);
    expect([type,...state],'frame owner, configured type and primed flag').toEqual([want,want,1]);
    for(let n=0;n<12;++n) {
      await rt.ui.wait({ms:80,why:'sample native LFO modulation on the tape'});
      feedback.add((await dspWords(session,tape+21*4,1))[0]!);
      carriers.add((await dspWords(session,frame+(24*12+56)*4,1))[0]! & 65535);
    }
    expect(carriers.size,'native feedback carrier '+JSON.stringify([...carriers])).toBeGreaterThan(1);
    expect(feedback.size,'stock LFO reaches this tape: '+JSON.stringify([...feedback])).toBeGreaterThan(1);
    expect((await dspWords(session,tape+5*4,1))[0],'stored feedback stays at its knob value').toBe(base);
  },150000);
});
