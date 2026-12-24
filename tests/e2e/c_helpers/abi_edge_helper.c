#include <stdint.h>
#include <stdarg.h>

typedef struct {
    uint8_t a;
    uint8_t b;
    uint8_t c;
} Tiny3;

typedef struct {
    uint32_t a;
    uint32_t b;
    uint32_t c;
} Mid12;

typedef struct {
    int64_t x;
    double y;
} VaMixed16;

Tiny3 c_bump_tiny3(Tiny3 t) {
    Tiny3 r = { (uint8_t)(t.a + 1), (uint8_t)(t.b + 2), (uint8_t)(t.c + 3) };
    return r;
}

Mid12 c_bump_mid12(Mid12 m) {
    Mid12 r = { m.a + 10u, m.b + 20u, m.c + 30u };
    return r;
}

extern int64_t krust_sum_mixed_va(int32_t count, ...);

int64_t c_call_krust_mixed_va(void) {
    VaMixed16 m1 = { 100, 2.5 };
    VaMixed16 m2 = { 200, 1.5 };
    return krust_sum_mixed_va(2, m1, m2);
}
