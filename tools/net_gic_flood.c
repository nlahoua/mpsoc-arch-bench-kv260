/* SPDX-License-Identifier: PolyForm-Noncommercial-1.0.0 */
/*
 * Zero-dependency Gigabit Ethernet / GIC Interrupt Storm Generator (Linux).
 * Used as reproducible disturbance load alongside iperf3 in Module 04.
 *
 * Build: gcc -O2 -Wall -Wextra tools/net_gic_flood.c -pthread -o net_gic_flood
 * Usage:
 *   ./net_gic_flood --mode server --port 5202
 *   ./net_gic_flood --mode client --host 192.168.137.2 --port 5202 --secs 10 --threads 2 --size 1400
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    const char *host;
    int port;
    int secs;
    int pkt_size;
    int tid;
    uint64_t bytes;
    uint64_t pkts;
} WorkerArg;

static uint64_t now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ULL + (uint64_t)ts.tv_nsec;
}

static void *client_thread(void *vp) {
    WorkerArg *a = (WorkerArg *)vp;
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return NULL;
    struct sockaddr_in dst;
    memset(&dst, 0, sizeof(dst));
    dst.sin_family = AF_INET;
    dst.sin_port = htons((uint16_t)a->port);
    inet_pton(AF_INET, a->host, &dst.sin_addr);

    uint8_t *buf = (uint8_t *)calloc(1, (size_t)a->pkt_size);
    if (!buf) { close(fd); return NULL; }
    uint64_t end_t = now_ns() + (uint64_t)a->secs * 1000000000ULL;
    uint64_t seq = 0;
    while (now_ns() < end_t) {
        memcpy(buf, &seq, sizeof(seq));
        ssize_t n = sendto(fd, buf, (size_t)a->pkt_size, 0, (struct sockaddr *)&dst, sizeof(dst));
        if (n > 0) {
            a->bytes += (uint64_t)n;
            a->pkts++;
            seq++;
        }
    }
    free(buf);
    close(fd);
    return NULL;
}

static int run_server(int port) {
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { perror("socket"); return 1; }
    int one = 1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
    int rcv = 4 * 1024 * 1024;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &rcv, sizeof(rcv));
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = INADDR_ANY;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0) { perror("bind"); close(fd); return 1; }
    uint8_t buf[2048];
    for (;;) {
        ssize_t n = recv(fd, buf, sizeof(buf), 0);
        if (n < 0 && errno != EINTR) break;
    }
    close(fd);
    return 0;
}

int main(int argc, char **argv) {
    const char *mode = "server";
    const char *host = "127.0.0.1";
    int port = 5202, secs = 5, threads = 2, pkt_size = 1400;
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--mode") && i + 1 < argc) mode = argv[++i];
        else if (!strcmp(argv[i], "--host") && i + 1 < argc) host = argv[++i];
        else if (!strcmp(argv[i], "--port") && i + 1 < argc) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--secs") && i + 1 < argc) secs = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--threads") && i + 1 < argc) threads = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--size") && i + 1 < argc) pkt_size = atoi(argv[++i]);
    }
    if (!strcmp(mode, "server")) return run_server(port);
    if (threads < 1) threads = 1;
    if (threads > 8) threads = 8;
    if (pkt_size < 16) pkt_size = 16;
    if (pkt_size > 1472) pkt_size = 1472;
    pthread_t th[8];
    WorkerArg args[8];
    memset(args, 0, sizeof(args));
    for (int i = 0; i < threads; ++i) {
        args[i].host = host; args[i].port = port; args[i].secs = secs;
        args[i].pkt_size = pkt_size; args[i].tid = i;
        pthread_create(&th[i], NULL, client_thread, &args[i]);
    }
    uint64_t tot_b = 0, tot_p = 0;
    for (int i = 0; i < threads; ++i) {
        pthread_join(th[i], NULL);
        tot_b += args[i].bytes;
        tot_p += args[i].pkts;
    }
    double mbps = ((double)tot_b * 8.0) / ((double)secs * 1e6);
    printf("{\"pkts\":%llu,\"bytes\":%llu,\"mbps\":%.2f}\n",
           (unsigned long long)tot_p, (unsigned long long)tot_b, mbps);
    return 0;
}
