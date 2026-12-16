#include "track-sequence.h"
#include "track-canopy.h"
#include "track-capture.h"
#include "track-memory.h"
#include "track-midi.h"
#include "track-native.h"
#include "track-pattern-fw.h"
#include "track-pool.h"
#include "tk-seam.h"
#include "../../instrument-play/src/cf/src-control.h"

extern const uint32_t tk_seq_length_table[128];
extern void tk_seq_set_step_length(const uint32_t *editor, uint32_t step, uint32_t length);
extern void tk_seq_record_position(uint32_t clock, uint32_t track, uint8_t result[3]);
extern uint8_t tk_seq_record_quantize(uintptr_t settings);
extern void tk_seq_enable_recorded_step(const uint32_t *editor, uint32_t step, uint32_t on);
extern void tk_seq_set_recorded_pitch(const uint32_t *editor, uint32_t step, int pitch);
extern void tk_seq_set_recorded_velocity(const uint32_t *editor, uint32_t step, int velocity);
extern void tk_seq_set_recorded_micro(const uint32_t *editor, uint32_t step, int micro);
extern uintptr_t tk_fw_project(void);
extern uint32_t tk_trig_pattern_editors(uint32_t project);
extern uint32_t tk_trig_track_editor(uint32_t editors, uint32_t track);

extern const uint8_t tk_seq_retrig_state_lit[];
extern const uint8_t tk_seq_audio_mute_lit[], tk_seq_audio_solo_lit[];
extern const uint8_t tk_seq_midi_mute_lit[], tk_seq_midi_solo_lit[];
extern const uint8_t tk_seq_record_ui_lit[];
extern const uint8_t tk_seq_queued_lit[], tk_seq_direct_target_lit[];
extern const uint8_t tk_seq_direct_request_lit[], tk_seq_direct_countdown_lit[];
#ifdef DK_SERVICE
#define pp_position ((volatile uint32_t *)TK_DATA(pp_position))
#else
extern volatile uint32_t pp_position[16];
#endif
extern uint32_t pp_current_pattern(void);
extern uint32_t pp_transport_running(void);
extern uint32_t dkrt_irq_mask(void);
extern void dkrt_irq_restore(uint32_t);

enum {
    TRACK_BYTES = 0x6a5,
    NOTE_TABLE = 0x6a50,
    NOTE_COUNT = 8192,
    NOTE_HEAD = 0xc000,
    NOTE_NEXT = 0xd000,
    DEFAULT_VELOCITY = 0x480,
    DEFAULT_LENGTH = 0x481,
    DEFAULT_PITCH = 0x485,
    TRACK_TRIG_TYPES = 0x482, /* The trig types a step without its own plays: a 16-bit word. */
    TRACK_LENGTH = 0x48c,
    TRACK_SCALE = 0x48f,
    TRACK_EUCLIDEAN = 0x498, /* One with EUC on: trig n then takes what step n holds. */
    TRACK_STEP_MAP = 0x5a4,  /* Not zero: stock takes each step from a second map of this length. */
    PATTERN_LENGTH = 0x1db74,
    PATTERN_MODE = 0x1db79,
    PATTERN_SCALE = 0x1db7a,
    PATTERN_SLOT = 0x1db88,
    RECORD_HELD_STEPS = 0x258,
    RECORD_ACTIVE = 0x269,
    RECORD_LIVE = 0x271,
    RECORD_STEP = 0x272,
    RECORD_STEP_CURSOR = 0x274,
    SOUND_LOCKS = 0x400,
    STAGED_EVENTS = 257,
    NATIVE_NOTE = 1,
    NATIVE_RETRIG = 2,
    NATIVE_NOTE_ON = 0x80,
    NATIVE_TRIG_TYPES = 0x780,      /* The note and the three other trig types of a trig. */
    NATIVE_OWN_TRIG_TYPES = 0x7800, /* The step sets that trig type itself. */
    NATIVE_OWN_RETRIG = 0x8000,
    NATIVE_PANEL = 0x10000,
    NATIVE_RETRIG_COPY = 0x40000,
    RETRIG_STATE_BYTES = 0x24,
    RETRIG_VELOCITY_PHASE = 8,
};

typedef struct {
    const uint32_t *volatile event;
    uintptr_t pattern;
    uint8_t track, step, from_start;
} Staged;

extern void *tk_fw_alloc(uint32_t size);
static Staged *volatile staged;
static Staged start_cache[TK_TRACKS];
static struct {
    uintptr_t pattern;
    uint8_t step;
} sequence_retrig[TK_TRACKS];
static uint16_t midi_tracks, relay_tracks;
static bool writing_recorded_length;

volatile uint32_t tk_sequence_audio_hits, tk_sequence_audio_locked_hits, tk_sequence_midi_hits;
volatile uint32_t tk_sequence_midi_info[5]; /* scheduled, due, matched, enabled, decoded */

static void barrier(void)
{
    __asm__ volatile("" ::: "memory");
}

bool tk_sequence_fw_init(void)
{
    if (staged)
        return true;
    Staged *memory = tk_fw_alloc(sizeof(*memory) * STAGED_EVENTS);
    if (!memory)
        return false;
    memset(memory, 0, sizeof(*memory) * STAGED_EVENTS);
    barrier();
    staged = memory;
    return true;
}

static uintptr_t literal(const uint8_t *operand)
{
    return (uintptr_t)operand[0] << 24 | (uintptr_t)operand[1] << 16 | (uintptr_t)operand[2] << 8 |
           operand[3];
}

static uint32_t read32(const uint8_t *operand)
{
    return *(const volatile uint32_t *)literal(operand);
}

