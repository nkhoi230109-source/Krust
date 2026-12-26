#include <stdint.h>
#include <stdlib.h>
#include <stddef.h>

struct OpaqueCtx {
    int64_t secret;
};

struct OpaqueCtx *c_ctx_create(int64_t val) {
    struct OpaqueCtx *c = (struct OpaqueCtx *)malloc(sizeof(struct OpaqueCtx));
    if (c) c->secret = val;
    return c;
}

int64_t c_ctx_get(const struct OpaqueCtx *c) {
    return c ? c->secret : -1;
}

void c_ctx_destroy(struct OpaqueCtx *c) {
    free(c);
}

struct P0AnonTest {
    uint8_t tag;
    union {
        int32_t i;
        double d;
        struct {
            uint16_t lo;
            uint16_t hi;
        };
    };
};

struct P0PackedAnon {
    uint8_t a;
    struct {
        uint8_t x;
        uint32_t y;
    };
} __attribute__((packed));

struct P0PackedAnonInner {
    uint8_t a;
    struct {
        uint8_t x;
        uint32_t y;
    } __attribute__((packed));
} __attribute__((packed));

struct P0FieldAlign {
    uint8_t a;
    uint32_t b __attribute__((aligned(16)));
    uint8_t c;
};

struct P0PackedWithFieldAlign {
    uint8_t a;
    uint32_t b __attribute__((aligned(8)));
    uint8_t c;
} __attribute__((packed));

struct P0FieldPacked {
    uint8_t a;
    uint64_t b __attribute__((packed));
    uint32_t c;
};

union P0UnionFieldAlign {
    uint8_t a;
    uint32_t b __attribute__((aligned(16)));
};

struct P0RawField {
    int32_t type;
    int32_t match;
};

int32_t c_p0_anon_sum_lohi(struct P0AnonTest t) {
    return (int32_t)t.tag + (int32_t)t.lo + (int32_t)t.hi;
}

int32_t c_p0_raw_field_sum(struct P0RawField r) {
    return r.type + r.match;
}

size_t c_p0_layout_check(void) {
    if (sizeof(struct P0AnonTest) != 16 || _Alignof(struct P0AnonTest) != 8) return 1;
    if (offsetof(struct P0AnonTest, i) != 8 || offsetof(struct P0AnonTest, hi) != 10) return 2;
    if (sizeof(struct P0PackedAnon) != 9 || _Alignof(struct P0PackedAnon) != 1) return 3;
    if (offsetof(struct P0PackedAnon, x) != 1 || offsetof(struct P0PackedAnon, y) != 5) return 4;
    if (sizeof(struct P0PackedAnonInner) != 6 || _Alignof(struct P0PackedAnonInner) != 1) return 5;
    if (offsetof(struct P0PackedAnonInner, y) != 2) return 6;
    if (sizeof(struct P0FieldAlign) != 32 || _Alignof(struct P0FieldAlign) != 16) return 7;
    if (offsetof(struct P0FieldAlign, b) != 16 || offsetof(struct P0FieldAlign, c) != 20) return 8;
    if (sizeof(struct P0PackedWithFieldAlign) != 16 || _Alignof(struct P0PackedWithFieldAlign) != 8) return 9;
    if (offsetof(struct P0PackedWithFieldAlign, b) != 8 || offsetof(struct P0PackedWithFieldAlign, c) != 12) return 10;
    if (sizeof(struct P0FieldPacked) != 16 || _Alignof(struct P0FieldPacked) != 4) return 11;
    if (offsetof(struct P0FieldPacked, b) != 1 || offsetof(struct P0FieldPacked, c) != 12) return 12;
    if (sizeof(union P0UnionFieldAlign) != 16 || _Alignof(union P0UnionFieldAlign) != 16) return 13;
    return 0;
}
