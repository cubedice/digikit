/* core/dsp-link: the ColdFire end of the code channel (docs/findings/31-dsp-link.md).
 *
 * The block-frame sender (an interrupt handler, 1500 times a second) calls the driver with the frame: dl_frame_hook (tramp.s)
 * replaces that call, runs dl_tick and continues in the stock driver with the same arguments. The driver builds a PUSHR
 * queue of 4 bytes per frame halfword (a command halfword, then the data halfword) and starts the DMA at its end, from the
 * words the caller prepared. Only `len` bytes of the 0xabc are data; the data halves of the entries behind them are never
 * written by any stock code, and the DSP's receive DMA stores them in its ring (finding 23, S4b). dl_tick writes a chunk
 * into those halves before the driver runs, and reads the DSP's acknowledgement from the record copy the driver made
 * from the previous reply.
 *
 * A transfer is a run of chunks, each carrying its own destination (idx, off), checked by the DSP, which takes them in
 * order. The sender keeps up to WINDOW chunks in flight and goes back to the first one not taken when the acknowledgement
 * stalls. Format and the DSP side: src/dsp/dsp-link.inc.
 *
 * Interface for the runtime (C ABI, no struct results):
 *   int dl_send(u32 dst_l2, const void *buf, u32 len);   0 started; -1 busy; -2 bad request or exhausted identity counter
 *   int dl_send_win(u32 win, u32 dst_word, const void *buf, u32 len);   the same into window `win` (1: the voices registry, 2: the effect rows of core/fx, 3: the stats control words, only the runtime
 *       sends them, 4: the optional V2 registration data of core/instrument-registry),
 *       5: the module buffers, see dl_send_buf), the destination in words from the start of the window; the DSP checks it against the window's
 *       size (status 3)
 *   int dl_send_buf(u32 buf, u32 word, const void *src, u32 len, u32 *ticket);   a tagged send into window 5, the module buffers: `buf` is the
 *       number of the caller's own buffer (the extern `link_buffers.<id>.index` of its `[[entry]] registry = "link_buffers"`), `word` the first
 *       word written in it; -2 when the buffer number or the words are outside what the window can address (32 buffers of 4096 words)
 *   int dl_poll(DlStatus *st);                           the state (DL_IDLE, DL_BUSY, DL_DONE, DL_ERROR), and *st filled
 *   int dl_send_tagged(u32 win, u32 dst, const void *buf, u32 len, u32 *ticket); returns the accepted identity
 *   int dl_poll_tagged(u32 ticket, DlStatus *st); -1 mismatch; 0 pending; 1 terminal and END frames drained
 *   int dl_claim(u32 *lease); 0 acquired; -1 busy; -2 null output/exhausted counter
 *   int dl_release(u32 lease); 0 released; -1 not drained; -2 stale/zero lease
 *   int dl_send_owned(u32 lease, u32 win, u32 dst, const void *buf, u32 len, u32 *ticket);
 *   int dl_diag(u32 *out, u32 n);                        the DSP's diagnostic words of the last block (layout: README.md and
 *       src/dsp/dsp-link.inc); returns the number of words written (at most n, at most DL_DG_WORDS), -1 when the image has no record
 *       address, -2 when the reply carries no diagnostic block (core/dsp-voice absent from the image, or the DSP halted
 *       before it ran: the heartbeat words of an earlier call stop moving, the block stays in the record copy)
 *   The one per-block callback of a module is set with dk_dsp_link_set_tick (below): `void cb(const volatile u16 *rec)` (NULL: off), called from dl_tick
 *       with the copy of the previous reply, in the block interrupt. It must be a short C function with no allocation and no logging. Off costs one pointer test.
 *   void dl_tick_cb_drop(u32 lo, u32 hi);   the runtime calls it after a module's fini: clears the callback when it points into [lo, hi)
 *   void dl_stats_hook(u32 (*cb)(u32 tag, u32 a, u32 b));   the runtime's feed of the DSP stats pages (P8d): dl_tick calls it for every reply whose
 *       acknowledgement slot holds a page of the stats window (tag magic DL_STATS_MAGIC, src/dsp/dsp-link.inc). Set by the runtime while the counters run and cleared when they stop or their owner is gone (with stats off the slot holds stock data); off costs one pointer test per block.
 * dst_l2 is a byte address in window 0 of the DSP: the reserved area (_dl_area; DL_AREA_BYTES - DL_SLOT_WORDS * 4 long) or the slot block of the hook stubs (DL_SLOT_WORDS words directly
 * below _dl_area, which a write may not leave), 4-aligned; len is a multiple of 4;
 * buf must stay valid until the state is DL_DONE or DL_ERROR. DL_DONE means the DSP has taken every chunk, has the bytes
 * in L2 and has invalidated its instruction caches. */