void tk_sequence_native_targets(TkSequenceNativeTarget targets[TK_SEQUENCE_TARGETS])
{
    uint32_t sr = dkrt_irq_mask();
    /* Finding 365 identifies the pattern/kit pairs used by the scheduler.
     * The longwords following the queued pattern are the scheduled, queued,
     * and outgoing kits. The direct request stores its kit next to its pattern. */
    const volatile uint32_t *queued = (const volatile uint32_t *)literal(tk_seq_queued_lit);
    const volatile uint32_t *direct = (const volatile uint32_t *)literal(tk_seq_direct_target_lit);
    targets[0] = (TkSequenceNativeTarget){pp_current_pattern(), queued[2]};
    targets[1] = (TkSequenceNativeTarget){queued[0], queued[3]};
    bool pending =
        read32(tk_seq_direct_request_lit) || (int32_t)read32(tk_seq_direct_countdown_lit) > 0;
    targets[2] =
        pending ? (TkSequenceNativeTarget){direct[0], direct[1]} : (TkSequenceNativeTarget){0};
    dkrt_irq_restore(sr);
}

int tk_sequence_target_kind(uint32_t kit, uint8_t track)
{
    if (kit < 0x40000000u || kit > 0x48000000u - 0x5574u || (kit & 3u) || track >= TK_TRACKS)
        return TK_NATIVE_UNSUPPORTED;
    if (*(const uint32_t *)(uintptr_t)kit != UINT32_C(0x4b495420)) /* KIT record */
        return TK_NATIVE_UNSUPPORTED;
    /* An inactive kit is serialized data. Read the Sound field directly
     * because the active-kit accessor calls methods that are not bound yet. */
    const uint8_t *native = (const uint8_t *)(uintptr_t)kit;
    int type = native[0xd6u + 0x450u * track];
    const uint8_t *mode = native + 0x552eu;
    uint16_t midi = (uint16_t)((uint16_t)mode[0] << 8 | mode[1]);
    if (midi & (UINT32_C(1) << track))
        return type == 5 ? TK_NATIVE_MIDI : TK_NATIVE_UNSUPPORTED;
    return type >= 0 && type <= 6 && type != 5 ? TK_NATIVE_AUDIO : TK_NATIVE_UNSUPPORTED;
}

uint32_t tk_capture_midi_mode(void)
{
    uintptr_t ui = read32(tk_seq_record_ui_lit);
    if (!ui)
        return TK_CAPTURE_OFF;
    const volatile uint8_t *state = (const volatile uint8_t *)ui;
    if (state[RECORD_ACTIVE] && state[RECORD_STEP])
        return TK_CAPTURE_STEP;
    if (state[RECORD_LIVE] && (pp_position[5] & 1u))
        return TK_CAPTURE_LIVE;
    const volatile uint32_t *held = (const volatile uint32_t *)(ui + RECORD_HELD_STEPS);
    return (held[0] | held[1] | held[2] | held[3]) ? TK_CAPTURE_HELD : TK_CAPTURE_OFF;
}

/* Live recording uses the recorder placement below. The note-list observer
 * accounts for step recording and edits made with a held trig. */
void tk_capture_note_list_commit(uint32_t note_table, uint32_t track, uint32_t step, uint32_t pitch,
                                 uint32_t velocity)
{
    if (!writing_recorded_length && tk_capture_midi_mode() != TK_CAPTURE_LIVE)
        tk_capture_note_commit(note_table, track, step, pitch, velocity);
}

static bool editor_ram(uintptr_t address, unsigned bytes)
{
    return !(address & 3u) && address >= 0x40000000u && address <= 0x48000000u - bytes;
}

static uint32_t editor_note_table(const uint32_t *track_editor)
{
    uintptr_t editor = track_editor[0xc];
    if (!editor_ram(editor, sizeof(uint32_t)))
        return 0;
    uintptr_t methods = *(const uint32_t *)editor;
    if ((methods & 3u) || methods < 0x40000400u || methods > 0x40400000u - 0x2cu)
        return 0;
    uintptr_t note_table = ((const uint32_t *)methods)[0xa];
    if ((note_table & 1u) || note_table < 0x40000400u || note_table >= 0x40400000u)
        return 0;
    typedef uint32_t (*EditNotes)(const uint32_t *);
    return ((EditNotes)note_table)((const uint32_t *)editor);
}

static bool progression_step_pulses(const uint8_t *pattern, uint8_t track, unsigned *master,
                                    unsigned *local)
{
    /* DTII 1.17 scale table (0x4020e28c), in twenty-fourths of a quarter note. */
    static const uint8_t scale[] = {3, 4, 6, 8, 12, 24, 48};
    unsigned mode = pattern[PATTERN_MODE];
    unsigned master_scale = mode == 1 ? 2u : pattern[PATTERN_SCALE];
    unsigned local_scale = mode == 1 ? pattern[TRACK_BYTES * track + TRACK_SCALE] : master_scale;
    if (mode > 1 || master_scale >= sizeof scale || local_scale >= sizeof scale)
        return false;
    *master = scale[master_scale];
    *local = scale[local_scale];
    return true;
}

int tk_progression_master_step(uint32_t pattern, uint8_t track, uint8_t step)
{
    unsigned master, local;
    if (track >= TK_TRACKS || step >= TK_STEPS || !editor_ram(pattern, PATTERN_SLOT + 4) ||
        !progression_step_pulses((const uint8_t *)(uintptr_t)pattern, track, &master, &local))
        return -1;
    unsigned position = step * local / master;
    return position < TK_STEPS ? (int)position : TK_STEPS - 1;
}

static volatile uint32_t *step_cursor(uint8_t track)
{
    uintptr_t ui = read32(tk_seq_record_ui_lit);
    if (track >= TK_TRACKS || !editor_ram(ui, RECORD_STEP_CURSOR + 4u * TK_TRACKS))
        return NULL;
    const volatile uint8_t *state = (const volatile uint8_t *)ui;
    if (!state[RECORD_ACTIVE] || !state[RECORD_STEP])
        return NULL;
    /* Use the same per-track cursor as the stock keyboard LEDs (0x4005b38e). */
    return (volatile uint32_t *)(ui + RECORD_STEP_CURSOR) + track;
}

int tk_progression_step_cursor(uint8_t track)
{
    const volatile uint32_t *cursor = step_cursor(track);
    uint32_t step = cursor ? *cursor : TK_STEPS;
    return step < TK_STEPS ? tk_progression_master_step(tk_pattern_fw_selected(), track, step) : -1;
}

/* A step of the track is the place it plays at. It is not in Euclidean mode, where trig n
 * takes what step n holds, nor with a step map, which the record adapter would apply. */
