#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "allocator.h"

// Forward declarations for module functions
// These will be implemented in their respective .c files
int cmd_ping(int argc, char **argv);
int cmd_encrypt(int argc, char **argv);
int cmd_decrypt(int argc, char **argv);
int cmd_runserver(int argc, char **argv);
int cmd_memsim(int argc, char **argv);

static void print_usage(const char *prog) {
    printf("MiniOS - A Userspace Operating System Toolkit\n");
    printf("Usage: %s <command> [options]\n", prog);
    printf("\nCommands:\n");
    printf("  ping <host>                - Send ICMP echo request\n");
    printf("  encrypt <in> <out>          - Encrypt a file\n");
    printf("  decrypt <in> <out>          - Decrypt a file\n");
    printf("  runserver <port>            - Run HTTP server\n");
    printf("  memsim <tracefile>          - Simulate virtual memory\n");
    printf("\nExample:\n");
    printf("  %s ping google.com\n", prog);
    printf("  %s encrypt file.txt out.enc\n", prog);
    printf("  %s runserver 8080\n", prog);
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }

    const char *cmd = argv[1];

    // Dispatch based on command
    if (strcmp(cmd, "ping") == 0) {
        return cmd_ping(argc - 1, argv + 1);
    } 
    else if (strcmp(cmd, "encrypt") == 0) {
        return cmd_encrypt(argc - 1, argv + 1);
    }
    else if (strcmp(cmd, "decrypt") == 0) {
        return cmd_decrypt(argc - 1, argv + 1);
    }
    else if (strcmp(cmd, "runserver") == 0) {
        return cmd_runserver(argc - 1, argv + 1);
    }
    else if (strcmp(cmd, "memsim") == 0) {
        return cmd_memsim(argc - 1, argv + 1);
    }
    else {
        fprintf(stderr, "Unknown command: %s\n\n", cmd);
        print_usage(argv[0]);
        return EXIT_FAILURE;
    }
}
