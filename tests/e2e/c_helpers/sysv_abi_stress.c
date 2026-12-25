#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>

typedef struct { uint8_t a; uint64_t b; } __attribute__((packed)) Packed9;
typedef struct { uint32_t a; double b; } __attribute__((packed)) Packed12;
typedef struct { uint8_t a; uint32_t b; } __attribute__((packed)) Packed5;
typedef struct { uint8_t a; Packed5 p; } OuterWithPacked;
typedef struct { uint32_t a; uint32_t b; } __attribute__((packed)) AlignedEvenIfPacked;
typedef struct { uint64_t a; } __attribute__((aligned(16))) Aligned16Pad;
typedef struct { double a; } __attribute__((aligned(16))) Aligned16F64Pad;
typedef struct { uint64_t a; uint8_t b; } TailPad16;
typedef struct { int64_t a; double b; } Mix16;
typedef struct { double a; double b; } DVec2;
typedef struct { float a; float b; float c; } Vec3;
typedef struct { float a; float b; float c; float d; } Vec4;
typedef struct { uint8_t a; uint64_t b; uint8_t c; } Big24;
typedef struct { } Empty;

int64_t abi_check_p9(Packed9 x, int64_t sentinel) { return (int64_t)x.a + (int64_t)x.b + sentinel; }
int64_t abi_check_p12(Packed12 x, int64_t sentinel) { return (int64_t)x.a + (int64_t)x.b + sentinel; }
int64_t abi_check_p5(Packed5 x, int64_t sentinel) { return (int64_t)x.a + (int64_t)x.b + sentinel; }
int64_t abi_check_owp(OuterWithPacked x, int64_t sentinel) {
    return (int64_t)x.a + (int64_t)x.p.a + (int64_t)x.p.b + sentinel;
}
int64_t abi_check_aligned_packed(AlignedEvenIfPacked x, int64_t sentinel) {
    return (int64_t)x.a + (int64_t)x.b + sentinel;
}
Packed9 abi_ret_p9(Packed9 x) { x.a += 1; x.b += 10; return x; }
int64_t abi_check_a16(Aligned16Pad x, int64_t sentinel) { return (int64_t)x.a + sentinel; }
int64_t abi_check_a16f(Aligned16F64Pad x, double sentinel) { return (int64_t)(x.a + sentinel); }
Aligned16Pad abi_ret_a16(Aligned16Pad x) { x.a += 20; return x; }
int64_t abi_check_empty(Empty e, int64_t a, int64_t b) { (void)e; return a * 10 + b; }

int64_t abi_partial_gp(int64_t a, int64_t b, int64_t c, int64_t d, int64_t e, TailPad16 s) {
    return a + b + c + d + e + (int64_t)s.a + (int64_t)s.b;
}
Big24 abi_sret_partial_gp(int64_t a, int64_t b, int64_t c, int64_t d, TailPad16 s) {
    Big24 r = { (uint8_t)(a + b + c + d), s.a + s.b, 9 };
    return r;
}
double abi_dvec2_after_7(double d0, double d1, double d2, double d3, double d4, double d5, double d6, DVec2 v) {
    return d0 + d1 + d2 + d3 + d4 + d5 + d6 + v.a + v.b;
}
Mix16 abi_mix16_after_8_sse(double d0, double d1, double d2, double d3, double d4, double d5, double d6, double d7,
                            Mix16 m) {
    (void)d0; (void)d1; (void)d2; (void)d3; (void)d4; (void)d5; (void)d6; (void)d7;
    return m;
}
int abi_vararg_enum(int n, ...) {
    va_list ap;
    va_start(ap, n);
    int v = va_arg(ap, int);
    va_end(ap);
    return v;
}
int abi_vararg_u8_enum(int n, ...) {
    va_list ap;
    va_start(ap, n);
    int v = va_arg(ap, int);
    va_end(ap);
    return v;
}

extern int64_t kr_partial_gp(int64_t a, int64_t b, int64_t c, int64_t d, int64_t e, TailPad16 s);
extern Packed9 kr_ret_p9(Packed9 x);
extern int64_t kr_check_a16(Aligned16Pad x, int64_t sentinel);
extern double kr_va_dvec2(int n, ...);
extern int64_t kr_va_vec3(int n, ...);
extern int64_t kr_va_p9(int n, ...);
extern int64_t kr_va_a16(int n, ...);
extern int64_t kr_va_dvec2_ovf(double d0, double d1, double d2, double d3, double d4, double d5, double d6, int n, ...);
extern int8_t kr_ret_neg_i8(void);
extern int64_t kr_take_narrow(bool b, int8_t s8, uint8_t u8, int16_t s16, uint16_t u16);

int64_t abi_call_kr_reverse(void) {
    TailPad16 tp = { 80, 20 };
    if (kr_partial_gp(1, 2, 3, 4, 5, tp) != 115) return 1;
    Packed9 p9 = { 2, 100 };
    Packed9 p9r = kr_ret_p9(p9);
    if (p9r.a != 3 || p9r.b != 110) return 2;
    Aligned16Pad a16 = { 7 };
    if (kr_check_a16(a16, 1000) != 1007) return 3;
    DVec2 v1 = { 10.5, 20.25 }, v2 = { 30.0, 40.25 };
    if (kr_va_dvec2(2, v1, v2) != 101.0) return 4;
    Vec3 vec = { 1.0f, 2.0f, 3.0f };
    if (kr_va_vec3(1, vec) != 6) return 5;
    Packed9 vp = { 7, 1000 };
    if (kr_va_p9(1, vp) != 1007) return 6;
    if (kr_va_a16(1, a16) != 7) return 7;
    if (kr_va_dvec2_ovf(1, 2, 3, 4, 5, 6, 7, 1, v1) != 30) return 8;
    if (kr_ret_neg_i8() != -5) return 9;
    if (kr_take_narrow(true, -5, 250, -1000, 60000) != 59246) return 10;
    return 0;
}
