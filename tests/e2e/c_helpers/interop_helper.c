#include <stdint.h>

typedef struct {
    int32_t a;
    int32_t b;
} SmallPair;

typedef struct {
    int64_t x;
    double y;
} MixedPair;

typedef struct {
    int64_t v[4];
} BigStruct;

SmallPair c_add_small(SmallPair p) {
    SmallPair out = { p.a + 1, p.b + 2 };
    return out;
}

MixedPair c_make_mixed(int64_t x, double y) {
    MixedPair m = { x * 2, y + 0.5 };
    return m;
}

BigStruct c_sum_big(BigStruct a, BigStruct b) {
    BigStruct r;
    for (int i = 0; i < 4; ++i) r.v[i] = a.v[i] + b.v[i];
    return r;
}

int32_t c_call_cb(int32_t (*cb)(int32_t), int32_t x) {
    return cb(x) + 1;
}

extern int32_t krust_exported_add(int32_t a, int32_t b);

int32_t c_call_krust_export(void) {
    return krust_exported_add(19, 23);
}