static bool steps_are_places(const uint8_t *track_data)
{
    return track_data[TRACK_EUCLIDEAN] != 1 && !track_data[TRACK_STEP_MAP];
}

bool tk_capture_grid_position(uint32_t pattern, uint8_t track, TkCaptureGrid *grid)
{
    if (track >= TK_TRACKS || !editor_ram(pattern, PATTERN_SLOT + 4) ||
        tk_pattern_fw_selected() != pattern || !pp_transport_running())
        return false;
    const uint8_t *native = (const uint8_t *)(uintptr_t)pattern;
    /* Otherwise the live phrase stays on its root timeline. */
    if (!steps_are_places(native + track * TRACK_BYTES))
        return false;
    uintptr_t project = tk_fw_project();
    if (!project)
        return false;
    uint8_t position[3] = {0xff};
    uint32_t sr = dkrt_irq_mask();
    /* Same input as the stock live-note ingress at DTII OS 1.17 0x401200f2. */
    tk_seq_record_position(*(const volatile uint32_t *)0x80004880u, track, position);
    dkrt_irq_restore(sr);
    if (position[0] >= TK_STEPS ||
        position[2] != (uint8_t)*(const uint32_t *)(native + PATTERN_SLOT))
        return false;
    *grid =
        (TkCaptureGrid){.step = position[0],
                        .micro = tk_seq_record_quantize(project + 0x30u) ? 0 : (int8_t)position[1]};
    return true;
}

void tk_fw_capture_native_live(const uint32_t *track_editor, uint32_t track, uint32_t step,
                               uint32_t pitch, uint32_t velocity)
{
    if (!editor_ram((uintptr_t)track_editor, 0x40) || track >= TK_TRACKS || step >= TK_STEPS ||
        pitch > 127)
        return;
    /* The recorder already resolved the editor and the potentially remapped
     * step. Each pitch retains a placement when the four-slot list is full. */
    tk_capture_live_commit(editor_note_table(track_editor), track, step, pitch,
                           velocity <= 127 ? velocity : 100, (uintptr_t)track_editor);
}

static Staged *slot_for(const uint32_t *event)
{
    return &staged[((uintptr_t)event >> 2) % STAGED_EVENTS];
}

/* The stock builders (DTII 1.17 0x400d6982 audio, 0x400d6e88 MIDI) give a Euclidean trig the
 * trig word of the step with its number. A lock trig there, a trig without a note, leaves
 * that Euclidean trig silent. A track that follows the pattern's chords plays every
 * Euclidean trig: give such a trig the trig types of a step that sets none itself, which is
 * what the builders give one whose step is empty. Its locks stay. */
static void sound_euclidean_trig(const uint32_t *event, uint32_t track, uint32_t step,
                                 uintptr_t note_table)
{
    uintptr_t pattern = note_table - NOTE_TABLE;
    const uint8_t *data = (const uint8_t *)(pattern + track * TRACK_BYTES);
    uint32_t types = (uint32_t)data[TRACK_TRIG_TYPES] << 8 | data[TRACK_TRIG_TYPES + 1];
    if (!staged || data[TRACK_EUCLIDEAN] != 1 || !(types & NATIVE_NOTE_ON) ||
        !tk_service_follows_progression((uint8_t)track))
        return;
    /* The audio event has its track in word 4 and its flags in word 14, the MIDI record its
     * track in word 2 and its flags in word 4. */
    bool audio = event[4] == track && event[7] == note_table;
    bool midi = event[2] == track && event[5] == note_table;
    if (audio == midi)
        return;
    uint32_t *flags = (uint32_t *)(uintptr_t)(event + (audio ? 0xe : 4));
    if (!(*flags & NATIVE_NOTE) || (*flags & NATIVE_NOTE_ON) ||
        !tk_sequence_wants_seed(pattern, (uint8_t)track, (uint8_t)step))
        return;
    uint32_t sounding = (*flags & ~(uint32_t)(NATIVE_TRIG_TYPES | NATIVE_OWN_TRIG_TYPES)) |
                        (types & NATIVE_TRIG_TYPES);
    if (audio && !(sounding & NATIVE_OWN_RETRIG)) /* The MIDI builder leaves the retrig bit. */
        sounding = (sounding & ~(uint32_t)NATIVE_RETRIG) | (types & NATIVE_RETRIG);
    *flags = sounding;
}

static void stage(Staged *slot, const uint32_t *event, uint32_t track, uint32_t step,
                  uintptr_t note_table, bool from_start)
{
    sound_euclidean_trig(event, track, step, note_table);
    slot->event = NULL;
    barrier();
    slot->pattern = note_table - NOTE_TABLE;
    slot->track = (uint8_t)track;
    slot->step = (uint8_t)step;
    slot->from_start = from_start;
    barrier();
    slot->event = event;
}

void tk_fw_seq_stage(const uint32_t *event, uint32_t track, uint32_t step, uintptr_t note_table)
{
    if (staged && event && track < TK_TRACKS && step < TK_STEPS && note_table >= NOTE_TABLE)
        stage(slot_for(event), event, track, step, note_table, false);
}

void tk_fw_seq_start_stage(const uint32_t *event, uint32_t track, uint32_t step,
                           uintptr_t note_table)
{
    /* Stock can build the first record before the adapter heap is ready. */
    if (event && track < TK_TRACKS && step < TK_STEPS && note_table >= NOTE_TABLE)
        stage(&start_cache[track], event, track, step, note_table, false);
}

void tk_fw_seq_start_copy(const uint32_t *event, const uint32_t *source, uint32_t track)
{
    if (!staged || !event || !source || track >= TK_TRACKS)
        return;
    const Staged *cached = &start_cache[track];
    if (cached->event != source)
        return;
    barrier();
    uintptr_t pattern = cached->pattern;
    uint32_t step = cached->step;
    if (pattern && cached->event == source)
        stage(slot_for(event), event, track, step, pattern + NOTE_TABLE, true);
}

void tk_fw_seq_stage_midi(const uint32_t *event, uint32_t track, uint32_t step,
                          uintptr_t note_table)
{
    ++tk_sequence_midi_info[0];
    tk_fw_seq_stage(event, track, step, note_table);
}

