#ifndef COSMOPOLITAN_LIBC_STR_UNICODE_H_
#define COSMOPOLITAN_LIBC_STR_UNICODE_H_
COSMOPOLITAN_C_START_

struct lconv {
  char *decimal_point;
  char *thousands_sep;
  char *grouping;
  char *int_curr_symbol;
  char *currency_symbol;
  char *mon_decimal_point;
  char *mon_thousands_sep;
  char *mon_grouping;
  char *positive_sign;
  char *negative_sign;
  char int_frac_digits;
  char frac_digits;
  char p_cs_precedes;
  char p_sep_by_space;
  char n_cs_precedes;
  char n_sep_by_space;
  char p_sign_posn;
  char n_sign_posn;
  char int_p_cs_precedes;
  char int_n_cs_precedes;
  char int_p_sep_by_space;
  char int_n_sep_by_space;
  char int_p_sign_posn;
  char int_n_sign_posn;
};

pureconst int wcwidth(wchar_t) libcesque;
int wcswidth(const wchar_t *, size_t) strlenesque;
struct lconv *localeconv(void) libcesque;

#ifdef _COSMO_SOURCE

/* bidirectional character classes */
#define kBidiL   0  /* left-to-right */
#define kBidiR   1  /* right-to-left */
#define kBidiAL  2  /* arabic letter */
#define kBidiEN  3  /* european number */
#define kBidiES  4  /* european separator */
#define kBidiET  5  /* european terminator */
#define kBidiAN  6  /* arabic number */
#define kBidiCS  7  /* common separator */
#define kBidiNSM 8  /* nonspacing mark */
#define kBidiBN  9  /* boundary neutral */
#define kBidiB   10 /* paragraph separator */
#define kBidiS   11 /* segment separator */
#define kBidiWS  12 /* whitespace */
#define kBidiON  13 /* other neutral */
#define kBidiLRE 14 /* left-to-right embedding */
#define kBidiRLE 15 /* right-to-left embedding */
#define kBidiPDF 16 /* pop directional format */
#define kBidiLRO 17 /* left-to-right override */
#define kBidiRLO 18 /* right-to-left override */
#define kBidiLRI 19 /* left-to-right isolate */
#define kBidiRLI 20 /* right-to-left isolate */
#define kBidiFSI 21 /* first strong isolate */
#define kBidiPDI 22 /* pop directional isolate */

int wcsnwidth(const wchar_t *, size_t, size_t) strlenesque;
int wcbidi(wchar_t) pureconst libcesque;
wchar_t wcmirror(wchar_t) pureconst libcesque;
int __wcbracket(wchar_t) pureconst libcesque;
int wcsdir(const wchar_t *, size_t) libcesque;
int wcsbidilevels(const wchar_t *, size_t, int, unsigned char *) libcesque;
int wcsbidi(wchar_t *, size_t, int) libcesque;

#endif /* _COSMO_SOURCE */

COSMOPOLITAN_C_END_
#endif /* COSMOPOLITAN_LIBC_STR_UNICODE_H_ */
