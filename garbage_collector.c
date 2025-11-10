#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <assert.h>
#include <unistd.h>

typedef struct header {
    unsigned int size;      // Size in header-sized units
    struct header *next;    // Next block pointer (or tagged pointer for marking)
} header_t;

#define MIN_ALLOC_SIZE 4096

static header_t base;          // Empty block to get started
static header_t *freep = &base; // Points to first free block
static header_t *usedp = NULL;  // Points to first used block
static uintptr_t stack_bottom;

// Helper macros for tagged pointers
#define UNTAG(p) ((header_t *)(((uintptr_t)(p)) & ~1))
#define IS_MARKED(p) (((uintptr_t)(p)) & 1)
#define MARK(p) ((header_t *)(((uintptr_t)(p)) | 1))
#define UNMARK(p) ((header_t *)(((uintptr_t)(p)) & ~1))

// Add a block to the free list coalescing neighbors
static void add_to_free_list(header_t *bp) {
    header_t *p;

    for (p = freep; !(bp > p && bp < p->next); p = p->next) {
        if (p >= p->next && (bp > p || bp < p->next))
            break;
    }

    if (bp + bp->size == p->next) {
        bp->size += p->next->size;
        bp->next = p->next->next;
    } else {
        bp->next = p->next;
    }

    if (p + p->size == bp) {
        p->size += bp->size;
        p->next = bp->next;
    } else {
        p->next = bp;
    }
    freep = p;
}

// Request more memory from kernel
static header_t *morecore(size_t num_units) {
    if (num_units < MIN_ALLOC_SIZE / sizeof(header_t))
        num_units = MIN_ALLOC_SIZE / sizeof(header_t);

    void *vp = sbrk(num_units * sizeof(header_t));
    if (vp == (void *) -1)
        return NULL;

    header_t *up = (header_t *)vp;
    up->size = num_units;
    add_to_free_list(up);
    return freep;
}

// Allocate memory from free list, add to used list
void *GC_malloc(size_t alloc_size) {
    size_t num_units = (alloc_size + sizeof(header_t) - 1) / sizeof(header_t) + 1;
    header_t *p, *prevp;

    if (freep == NULL) {
        base.next = freep = &base;
        base.size = 0;
    }
    prevp = freep;

    for (p = prevp->next;; prevp = p, p = p->next) {
        if (p->size >= num_units) {
            if (p->size == num_units) {
                prevp->next = p->next;
            } else {
                p->size -= num_units;
                p += p->size;
                p->size = num_units;
            }
            freep = prevp;

            // Add p to used list
            if (usedp == NULL) {
                usedp = p;
                p->next = p;
            } else {
                p->next = usedp->next;
                usedp->next = p;
            }
            return (void *)(p + 1);
        }
        if (p == freep) {
            p = morecore(num_units);
            if (p == NULL)
                return NULL;
        }
    }
}

// Scan a memory region for pointers to heap blocks and mark them
static void scan_region(uintptr_t *sp, uintptr_t *end) {
    for (; sp < end; sp++) {
        uintptr_t v = *sp;
        header_t *bp = usedp;
        if (bp == NULL) return;
        do {
            if ((uintptr_t)(bp + 1) <= v && v < (uintptr_t)(bp + 1) + bp->size * sizeof(header_t)) {
                if (!IS_MARKED(bp->next)) {
                    bp->next = MARK(bp->next);
                }
                break;
            }
            bp = UNTAG(bp->next);
        } while (bp != usedp);
    }
}

// Scan blocks in heap that have been marked for more references
static void scan_heap(void) {
    if (usedp == NULL) return;

    header_t *bp = UNTAG(usedp->next);
    do {
        if (IS_MARKED(bp->next)) {
            uintptr_t *vp = (uintptr_t *)(bp + 1);
            uintptr_t *end = (uintptr_t *)(bp + 1 + bp->size);
            for (; vp < end; vp++) {
                uintptr_t v = *vp;
                header_t *up = UNTAG(usedp->next);
                do {
                    if (up != bp && (uintptr_t)(up + 1) <= v && v < (uintptr_t)(up + 1) + up->size * sizeof(header_t)) {
                        if (!IS_MARKED(up->next)) {
                            up->next = MARK(up->next);
                        }
                        break;
                    }
                    up = UNTAG(up->next);
                } while (up != bp);
            }
        }
        bp = UNTAG(bp->next);
    } while (bp != usedp);
}

// Initialize: find bottom of the stack and set up lists
void GC_init(void) {
    static int initted = 0;
    if (initted) return;
    initted = 1;

    FILE *statfp = fopen("/proc/self/stat", "r");
    assert(statfp != NULL);
    // The bottom of stack is 28th entry in /proc/self/stat
    for (int i = 0; i < 27; i++) {
        fscanf(statfp, "%*s"); // Skip 27 tokens
    }
    fscanf(statfp, "%lu", &stack_bottom);
    fclose(statfp);

    usedp = NULL;
    base.next = freep = &base;
    base.size = 0;
}

// Run the garbage collection: mark then sweep
void GC_collect(void) {
    if (usedp == NULL) return;

    // Get stack top (current frame pointer)
    uintptr_t stack_top;
    //asm volatile ("movl %%ebp, %0" : "=r" (stack_top));
    asm volatile ("mov %%rbp, %0" : "=r" (stack_top));

    extern char etext, end;

    // Scan data and BSS segments
    scan_region((uintptr_t *)&etext, (uintptr_t *)&end);

    // Scan stack from current stack frame to bottom
    scan_region((uintptr_t *)stack_top, (uintptr_t *)stack_bottom);

    // Scan heap blocks recursively
    scan_heap();

    // Sweep: free unmarked blocks in used list
    header_t *p = UNTAG(usedp->next);
    header_t *prevp = usedp;
    while (1) {
        if (!IS_MARKED(p->next)) {
            // Not marked: free block
            header_t *tp = p;
            p = UNTAG(p->next);
            add_to_free_list(tp);
            if (usedp == tp) {
                usedp = NULL;
                break;
            }
            prevp->next = (header_t *)((uintptr_t)p | ((uintptr_t)prevp->next & 1));
        } else {
            // Unmark for next cycle
            p->next = UNMARK(p->next);
            if (p == usedp) break;
            prevp = p;
            p = UNTAG(p->next);
        }
    }
}

int main() {
    GC_init();

    printf("Allocating 3 blocks\n");
    int *arr1 = (int *)GC_malloc(10 * sizeof(int));
    int *arr2 = (int *)GC_malloc(20 * sizeof(int));
    int *arr3 = (int *)GC_malloc(30 * sizeof(int));

    // Use allocated memory
    for (int i = 0; i < 10; i++) arr1[i] = i;
    for (int i = 0; i < 20; i++) arr2[i] = i * 2;
    for (int i = 0; i < 30; i++) arr3[i] = i * 3;

    printf("Before GC_collect\n");
    printf("arr1[5] = %d\n", arr1[5]);
    printf("arr2[10] = %d\n", arr2[10]);
    printf("arr3[15] = %d\n", arr3[15]);

    // Simulate losing reference to arr2 by not using it anymore
    arr2 = NULL;

    printf("Running garbage collection\n");
    GC_collect();

    // Allocate again after collection
    int *arr4 = (int *)GC_malloc(15 * sizeof(int));
    for (int i = 0; i < 15; i++) arr4[i] = i + 100;

    printf("After GC_collect:\n");
    printf("arr1[5] = %d\n", arr1[5]);      // Should still be valid and unchanged
    printf("arr4[10] = %d\n", arr4[10]);

    return 0;
}