static bool take(const uint32_t *event, uint32_t track, uintptr_t note_table, uintptr_t track_data,
                 bool require_start, TkSequenceHit *hit)
{
    if (!staged)
        return false;
    Staged *slot = slot_for(event);
    if (slot->event != event)
        return false;
    barrier();
    uintptr_t pattern = slot->pattern;
    uint8_t step = slot->step;
    if (track != slot->track || pattern + NOTE_TABLE != note_table ||
        pattern + track * TRACK_BYTES != track_data || (require_start && !slot->from_start) ||
        slot->event != event)
        return false;
    /* Only the due consumers clear entries. Timer interrupt reuse republishes
     * the slot, so a collision defaults to native dispatch.
     */
    slot->event = NULL;
    *hit = (TkSequenceHit){.pattern = pattern, .track = (uint8_t)track, .step = step};
    return true;
}

static int signed16(const uint8_t *addr)
{
    return (int16_t)((uint16_t)addr[0] << 8 | addr[1]);
}

static bool take_progression_start(uint32_t track, uintptr_t table, uintptr_t track_data,
                                   int32_t head, TkSequenceHit *hit)
{
    /* A stock START event can reach the due hook without a matching tag.
     * Recover only a PROG onset identified by the current step-one note head. */
    if (track >= TK_TRACKS || !tk_service_follows_progression((uint8_t)track) ||
        table < NOTE_TABLE || head < 0 || head >= NOTE_COUNT)
        return false;
    uintptr_t pattern = table - NOTE_TABLE;
    if (!editor_ram(pattern, PATTERN_SLOT + 4) || track_data != pattern + track * TRACK_BYTES)
        return false;
    const uint8_t *notes = (const uint8_t *)table;
    const uint8_t *record = notes + 6u * (unsigned)head;
    if (signed16(notes + NOTE_HEAD + 2u * (TK_STEPS * track)) != head || record[0] != track ||
        record[1] || !tk_pattern_fw_note_step((uint32_t)pattern, (uint8_t)track, 0))
        return false;
    *hit = (TkSequenceHit){.pattern = pattern, .track = (uint8_t)track};
    return true;
}

static int inherited(int8_t value, uint8_t fallback)
{
    return value < 0 ? (int8_t)fallback : value;
}

static const uint8_t *recorded_note(const uint8_t *table, const uint8_t *defaults, uint8_t track,
                                    uint8_t step, uint8_t pitch)
{
    int index = signed16(table + NOTE_HEAD + 2u * (TK_STEPS * track + step));
    if (index < 0 || index >= NOTE_COUNT)
        return NULL;
    const uint8_t *note = table + 6u * (unsigned)index;
    return note[0] == track && note[1] == step &&
                   inherited((int8_t)note[2], defaults[DEFAULT_PITCH]) == pitch
               ? note
               : NULL;
}

bool tk_capture_write_native_step(uintptr_t owner, uint32_t pattern, uint8_t track,
                                  TkCaptureGrid grid, uint8_t pitch, uint8_t velocity, bool enable)
{
    if (!editor_ram(owner, 0x40) || grid.step >= TK_STEPS || track >= TK_TRACKS ||
        !editor_ram(pattern, NOTE_TABLE + NOTE_HEAD + 2u * TK_TRACKS * TK_STEPS) ||
        (enable && tk_pattern_fw_selected() != pattern))
        return false;
    const uint32_t *editor = (const uint32_t *)owner;
    if (editor[0xf] != track || editor_note_table(editor) != pattern + NOTE_TABLE)
        return false;
    const uint8_t *native = (const uint8_t *)(uintptr_t)pattern + TRACK_BYTES * track;
    const uint8_t *table = (const uint8_t *)(uintptr_t)(pattern + NOTE_TABLE);
    /* Live recording can leave note-list entries on inactive steps.
     * The trig flags protect visible note and lock trigs. */
    if (enable && (native[2u * grid.step + 1u] & 3u))
        return false;
    /* Rollback may follow a pattern switch. The original editor, note table
     * and recorded pitch must still identify the trig we created. */
    if (!enable && !recorded_note(table, native, track, grid.step, pitch))
        return false;
    writing_recorded_length = true;
    tk_seq_enable_recorded_step(editor, grid.step, enable);
    bool written;
    if (enable) {
        tk_seq_set_recorded_pitch(editor, grid.step, pitch);
        tk_seq_set_recorded_velocity(editor, grid.step, velocity);
        tk_seq_set_recorded_micro(editor, grid.step, 64 + grid.micro);
        written = tk_pattern_fw_note_step(pattern, track, grid.step) &&
                  recorded_note(table, native, track, grid.step, pitch);
        if (!written)
            tk_seq_enable_recorded_step(editor, grid.step, 0);
    } else {
        written = !(native[2u * grid.step + 1u] & 1u);
    }
    writing_recorded_length = false;
    return written;
}

TkCaptureLength tk_capture_write_native_length(uintptr_t owner, uint32_t pattern, uint8_t track,
                                               uint8_t step, uint8_t pitch, uint64_t ticks,
                                               bool await_stock)
{
    if (step >= TK_STEPS || track >= TK_TRACKS || !editor_ram(owner, 0x40) ||
        !editor_ram(pattern, NOTE_TABLE + NOTE_HEAD + 2u * TK_TRACKS * TK_STEPS))
        return TK_CAPTURE_LENGTH_STALE;
    const uint32_t *editor = (const uint32_t *)owner;
    if (editor[0xf] != track)
        return TK_CAPTURE_LENGTH_STALE;
    uint32_t note_table = editor_note_table(editor);
    if (note_table != pattern + NOTE_TABLE)
        return TK_CAPTURE_LENGTH_STALE;
    const uint8_t *table = (const uint8_t *)(uintptr_t)note_table;
    const uint8_t *defaults = (const uint8_t *)(uintptr_t)pattern + TRACK_BYTES * track;
    const uint8_t *note = recorded_note(table, defaults, track, step, pitch);
    if (!note || !tk_pattern_fw_note_step(pattern, track, step))
        return TK_CAPTURE_LENGTH_STALE;
    if (await_stock && note[4] >= 128u)
        return TK_CAPTURE_LENGTH_PENDING;
    /* Stock LEN 127 is unbounded. Round finite lengths up so the native
     * boundary cannot swallow the end of the recorded hold. */
    unsigned length = 0;
    while (length < 127 && 2u * (uint64_t)tk_seq_length_table[length] < ticks)
        ++length;
    if (note[4] != length) {
        writing_recorded_length = true;
        tk_seq_set_step_length(editor, step, length);
        writing_recorded_length = false;
        note = recorded_note(table, defaults, track, step, pitch);
    }
    if (!note || !tk_pattern_fw_note_step(pattern, track, step))
        return TK_CAPTURE_LENGTH_STALE;
    return note[4] == length ? TK_CAPTURE_LENGTH_WRITTEN : TK_CAPTURE_LENGTH_PENDING;
}

