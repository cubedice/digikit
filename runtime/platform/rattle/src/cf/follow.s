/* DT2 1.17 hook of core/rattle's copy client (docs/plans/rattle-track-fx.md, step 4e; follow.c does the work).
 *
 * The frame handler's mirror copy FUN_4002d438 (sound, track) copies a trig's Sound into the track's parameter mirror when it is
 * another Sound than the one in the track's table (finding 384). The site is its `lea 0x80003340,a0` after both checks, before the
 * Sound is stored into the table: a2 is the Sound, d2 the track. d0, d1, a0 and a1 are dead there (d0 is set next, a0 by the
 * displaced lea, d1 and a1 are not read again). The hook calls rattle_mirror_copy, replays the lea and resumes after it. */
    .text
    .even

    .globl rt_mirror_copy_site
rt_mirror_copy_site:
    move.l %d2,-(%sp)
    move.l %a2,-(%sp)
    jsr rattle_mirror_copy
    addq.l #8,%sp
    lea 0x80003340,%a0
    jmp rt_mirror_copy_resume