#include <stdint.h>

/* The opaque handle types of the service imports (sdk/sdk.toml [handle]); <dk/gen/imports.h> is not included: it also declares the old import names with the SDK's integer types. */
typedef struct dk_module_ctx dk_module_ctx;
typedef struct dk_dsp_link dk_dsp_link;

#include "dl-limits.h"

typedef unsigned int u32;
typedef unsigned short u16;
typedef unsigned char u8;

#define DL_MAGIC 0xD15Cu
#define DL_ACK_MAGIC 0xA5D1u
#define DL_ACK_OFF 0x60u
#define DL_DG_MAGIC 0xD1A6u /* low half of diagnostic word 0; the high half is the word count */
#define DL_DG_WORDS 32u
#define DL_STATS_MAGIC                                                                             \
    0x57A7u /* low half of the tag word of a stats page in the acknowledgement slot */
/* The largest area the 17-bit offset reaches (generated, sdk.toml); the DSP knows the real size (status 3). */
#define DL_AREA_BYTES DL_AREA_MAX_BYTES
/* DL_SLOT_WORDS (generated, sdk.toml [dsp.slots]): window 0 words 0 to DL_SLOT_WORDS - 1 are the slot block, the next word is the first word of the area. */
#define DL_WINDOW 12u
/* The last window: 5, the module buffers (4 is the V2 registration data). Their numbers need a third bit, bit 29 of the header word, which
 * windows 0 to 3 leave clear (write_chunk, src/dsp/dsp-link.inc); idx keeps the 13 bits below it. */
#define DL_WIN_LAST 5u
/* Window 5: bits 12-16 of the destination are the buffer, bits 0-11 the word in it (src/dsp/dsp-link.inc). */
#define DL_WIN_BUFS 5u
#define DL_BUFS_MAX 32u
#define DL_BUF_WORDS 4096u
/* A transfer has at most 2^13 chunks. The most a device needs: the whole DT2 area (131072 words) in chunks of 17 words, the smallest DT2 chunk (every
 * frame provider in the image), is 7711; the DN2 area (81920 words) in its 12-word chunks is 6827. */
#define DL_MAX_CHUNKS 8192u
#define DL_STALL_FRAMES 900u /* 0.6 s without progress */
#define DL_END_FRAMES 6u
#define DL_POSITION_WORDS                                                                          \
    16u /* optional DT2 per-frame sideband; never part of a code-channel chunk */
#define DL_INSTRUMENT_WORDS 32u /* immediately before position; paired with the DSP-side limit */
#define DL_LOCK_WORDS 18u       /* optional note-locked sideband before instrument packet */
#define DL_PHRASE_WORDS 64u     /* fixed suffix before all three existing providers */
#define DL_RELAY_WORDS 20u
/* the track keyboard's stock-chord shape word, then its pool map (4) */
#define DL_TRACK_POOL_WORDS 5u
/* core/rattle's update (docs/findings/388-rattle-frame-region.md): tail word 18 (ring byte 0x84c), the last word of the chunk area
 * that the track keyboard's geometry leaves, and the pad halfword before the tail (frame entry e0 - 1, wire halfword 0x401), which
 * no stock code writes. The chunk area keeps 18 words: CANOPY's glide frame while the link is idle, a chunk of 15 payload words
 * while a transfer runs. */
#define DL_RATTLE_WORD 18u

#define DL_IDLE 0u
#define DL_BUSY 1u
#define DL_DONE 2u
#define DL_ERROR 3u
#define DL_START 4u /* internal: dl_send has filled the request; the next tick starts it */

#define DL_E_RANGE 3u /* the DSP refused the destination (its status 3) */
#define DL_E_TIMEOUT 100u
#define DL_E_GEOMETRY 101u
#define DL_E_RESET 102u

