// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
/*
 * The CCM: 64 KB of zero wait state RAM on the CPU's data bus, off the bus the audio, ADC and display DMA use. No DMA
 * reaches it, so nothing there may be a DMA buffer: the DMA buffers are statics in main RAM. In link order
 * (common.ld):
 *
 *   .ccmdata  RFOUNDRY_CPU_DATA, hot tables, copied from flash
 *   .ccmbss   RFOUNDRY_CPU_RAM, zeroed
 *   .ccmram   RFOUNDRY_CPU_RAM_NOINIT, left as it is
 *   heap      the rest: the RTOS heap, and with it every task stack (so nothing on a stack or from pvPortMalloc may be
 *             a DMA buffer either)
 *
 * The heap grows and shrinks with the statics above it, so the CCM stays full; the link fails when it would get less
 * than _Min_Task_Heap.
 */

#include <stddef.h>
#include <stdint.h>
#include "FreeRTOS.h"

extern uint32_t _sccmdata[], _eccmdata[], _siccmdata[], _sccmbss[], _eccmbss[];
extern uint8_t _sccmheap[], _eccmheap[];

// From __libc_init_array, before main and before any interrupt (the CCM clock is on from reset), and before anything
// allocates
static void ccm_init(void)
{
	const uint32_t *src = _siccmdata;

	for (uint32_t *p = _sccmdata; p < _eccmdata; p++)
		*p = *src++;
	for (uint32_t *p = _sccmbss; p < _eccmbss; p++)
		*p = 0;

	HeapRegion_t heap[] = {
		{ _sccmheap, (size_t)(_eccmheap - _sccmheap) },
		{ NULL, 0 },
	};
	vPortDefineHeapRegions(heap);
}
__attribute__((section(".preinit_array"), used)) static void (*const ccm_init_entry)(void) = ccm_init;

// What the heap was asked for since boot (the tasks view carries it): the biggest single request, and how many were a
// kilobyte or more. A radio whose heap runs out then says whether one large block or many small ones took it
static uint32_t heap_alloc_max;
static uint16_t heap_alloc_over_1k;

void ccm_heap_note(size_t size)
{
	if (size > heap_alloc_max)
		heap_alloc_max = (uint32_t)size;
	if (size >= 1024u && heap_alloc_over_1k != 0xFFFFu)
		heap_alloc_over_1k++;
}

uint32_t ccm_heap_alloc_max(void) { return heap_alloc_max; }
uint16_t ccm_heap_alloc_over_1k(void) { return heap_alloc_over_1k; }

// The largest task stack the heap gave out, and whose (traceTASK_CREATE): with the allocation counters it says where
// the heap went (the tasks view)
static char heap_task_max_name[9];
static uint16_t heap_task_max_words;

void ccm_heap_task(const char *name, unsigned words)
{
	if (words > heap_task_max_words) {
		heap_task_max_words = (uint16_t)words;
		for (unsigned i = 0; i < 8u; i++)
			heap_task_max_name[i] = (name != NULL && name[i] != '\0') ? name[i] : '\0';
		heap_task_max_name[8] = '\0';
	}
}

uint16_t ccm_heap_task_max_words(void) { return heap_task_max_words; }
const char *ccm_heap_task_max_name(void) { return heap_task_max_name; }
