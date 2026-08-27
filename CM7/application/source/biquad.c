/*
 * biquad.c
 *
 * The coefficient table and the out-of-line entry points. Everything on the
 * per-sample path is inline in biquad.h.
 *
 * Created: 25/8/2026
 *  Author: Sofian.jafar
 */

#include "biquad.h"

/* ---------------------------------------------------------------------------
 * The coefficient table
 *
 * Each row is a divisor and the second-order Butterworth low-pass designed for
 * it: bilinear-transformed with the pre-warp folded in, at r = 1/divisor.
 *
 *     K    = tan(pi * r)
 *     norm = 1 + sqrt(2)*K + K^2
 *     b0   = b2 = K^2 / norm          b1 = 2*b0
 *     a1   = 2*(1 - K^2) / norm       a2 = -(1 - sqrt(2)*K + K^2) / norm
 *
 * with a1 and a2 already negated for the  1 - a1*z^-1 - a2*z^-2  denominator
 * (see biquad.h). Recording the divisor in the row and the formula above it is
 * the point: the table this replaces was a transcribed 10 kHz design running on
 * a 7.5 kHz stream, and nothing in the file said where it had come from or how
 * to check it. Documents_Tools/feedback_filter_test recomputes all fifteen rows
 * from the expressions above, in double, against each row's OWN divisor, and
 * fails if any coefficient has drifted.
 *
 * Every row sums to one - unity DC gain - and every pole radius sqrt(-a2) is
 * strictly inside the unit circle, both by construction and both checked.
 *
 * The Hz column is what the DEFAULT timing chain makes of each row. It moves
 * with the ADC divider, which is the whole reason the corner is stored as a
 * ratio; it is here to make the table readable, not to define anything.
 *
 * The literals carry NINE SIGNIFICANT digits, not nine decimal places, which is
 * why the narrow rows are written in exponent form. float32 needs nine
 * significant digits to round-trip, and b0 at fs/512 is 3.7e-05 - written to
 * nine decimal places it would keep five significant digits and land two hundred
 * ulps from the design. The harness caught exactly that on the first run of this
 * table; family B1 compares against a design recomputed in double, so a literal
 * short of the precision float32 can hold fails rather than quietly becoming a
 * slightly different filter.
 * ---------------------------------------------------------------------------*/
const biquad_entry_t biquad_corner_table[BIQUAD_CORNER_COUNT] =
{
    /* div             b0              b1              b2              a1               a2           r      pole   Hz@7.5k */
    {    4u, {    0.292893219f,    0.585786438f,    0.292893219f,            0.0f,    -0.171572875f } }, /* 0.2500000  0.4142  1875.0 */
    {    6u, {    0.155051026f,    0.310102051f,    0.155051026f,    0.620204103f,    -0.240408206f } }, /* 0.1666667  0.4903  1250.0 */
    {    8u, {   0.0976310729f,    0.195262146f,   0.0976310729f,    0.942809042f,    -0.333333333f } }, /* 0.1250000  0.5774   937.5 */
    {   12u, {   0.0494899563f,   0.0989799125f,   0.0494899563f,     1.27963242f,     -0.47759225f } }, /* 0.0833333  0.6911   625.0 */
    {   16u, {   0.0299545822f,   0.0599091644f,   0.0299545822f,     1.45424359f,    -0.574061915f } }, /* 0.0625000  0.7577   468.8 */
    {   24u, {   0.0144014403f,   0.0288028807f,   0.0144014403f,     1.63299316f,    -0.690598923f } }, /* 0.0416667  0.8310   312.5 */
    {   32u, {  0.00844269293f,   0.0168853859f,  0.00844269293f,     1.72377617f,    -0.757546944f } }, /* 0.0312500  0.8704   234.4 <-default */
    {   48u, {  0.00391612666f,  0.00783225332f,  0.00391612666f,     1.81534108f,    -0.831005589f } }, /* 0.0208333  0.9116   156.2 */
    {   64u, {  0.00225158266f,  0.00450316531f,  0.00225158266f,     1.86136115f,    -0.870367477f } }, /* 0.0156250  0.9329   117.2 */
    {   96u, {  0.00102321764f,  0.00204643528f,  0.00102321764f,     1.90750163f,    -0.911594497f } }, /* 0.0104167  0.9548    78.1 */
    {  128u, { 0.000582076134f,  0.00116415227f, 0.000582076134f,     1.93060643f,    -0.932934732f } }, /* 0.0078125  0.9659    58.6 */
    {  192u, { 0.000261652695f,  0.00052330539f, 0.000261652695f,     1.95372795f,     -0.95477456f } }, /* 0.0052083  0.9771    39.1 */
    {  256u, { 0.000148021987f, 0.000296043973f, 0.000148021987f,     1.96529337f,    -0.965885461f } }, /* 0.0039062  0.9828    29.3 */
    {  384u, { 6.61655435e-05f, 0.000132331087f, 6.61655435e-05f,       1.976861f,    -0.977125662f } }, /* 0.0026042  0.9885    19.5 */
    {  512u, { 3.73251989e-05f, 7.46503979e-05f, 3.73251989e-05f,     1.98264542f,    -0.982794719f } }, /* 0.0019531  0.9914    14.6 */
};

