#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "allocator.h"

// Simple pseudo-random XOR cipher using a key string
static void xor_prng(unsigned char *data, size_t size, const char *key) {
    size_t keylen = strlen(key);
    uint32_t state = 0xDEADBEEF; // initial state
    for (size_t i = 0; i < size; i++) {
        state = (state * 1664525 + 1013904223); // LCG PRNG
        data[i] ^= key[i % keylen] ^ (uint8_t)(state & 0xFF);
    }
}

static int xor_file_prng(const char *infile, const char *outfile, const char *key) {
    FILE *fin = fopen(infile, "rb");
    if (!fin) { perror("Error opening input file"); return 1; }

    FILE *fout = fopen(outfile, "wb");
    if (!fout) { perror("Error opening output file"); fclose(fin); return 1; }

    fseek(fin, 0, SEEK_END);
    long filesize = ftell(fin);
    rewind(fin);
    if (filesize <= 0) { fprintf(stderr, "Empty or invalid file.\n"); fclose(fin); fclose(fout); return 1; }

    unsigned char *buffer = (unsigned char *) mini_malloc(filesize);
    if (!buffer) { fprintf(stderr, "Memory allocation failed.\n"); fclose(fin); fclose(fout); return 1; }

    size_t read_bytes = fread(buffer, 1, filesize, fin);
    if (read_bytes != (size_t)filesize) { fprintf(stderr, "Error reading file.\n"); mini_free(buffer); fclose(fin); fclose(fout); return 1; }

    // Apply pseudo-random XOR cipher
    xor_prng(buffer, filesize, key);

    size_t written = fwrite(buffer, 1, filesize, fout);
    if (written != (size_t)filesize) { fprintf(stderr, "Error writing output file.\n"); mini_free(buffer); fclose(fin); fclose(fout); return 1; }

    mini_free(buffer);
    fclose(fin);
    fclose(fout);
    return 0;
}

int cmd_encrypt(int argc, char **argv) {
    if (argc < 4) {
        printf("Usage: %s encrypt <infile> <outfile> <key>\n", argv[-1]);
        return 1;
    }
    return xor_file_prng(argv[1], argv[2], argv[3]);
}

int cmd_decrypt(int argc, char **argv) {
    if (argc < 4) {
        printf("Usage: %s decrypt <infile> <outfile> <key>\n", argv[-1]);
        return 1;
    }
    return xor_file_prng(argv[1], argv[2], argv[3]);
}