static unsigned split_length(uint32_t pattern, uint8_t track)
{
    if (track >= TK_TRACKS || !editor_ram(pattern, PATTERN_SLOT + 4))
        return 0;
    const uint8_t *base = (const uint8_t *)(uintptr_t)pattern;
    if (base[PATTERN_MODE] > 1)
        return 0;
    unsigned offset = base[PATTERN_MODE] ? TRACK_BYTES * track + TRACK_LENGTH : PATTERN_LENGTH;
    int length = signed16(base + offset);
    return length > 0 && length <= TK_STEPS ? (unsigned)length : 0;
}

bool tk_split_grid(uint8_t track, bool step, TkCaptureGrid *grid)
{
    uint32_t pattern = tk_pattern_fw_selected();
    if (!grid || !pattern)
        return false;
    if (!step)
        return tk_capture_grid_position(pattern, track, grid);
    if (track != tk_midi_selected_track())
        return false;
    const volatile uint32_t *cursor = step_cursor(track);
    uint32_t position = cursor ? *cursor : TK_STEPS;
    if (position >= split_length(pattern, track))
        return false;
    *grid = (TkCaptureGrid){.step = (uint8_t)position};
    return true;
}

void tk_split_advance(uint8_t track, uint8_t step)
{
    unsigned length = split_length(tk_pattern_fw_selected(), track);
    if (step >= length)
        return;
    /* A held group owns one cursor move. Never undo a new step selection
     * or advance again if the stock handler already moved the cursor. */
    uint32_t sr = dkrt_irq_mask();
    volatile uint32_t *cursor = step_cursor(track);
    if (cursor && *cursor == step && tk_midi_selected_track() == track)
        *cursor = step + 1u < length ? step + 1u : 0;
    dkrt_irq_restore(sr);
}

static uintptr_t track_editor_for(uint8_t track)
{
    uintptr_t project = tk_fw_project();
    uint32_t editors = project ? tk_trig_pattern_editors((uint32_t)project) : 0;
    return editors ? tk_trig_track_editor(editors, track) : 0;
}

bool tk_split_native(uint8_t track, TkCaptureGrid grid, uint8_t pitch, uint8_t velocity,
                     uint64_t ticks)
{
    uint32_t pattern = tk_pattern_fw_selected();
    if (!pattern || track >= TK_TRACKS || pitch >= 128 || velocity >= 128 ||
        (!ticks && velocity && grid.step >= split_length(pattern, track)))
        return false;
    uintptr_t owner = track_editor_for(track);
    if (ticks)
        return tk_capture_write_native_length(owner, pattern, track, grid.step, pitch, ticks,
                                              false) == TK_CAPTURE_LENGTH_WRITTEN;
    return tk_capture_write_native_step(owner, pattern, track, grid, pitch, velocity,
                                        velocity != 0);
}

unsigned tk_progression_step_ticks(uint32_t pattern)
{
    unsigned master, local;
    if (!editor_ram(pattern, PATTERN_SLOT + 4) ||
        !progression_step_pulses((const uint8_t *)(uintptr_t)pattern, 0, &master, &local))
        return 0;
    return master * (TK_TICKS_PER_QUARTER / 24u);
}

unsigned tk_progression_length(uint32_t pattern)
{
    if (!editor_ram(pattern, PATTERN_SLOT + 4))
        return TK_STEPS;
    int length = signed16((const uint8_t *)(uintptr_t)pattern + PATTERN_LENGTH);
    return length > 0 && length < TK_STEPS ? (unsigned)length : TK_STEPS;
}

