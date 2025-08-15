// src/webserver.c
#define _DEFAULT_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

#include "allocator.h"

static volatile sig_atomic_t g_stop_server = 0;
static void handle_sigint(int s) { (void)s; g_stop_server = 1; }

static void perror_and_close(const char *msg, int fd) {
    perror(msg);
    if (fd >= 0) close(fd);
}

static int make_listen_socket(uint16_t port) {
    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) return -1;

    int one = 1;
    setsockopt(listen_fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = INADDR_ANY;
    addr.sin_port = htons(port);

    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(listen_fd);
        return -1;
    }

    if (listen(listen_fd, 10) < 0) {
        close(listen_fd);
        return -1;
    }

    return listen_fd;
}

// Read a line ending with \r\n
static char *sock_readline(int fd) {
    size_t cap = 256, len = 0;
    char *buf = (char *)mini_malloc(cap);
    if (!buf) return NULL;

    while (1) {
        ssize_t r = recv(fd, buf + len, 1, 0);
        if (r <= 0) break;
        len += (size_t)r;
        if (len >= 2 && buf[len-2] == '\r' && buf[len-1] == '\n') break;
        if (len + 1 >= cap) {
            cap *= 2;
            char *nb = (char *)mini_realloc(buf, cap);
            if (!nb) { mini_free(buf); return NULL; }
            buf = nb;
        }
    }
    buf[len] = '\0';
    return buf;
}

static int sock_write_all(int fd, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    size_t sent = 0;
    while (sent < len) {
        ssize_t s = send(fd, p + sent, len - sent, 0);
        if (s <= 0) return -1;
        sent += (size_t)s;
    }
    return 0;
}

static void serve_file(int fd, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        const char *resp = "HTTP/1.1 404 Not Found\r\nContent-Length: 13\r\n\r\n404 Not Found\n";
        sock_write_all(fd, resp, strlen(resp));
        return;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);

    const char *ctype = "application/octet-stream";
    const char *ext = strrchr(path, '.');
    if (ext) {
        if (strcmp(ext, ".html") == 0 || strcmp(ext, ".htm") == 0) ctype = "text/html";
        else if (strcmp(ext, ".txt") == 0) ctype = "text/plain";
        else if (strcmp(ext, ".css") == 0) ctype = "text/css";
        else if (strcmp(ext, ".js") == 0) ctype = "application/javascript";
        else if (strcmp(ext, ".png") == 0) ctype = "image/png";
        else if (strcmp(ext, ".jpg") == 0 || strcmp(ext, ".jpeg") == 0) ctype = "image/jpeg";
    }

    char header[512];
    int hlen = snprintf(header, sizeof(header),
                        "HTTP/1.1 200 OK\r\nContent-Type: %s\r\nContent-Length: %ld\r\nConnection: close\r\n\r\n",
                        ctype, sz);
    sock_write_all(fd, header, (size_t)hlen);

    size_t bufsize = 16 * 1024;
    uint8_t *buf = (uint8_t *)mini_malloc(bufsize);
    while (!feof(f)) {
        size_t r = fread(buf, 1, bufsize, f);
        if (r > 0) {
            if (sock_write_all(fd, buf, r) != 0) break;
        } else break;
    }
    mini_free(buf);
    fclose(f);
}

static int ensure_uploads_dir(void) {
    struct stat st;
    if (stat("uploads", &st) == 0) {
        if (S_ISDIR(st.st_mode)) return 0;
        return -1;
    }
    if (mkdir("uploads", 0755) < 0 && errno != EEXIST) return -1;
    return 0;
}

// XOR encrypt file using custom allocator
static int xor_encrypt_file(const char *inpath, const char *outpath, const uint8_t *key, size_t klen) {
    FILE *in = fopen(inpath, "rb");
    if (!in) return -1;
    FILE *out = fopen(outpath, "wb");
    if (!out) { fclose(in); return -1; }

    size_t bufsize = 64 * 1024;
    uint8_t *buf = (uint8_t *)mini_malloc(bufsize);
    if (!buf) { fclose(in); fclose(out); return -1; }

    size_t ks_pos = 0, ok = 0;
    while (1) {
        size_t r = fread(buf, 1, bufsize, in);
        if (r == 0) break;
        for (size_t i = 0; i < r; ++i) buf[i] ^= key[ks_pos++ % klen];
        if (fwrite(buf, 1, r, out) != r) { ok = -1; break; }
    }

    mini_free(buf);
    fclose(in);
    fclose(out);
    return ok;
}

