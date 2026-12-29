#ifndef TK_MOTION_STORE_H
#define TK_MOTION_STORE_H
#include "motion.h"
bool motion_load(uint32_t epoch, unsigned pattern, unsigned pair, Motion *bank);
bool motion_store(uint32_t epoch, unsigned pattern, unsigned pair, const Motion *bank,
                  unsigned slot, const Motion *draft);
#endif