int tk_progression_fill_track(uint32_t pattern, uint8_t track, const TkPattern *progression,
                              unsigned every, bool level)
{
    if (!progression || progression->chord_count > TK_PATTERN_CHORDS || track >= TK_TRACKS ||
        !editor_ram(pattern, PATTERN_SLOT + 4) || tk_pattern_fw_selected() != pattern ||
        pp_transport_running())
        return TK_PROG_FILL_UNAVAILABLE;
    if (!progression->chord_count)
        return 0;

    const uint8_t *base = (const uint8_t *)(uintptr_t)pattern;
    const uint8_t *native = base + TRACK_BYTES * track;
    int master_length = signed16(base + PATTERN_LENGTH);
    int track_length = base[PATTERN_MODE] == 1 ? signed16(native + TRACK_LENGTH) : master_length;
    unsigned master_pulses, track_pulses;
    if (master_length <= 0 || master_length > 1024 || track_length <= 0 ||
        track_length > TK_STEPS || !steps_are_places(native) ||
        !progression_step_pulses(base, track, &master_pulses, &track_pulses))
        return TK_PROG_FILL_TIMING;

    if ((unsigned)master_length * master_pulses != track_length * track_pulses)
        return TK_PROG_FILL_TIMING;

    enum { FILLS = 48 };
    struct {
        TkCaptureGrid grid;
        uint8_t pitch;
        unsigned pulses;
    } fill[FILLS];
    unsigned count = 0;
    unsigned octave = tk_chord_view_root_base(track);
    unsigned length = (unsigned)master_length;
    unsigned limit = length < TK_STEPS ? length : TK_STEPS;
    for (unsigned position = progression->chords[0].step; position < limit; ++position) {
        const TkPatternChord *chord = tk_pattern_chord_at(progression, (uint8_t)position);
        bool change = chord->step == position;
        if (!change && !(every && position % every == 0))
            continue;
        /* A trig lasts to the next change or grid line, or to the pattern end. */
        unsigned end = position + 1;
        while (end < length && !(every && end % every == 0) &&
               !(end < TK_STEPS && tk_pattern_chord_exact(progression, (uint8_t)end)))
            ++end;
        unsigned start = position * master_pulses;
        if (start % track_pulses) {
            if (change)
                return TK_PROG_FILL_TIMING;
            continue;
        }
        unsigned step = start / track_pulses;
        TkStepAttachment attachment;
        if ((native[2u * step + 1u] & 3u) ||
            tk_pattern_step_attachment(progression, track, step, &attachment))
            continue;
        if (count == FILLS)
            return TK_PROG_FILL_UNAVAILABLE;
        unsigned pitch = octave + (level ? progression->chords[0].root : chord->root);
        fill[count].grid = (TkCaptureGrid){.step = step, .micro = 0};
        fill[count].pitch = pitch >= 128u ? pitch - 12u : pitch;
        fill[count].pulses = end * master_pulses - start;
        ++count;
    }
    if (!count)
        return 0;

    uintptr_t owner = track_editor_for(track);
    if (!editor_ram(owner, 0x40))
        return TK_PROG_FILL_UNAVAILABLE;

    uint8_t velocity = native[DEFAULT_VELOCITY];
    if (!velocity || velocity >= 128)
        velocity = 100;
    unsigned written = 0;
    while (written < count) {
        TkCaptureGrid grid = fill[written].grid;
        uint8_t pitch = fill[written].pitch;
        if (pp_transport_running() ||
            !tk_capture_write_native_step(owner, pattern, track, grid, pitch, velocity, true))
            break;
        uint64_t ticks = (uint64_t)fill[written].pulses * (TK_TICKS_PER_QUARTER / 24u);
        ++written;
        if (tk_capture_write_native_length(owner, pattern, track, grid.step, pitch, ticks, false) !=
            TK_CAPTURE_LENGTH_WRITTEN)
            break;
        if (written == count)
            return (int)count;
    }
    while (written) {
        --written;
        tk_capture_write_native_step(owner, pattern, track, fill[written].grid, fill[written].pitch,
                                     velocity, false);
    }
    return TK_PROG_FILL_UNAVAILABLE;
}

static bool decode(TkSequenceHit *hit, const uint8_t *table, const uint8_t *track, int head,
                   const uint8_t *fallback, bool midi)
{
    if (head < -1 || head >= NOTE_COUNT)
        return false;
    const uint8_t *record = head < 0 ? fallback : table + head * 6;
    uint8_t group = record[5];
    int root = inherited((int8_t)record[2], track[DEFAULT_PITCH]);
    for (unsigned visited = 0; visited < (midi ? 4u : 1u); ++visited) {
        if (record[5] != group)
            return true;
        int pitch = inherited((int8_t)record[2], track[DEFAULT_PITCH + visited]);
        int velocity = inherited((int8_t)record[3], track[DEFAULT_VELOCITY]);
        int8_t step_length = (int8_t)record[4];
        int length = inherited(step_length, track[DEFAULT_LENGTH]);
        bool enabled = !visited || pitch != 64;
        if (visited)
            pitch += root - 64;
        if (enabled && pitch >= 0 && pitch <= 127 && velocity > 0 && velocity <= 127 &&
            length >= 0 && length <= 127) {
            if (!hit->count)
                hit->inherited_length = step_length < 0;
            hit->notes[hit->count++] =
                (TkSequenceNote){(uint8_t)pitch, (uint8_t)velocity, (uint8_t)length};
        }
        if (!midi || head < 0)
            return true;
        head = signed16(table + NOTE_NEXT + 2 * head);
        if (head == -1)
            return true;
        if (head < 0 || head >= NOTE_COUNT)
            return false;
        record = table + head * 6;
    }
    return !midi || record[5] != group;
}

bool tk_sequence_native_play(uint32_t pattern, uint8_t track, uint8_t step, bool midi, TkSeed *seed)
{
    if (!tk_pattern_fw_note_step(pattern, track, step))
        return 0;
    const uint8_t *base = (const uint8_t *)(uintptr_t)pattern;
    const uint8_t *table = base + NOTE_TABLE;
    const uint8_t *data = base + TRACK_BYTES * track;
    int head = signed16(table + NOTE_HEAD + 2u * (TK_STEPS * track + step));
    const uint8_t fallback[6] = {track, step, 0xff, 0xff, 0xff, 0};
    TkSequenceHit hit = {0};
    if (!decode(&hit, table, data, head, fallback, midi) || !hit.count)
        return false;
    *seed = (TkSeed){.count = hit.count};
    for (uint8_t i = 0; i < hit.count; ++i) {
        TkSequenceNote note = hit.notes[i];
        seed->notes[i] =
            (TkSeedNote){.pitch = note.pitch,
                         .velocity = note.velocity,
                         .gate_ticks = 2u * (uint64_t)tk_seq_length_table[note.length]};
    }
    return true;
}

uint8_t tk_sequence_native_pitches(uint32_t pattern, uint8_t track, uint8_t step, bool midi,
                                   uint8_t pitches[4])
{
    TkSeed seed;
    if (!tk_sequence_native_play(pattern, track, step, midi, &seed))
        return 0;
    for (uint8_t i = 0; i < seed.count; ++i)
        pitches[i] = seed.notes[i].pitch;
    return seed.count;
}

static bool end_stock(uint8_t source, TkSequenceHit *hit)
{
    hit->count = 0;
    tk_sequence_offer(source, hit);
    return false;
}

/* The stock audio callback skips an event whose source is below the source of the note that
 * holds its track (DTII 1.17 0x4002e284): a key held on the keyboard silences the pattern's
 * trigs of that track. The track keyboard sends its notes as keyboard notes (source 2), so
 * one that lasts into the next trig would silence that trig too. `seed_hold` is the
 * pitch + 1 of such a note while it holds its own track; the pattern's events then go on as
 * if no key were held. A key that the player holds still silences the pattern. */
