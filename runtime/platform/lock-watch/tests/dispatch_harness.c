/* core/lock-watch's dispatch (src/cf/lock-watch.c) on the host, with the clients that the build defines: CANOPY's (WITH_CANOPY)
 * and RATTLE's (WITH_RATTLE). Each client prints its call.
 *
 *   harness   stdin lines "due TRACK LIST EVENT SITE" (hex): lw_due; "info": lw_info */
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "../src/cf/lock-watch.c"

#ifdef WITH_CANOPY
void ip_lock_capture(uint32_t track, uint32_t list)
{
    printf("ip_lock_capture %x %x\n", track, list);
}
#endif

#ifdef WITH_RATTLE
void rattle_due(uint32_t track, uint32_t event, uint32_t site)
{
    printf("rattle_due %x %x %x\n", track, event, site);
}
#endif

int main(void)
{
    char line[256];
    unsigned a, b, c, d;
    while (fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "due %x %x %x %x", &a, &b, &c, &d) == 4)
            lw_due(a, b, c, d);
        else if (!strncmp(line, "info", 4))
            printf("info %u %u\n", lw_info[0], lw_info[1]);
        else
            return 3;
    }
    return 0;
}
