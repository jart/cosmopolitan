#ifndef MATH_POLY_SCALAR_F64_H
#define MATH_POLY_SCALAR_F64_H
#include "libc/math.h"

/* Wrap scalar f64 helpers: evaluation of some scheme/order has form:
   [scheme]_[order]_f64.  */
#define VTYPE double
#define FMA fma
#define VWRAP(f) f##_f64
#include "libc/tinymath/poly_generic.inc"
#undef VWRAP
#undef FMA
#undef VTYPE

#endif
