// device-literals: allow — the pattern view name uses the DTII 1.17 native View layout.
import fs from 'node:fs';
import path from 'node:path';
import { oledPng, readViewStack, repoRoot, viewStackFacts } from '@digi/test-support';
import { Session, emulatorRead } from '@digi/test-support/device';
import { afterAll, beforeAll, expect, onTestFinished, test, vi } from 'vitest';
import { withSession } from '@digi/regression/device/session-handle.ts';
import { describeOn } from '@digi/regression/runtime/devices.ts';
import { liveOptions } from '@digi/regression/runtime/live-options.ts';
import { liveSampleFolder, seededCard } from '@digi/regression/runtime/live-card.ts';
import { expectRuntimeUi } from '@digi/regression/runtime/ready.ts';
import { prepareRuntimePlanListedOffline } from '@digi/regression/runtime/runtime-plan.ts';
import { loadedServiceSymbols } from '@digi/regression/runtime/loaded-service-symbols.ts';
import { waitInstrumentReady } from '@digi/regression/runtime/instrument-ready.ts';
import { acknowledgedPanel } from '@digi/regression/runtime/panel-ack.ts';
import { moduleArtifact } from '@digi/regression/runtime/module-artifact.ts';
import { seedModules, seedServices } from '@digi/regression/runtime/card-seed.ts';
import { pollEmulated } from '@digi/regression/runtime/waits.ts';
import { word } from '@digi/regression/runtime/guest-access.ts';
import { sessionRt } from '@digi/regression/runtime/session-rt.ts';
import { savePanelProject, loadPanelProject } from '@digi/regression/runtime/project-kit.ts';
import { cardAfter } from '@digi/regression/runtime/write-safety.ts';
import { canopyPanel } from './canopy-panel.ts';

