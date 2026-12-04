/* core/sound-watch's dispatch (src/cf/sound-watch.c) on the host, with the clients that the build defines: CANOPY's (WITH_CANOPY)
 * and RATTLE's (WITH_RATTLE). The others are missing, as in an image without that module. Each client prints its call, so the
 * test sees the order and the arguments.
 *
 *   harness   stdin lines, one call each, every argument in hex:
 *     begin DST REC        sw_load_begin with the keep area KEEP; prints "= TOKEN" after the clients' lines
 *     end DST RESULT TOKEN sw_load_end with the keep area KEEP
 *     save REC SOUND RESULT  sw_saved; prints "= RESULT"
 *     init SOUND           sw_sound_init
 *     type SOUND           sw_sound_type
 *     info                 prints sw_info
 *   A keep pointer prints as its offset from KEEP. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/cf/sound-watch.c"

static uint8_t keep[SW_CANOPY_KEEP + SW_RATTLE_KEEP];

static __attribute__((unused)) long at(const uint8_t *p)
{
    return (long)(p - keep);
}

#ifdef WITH_CANOPY
void ip_sa_load_begin(uint32_t destination, uint32_t record, uint8_t *k)
{
    printf("ip_sa_load_begin %x %x %ld\n", destination, record, at(k));
}
void ip_sa_load_end(uint32_t destination, uint32_t result, const uint8_t *k)
{
    printf("ip_sa_load_end %x %x %ld\n", destination, result, at(k));
}
uint32_t ip_sound_begin(uint32_t destination, uint32_t record)
{
    printf("ip_sound_begin %x %x\n", destination, record);
    return 0x7001u;
}
void ip_sound_end(uint32_t token)
{
    printf("ip_sound_end %x\n", token);
}
uint32_t ip_sa_saved(uint32_t record, uint32_t sound, uint32_t result)
{
    printf("ip_sa_saved %x %x %x\n", record, sound, result);
    /* a refused save (rtm_can_save), as CANOPY answers for a Sound it cannot write */
    return record == 0xdeadu ? 0 : result | 0x100u;
}
void ip_sa_reset(uint32_t sound)
{
    printf("ip_sa_reset %x\n", sound);
}
#endif

#ifdef WITH_RATTLE
void rattle_sound_load_begin(uint32_t destination, uint32_t record, uint8_t *k)
{
    printf("rattle_sound_load_begin %x %x %ld\n", destination, record, at(k));
}
void rattle_sound_load_end(uint32_t destination, uint32_t result, const uint8_t *k)
{
    printf("rattle_sound_load_end %x %x %ld\n", destination, result, at(k));
}
uint32_t rattle_sound_saved(uint32_t record, uint32_t sound, uint32_t result)
{
    printf("rattle_sound_saved %x %x %x\n", record, sound, result);
    return result;
}
void rattle_sound_init(uint32_t sound)
{
    printf("rattle_sound_init %x\n", sound);
}
#endif

int main(void)
{
    char line[256];
    unsigned a, b, c;
    while (fgets(line, sizeof line, stdin)) {
        if (sscanf(line, "begin %x %x", &a, &b) == 2) {
            uint32_t token = sw_load_begin(a, b, keep);
            printf("= %x\n", token);
        } else if (sscanf(line, "end %x %x %x", &a, &b, &c) == 3) {
            sw_load_end(a, b, keep, c);
        } else if (sscanf(line, "save %x %x %x", &a, &b, &c) == 3) {
            printf("= %x\n", sw_saved(a, b, c));
        } else if (sscanf(line, "init %x", &a) == 1) {
            sw_sound_init(a);
        } else if (sscanf(line, "type %x", &a) == 1) {
            sw_sound_type(a);
        } else if (!strncmp(line, "info", 4)) {
            printf("info %u %u %u %u\n", sw_info[0], sw_info[1], sw_info[2], sw_info[3]);
        } else {
            return 3;
        }
    }
    return 0;
}
