/* Stubs for stripped MMR handler. See setup_jbig2dec.sh.
 * Header include order mirrors jbig2_mmr.c (which we dropped) so all
 * forward-declared types resolve. */
#include <stddef.h>
#include <stdint.h>

#include "os_types.h"
#include "jbig2.h"
#include "jbig2_priv.h"
#include "jbig2_arith.h"
#include "jbig2_generic.h"
#include "jbig2_image.h"
#include "jbig2_segment.h"
#include "jbig2_mmr.h"

int
jbig2_decode_generic_mmr(Jbig2Ctx *ctx, Jbig2Segment *segment,
                         const Jbig2GenericRegionParams *params,
                         const byte *data, size_t size, Jbig2Image *image)
{
    (void)params; (void)data; (void)size; (void)image;
    return jbig2_error(ctx, JBIG2_SEVERITY_FATAL, segment->number,
                       "MMR decode requested but MMR support stripped from build");
}
