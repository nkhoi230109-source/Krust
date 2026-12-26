#include <stdio.h>
#include <stdint.h>
typedef int(*F)(int);
typedef struct{int id; F f; void*p; const char*s;} D;
extern D T[3];
typedef union{float f;int32_t i;} U; extern U u;
typedef struct{uint8_t tag; union{struct{uint16_t lo,hi;}; uint32_t all;}; _Bool b; double d;} A; extern A an[2];
extern int grid[2][3]; extern __int128 wide; extern float fs[3];
void c_check(void){ printf("C: %d %d %s | %g | %d %d %d %d %g %u | %d %d | %lld | %g %g\n", T[0].id, T[0].f(41), T[0].s, (double)u.f, an[0].tag, an[0].lo, an[0].hi, an[0].b, an[0].d, an[1].all, grid[0][0], grid[1][2], (long long)(wide>>64), fs[0], fs[2]); }