static volatile uint8_t seed_expect[TK_TRACKS], seed_hold[TK_TRACKS];

void tk_fw_seq_seed_expect(uint8_t track, uint8_t pitch)
{
    if (track < TK_TRACKS)
        seed_expect[track] = (uint8_t)(pitch + 1u);
}

/* Every keyboard event of a track passes here just before stock handles it. */
static void seed_hold_edge(const uint32_t *event, uint8_t track)
{
    uint8_t key = (uint8_t)(((const uint8_t *)(event + 9))[2] + 1u);
    if (event[1] == 1 && seed_expect[track] == key) {
        seed_expect[track] = 0;
        seed_hold[track] = key;
    } else if (event[1] == 1 || (event[1] == 2 && seed_hold[track] == key)) {
        seed_hold[track] = 0; /* Another keyboard note took the track, or the note ended. */
    }
}

static void canopy_manual_retrig(const uint32_t *event, uint8_t track)
{
    uint32_t id = tk_service_manual_retrig_id(track);
    const uint8_t *note = (const uint8_t *)(event + 9);
    if (!id || note[2] > 127 || !note[3] || note[3] > 127)
        return;
    TkSequenceHit hit = {.track = track,
                         .count = 1,
                         .retrig = TK_RETRIG_MANUAL,
                         .retrig_id = id,
                         .notes = {{note[2], note[3], 0}}};
    tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit);
}

static void canopy_sequence_retrig(const uint32_t *event, uint8_t track)
{
    uintptr_t pattern = sequence_retrig[track].pattern;
    if (!pattern || event[7] != pattern + NOTE_TABLE || event[0xb] != pattern + track * TRACK_BYTES)
        return;
    TkSequenceHit hit = {.pattern = pattern,
                         .track = track,
                         .step = sequence_retrig[track].step,
                         .retrig = TK_RETRIG_SEQUENCE};
    if (!decode(&hit, (const uint8_t *)(uintptr_t)event[7], (const uint8_t *)(uintptr_t)event[0xb],
                (int32_t)event[8], (const uint8_t *)(event + 9), false) ||
        !hit.count)
        return;
    /* The stock repeat handler applies its signed VFAD times the Q31
     * retrig phase to the note velocity. Shift the phase first to keep
     * the product in 32 bits; the result is in whole MIDI velocity units. */
    int32_t fade = (int32_t)event[0x13];
    if (fade >= -128 && fade <= 126) {
        uintptr_t phase_address =
            literal(tk_seq_retrig_state_lit) + track * RETRIG_STATE_BYTES + RETRIG_VELOCITY_PHASE;
        uint32_t phase = *(const volatile uint32_t *)phase_address;
        hit.velocity_delta = (int8_t)((fade * (int32_t)(phase >> 8)) >> 23);
    }
    tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit);
}

static void canopy_live_shadow(const uint32_t *event, uint8_t track, uint8_t ticket)
{
    const uint32_t flags = event[0xe];
    const uint8_t *note = (const uint8_t *)(event + 9);
    if (note[2] > 127)
        return;
    if (!(flags & NATIVE_RETRIG_COPY)) {
        if (event[1] == 2 || (event[1] == 1 && (flags & NATIVE_NOTE_ON)))
            tk_service_live_shadow_due(track, ticket, note[2], event[1] == 1);
        return;
    }
    if (event[1] != 1 || !(flags & NATIVE_NOTE_ON) || !note[3] || note[3] > 127)
        return;
    TkSequenceHit hit = {.track = track,
                         .count = 1,
                         .retrig = TK_RETRIG_LIVE,
                         .retrig_id = ticket,
                         .notes = {{note[2], note[3], 0}}};
    tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit);
}

