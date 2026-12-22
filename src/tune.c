#include "tune.h"
#include "gen.h"
#include "cpu.h"
#include "error.h"

#include <string.h>

/* Resolve after choosing the algorithm and any polynomial-specific folds. */
struct tuning select_tuning(const struct gen *g, const char *name)
{
    struct tuning t = { .lanes = CLMUL_BLOCKS, .hybrid_min = 4 * ARM_STRIPE };

    if (!name || !strcmp(name, "generic")) return t;
    if (strcmp(name, "cortex-a76")) usage_error("unknown --tune profile '%s'", name);

    /*
     * On Cortex-A76, wider PMULL loops improve long updates. CRC-64
     * benefits from extra lanes in both bit orders. Leave the dedicated
     * CRC32 and NEON XOR paths alone, including their PMULL fallbacks.
     */
    if (t.lanes == 4 && uses_clmul(g) && !arm_crc32(g) && !g->neon.cutoff &&
        (g->m.refin || g->m.width == 64)) {
        t.name = name;
        t.arm_lanes = 7;
        if (g->m.width == 64) {
            t.arm_lanes = g->m.refin ? (g->rust ? 12 : 9) : 10;
        }
        t.arm_min = 2048;
    }
    return t;
}
