#define _DEFAULT_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
#include <netinet/ip.h>
#include <netinet/ip_icmp.h>
#include <netinet/ip6.h>
#include <netinet/icmp6.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include "allocator.h" // Your custom allocator

#ifndef ICMP_ECHO
#define ICMP_ECHO 8
#endif
#ifndef ICMP_ECHOREPLY
#define ICMP_ECHOREPLY 0
#endif

#define COLOR_GREEN "\033[1;32m"
#define COLOR_RED   "\033[1;31m"
#define COLOR_RESET "\033[0m"

static volatile sig_atomic_t g_stop = 0;
static void on_sigint(int sig) { (void)sig; g_stop = 1; }

static uint16_t checksum(void *data, size_t len) {
    uint32_t sum = 0;
    uint16_t *ptr = (uint16_t *)data;
    while (len > 1) { sum += *ptr++; len -= 2; }
    if (len == 1) { uint16_t last = 0; *(uint8_t *)&last = *(uint8_t *)ptr; sum += last; }
    sum = (sum >> 16) + (sum & 0xFFFF);
    sum += (sum >> 16);
    return (uint16_t)(~sum);
}

static double timeval_diff_ms(const struct timeval *start, const struct timeval *end) {
    double s = (double)start->tv_sec * 1000.0 + (double)start->tv_usec / 1000.0;
    double e = (double)end->tv_sec * 1000.0 + (double)end->tv_usec / 1000.0;
    return e - s;
}

static void usage_ping(const char *prog) {
    fprintf(stderr, "Usage: %s ping <host> [count=4] [timeout_ms=1000] [interval_ms=1000] [size=56]\n", prog);
}

// TCP fallback ping
static int tcp_ping(const char *host, int port, int timeout_ms) {
    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) return 1;

    if (res->ai_family == AF_INET)
        ((struct sockaddr_in *)res->ai_addr)->sin_port = htons(port);
    else if (res->ai_family == AF_INET6)
        ((struct sockaddr_in6 *)res->ai_addr)->sin6_port = htons(port);

    int sock = socket(res->ai_family, SOCK_STREAM, 0);
    if (sock < 0) return 1;

    struct timeval tv = {timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));

    printf(COLOR_GREEN "[tcp-ping] Connecting to %s:%d ... " COLOR_RESET, host, port);
    fflush(stdout);
    int ret = connect(sock, res->ai_addr, res->ai_addrlen);
    if (ret == 0) printf("Success!\n");
    else printf(COLOR_RED "Failed (%s)\n" COLOR_RESET, strerror(errno));

    close(sock);
    freeaddrinfo(res);
    return (ret == 0) ? 0 : 1;
}