describeOn('dt2', 'SCENES on the DTII panel', () => {
  vi.setConfig({ hookTimeout: 600_000 });
  const options = liveOptions('dt2', { fresh: true });
  const root = fs.realpathSync(path.join(repoRoot(), 'out'));
  const seed = fs.mkdtempSync(path.join(root, 'scenes-card-'));
  beforeAll(async () => {
    for (const name of ['1-sine220.wav', '2-sine880.wav', '3-noise.wav'])
      fs.copyFileSync(path.join(liveSampleFolder('dt2')!, name), path.join(seed, name));
    await seedModules(seed, 'dt2', [{ file: moduleArtifact('dt2', 'digikit/canopy'), name: 'canopy.dkm' }]);
    await seedServices(seed, 'dt2', ['project', 'track-keyboard']);
  });
  afterAll(() => {
    const owned = fs.realpathSync(seed);
    if (path.dirname(owned) !== root || !path.basename(owned).startsWith('scenes-card-'))
      throw new Error('Refusing to remove an unowned card fixture');
    fs.rmSync(owned, { recursive: true });
  });
  const h = withSession({
    ...options,
    cardImage: () => seededCard('dt2', options.firmware, seed, { selection: ['modules/canopy.dkm'] }),
    dsp: 'sharc',
    restart: false,
  });
  test(
    'morphs and punches from SRC, restores the sound and boots dry with the saved bank',
    { timeout: 420_000 },
    async () => {
      let session = h.session;
      let cold: Session | undefined;
      onTestFinished(async () => {
        await cold?.close();
      });
      const folder = path.join(root, 'scenes', path.basename(session.runDir));
      fs.mkdirSync(folder, { recursive: true });
      const { syx, plan } = await prepareRuntimePlanListedOffline(
        session.options,
        session.runDir,
        folder,
        ['DKRT_BOOT'],
        {
          modules: ['core/instrument-play', 'core/track-keyboard', 'core/health'],
        },
      );
      const boot = async (card: string) => {
        const epoch = Number((await session.status()).epoch);
        await session.client.firmwareLoad({
          syx,
          base_sha256: plan.base.syx_sha256,
          start: 'auto',
          force: true,
          auto_no: true,
          card,
        });
        await session.client.call('run.mode', { mode: 'free' });
        await expectRuntimeUi(session, plan, folder, { afterEpoch: epoch, emulatedMs: 180_000 });
        const sym = await loadedServiceSymbols(session, plan, ['instrument', 'track-keyboard', 'project']);
        const panel = canopyPanel(session, plan, sym);
        await waitInstrumentReady(session, panel.cf);
        return { panel, sym, read: emulatorRead(session), ...acknowledgedPanel(session) };
      };
      if (!session.cardPath) throw new Error('Missing test card');
      let { panel, sym, read, edge, tap, turn } = await boot(session.cardPath);
      await panel.chooseCanopy(1);
      const before = await panel.sound(1);
      const facts = viewStackFacts('dt2')!;
      // Stop between steps when walking a stock dialog's linked list. In
      // free run the firmware may detach a node between two memory reads.
      const project = async (reload = false) => {
        await session.client.call('run.mode', { mode: 'paused' });
        try {
          const rt = sessionRt(session);
          if (reload) await loadPanelProject(rt);
          else await savePanelProject(rt);
        } finally {
          await session.client.call('run.mode', { mode: 'free' });
        }
      };
      // The factory project on a fresh card can have a slot number before
      // it has a saved project record. Bind it with a stock save first.
      await project();
      await panel.voicePage(1);
      const top = async () => {
        const [entry] = await readViewStack(read, facts, 1);
        if (!entry) return '';
        const name = await word(session, entry.view + 0x28);
        return name
          ? Buffer.from(await read(name, 13))
              .toString('ascii')
              .split('\0')[0]
          : '';
      };
      const shot = async (name: string) => {
        const frame = await session.client.framebufferGet({ data: true });
        fs.writeFileSync(path.join(folder, name + '.png'), oledPng(Buffer.from(frame.data_b64 ?? '', 'base64')));
      };
      const open = async () => {
        await edge('PTN', true);
        try {
          await tap('MOD');
        } finally {
          await edge('PTN', false);
        }
        await pollEmulated(session, top, (v) => v === 'PatternScenes', {
          emulatedMs: 2500,
          message: 'PTN + MOD opened SCENES',
        });
      };
      try {
        await shot('src');
        await open();
        await shot('live');
        await tap('YES');
        await shot('picker');
        await tap('TRIG 2');
        await tap('SRC');
        const change = before.drift <= 100 ? 24 : -24;
        await turn(8, change);
        // Inspect the published packet, not a draft or the previously sent half.
        const drift = async () => {
          const packet = sym('scene_frames') + 72 * (await word(session, sym('scene_index')));
          const header = await word(session, packet);
          if (!header) return 0;
          const first = await word(session, packet + 4);
          expect(header >>> 16).toBe(0x5343);
          expect((first >>> 8) & 63).toBe(2);
          return first & 255;
        };
        const waitFor = (value: number) =>
          pollEmulated(session, drift, (v) => v === (value & 255), {
            emulatedMs: 1500,
            message: 'T1 scene offset ' + value,
          });
        await waitFor(change);
        await shot('voice');
        // Pair a custom parameter with an ordinary AMP pan. Inspect the
        // real outgoing row after smoothing, and the independent kit value.
        const kitPan = async () => {
          const kit = await word(session, 0x80004704);
          return (await read(kit + 0x34 + 0x14 + 2 * 58, 1))[0]!;
        };
        const pan = await kitPan();
        const move = pan > 95 ? -24 : 24;
        const checkPan = async (delta: number) => {
          await pollEmulated(
            session,
            async () => (await read((await word(session, sym('projected'))) + 0x128, 1))[0]!,
            (v) => v === pan + delta,
            { emulatedMs: 2500, message: 'T1 AMP pan in the projected audio frame' },
          );
          expect(await kitPan()).toBe(pan);
        };
        await tap('AMP');
        await turn(7, move);
        await checkPan(move);
        await shot('amp');
        await tap('NO');
        await shot('edit');
        await tap('YES');
        await waitFor(0);
        await turn(9, 25);
        await waitFor(change / 4);
        await checkPan(move / 4);
        await pollEmulated(
          session,
          async () => Buffer.from((await session.leds()).leds, 'hex')[24 + 2],
          (light) => light === 0x71,
          { emulatedMs: 2000, message: 'B lights TRIG 2 white' },
        );
        await shot('morph');
        await edge('TRIG 2', true);
        try {
          await waitFor(change);
          await shot('punch');
        } finally {
          await edge('TRIG 2', false);
        }
        await waitFor(change / 4);
        await tap('DOWN');
        await waitFor(0);
        await tap('DOWN');
        await waitFor(change / 4);
        await tap('NO');
        await waitFor(0);
        expect(await panel.sound(1)).toEqual(before);
        await open();
        await tap('DOWN');
        await waitFor(change / 4);
        await tap('NO');
        await waitFor(0);

        // Selecting the same slot again leaves the live project in memory.
        // A fresh emulator on the written sectors can only recover the bank from disk.
        await project();
        const overlay = path.join(session.runDir, 'scenes.overlay.bin');
        await session.client.call('card.overlay', { path: overlay });
        const card = cardAfter(session.cardPath, overlay, path.join(session.runDir, 'scenes-saved'));
        cold = await Session.start({
          ...options,
          card: undefined,
          cardImage: undefined,
          dsp: 'sharc',
          env: { DIGI_COLD_RELAX_FS: '1' },
        });
        session = cold;
        ({ panel, sym, read, edge, tap, turn } = await boot(card));
        await project(true);
        await pollEmulated(session, panel.admitted, (tracks) => tracks.includes(0), {
          emulatedMs: 60_000,
          message: 'project restores CANOPY on track 1',
        });
        await panel.voicePage(1);
        await open();
        await pollEmulated(
          session,
          async () => Buffer.from((await session.leds()).leds, 'hex')[24 + 2],
          (light) => light === 0x41,
          { emulatedMs: 2000, message: 'reloaded scene 2 is stored and unassigned' },
        );
        for (let i = 0; i < 4; ++i) await turn(9, 25);
        await waitFor(0);
        await tap('RIGHT');
        await tap('TRIG 2');
        await waitFor(change);
        await checkPan(move);
        await shot('loaded');
        await tap('NO');
        await waitFor(0);

        // A separate MOD lane listens to T1's audio and moves T2's pan
        // after its view closes. No SCENES endpoint is active here.
        const openMod = async () => {
          // Auditioning T1 can make it the current track. Explicitly return
          // to the receiving track before each visit.
          await edge('TRK', true);
          try {
            await tap('TRIG 2');
          } finally {
            await edge('TRK', false);
          }
          await edge('TRK', true);
          try {
            await tap('MOD');
          } finally {
            await edge('TRK', false);
          }
          await pollEmulated(session, top, (v) => v === 'TrackMod', {
            emulatedMs: 2500,
            message: 'TRK + MOD opened the receiving track',
          });
        };
        await openMod();
        await turn(3, 2); // FLTR to AMP
        await turn(4, -2); // ATK back through VOL to PAN
        await turn(7, 24);
        await turn(1, 1);
        const listening = async () => (await read(sym('listening'), 2))[1]!;
        await pollEmulated(session, listening, (v) => v === 1, { emulatedMs: 1800, message: 'T1 stereo tap enabled' });
        await shot('follow');
        await tap('YES');
        await tap('NO');
        expect(await listening()).toBe(1);
        const pan2 = (await word(session, 0x80004704)) + 0x34 + 0x450 + 0x14 + 2 * 58;
        const dry = (await read(pan2, 1))[0]!;
        const outgoing = async () => (await read((await word(session, sym('projected'))) + 0x188, 1))[0]!;
        await edge('TRIG 1', true);
        try {
          await pollEmulated(session, outgoing, (v) => v > dry, { emulatedMs: 2500, message: 'T1 audio moves T2 pan' });
          expect((await read(pan2, 1))[0]).toBe(dry);
        } finally {
          await edge('TRIG 1', false);
        }
        await openMod();
        await turn(1, -1);
        await pollEmulated(session, listening, (v) => v === 0, { emulatedMs: 1800, message: 'T2 releases source T1' });
        await tap('YES');
        await tap('NO');
        expect(await listening()).toBe(0);

        // Capture positive and negative offsets using the panel, with
        // the real sequencer clock driving both recording and replay.
        await openMod();
        await tap('PAGE');
        await turn(2, -8); // eight steps
        await turn(3, 2);
        await turn(4, -2); // AMP PAN
        await tap('PUSH H');
        await turn(9, 24);
        await shot('motion-armed');
        const hear = (sign: number) =>
          pollEmulated(session, outgoing, (v) => sign * (v - dry) >= 10, {
            emulatedMs: 4000,
            message: 'T2 Motion pan offset, sign ' + sign,
          });
        await tap('PLAY');
        try {
          await pollEmulated(session, outgoing, (v) => v === dry + 24, {
            emulatedMs: 3500,
            message: 'Motion first recorded pan offset',
          });
          await turn(9, -24);
          await turn(9, -24);
          await hear(-1);
          await hear(1);
          await shot('motion-loop');
          await tap('YES');
          await tap('NO');
          await pollEmulated(session, top, (name) => name !== '' && name !== 'TrackMod', {
            emulatedMs: 1800,
            message: 'Motion closed before the background playback check',
          });
          await hear(-1);
          await hear(1);
          expect((await read(pan2, 1))[0]).toBe(dry);
        } finally {
          await tap('STOP');
        }
      } finally {
        await shot('last');
      }
    },
  );
});
