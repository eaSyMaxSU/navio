#include "../src/arena.h"

#include <assert.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

static void test_basic_alloc(void) {
    Arena a = arena_create();
    assert(a.head != NULL);
    assert(a.current != NULL);

    char *p1 = arena_alloc(&a, 100);
    assert(p1 != NULL);

    char *p2 = arena_alloc(&a, 200);
    assert(p2 != NULL);
    assert(p2 != p1);

    /* Pointers should be aligned to max_align_t. */
    size_t align = _Alignof(max_align_t);
    assert(((size_t)p1 & (align - 1)) == 0);
    assert(((size_t)p2 & (align - 1)) == 0);

    arena_destroy(&a);
    printf("  PASS: test_basic_alloc\n");
}

static void test_strdup(void) {
    Arena a = arena_create();

    const char *original = "src/rtl/top_module.v";
    char *copy = arena_strdup(&a, original);
    assert(copy != NULL);
    assert(copy != original);
    assert(strcmp(copy, original) == 0);

    /* Duplicate many strings */
    for (int i = 0; i < 1000; i++) {
        char buf[64];
        snprintf(buf, sizeof(buf), "path/to/file_%d.v", i);
        char *s = arena_strdup(&a, buf);
        assert(s != NULL);
        assert(strcmp(s, buf) == 0);
    }

    arena_destroy(&a);
    printf("  PASS: test_strdup\n");
}

static void test_large_alloc(void) {
    Arena a = arena_create();

    /* Allocate something larger than ARENA_BLOCK_SIZE */
    size_t big = ARENA_BLOCK_SIZE * 2;
    char *p = arena_alloc(&a, big);
    assert(p != NULL);

    /* Should still be able to allocate more afterwards */
    char *p2 = arena_alloc(&a, 64);
    assert(p2 != NULL);

    arena_destroy(&a);
    printf("  PASS: test_large_alloc\n");
}

static void test_many_allocs_across_blocks(void) {
    Arena a = arena_create();

    /* Allocate enough to span multiple blocks */
    size_t alloc_size = 1024;
    size_t count = (ARENA_BLOCK_SIZE / alloc_size) * 3; /* ~3 blocks worth */

    for (size_t i = 0; i < count; i++) {
        char *p = arena_alloc(&a, alloc_size);
        assert(p != NULL);
        memset(p, (int)(i & 0xFF), alloc_size); /* Write to verify no overlap */
    }

    /* Verify total_allocated is reasonable. */
    size_t align = _Alignof(max_align_t);
    size_t aligned_size = (alloc_size + (align - 1)) & ~(align - 1);
    assert(a.total_allocated >= count * aligned_size);

    arena_destroy(&a);
    printf("  PASS: test_many_allocs_across_blocks\n");
}

static void test_zero_alloc(void) {
    Arena a = arena_create();

    char *p = arena_alloc(&a, 0);
    assert(p == NULL);

    arena_destroy(&a);
    printf("  PASS: test_zero_alloc\n");
}

int main(void) {
    printf("=== Arena Tests ===\n");
    test_basic_alloc();
    test_strdup();
    test_large_alloc();
    test_many_allocs_across_blocks();
    test_zero_alloc();
    printf("All arena tests passed.\n");
    return 0;
}
