# Simple Garbage Collector in C

## Overview
This project implements a simple, educational mark-and-sweep garbage collector in C for dynamically allocated memory. It provides a custom allocator and garbage collector to manage heap memory with:

- A free and used linked list of memory blocks
- Allocation using a first-fit algorithm
- Mark and sweep phases triggered explicitly
- Memory scanning of stack, data segments, and heap

## Features
- Custom `GC_malloc(size_t size)` replacement for `malloc`
- `GC_collect()` function to manually trigger garbage collection
- Conservative pointer scanning for heap roots from stack and data
- Simple pointer tagging to mark used blocks
- Basic memory allocator backed by `sbrk` system call
- Fully self-contained, single-file implementation

## Usage

### Integration
- Include the GC source in your project.
- Call `GC_init()` once at program start.
- Allocate memory with `GC_malloc()` instead of standard `malloc`.
- Call `GC_collect()` whenever you want to perform garbage collection.

### Example
```c
GC_init();
int *arr = (int*)GC_malloc(100 * sizeof(int));
GC_collect();
```

## How to Build

```bash
gcc -Wall -o gc_test garbage_collector.c
./gc_test
```

- For 64-bit Linux, the GC includes fixes to the inline assembly to avoid register mismatch errors.
- `gcc-multilib` or `-m32` is not required if compiled for 64-bit with the updated assembly or alternate stack pointer retrieval.

## Limitations and Warnings
- This GC is an educational prototype, not production-quality.
- Conservative pointer scanning may retain garbage if integers resemble pointers.
- No multithreading support; allocator and GC are not thread-safe.
- Assumes Linux-like environment with `/proc/self/stat` available for stack bounds.
- Uses low-level pointer manipulation and inline assembly (can be platform-dependent).
- No integration with standard library malloc or other allocators.
- Users must trigger `GC_collect()` manually.

## Design Highlights
- Uses a `header_t` struct for block headers containing size and linked-list pointers.
- Memory allocated in page-sized chunks using `sbrk`.
- Marking uses pointer tagging on `next` pointers in used lists.
- Scans the stack, data segments, and heap blocks conservatively.
- Sweep phase moves unmarked blocks back to the free list and updates pointers.

## References
Includes concepts inspired by:
- Boehm-Demers-Weiser conservative GC algorithm
- Unix memory models (`sbrk`, `/proc/self/stat`)
- Simple mark-and-sweep algorithms from educational resources