static void handle_client(int client_fd) {
    char *line = sock_readline(client_fd);
    if (!line) { close(client_fd); return; }

    char method[16] = {0}, path[512] = {0};
    if (sscanf(line, "%15s %511s", method, path) != 2) {
        mini_free(line);
        close(client_fd);
        return;
    }
    mini_free(line);

    // Read headers
    size_t content_length = 0;
    char filename_hdr[256] = {0};
    while (1) {
        char *hdr = sock_readline(client_fd);
        if (!hdr) break;
        if (strcmp(hdr, "\r\n") == 0 || strcmp(hdr, "\n") == 0) { mini_free(hdr); break; }
        if (strncasecmp(hdr, "Content-Length:", 15) == 0)
            content_length = (size_t)strtoul(hdr + 15, NULL, 10);
        if (strncasecmp(hdr, "X-Filename:", 11) == 0) {
            char *val = hdr + 11;
            while (*val == ' ' || *val == '\t') ++val;
            strncpy(filename_hdr, val, sizeof(filename_hdr)-1);
            char *cr = strchr(filename_hdr, '\r'); if (cr) *cr = '\0';
            char *nl = strchr(filename_hdr, '\n'); if (nl) *nl = '\0';
        }
        mini_free(hdr);
    }

    if (strcmp(method, "GET") == 0) {
        char local_path[1024];
        if (strcmp(path, "/") == 0) strcpy(local_path, "index.html");
        else snprintf(local_path, sizeof(local_path), ".%s", path[0]=='/'? path:"/");

        serve_file(client_fd, local_path);
        close(client_fd);
        return;
    } else if (strcmp(method, "POST") == 0 && strcmp(path, "/upload") == 0) {
        if (content_length == 0) {
            const char *resp = "HTTP/1.1 400 Bad Request\r\nContent-Length: 11\r\n\r\nNo Body\n";
            sock_write_all(client_fd, resp, strlen(resp));
            close(client_fd);
            return;
        }

        if (ensure_uploads_dir() != 0) {
            const char *resp = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 21\r\n\r\nCannot create uploads\n";
            sock_write_all(client_fd, resp, strlen(resp));
            close(client_fd);
            return;
        }

        char outname[512];
        if (filename_hdr[0]) snprintf(outname, sizeof(outname), "uploads/%s", filename_hdr);
        else snprintf(outname, sizeof(outname), "uploads/upload_%ld.bin", (long)time(NULL));

        int fd = open(outname, O_CREAT | O_TRUNC | O_WRONLY, 0644);
        if (fd < 0) { perror_and_close("open", fd); close(client_fd); return; }

        size_t remaining = content_length;
        size_t bufsize = 16*1024;
        uint8_t *buf = (uint8_t *)mini_malloc(bufsize);
        int write_err = 0;
        while (remaining > 0) {
            ssize_t toread = remaining < bufsize ? (ssize_t)remaining : (ssize_t)bufsize;
            ssize_t r = recv(client_fd, buf, (size_t)toread, 0);
            if (r <= 0) { write_err = 1; break; }
            if (write(fd, buf, (size_t)r) != r) { write_err = 1; break; }
            remaining -= (size_t)r;
        }
        mini_free(buf);
        close(fd);

        if (write_err) {
            const char *resp = "HTTP/1.1 500 Internal Server Error\r\nContent-Length: 18\r\n\r\nUpload Failed\n";
            sock_write_all(client_fd, resp, strlen(resp));
            close(client_fd);
            return;
        }

        const uint8_t xor_key[] = {0x42,0x13,0x37,0xC0,0xFF,0xEE,0xAA,0x55};
        char encpath[1024];
        snprintf(encpath, sizeof(encpath), "%s.enc", outname);
        xor_encrypt_file(outname, encpath, xor_key, sizeof(xor_key));

        char body[1024];
        int blen = snprintf(body, sizeof(body), "Saved: %s\nEncrypted: %s\n", outname, encpath);
        char header[256];
        int hlen = snprintf(header, sizeof(header),
                            "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: %d\r\n\r\n", blen);
        sock_write_all(client_fd, header, (size_t)hlen);
        sock_write_all(client_fd, body, (size_t)blen);
        close(client_fd);
        return;
    } else {
        const char *resp = "HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 18\r\n\r\nMethod Not Allowed\n";
        sock_write_all(client_fd, resp, strlen(resp));
        close(client_fd);
        return;
    }
}

int cmd_runserver(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr,"Usage: minios runserver <port>\n"); return 1; }
    int port = atoi(argv[1]);
    if (port <= 0 || port > 65535) { fprintf(stderr,"Invalid port\n"); return 1; }

    signal(SIGINT, handle_sigint);
    signal(SIGTERM, handle_sigint);

    int listen_fd = make_listen_socket((uint16_t)port);
    if (listen_fd < 0) { perror("Failed to bind"); return 1; }

    printf("[webserver] Listening on 0.0.0.0:%d\n", port);

    while (!g_stop_server) {
        struct sockaddr_in client_addr;
        socklen_t addrlen = sizeof(client_addr);
        int client_fd = accept(listen_fd, (struct sockaddr *)&client_addr, &addrlen);
        if (client_fd < 0) { if (errno == EINTR) continue; perror("accept"); break; }
        handle_client(client_fd);
    }

    close(listen_fd);
    printf("[webserver] Server stopped\n");
    return 0;
}
