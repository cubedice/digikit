#ifndef DK_RELAY_MOD_TARGETS_INC
#define DK_RELAY_MOD_TARGETS_INC

// Each route names its native registry entry and the half of the stock DSP
// frame word that carries it. Native SRC mirror zero starts at halfword 84.
#define RELAY_MOD_FRAME_FIRST 84
#define RELAY_MOD_RATE(target) target(rtm_mod_rate, 55, RELAY_MOD_LOW)
#define RELAY_MOD_SPACING(target) target(rtm_mod_spacing, 55, RELAY_MOD_HIGH)
#define RELAY_MOD_FEEDBACK(target) target(rtm_mod_feedback, 56, RELAY_MOD_LOW)
#define RELAY_MOD_MIX(target) target(rtm_mod_mix, 57, RELAY_MOD_HIGH)
#define RELAY_MOD_GAIN(target) target(rtm_mod_gain, 58, RELAY_MOD_LOW)
#define RELAY_MOD_POSITION(target) target(rtm_mod_position, 58, RELAY_MOD_HIGH)

#define RELAY_MOD_TARGETS(target) \
    RELAY_MOD_RATE(target) \
    RELAY_MOD_SPACING(target) \
    RELAY_MOD_FEEDBACK(target) \
    RELAY_MOD_MIX(target) \
    RELAY_MOD_GAIN(target) \
    RELAY_MOD_POSITION(target)

#endif