/* Catches a row added to the enum without coefficients, or the reverse. */
_Static_assert((sizeof(biquad_corner_table) / sizeof(biquad_corner_table[0]))
                   == (unsigned)BIQUAD_CORNER_COUNT,
               "biquad_corner_table must have exactly BIQUAD_CORNER_COUNT rows");

/* Rejects a corner nothing can be done with, so an out-of-range value can only
 * ever become the default and never an out-of-bounds read. Compared as unsigned
 * so a negative corner wraps into the same rejection as an oversized one -
 * `corner < 0` on an enum whose enumerators are all non-negative is a comparison
 * the compiler knows is always false. */
static biquad_corner_t corner_or_default(biquad_corner_t corner)
{
    if ((unsigned)corner >= (unsigned)BIQUAD_CORNER_COUNT)
    {
        return BIQUAD_CORNER_DEFAULT;
    }
    return corner;
}

uint32_t biquad_corner_divisor(biquad_corner_t corner)
{
    return biquad_corner_table[corner_or_default(corner)].divisor;
}

biquad_corner_t biquad_corner_for_regulation_divider(uint32_t regulation_divider)
{
    /* The rule is "the entry at fs/(8M)". M is rounded down to a power of two
     * first, so a non-power-of-two M lands on a wider corner - which costs
     * rejection rather than phase, and phase is the scarcer resource here.
     *
     * The walk stops at 64 because 8*64 = 512 is already the narrowest entry;
     * beyond that biquad_corner_for_divisor() would clamp to the same row. */
    uint32_t m = 1u;

    while ((m * 2u) <= regulation_divider && m < 64u)
    {
        m *= 2u;
    }

    return biquad_corner_for_divisor(8u * m);
}

biquad_corner_t biquad_corner_for_divisor(uint32_t divisor)
{
    /* Walk the table and take the last row whose GEOMETRIC midpoint with the
     * next row the request has already passed. The midpoint of a geometric pair
     * is sqrt(d[i] * d[i+1]), and squaring both sides keeps it in integers:
     *
     *     advance while  divisor^2 >= d[i] * d[i+1]
     *
     * Walking rather than computing also means the loop bound IS the table size,
     * so a row added to the enum without coefficients cannot be selected. */
    biquad_corner_t corner = (biquad_corner_t)0;
    uint32_t        squared;

    /* Clamped first, so the squaring below cannot overflow: past this point the
     * divisor is inside the table, at most 512, and 512*512 is far under 2^32.
     * The largest product it is compared against is 384 * 512 = 196,608. */
    if (divisor <= biquad_corner_table[0].divisor)
    {
        return (biquad_corner_t)0;
    }
    if (divisor >= biquad_corner_table[BIQUAD_CORNER_COUNT - 1u].divisor)
    {
        return (biquad_corner_t)(BIQUAD_CORNER_COUNT - 1u);
    }

    squared = divisor * divisor;

    for (uint32_t i = 0u; (i + 1u) < (uint32_t)BIQUAD_CORNER_COUNT; i++)
    {
        if (squared >= (biquad_corner_table[i].divisor * biquad_corner_table[i + 1u].divisor))
        {
            corner = (biquad_corner_t)(i + 1u);
        }
    }

    return corner;
}

void biquad_init(biquad_t *filter, biquad_corner_t corner)
{
    filter->coeffs = biquad_corner_table[corner_or_default(corner)].coeffs;

    biquad_reset(filter);
}
