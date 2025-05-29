/*
 * filter.c
 *
 * Created: 3/8/2022 11:41:52 AM
 *  Author: Sofian.jafar
 */ 

#include "filter.h"

#include <string.h>

// Disable optimization
#pragma GCC push_options
#pragma GCC optimize("O0")

void arm_biquad_cascade_df2T_f32(
    arm_biquad_cascade_df2T_instance_f32 * S,
    const float * pSrc,
          float * pDst)
{
  const float *pIn = pSrc;                         /* Source pointer */
        float *pOut = pDst;                        /* Destination pointer */
        float acc1;                                /* Accumulator */
        float Xn1;                                 /* Temporary input */

     Xn1 = *pIn;
     acc1 = S->coeffs.b0 * Xn1 + S->state.d1;
     S->state.d1 = S->coeffs.b1 * Xn1 + S->state.d2 + S->coeffs.a1 * acc1;
     S->state.d2 = S->coeffs.b2 * Xn1 + S->coeffs.a2 * acc1;
     *pOut = acc1;
}

#pragma GCC pop_options