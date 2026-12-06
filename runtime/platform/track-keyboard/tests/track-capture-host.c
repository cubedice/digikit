#include <stdbool.h>
#include <stdlib.h>

unsigned tk_test_capture_allocations;
bool tk_test_capture_reject_allocation;

static void *capture_test_allocate(size_t size)
{
    ++tk_test_capture_allocations;
    if (tk_test_capture_reject_allocation) {
        tk_test_capture_reject_allocation = false;
        return NULL;
    }
    return malloc(size);
}

#define malloc capture_test_allocate
#include "../src/track-capture.c"
#undef malloc
