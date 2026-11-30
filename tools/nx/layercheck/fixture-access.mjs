import { rel } from './modules.mjs';

// These emulator-only proofs exercise private transport and lifecycle interfaces.
// The exceptions name the fixture id and directory and only the files or symbols it needs.
const TRANSPORT_INCLUDES = new Set([
  'runtime/platform/midi-events/src/cf/bridge.h',
  ...['voice', 'tuning', 'instrument', 'events'].map((name) => `modules/machine/digikit/canopy/src/dsp/${name}.s`),
]);
const TRANSPORT_IMPORTS = new Set([
  'canopy_carrier_prepare',
  'isp_request',
  'mi_registry_reply',
  'mi_config_submit',
  'mi_instance_reset',
  'mi_ledger',
  'mi_route_enable',
  'mi_transport',
  '_mi_epoch',
]);

const CARRIER_INCLUDES = new Set([
  ...['carrier', 'carrier-frame', 'envelope', 'workspace', 'velocity', 'velocity-entry'].map(
    (name) => `runtime/platform/midi-events/src/dsp/${name}.s`,
  ),
  'modules/machine/digikit/canopy/src/dsp/render.s',
  'modules/machine/digikit/canopy/src/dsp/carrier-prepare.s',
]);
const CARRIER_EXTERNS = {
  cp_project: 'cf.project.fn.singleton',
  cp_kit: 'cf.project.fn.active_kit',
  cp_refresh: 'cf.machine.fn.refresh_track',
  cp_sound_resume: 'hook.cf.machine.site.sound_deserialize.return',
  _mi_workspace_next: 'dsp.voice.site.envelope_workspace.next',
  _mi_envelope_next: 'dsp.voice.site.envelope_entry.next',
  _mi_velocity_next: 'dsp.voice.site.velocity_operand.next',
};
const CARRIER_IMPORTS = new Set([
  'pp_position',
  'canopy_carrier_suspend',
  'dkrt_irq_mask',
  'dkrt_irq_restore',
  'pp_current_pattern',
  '_cp_render_track',
  '_cp_ready',
  '_cp_banks',
  ...Object.keys(CARRIER_EXTERNS),
]);
const LOAD_ENABLE_IMPORTS = new Set(['_instrument_session', '_ir_lifecycle_ready', '_ir_rows', '_ir_process_packet']);

const fixture = (module, dir, name) => module.id === `test/${name}` && dir === `tests/fixtures/modules/${name}`;
const object = (obj, path, source) => obj.path === path && obj.sources?.length === 1 && obj.sources[0] === source;

export const allowsFixtureInclude = (root, module, target) => {
  const dir = rel(root, module.dir);
  const path = rel(root, target);
  return (
    (fixture(module, dir, 'canopy-transport') && TRANSPORT_INCLUDES.has(path)) ||
    (fixture(module, dir, 'canopy-carrier') && CARRIER_INCLUDES.has(path))
  );
};

export const allowsFixtureExtern = (module, dir, symbol, anchor) =>
  fixture(module, dir, 'canopy-carrier') &&
  Object.hasOwn(CARRIER_EXTERNS, symbol) &&
  CARRIER_EXTERNS[symbol] === anchor;

export function allowsFixtureImport(module, dir, obj, symbol) {
  if (fixture(module, dir, 'canopy-transport')) return TRANSPORT_IMPORTS.has(symbol);
  if (fixture(module, dir, 'canopy-carrier')) return CARRIER_IMPORTS.has(symbol);
  if (fixture(module, dir, 'instrument-session-loss')) {
    return object(obj, 'build/loss.dko.json', 'src/dsp/loss.s') && symbol === '_instrument_session';
  }
  if (fixture(module, dir, 'instrument-load')) {
    return (
      (object(obj, 'build/probe-cf.dko.json', 'src/probe.c') && symbol === '_dl_area') ||
      (object(obj, 'build/enable-dsp.dko.json', 'src/dsp/enable.s') && LOAD_ENABLE_IMPORTS.has(symbol))
    );
  }
  return false;
}
