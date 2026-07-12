#include <math.h>

// This is the workaround function you found to satisfy the linker for the v141_xp toolset.
unsigned __int64 _dtoul3_legacy(double v) {
    return (unsigned __int64)llround(v);
}