static bool audio_due(const uint32_t *event)
{
    const uint32_t flags = event[0xe];
    /* The audio builder uses type 0 for heap events and type 1 for a
     * cached record. Only a verified START copy can admit the latter. */
    if (event[0] > 1 || event[4] >= TK_TRACKS)
        return false;
    uint8_t track_index = (uint8_t)event[4];
    bool canopy = tk_canopy_routed(track_index);
    uint32_t tag = event[0x19];
    if (canopy && event[5] == 2 && (tag & 0xffffff00u) == TK_CANOPY_SHADOW_TAG && (uint8_t)tag) {
        canopy_live_shadow(event, track_index, (uint8_t)tag);
        return false;
    }
    if (event[1] != 1 || !(flags & NATIVE_NOTE))
        return false;
    if (canopy && (event[5] == 1 || event[5] == 2) && (flags & NATIVE_NOTE_ON))
        tk_service_live_shadow_clear(track_index, event[5] == 1);
    if (event[5] != 1) {
        if (canopy && event[5] == 2 &&
            (flags & (NATIVE_NOTE_ON | NATIVE_PANEL)) == (NATIVE_NOTE_ON | NATIVE_PANEL))
            canopy_manual_retrig(event, track_index);
        return false;
    }
    if (canopy && (flags & NATIVE_RETRIG_COPY)) {
        if (flags & NATIVE_NOTE_ON)
            canopy_sequence_retrig(event, track_index);
        return false;
    }
    bool reserved = tk_pool_fw_reserved(track_index);
    if (reserved && !event[0])
        return true;
    TkSequenceHit hit;
    if (!take(event, track_index, event[7], event[0xb], event[0] == 1, &hit) &&
        (!(flags & NATIVE_NOTE_ON) ||
         !take_progression_start(track_index, event[7], event[0xb], (int32_t)event[8], &hit)))
        return false;
    if (reserved)
        return true;
    const uint8_t *track = (const uint8_t *)(uintptr_t)event[0xb];
    hit.parameters_only = !(flags & NATIVE_NOTE_ON);
    if (hit.parameters_only && canopy)
        return false;
    if (canopy)
        sequence_retrig[track_index].pattern = 0;
    if (!hit.parameters_only && !tk_sequence_wants_seed(hit.pattern, hit.track, hit.step))
        return end_stock(TK_SEQUENCE_AUDIO, &hit);
    hit.audio.sound = event[0x10] ? event[0x10] : event[0xf];
    if ((relay_tracks & (1u << hit.track)) && !tk_native_relay_sound(hit.audio.sound))
        return hit.parameters_only ? false : end_stock(TK_SEQUENCE_AUDIO, &hit);
    int8_t pool = (int8_t)track[SOUND_LOCKS + hit.step];
    if (pool >= 0)
        hit.audio.pool_sound = (uint8_t)pool + 1u;
    hit.audio.flags =
        flags & ~NATIVE_RETRIG; /* A generated native note never starts another repeat chain. */
    if (!hit.parameters_only && !hit.audio.sound)
        return end_stock(TK_SEQUENCE_AUDIO, &hit);
    const uint32_t *locks = (const uint32_t *)(uintptr_t)event[0x15];
    if (locks) {
        uint32_t count = locks[2];
        if (count > TK_NATIVE_LOCKS_PER_HIT)
            return hit.parameters_only ? false : end_stock(TK_SEQUENCE_AUDIO, &hit);
        hit.audio.count = (uint8_t)count;
        const uint16_t *values = (const uint16_t *)(locks + 5);
        for (uint32_t i = 0; i < count; ++i, values += 4) {
            if (values[0] >= TK_NATIVE_LOCKS_PER_HIT)
                return hit.parameters_only ? false : end_stock(TK_SEQUENCE_AUDIO, &hit);
            hit.audio.locks[i] = (TkSequenceLock){.parameter = values[0], .value = values[1]};
        }
    }
    if (hit.parameters_only) {
        if (hit.audio.count)
            tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit);
        return false; /* Stock still applies the automation at its due time. */
    }
    if (!decode(&hit, (const uint8_t *)(uintptr_t)event[7], track, (int32_t)event[8],
                (const uint8_t *)(event + 9), false) ||
        !hit.count || !tk_sequence_offer(TK_SEQUENCE_AUDIO, &hit))
        return end_stock(TK_SEQUENCE_AUDIO, &hit);
    if (canopy && (flags & NATIVE_RETRIG)) {
        sequence_retrig[track_index].pattern = hit.pattern;
        sequence_retrig[track_index].step = hit.step;
    }
    ++tk_sequence_audio_hits;
    if (hit.audio.count)
        ++tk_sequence_audio_locked_hits;
    /* Native CANOPY dispatch still applies the stock AMP/filter/FX locks.
     * Its instrument event adapter discards stock key events while the
     * shared keyboard owns note generation. */
    return !canopy;
}

/* `masked` is set for an event that the stock priority check would skip. The result tells
 * the hook what to do: 0 leaves the event to stock, which skips a masked one; 1 skips it;
 * 2 lets a masked one go on. */
int tk_fw_seq_audio_due(const uint32_t *event, uint32_t masked)
{
    if (event[0] > 1 || event[4] >= TK_TRACKS)
        return 0;
    uint8_t track = (uint8_t)event[4];
    if (!masked) {
        if (event[5] == 2)
            seed_hold_edge(event, track);
        return audio_due(event);
    }
    if (event[5] != 1 || !seed_hold[track] || tk_canopy_routed(track))
        return 0;
    return audio_due(event) ? 1 : 2;
}

int tk_fw_seq_midi_due(const uint32_t *event, int32_t channel)
{
    if (event[3] != 1 || event[0xd] != 1 || (event[4] & 0x81u) != 0x81u)
        return false;
    ++tk_sequence_midi_info[1];
    TkSequenceHit hit;
    if (!take(event, event[2], event[5], event[0xb], false, &hit) &&
        !take_progression_start(event[2], event[5], event[0xb], (int32_t)event[6], &hit))
        return false;
    ++tk_sequence_midi_info[2];
    if (channel < 0 || channel > 15 || !tk_sequence_wants_seed(hit.pattern, hit.track, hit.step))
        return end_stock(TK_SEQUENCE_MIDI, &hit);
    ++tk_sequence_midi_info[3];
    /* Controller locks are already applied. The downstream native worker
     * still applies the track and global MIDI transpositions to each pitch. */
    if (!decode(&hit, (const uint8_t *)(uintptr_t)event[5], (const uint8_t *)(uintptr_t)event[0xb],
                (int32_t)event[6], (const uint8_t *)(event + 9), true) ||
        !hit.count)
        return end_stock(TK_SEQUENCE_MIDI, &hit);
    ++tk_sequence_midi_info[4];
    if (!tk_sequence_offer(TK_SEQUENCE_MIDI, &hit))
        return end_stock(TK_SEQUENCE_MIDI, &hit);
    ++tk_sequence_midi_hits;
    return true;
}

void tk_sequence_poll(uint32_t pattern, bool running)
{
    uint32_t audio_solo = read32(tk_seq_audio_solo_lit);
    uint32_t midi_solo = read32(tk_seq_midi_solo_lit);
    uint16_t audio_muted = (uint16_t)(audio_solo ? ~audio_solo : read32(tk_seq_audio_mute_lit));
    uint16_t midi_muted = (uint16_t)(midi_solo ? ~midi_solo : read32(tk_seq_midi_mute_lit));
    uint16_t muted = (uint16_t)((audio_muted & ~midi_tracks) | (midi_muted & midi_tracks));
    uint32_t sr = dkrt_irq_mask();
    TkSequenceQueueEnds ends = tk_sequence_queue_ends();
    bool current = pp_transport_running() != 0;
    dkrt_irq_restore(sr);
    if (current == running)
        tk_sequence_drain_through(pattern, running, muted, tk_seq_length_table, ends);
}

void tk_sequence_set_midi(uint8_t track, bool midi)
{
    if (track >= TK_TRACKS)
        return;
    uint16_t bit = (uint16_t)(1u << track);
    if (midi)
        midi_tracks |= bit;
    else
        midi_tracks &= (uint16_t)~bit;
}

void tk_sequence_set_relay(uint8_t track, bool relay)
{
    if (track >= TK_TRACKS)
        return;
    uint16_t bit = (uint16_t)(1u << track);
    if (relay)
        relay_tracks |= bit;
    else
        relay_tracks &= (uint16_t)~bit;
}