typedef struct DlStatus {
    u32 state;
    u32 err;
    u32 nchunks; /* chunks of the transfer (known after the first tick) */
    u32 acked;   /* chunks the DSP has taken */
    u32 sent;    /* chunks written into frames, resends included */
    u32 resent;  /* times the sender went back */
    u32 nerr;    /* chunks the DSP dropped for a bad check */
} DlStatus;

/* The state of the sender. Offsets are read and written by tests (tools/patchkit/pk_dsplink.py): keep the order. */
typedef struct DlLink {
    volatile u32 state;
    u32 err;
    u32 buf;     /* address of the bytes */
    u32 dst_off; /* destination, words from the start of _dl_area */
    u32 nwords;
    u32 xid;
    u32 cap; /* payload words per chunk (from the frame geometry) */
    u32 nchunks;
    u32 acked;
    u32 next;
    u32 stall;
    u32 since;
    u32 sent;
    u32 resent;
    u32 nerr;
    u32 ending;
    u32 dirty;
    u32 win; /* the window of the transfer (appended: the order of the fields above is read by tests) */
    u32 serial;       /* nonzero accepted-request identity; never wraps within a boot */
    u32 lease;        /* exclusive UI-task transaction owner, 0 permits legacy starts */
    u32 lease_serial; /* nonwrapping boot-local ownership generation */
    u32 revoked;      /* sticky reset after link use; no completion/drainage claim */
    u32 pad[2];       /* 96 bytes: whole 16-byte cache lines, no code shares a written line */
} DlLink;

DlLink dl_link __attribute__((aligned(16)));

/* The per-block callback of a probe module (dk_dsp_link_set_tick); 0 = none. */
static void (*volatile dl_tick_cb)(const volatile u16 *rec);

/* The runtime's feed of the stats pages (dl_stats_hook); 0 = none. */
static u32 (*volatile dl_stats_cb)(u32 tag, u32 a, u32 b);

void dl_stats_hook(u32 (*cb)(u32, u32, u32))
{
    dl_stats_cb = cb;
}

void dl_tick_cb_drop(u32 lo, u32 hi)
{
    u32 a = (u32)dl_tick_cb;
    if (a >= lo && a < hi)
        dl_tick_cb = 0;
}

extern char _dl_area[]; /* the DSP object's reserved area (a DSP address) */
extern volatile u32
    dl_tx_lit; /* the literal of the driver's `lea tx_queue,a0`: the queue's address */
extern volatile u32
    dl_rec_lit; /* the literal of the handler's first `pea`: the address of the reply record copy (dl_diag) */
/* A direct optional patchkit symbol, zero without core/pattern-position. Weak keeps the compiler's null check.
 * The callback writes exactly DL_POSITION_WORDS at the supplied halfword entry; it cannot wait or allocate. */
extern void pp_write_frame(u32 tx_queue, u32 suffix_entry) __attribute__((weak));
/* A persistent-instrument provider requires pattern-position and supplies its
 * matching DSP reply symbol. No waits/allocations; called from the frame ISR. */
extern void instrument_write_frame(u32 tx_queue, u32 entry, const volatile u16 *rec,
                                   const volatile u16 *frame) __attribute__((weak));
extern void instrument_write_lock_frame(u32 tx_queue, u32 entry) __attribute__((weak));
extern void ip_write_glide_frame(u32 tx_queue, u32 entry) __attribute__((weak));
extern void phrase_write_frame(u32 tx_queue, u32 entry, const volatile u16 *rec)
    __attribute__((weak));
/* core/loop-control: reads the loop effect's status from the reply copy, every block. It only reads. */
extern void loop_reply_frame(const volatile u16 *rec) __attribute__((weak));
extern void relay_reply_frame(const volatile u16 *rec) __attribute__((weak));
extern void relay_write_frame(u32 queue, u32 entry) __attribute__((weak));
extern void tk_pool_link_write(u32 queue, u32 entry) __attribute__((weak));
extern void tk_pool_link_reply(const volatile u16 *rec) __attribute__((weak));
/* core/rattle: one track's update a block, in the pad halfword (entry `pad`) and tail word 18 (entries `word`, `word` + 1). It
 * writes those three data halfwords every block and nothing else. */
