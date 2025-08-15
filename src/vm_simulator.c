// src/vm_simulator.c
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include "allocator.h"

#define PAGE_SIZE 4096
#define MAX_PAGES 1024
#define MAX_FRAMES 128

typedef struct {
    int page_num;
    void *frame;
    int valid;
    unsigned long last_access; // for LRU
} Frame;

static Frame frames[MAX_FRAMES];
static unsigned long access_counter = 0;

static int num_frames = 0;
static char policy[16] = "LRU";

static void init_frames(void) {
    for (int i = 0; i < num_frames; i++) {
        frames[i].valid = 0;
        frames[i].page_num = -1;
        frames[i].frame = NULL;
        frames[i].last_access = 0;
    }
}

static int find_page_in_frames(int page_num) {
    for (int i = 0; i < num_frames; i++) {
        if (frames[i].valid && frames[i].page_num == page_num)
            return i;
    }
    return -1;
}

static int find_victim_frame(void) {
    int victim = 0;
    unsigned long oldest = frames[0].last_access;
    for (int i = 1; i < num_frames; i++) {
        if (frames[i].last_access < oldest) {
            oldest = frames[i].last_access;
            victim = i;
        }
    }
    return victim;
}

static void allocate_frame(int frame_idx, int page_num) {
    if (frames[frame_idx].valid) {
        // Evict old page
        mini_free(frames[frame_idx].frame);
    }
    frames[frame_idx].frame = mini_malloc(PAGE_SIZE);
    memset(frames[frame_idx].frame, 0, PAGE_SIZE);
    frames[frame_idx].valid = 1;
    frames[frame_idx].page_num = page_num;
    frames[frame_idx].last_access = access_counter;
}

int cmd_memsim(int argc, char **argv) {
    if (argc < 4) {
        fprintf(stderr, "Usage: %s memsim <tracefile> <num_frames> <policy>\n", argv[0]);
        return 1;
    }

    num_frames = atoi(argv[2]);
    if (num_frames <= 0 || num_frames > MAX_FRAMES) {
        fprintf(stderr, "Invalid number of frames.\n");
        return 1;
    }
    strncpy(policy, argv[3], sizeof(policy) - 1);

    FILE *f = fopen(argv[1], "r");
    if (!f) {
        perror("Cannot open trace file");
        return 1;
    }

    char op;
    int addr;
    int accesses = 0, faults = 0;
    init_frames();

    while (fscanf(f, " %c %d", &op, &addr) == 2) {
        if (op != 'R' && op != 'W') continue;
        accesses++;
        access_counter++;

        int page_num = addr / PAGE_SIZE;
        int offset = addr % PAGE_SIZE;

        int idx = find_page_in_frames(page_num);
        if (idx != -1) {
            // Page hit
            frames[idx].last_access = access_counter;
        } else {
            // Page fault
            faults++;
            int empty_idx = -1;
            for (int i = 0; i < num_frames; i++) {
                if (!frames[i].valid) {
                    empty_idx = i;
                    break;
                }
            }
            if (empty_idx != -1) {
                allocate_frame(empty_idx, page_num);
            } else {
                int victim = find_victim_frame(); // LRU
                allocate_frame(victim, page_num);
            }
        }

        // Simulate read/write
        int frame_idx = find_page_in_frames(page_num);
        char *ptr = (char *)frames[frame_idx].frame;
        if (op == 'W') {
            ptr[offset] ^= 0xAA;
        } else {
            volatile char tmp = ptr[offset];
            (void)tmp;
        }
    }

    fclose(f);

    for (int i = 0; i < num_frames; i++) {
        if (frames[i].valid) {
            mini_free(frames[i].frame);
        }
    }

    printf("Simulation complete.\n");
    printf("Accesses: %d\n", accesses);
    printf("Page faults: %d\n", faults);
    printf("Replacement policy: %s\n", policy);
    return 0;
}