int cmd_ping(int argc, char **argv) {
    if (argc < 2) { usage_ping("minios"); return EXIT_FAILURE; }
    const char *host = argv[1];
    int count = (argc >= 3) ? atoi(argv[2]) : 4;
    int timeout_ms = (argc >= 4) ? atoi(argv[3]) : 1000;
    int interval_ms = (argc >= 5) ? atoi(argv[4]) : 1000;
    int data_len = (argc >= 6) ? atoi(argv[5]) : 56;

    if (count <= 0) count = 4;
    if (timeout_ms <= 0) timeout_ms = 1000;
    if (interval_ms <= 0) interval_ms = 1000;
    if (data_len < (int)sizeof(struct timeval)) data_len = sizeof(struct timeval);

    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_UNSPEC; // IPv4 or IPv6
    hints.ai_socktype = SOCK_RAW;

    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) {
        fprintf(stderr, COLOR_RED "[ping] getaddrinfo failed for '%s'. Falling back to TCP ping.\n" COLOR_RESET, host);
        return tcp_ping(host, 80, timeout_ms);
    }

    char dst_ipstr[INET6_ADDRSTRLEN] = {0};
    if (res->ai_family == AF_INET)
        inet_ntop(AF_INET, &((struct sockaddr_in *)res->ai_addr)->sin_addr, dst_ipstr, sizeof(dst_ipstr));
    else
        inet_ntop(AF_INET6, &((struct sockaddr_in6 *)res->ai_addr)->sin6_addr, dst_ipstr, sizeof(dst_ipstr));

    int proto = (res->ai_family == AF_INET) ? IPPROTO_ICMP : IPPROTO_ICMPV6;
    int sock = socket(res->ai_family, SOCK_RAW, proto);
    if (sock < 0) {
        fprintf(stderr, COLOR_RED "[ping] Raw ICMP not permitted. Falling back to TCP ping.\n" COLOR_RESET);
        freeaddrinfo(res);
        return tcp_ping(host, 80, timeout_ms);
    }

    struct timeval tv = {timeout_ms / 1000, (timeout_ms % 1000) * 1000};
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));

    printf("PING %s (%s): %d data bytes\n", host, dst_ipstr, data_len);

    struct sigaction sa = {0};
    sa.sa_handler = on_sigint;
    sigaction(SIGINT, &sa, NULL);

    const size_t pkt_len = ((res->ai_family == AF_INET) ? sizeof(struct icmphdr) : sizeof(struct icmp6_hdr)) + data_len;
    pid_t pid = getpid() & 0xFFFF;
    int sent = 0, received = 0;
    double rtt_min = 0, rtt_max = 0, rtt_sum = 0, rtt_sq_sum = 0;

    for (int seq = 1; seq <= count && !g_stop; ++seq) {
        uint8_t *packet = (uint8_t *)mini_malloc(pkt_len);
        memset(packet, 0, pkt_len);

        if (res->ai_family == AF_INET) {
            struct icmphdr *icmp = (struct icmphdr *)packet;
            icmp->type = ICMP_ECHO;
            icmp->un.echo.id = htons((uint16_t)pid);
            icmp->un.echo.sequence = htons((uint16_t)seq);
            struct timeval t_send;
            gettimeofday(&t_send, NULL);
            memcpy(packet + sizeof(struct icmphdr), &t_send, sizeof(t_send));
            for (size_t i = sizeof(t_send); i < data_len; ++i)
                packet[sizeof(struct icmphdr) + i] = (uint8_t)(i & 0xFF);
            icmp->checksum = checksum(packet, pkt_len);
        } else {
            struct icmp6_hdr *icmp6 = (struct icmp6_hdr *)packet;
            icmp6->icmp6_type = ICMP6_ECHO_REQUEST;
            icmp6->icmp6_id = htons((uint16_t)pid);
            icmp6->icmp6_seq = htons((uint16_t)seq);
            struct timeval t_send;
            gettimeofday(&t_send, NULL);
            memcpy(packet + sizeof(struct icmp6_hdr), &t_send, sizeof(t_send));
            for (size_t i = sizeof(t_send); i < data_len; ++i)
                packet[sizeof(struct icmp6_hdr) + i] = (uint8_t)(i & 0xFF);
            // checksum handled by kernel for IPv6
        }

        ssize_t s = sendto(sock, packet, pkt_len, 0, res->ai_addr, res->ai_addrlen);
        sent++;
        if (s < 0) {
            printf("Request timeout for icmp_seq %d\n", seq);
            mini_free(packet);
            usleep(interval_ms * 1000);
            continue;
        }

        uint8_t *recvbuf = (uint8_t *)mini_malloc(1500);
        struct sockaddr_storage from;
        socklen_t fromlen = sizeof(from);
        struct timeval t_recv;
        ssize_t r = recvfrom(sock, recvbuf, 1500, 0, (struct sockaddr *)&from, &fromlen);
        gettimeofday(&t_recv, NULL);

        if (r > 0) {
            double rtt_ms = 0;
            if (res->ai_family == AF_INET) {
                struct ip *iph = (struct ip *)recvbuf;
                int iphdr_len = iph->ip_hl * 4;
                struct icmphdr *icmpr = (struct icmphdr *)(recvbuf + iphdr_len);
                if (icmpr->type == ICMP_ECHOREPLY && ntohs(icmpr->un.echo.id) == (uint16_t)pid) {
                    struct timeval *t_sent_ptr = (struct timeval *)(recvbuf + iphdr_len + sizeof(struct icmphdr));
                    rtt_ms = timeval_diff_ms(t_sent_ptr, &t_recv);
                    printf(COLOR_GREEN "%zd bytes from %s: icmp_seq=%d ttl=%d time=%.2f ms\n" COLOR_RESET,
                           r - iphdr_len, dst_ipstr, seq, iph->ip_ttl, rtt_ms);
                }
            } else {
                struct icmp6_hdr *icmpr6 = (struct icmp6_hdr *)recvbuf;
                if (icmpr6->icmp6_type == ICMP6_ECHO_REPLY && ntohs(icmpr6->icmp6_id) == (uint16_t)pid) {
                    struct timeval *t_sent_ptr = (struct timeval *)(recvbuf + sizeof(struct icmp6_hdr));
                    rtt_ms = timeval_diff_ms(t_sent_ptr, &t_recv);
                    printf(COLOR_GREEN "%zd bytes from %s: icmp_seq=%d time=%.2f ms\n" COLOR_RESET,
                           r, dst_ipstr, seq, rtt_ms);
                }
            }

            if (rtt_ms > 0) {
                received++;
                if (received == 1) rtt_min = rtt_max = rtt_sum = rtt_sq_sum = rtt_ms;
                else {
                    if (rtt_ms < rtt_min) rtt_min = rtt_ms;
                    if (rtt_ms > rtt_max) rtt_max = rtt_ms;
                    rtt_sum += rtt_ms;
                    rtt_sq_sum += rtt_ms * rtt_ms;
                }
            }
        } else {
            printf(COLOR_RED "Request timeout for icmp_seq %d\n" COLOR_RESET, seq);
        }

        mini_free(packet);
        mini_free(recvbuf);
        if (!g_stop && seq < count) usleep(interval_ms * 1000);
    }

    printf("\n--- %s ping statistics ---\n", host);
    int lost = sent - received;
    double loss_pct = sent ? (100.0 * lost / sent) : 0.0;
    printf("%d packets transmitted, %d received, %.1f%% packet loss\n", sent, received, loss_pct);
    if (received > 0) {
        double avg = rtt_sum / received;
        double mdev = sqrt((rtt_sq_sum / received) - (avg * avg));
        printf("round-trip min/avg/max/mdev = %.2f/%.2f/%.2f/%.2f ms\n", rtt_min, avg, rtt_max, mdev);
    }

    freeaddrinfo(res);
    close(sock);

    if (received == 0) {
        printf(COLOR_RED "[ping] No ICMP replies. Trying TCP fallback...\n" COLOR_RESET);
        return tcp_ping(host, 80, timeout_ms);
    }
    return (received > 0) ? EXIT_SUCCESS : EXIT_FAILURE;
}