extern void rattle_write_frame(u32 queue, u32 pad, u32 word) __attribute__((weak));

static u32 word_at(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void put_half(u32 tx, u32 entry, u32 v)
{
    *(volatile u16 *)(tx + 4u * entry + 2u) = (u16)v;
}

/* word j of the tail, which starts at frame entry e0 */
static void put_word(u32 tx, u32 e0, u32 j, u32 v)
{
    put_half(tx, e0 + 2u * j, v & 0xffffu);
    put_half(tx, e0 + 2u * j + 1u, v >> 16);
}

/* Leases cover entire transactions, including idle gaps awaiting a DSP reply.
 * All producer calls remain serialized on the UI task. The ISR never claims,
 * releases or changes ownership; a timeout does not implicitly release it. */
static int can_send(u32 lease)
{
    DlLink *l = &dl_link;
    u32 st = l->state;
    if (l->revoked)
        return -2;
    if (lease != l->lease)
        return lease ? -2 : -1;
    if (st == DL_BUSY || st == DL_START || l->ending)
        return -1;
    return 0;
}

int dl_claim(u32 *lease)
{
    DlLink *l = &dl_link;
    if (!lease || l->revoked || l->lease_serial == 0xffffffffu)
        return -2;
    if (l->lease || can_send(0))
        return -1;
    l->lease_serial++;
    l->lease = l->lease_serial;
    *lease = l->lease;
    return 0;
}

int dl_release(u32 lease)
{
    DlLink *l = &dl_link;
    if (l->revoked || !lease || lease != l->lease)
        return -2;
    if (can_send(lease))
        return -1;
    l->lease = 0;
    return 0;
}

/* Called with interrupts masked before DSP reset assertion. Cold boot before
 * any use is harmless. Preserve the source/lease/identity and never manufacture
 * a terminal drained result: a frame already owned by DMA may still exist. */
void dl_reset_begin(void)
{
    DlLink *l = &dl_link;
    if (!l->revoked && (l->serial || l->lease_serial)) {
        l->revoked = 1;
        l->err = DL_E_RESET;
        l->state = DL_BUSY;
    }
}

/* MCF54418RM rev 5, chapters 19 and 40. Called with CPU interrupts masked.
 * Revocation prevents the periodic driver from rearming channels 28/29. DMA
 * itself is asynchronous: disabling requests does not cancel a current minor
 * loop, and HALT takes effect after the current serial frame. Never flush the
 * FIFOs until both engines report stopped. State 2 is terminal: hold DSP reset.
 * [state, polls, old MCR, old SR, old RX CSR, old TX CSR, final SR, final CSRs]. */
volatile u32 dl_reset_hw[8];
int dl_reset_quiesce_regs(volatile u32 *mcr, volatile u32 *sr, volatile u8 *cerq, volatile u16 *rx,
                          volatile u16 *tx)
{
    u32 i, status, channels;
    if (!dl_link.revoked)
        return 0;
    if (dl_reset_hw[0])
        return (int)dl_reset_hw[0];
    dl_reset_hw[2] = *mcr;
    dl_reset_hw[3] = *sr;
    dl_reset_hw[4] = *rx;
    dl_reset_hw[5] = *tx;
    *cerq = 28;
    *cerq = 29;
    *mcr = *mcr | 1u; /* HALT; preserve configuration */
    for (i = 0; i < 65536u; ++i) {
        status = *sr;
        channels = (u32)*rx | (u32)*tx;
        channels |= ((u32)rx[-5] | rx[-1] | tx[-5] | tx[-1]) & 0x8000u;
        dl_reset_hw[1] = i + 1;
        dl_reset_hw[6] = status;
        dl_reset_hw[7] = channels;
        /* START or ACTIVE, plus unexpected scatter/gather or major/minor linking:
         * this path supports only the stock independent DSPI descriptors. */
        if (!(status & 0x40000000u) && !(channels & 0x8071u)) {
            *mcr = *mcr | 0xc00u; /* CLR_TXF | CLR_RXF while halted */
            dl_reset_hw[0] = 1;
            return 1;
        }
    }
    dl_reset_hw[0] = 2;
    return 2;
}

int dl_reset_quiesce(void)
{
    return dl_reset_quiesce_regs((volatile u32 *)0xec038000u, (volatile u32 *)0xec03802cu,
                                 (volatile u8 *)0xfc044019u, (volatile u16 *)0xfc04539eu,
                                 (volatile u16 *)0xfc0453beu);
}

static int send_area(u32 lease, u32 dst_l2, const void *buf, u32 len)
{
    u32 lo = (u32)_dl_area;
    DlLink *l = &dl_link;
    int ready = can_send(lease);
    if (ready)
        return ready;
    /* window 0 is the slot block (DL_SLOT_WORDS words directly below _dl_area) and then the area; one transfer stays inside one of the two (the DSP refuses a chunk that
     * crosses word 16) */
    u32 slots = lo - 4u * DL_SLOT_WORDS;
    if ((dst_l2 & 3u) || (len & 3u) || len == 0u || dst_l2 < slots || buf == 0)
        return -2;
    if (dst_l2 < lo ? len > lo - dst_l2
                    : dst_l2 - lo >= DL_AREA_BYTES - 4u * DL_SLOT_WORDS ||
                          len > DL_AREA_BYTES - 4u * DL_SLOT_WORDS - (dst_l2 - lo))
        return -2;
    if (l->serial == 0xffffffffu)
        return -2;
    l->serial++;
    l->win = 0;
    l->buf = (u32)buf;
    l->dst_off = (dst_l2 - slots) >> 2;
    l->nwords = len >> 2;
    l->err = 0;
    l->acked = 0;
    l->nerr = 0;
    l->state = DL_START; /* last: the tick takes the request only now */
    return 0;
}

static int send_window(u32 lease, u32 win, u32 dst_word, const void *buf, u32 len)
{
    DlLink *l = &dl_link;
    int ready = can_send(lease);
    if (ready)
        return ready;
    if (win == 0u || win > DL_WIN_LAST || (len & 3u) || len == 0u ||
        dst_word >= DL_AREA_MAX_WORDS || buf == 0)
        return -2;
    if (l->serial == 0xffffffffu)
        return -2;
    l->serial++;
    l->win = win;
    l->buf = (u32)buf;
    l->dst_off = dst_word;
    l->nwords = len >> 2;
    l->err = 0;
    l->acked = 0;
    l->nerr = 0;
    l->state = DL_START;
    return 0;
}

int dl_send(u32 dst_l2, const void *buf, u32 len)
{
    return send_area(0, dst_l2, buf, len);
}

int dl_send_win(u32 win, u32 dst_word, const void *buf, u32 len)
{
    return send_window(0, win, dst_word, buf, len);
}

/* Same request identity and poll API as tagged sends. No unowned fallback:
 * a stale lease cannot enter a later owner's transaction, even while idle. */
int dl_send_owned(u32 lease, u32 win, u32 dst, const void *buf, u32 len, u32 *ticket)
{
    int result;
    if (!lease || !ticket)
        return -2;
    result = win == 0u ? send_area(lease, dst, buf, len) : send_window(lease, win, dst, buf, len);
    if (result == 0)
        *ticket = dl_link.serial;
    return result;
}

int dl_poll(DlStatus *s)
{
    DlLink *l = &dl_link;
    u32 st = l->state;
    if (l->revoked || st == DL_START)
        st = DL_BUSY;
    s->state = st;
    s->err = l->err;
    s->nchunks = l->nchunks;
    s->acked = l->acked;
    s->sent = l->sent;
    s->resent = l->resent;
    s->nerr = l->nerr;
    return (int)st;
}

/* Single UI-task producer, like dl_send. All accepted requests, including legacy
 * ones, consume an identity. Rejection leaves the caller's ticket untouched.
 * Window 0 takes an L2 byte address; other windows take a word offset. */
int dl_send_tagged(u32 win, u32 dst, const void *buf, u32 len, u32 *ticket)
{
    int result;
    if (!ticket)
        return -2;
    result = win == 0u ? dl_send(dst, buf, len) : dl_send_win(win, dst, buf, len);
    if (result == 0)
        *ticket = dl_link.serial;
    return result;
}

/* A tagged send into the caller's own buffer of window 5 (the registry `link_buffers` of module.toml). The DSP checks the buffer number and
 * the end of the write against the image's table (status 3); here only what the destination field can carry. */
int dl_send_buf(u32 buf, u32 word, const void *src, u32 len, u32 *ticket)
{
    if (buf >= DL_BUFS_MAX || word >= DL_BUF_WORDS || len > 4u * (DL_BUF_WORDS - word))
        return -2;
    return dl_send_tagged(DL_WIN_BUFS, buf << 12 | word, src, len, ticket);
}

/* -1: stale/zero identity or null output (output untouched); 0: pending;
 * 1: this request is terminal AND its END frames have drained. Inspect s->state
 * to distinguish DONE from ERROR. This proves link drainage, not row lifecycle.
 * The UI task serializes starts/polls; the ISR may only advance the current job.
 * A timeout in the caller must not be treated as a drained return here. */
int dl_poll_tagged(u32 ticket, DlStatus *s)
{
    int state;
    if (!ticket || ticket != dl_link.serial || !s)
        return -1;
    state = dl_poll(s);
    return !dl_link.revoked && (state == DL_DONE || state == DL_ERROR) && dl_link.ending == 0u;
}

/* Record byte offset of diagnostic word j: slot row 1 + j / 2 (0x1c + 0x54 row), +0x44 for even j, +0x48 for odd j (words 14 and 15 are in row 8, 16 and 17 in row 9, 22 and 23 in row 12, 24 and 25 in row 13, 30 and 31 in row 16). */
static u32 diag_off(u32 j)
{
    return 0x1cu + 0x54u * (1u + j / 2u) + ((j & 1u) ? 0x48u : 0x44u);
}

int dl_diag(u32 *out, u32 n)
{
    const volatile u16 *rec = (const volatile u16 *)dl_rec_lit;
    u32 j, w0, count;
    if (!rec)
        return -1;
    w0 = (u32)rec[diag_off(0) / 2u] | ((u32)rec[diag_off(0) / 2u + 1u] << 16);
    if ((w0 & 0xffffu) != DL_DG_MAGIC)
        return -2;
    count = w0 >> 16;
    if (count > DL_DG_WORDS)
        count = DL_DG_WORDS;
    if (count > n)
        count = n;
    for (j = 0; j < count; j++) {
        u32 h = diag_off(j) / 2u;
        out[j] = (u32)rec[h] | ((u32)rec[h + 1u] << 16);
    }
    return (int)count;
}

static void finish(DlLink *l, u32 state, u32 err)
{
    l->err = err;
    l->state = state;
    l->ending = DL_END_FRAMES; /* END chunks tell the DSP to stop acknowledging */
}

static void write_chunk(DlLink *l, u32 tx, u32 e0, u32 idx, int end)
{
    u32 cap = l->cap;
    u32 first = idx * cap;
    u32 n = end ? 0u : l->nwords - first;
    u32 w0, w1, s1, s2, j;
    const u8 *p;
    if (n > cap)
        n = cap;
    /* bits 30-31 the window's low two bits, bit 29 its third: windows 0 to 3 are encoded as with a two-bit field */
    w0 = DL_MAGIC | (idx << 16) | ((l->win & 3u) << 30) | ((l->win >> 2) << 29);
    w1 = end ? (1u << 26)
             : ((l->dst_off + first) | (n << 17) | ((idx + 1u == l->nchunks) ? (1u << 25) : 0u));
    w1 |= l->xid << 27;
    s1 = w0 + w1;
    s2 = w0 + s1;
    put_word(tx, e0, 0, w0);
    put_word(tx, e0, 1, w1);
    p = (const u8 *)l->buf + 4u * first;
    for (j = 0; j < n; j++) {
        u32 w = word_at(p + 4u * j);
        s1 += w;
        s2 += s1;
        put_word(tx, e0, 2u + j, w);
    }
    put_word(tx, e0, 2u + n, s1 ^ s2);
}

/* Called before the stock driver, with its arguments: len = data bytes, src = the data, reclen = frame bytes,
 * rec = the copy of the DSP's previous reply. Interrupt context. */
void dl_tick(int len, const u16 *src, int reclen, const volatile u16 *rec)
{
    DlLink *l = &dl_link;
    u32 st = l->state;
    u32 tx, e0, total, words;
    int dt2_reply = len == 0x802 && reclen == 0xabc;
    void (*cb)(const volatile u16 *) = dl_tick_cb;
    if (cb)
        cb(rec);
    if (loop_reply_frame && dt2_reply)
        loop_reply_frame(rec);
    if (relay_reply_frame)
        relay_reply_frame(rec);
    if (tk_pool_link_reply && dt2_reply)
        tk_pool_link_reply(rec);
    {
        u32 (*scb)(u32, u32, u32) = dl_stats_cb;
        if (scb && rec && rec[DL_ACK_OFF / 2u] == DL_STATS_MAGIC) {
            /* the slot holds a tag and two window words: three 32-bit words, the low half first (like the acknowledgement's) */
            const volatile u16 *p = rec + DL_ACK_OFF / 2u;
            scb((u32)p[0] | ((u32)p[1] << 16), (u32)p[2] | ((u32)p[3] << 16),
                (u32)p[4] | ((u32)p[5] << 16));
        }
    }
    if (!pp_write_frame && !instrument_write_frame && st != DL_START && st != DL_BUSY &&
        !l->ending && !l->dirty)
        return;
    tx = dl_tx_lit;
    e0 = ((u32)len / 2u + 1u) & ~1u;
    total = (u32)reclen / 2u;
    words = (total > e0 + 2u && total < 0x600u) ? (total - e0) / 2u : 0u;
    if (pp_write_frame || instrument_write_frame) {
        /* The provider is DT2 1.17 only. Reject another geometry before writing a single queue halfword. */
        if (len != 0x802 || reclen != 0xabc || words != 174u || !tx || (tx & 3u) ||
            !pp_write_frame) {
            if (!l->revoked && (st == DL_START || st == DL_BUSY))
                finish(l, DL_ERROR, DL_E_GEOMETRY);
            return;
        }
        words -= DL_POSITION_WORDS;
        pp_write_frame(tx, total - 2u * DL_POSITION_WORDS);
        if (instrument_write_frame) {
            words -= DL_INSTRUMENT_WORDS;
            instrument_write_frame(tx, total - 2u * (DL_POSITION_WORDS + DL_INSTRUMENT_WORDS), rec,
                                   src);
            if (instrument_write_lock_frame) {
                words -= DL_LOCK_WORDS;
                instrument_write_lock_frame(
                    tx, total - 2u * (DL_POSITION_WORDS + DL_INSTRUMENT_WORDS + DL_LOCK_WORDS));
            }
        }
        if (phrase_write_frame) {
            /* Fixed geometry leaves instrument/lock reservations untouched,
             * including an image which has phrase capture but no instrument. */
            words =
                174u - DL_POSITION_WORDS - DL_INSTRUMENT_WORDS - DL_LOCK_WORDS - DL_PHRASE_WORDS;
            phrase_write_frame(tx,
                               total - 2u * (DL_POSITION_WORDS + DL_INSTRUMENT_WORDS +
                                             DL_LOCK_WORDS + DL_PHRASE_WORDS),
                               rec);
        }
        if (relay_write_frame) {
            const u32 reserved = DL_POSITION_WORDS + DL_INSTRUMENT_WORDS + DL_LOCK_WORDS +
                                 DL_PHRASE_WORDS + DL_RELAY_WORDS;
            words = 174u - reserved;
            u32 relay_entry = total - 2u * reserved;
            relay_write_frame(tx, relay_entry);
            /* Carry the stock note edges before the transport and keyboard project
             * synthetic gates. Word zero of RELAY's timing prefix was unused.
             * An all-voice reset releases every input gate. */
            u32 edges = !src || src[0x15] ? 0xffff0000u : ((u32)src[0x12] << 16) | src[0x11];
            put_word(tx, relay_entry, 0, edges);
        }
        if (tk_pool_link_write) {
            const u32 reserved = DL_POSITION_WORDS + DL_INSTRUMENT_WORDS + DL_LOCK_WORDS +
                                 DL_PHRASE_WORDS + DL_RELAY_WORDS + DL_TRACK_POOL_WORDS;
            words = 174u - reserved;
            tk_pool_link_write(tx, total - 2u * reserved);
        }
        if (rattle_write_frame) {
            /* the chunk area ends before RATTLE's word in every geometry, so the DSP finds it at one place */
            if (words > DL_RATTLE_WORD)
                words = DL_RATTLE_WORD;
            rattle_write_frame(tx, e0 - 1u, e0 + 2u * DL_RATTLE_WORD);
        }
        /* One idle link header and seventeen words of portamento telemetry.
         * A pending upload retains the complete original transfer capacity. */
        if (st != DL_START && st != DL_BUSY && !l->ending && !l->dirty) {
            if (ip_write_glide_frame && !l->revoked && words >= 18u)
                ip_write_glide_frame(tx, e0);
            return;
        }
    }
    if (l->revoked) {
        /* Suppress future chunks and END packets; old ACKs cannot complete the
         * request. This clears the next queue image, not an active DMA frame. */
        if (words >= 1u && tx && !(tx & 3u))
            put_word(tx, e0, 0, 0);
        l->dirty = 0;
        return;
    }
    if (st == DL_START) {
        if (words < 4u) {
            l->cap = 0;
            finish(l, DL_ERROR, DL_E_GEOMETRY);
            return;
        }
        l->cap = words - 3u;
        l->nchunks = (l->nwords + l->cap - 1u) / l->cap;
        if (l->nchunks > DL_MAX_CHUNKS) {
            /* the 13 idx bits cannot number the chunks of this frame geometry: refused before a chunk is written */
            l->cap = 0;
            finish(l, DL_ERROR, DL_E_GEOMETRY);
            return;
        }
        l->xid = (l->xid & 31u) + 1u;
        if (l->xid > 31u)
            l->xid = 1;
        l->next = 0;
        l->acked = 0;
        l->stall = 0;
        l->since = 0;
        l->sent = 0;
        l->resent = 0;
        st = l->state = DL_BUSY;
    }
    if (st == DL_BUSY) {
        u32 idx;
        if (rec && rec[DL_ACK_OFF / 2u] == DL_ACK_MAGIC) {
            u32 cum = rec[DL_ACK_OFF / 2u + 1u];
            u32 xs = rec[DL_ACK_OFF / 2u + 2u];
            if ((xs & 0xffu) == l->xid) {
                u32 status = xs >> 8;
                l->nerr = rec[DL_ACK_OFF / 2u + 3u];
                if (cum > l->acked && cum <= l->nchunks) {
                    l->acked = cum;
                    l->stall = 0;
                }
                if (status >= 2u) {
                    finish(l, DL_ERROR, status);
                    st = DL_ERROR;
                } else if (status == 1u && l->acked >= l->nchunks) {
                    finish(l, DL_DONE, 0);
                    st = DL_DONE;
                }
            }
        }
        if (st == DL_BUSY) {
            if (++l->stall > DL_STALL_FRAMES) {
                finish(l, DL_ERROR, DL_E_TIMEOUT);
            } else {
                l->since++;
                if (l->next > l->acked + DL_WINDOW ||
                    (l->next >= l->nchunks && (l->since % 24u) == 23u)) {
                    l->next = l->acked;
                    l->resent++;
                }
                idx = l->next < l->nchunks ? l->next : l->nchunks - 1u;
                if (l->next < l->nchunks)
                    l->next++;
                write_chunk(l, tx, e0, idx, 0);
                l->sent++;
                l->dirty = 1;
                return;
            }
        }
    }
    if (l->ending) {
        if (words >= 4u && l->cap) {
            write_chunk(l, tx, e0, 0, 1);
            l->dirty = 1;
        }
        l->ending--;
        return;
    }
    if (l->dirty && words >= 1u) {
        put_word(tx, e0, 0, 0); /* no magic: the DSP sees stock frames again */
        l->dirty = 0;
    }
}

/* ---- the service imports of <dk/gen/imports.h> (docs/plans/sdk.md section 5.1) ---- */

static int dl_token; /* the dk_dsp_link handle: only a token */

int32_t dk_dsp_link_open(dk_module_ctx *ctx, dk_dsp_link **out)
{
    if (!ctx || !out)
        return -48; /* DK_E_CONTRACT */
    *out = (dk_dsp_link *)&dl_token;
    return 0;
}

int32_t dk_dsp_link_set_tick(dk_dsp_link *dl, uint8_t *cb)
{
    (void)dl;
    dl_tick_cb = (void (*)(const volatile u16 *))cb;
    return 0;
}
