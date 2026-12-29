/* One aligned store per change. The audio ISR samples it while forming the checked phrase frame.
 * A fault never requests OFF. Only a fresh, stopped confirmation can release a reserved jack. */
volatile u32 loop_aux_command;
static u32 aux_ticket, aux_ack;
u32 dkrt_aux_command(void)
{
    return loop_aux_command;
}
static u32 aux_route(void)
{
    return (loop_aux_command >> AX_MODE_SHIFT) & AX_ROUTE;
}
static void aux_expire(void)
{
    if (aux_route())
        loop_aux_command = (loop_aux_command & 0xffff0000u) | AX_PANIC;
    aux_ack = 0;
}
static void aux_observe(u32 flags)
{
    if (aux_route() != (flags & AX_ROUTE))
        return;
    if (flags & AX_SAFE) {
        if (aux_ack)
            aux_expire();
    } else {
        aux_ack = 1;
    }
}
u32 dkrt_aux_confirm(u32 mode)
{
    if (mode > AX_STEREO || age >= STALE || (status[LS_STEPS] >> 24 & AX_MOVING) ||
        (mode && (status[LS_STATE] & LS_LOOP)))
        return 0;
    aux_ticket = (aux_ticket + 1) & 255;
    aux_ack = 0;
    loop_aux_command = AX_TAG | (mode << AX_MODE_SHIFT) | (aux_ticket << 16);
    return 1;
}
void dkrt_aux_turn(u32 send, int32_t delta)
{
    u32 cmd = loop_aux_command;
    if (!aux_ack || !aux_route() || (cmd & AX_PANIC))
        return;
    if (!send && (status[LS_STEPS] >> 24 & AX_EXT_LOCK))
        return;
    u32 shift = send ? 0 : 8, v = (cmd >> shift) & LP_MAX;
    if (delta < -(int32_t)v)
        v = 0;
    else if (delta > (int32_t)(LP_MAX - v))
        v = LP_MAX;
    else
        v += (u32)delta;
    loop_aux_command = (cmd & ~((u32)LP_MAX << shift)) | (v << shift);
}
void dkrt_aux_push(u32 send)
{
    if (!send)
        aux_expire();
    else if (aux_ack && aux_route() && !(loop_aux_command & AX_PANIC))
        loop_aux_command ^= AX_CUT;
}
