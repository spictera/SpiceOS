#ifndef BROWSER_FENV_H
#define BROWSER_FENV_H
#define FE_TONEAREST 0
#define FE_TOWARDZERO 1
#define FE_DOWNWARD 2
#define FE_UPWARD 3
#define FE_INEXACT 1
#define FE_UNDERFLOW 2
#define FE_OVERFLOW 4
#define FE_DIVBYZERO 8
#define FE_INVALID 16
#define FE_ALL_EXCEPT 31
int fegetround(void);int fesetround(int);int feclearexcept(int);int fetestexcept(int);int feraiseexcept(int);
#endif
