/* PES11PORT — red ad hoc propia de PES 2011 Recomp, solo en la misma LAN.
 *
 * Los clientes de este Recomp hablan un protocolo UDP propio (magic "P11N1"):
 * descubrimiento por difusión/difusión dirigida y pares explícitos, PDP para
 * los mensajes del juego y Matching para el lobby. No hay servidor externo ni
 * compatibilidad con PSP/PPSSPP: solo se entienden instancias de este Recomp. */
#include "net.h"

#include <psprecomp/cpu.h>
#include <psprecomp/dispatch.h>
#include <psprecomp/hle.h>
#include <psprecomp/mem.h>

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define NET_MAGIC "P11N2"
#define DEFAULT_PORT 27620
#define MAX_PEERS 16
#define MAX_PDP 8
#define PDP_QUEUE 64
#define MAX_PACKET 2048
#define NAME_MAX 16
#define HELLO_USEC 500000u
#define SWEEP_USEC 3000000u
#define MATCH_OPT_MAX 2048   /* PES 2011 usa hello de 1172 B (optlen exacto comprobado en el callback) */
#define MATCH_EVENTS 32
#define SCRATCH 0x087F4000u
#define ERR_ADHOC_INVALID_ARG 0x80410711u
#define ERR_ADHOC_WOULD_BLOCK 0x80410709u
#define ERR_ADHOC_TIMEOUT 0x80410715u
#define ERR_ADHOC_INVALID_ID 0x80410701u
#define ERR_ADHOC_NOT_ENOUGH 0x80410712u

typedef struct {
    int seen;
    uint8_t mac[6];
    struct sockaddr_in addr;
    uint64_t seen_us;
    char group[9];
    char name[NAME_MAX + 1];
} peer;

typedef struct {
    uint8_t mac[6];
    uint16_t sport;
    uint16_t len;
    uint8_t data[MAX_PACKET];
} pdp_packet;

typedef struct {
    int used;
    uint16_t port;
    pdp_packet *q;
    int head, count;
} pdp_socket;

static struct {
    int sock, log;
    uint8_t mac[6];
    char name[NAME_MAX + 1];
    char group[9];
    int connected;
    uint32_t handler, handler_arg;
    int pending_event;
    peer peers[MAX_PEERS];
    struct sockaddr_in extra[MAX_PEERS];
    int nextra;
    pdp_socket pdp[MAX_PDP];
    uint64_t last_hello, last_sweep;
    uint64_t pdp_tx, pdp_rx;
    int port;
} N = { .sock = -1 };

static pthread_mutex_t open_mu = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t rx_mu = PTHREAD_MUTEX_INITIALIZER;

static uint64_t wall_usec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
}

static void nlog(const char *fmt, ...) {
    if (!N.log) return;
    va_list ap;
    va_start(ap, fmt);
    fprintf(stderr, "[net11 %8.3f] ", (double)(wall_usec() % 100000000u) / 1e6);
    vfprintf(stderr, fmt, ap);
    fprintf(stderr, "\n");
    va_end(ap);
}

static void guest_read(void *dst, uint32_t addr, uint32_t len) {
    if (psp_mem_read_block(dst, addr, len) != 0)
        for (uint32_t i = 0; i < len; i++) ((uint8_t *)dst)[i] = psp_read8(addr + i);
}
static void guest_write(uint32_t addr, const void *src, uint32_t len) {
    if (psp_mem_write_block(addr, src, len) != 0)
        for (uint32_t i = 0; i < len; i++) psp_write8(addr + i, ((const uint8_t *)src)[i]);
}

/* Llama a una función del juego desde HLE, con la pila del huésped. */
static void call_guest(uint32_t fn, uint32_t a0, uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4) {
    if (!fn) return;
    psp_cpu_state saved = psp_cpu;
    psp_cpu.r[PSP_REG_A0] = a0; psp_cpu.r[PSP_REG_A1] = a1;
    psp_cpu.r[PSP_REG_A2] = a2; psp_cpu.r[PSP_REG_A3] = a3;
    psp_cpu.r[8] = a4;
    psp_cpu.r[PSP_REG_SP] = (saved.r[PSP_REG_SP] - 0x200) & ~15u;
    psp_cpu.r[PSP_REG_RA] = 0;
    psp_dispatch(fn);
    psp_cpu = saved;
}

static uint32_t device_id(void) {
    static uint32_t id;
    if (id) return id;
    char path[1024];
    snprintf(path, sizeof path, "%s/net_id", psp_io_root() ? psp_io_root() : ".");
    FILE *f = fopen(path, "r");
    if (!f || fscanf(f, "%x", &id) != 1 || !id) {
        FILE *r = fopen("/dev/urandom", "rb");
        if (!r || fread(&id, sizeof id, 1, r) != 1 || !id) id = (uint32_t)time(NULL) ^ ((uint32_t)getpid() << 16);
        if (r) fclose(r);
        FILE *w = fopen(path, "w");
        if (w) { fprintf(w, "%08x\n", id); fclose(w); }
    }
    if (f) fclose(f);
    return id;
}

static void clean_name(char *dst, const char *src, size_t cap) {
    size_t n = 0;
    for (const char *p = src; p && *p && n + 1 < cap; p++) {
        const unsigned char c = (unsigned char)*p;
        if (c >= 0x20 && c < 0x7F && c != '|' && c != '=') dst[n++] = (char)c;
    }
    while (n && dst[n - 1] == ' ') n--;
    dst[n] = 0;
}

/* El nombre del dispositivo lo elige el jugador en Configuracion LAN (launcher) y Viaja en el
 * saludo P11N2 para identificar la instancia en la LAN; PES11_NET_NAME o lan_nombre.txt en
 * pruebas de escritorio. */
static void net_name_init(void) {
    if (N.name[0]) return;
    char src[128] = "";
    const char *e = getenv("PES11_NET_NAME");
    if (e && *e) snprintf(src, sizeof src, "%s", e);
    else {
        char path[1024];
        snprintf(path, sizeof path, "%s/lan_nombre.txt", psp_io_root() ? psp_io_root() : ".");
        FILE *f = fopen(path, "r");
        if (f) { if (!fgets(src, sizeof src, f)) src[0] = 0; fclose(f); }
    }
    clean_name(N.name, src, sizeof N.name);
    if (!N.name[0]) snprintf(N.name, sizeof N.name, "PES2011");
}

static int net_open_locked(void) {
    if (N.sock >= 0) return 0;
    N.log = getenv("PES11_NET_LOG") != NULL;
    const char *pe = getenv("PES11_NET_PORT");
    const int port = pe && *pe ? atoi(pe) : DEFAULT_PORT;
    N.port = port;
    N.sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (N.sock < 0) return -1;
    int on = 1;
    setsockopt(N.sock, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
    setsockopt(N.sock, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    int bufsize = 256 * 1024;
    setsockopt(N.sock, SOL_SOCKET, SO_RCVBUF, &bufsize, sizeof bufsize);
    setsockopt(N.sock, SOL_SOCKET, SO_SNDBUF, &bufsize, sizeof bufsize);
    fcntl(N.sock, F_SETFL, fcntl(N.sock, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in a = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port),
                             .sin_addr.s_addr = htonl(INADDR_ANY) };
    if (bind(N.sock, (struct sockaddr *)&a, sizeof a) != 0) {
        fprintf(stderr, "[net11] no se puede abrir UDP %d: %s\n", port, strerror(errno));
        close(N.sock); N.sock = -1; return -1;
    }
    const uint32_t id = device_id();
    uint32_t h = 2166136261u ^ (uint32_t)port;
    for (int k = 0; k < 4; k++) h = (h ^ (uint8_t)(id >> (8 * k))) * 16777619u;
    N.mac[0] = 0x02; N.mac[1] = 0x50; N.mac[2] = 0x31; N.mac[3] = (uint8_t)(h >> 16);
    N.mac[4] = (uint8_t)(h >> 8); N.mac[5] = (uint8_t)h;
    net_name_init();

    const char *peers = getenv("PES11_NET_PEERS");
    for (const char *p = peers; p && *p && N.nextra < MAX_PEERS; ) {
        char ip[64];
        const size_t n = strcspn(p, ":,");
        if (n == 0 || n >= sizeof ip) break;
        memcpy(ip, p, n); ip[n] = 0;
        int pp = DEFAULT_PORT;
        p += n;
        if (*p == ':') { pp = atoi(p + 1); p += 1 + strcspn(p + 1, ","); }
        if (*p == ',') p++;
        struct sockaddr_in e = { .sin_family = AF_INET, .sin_port = htons((uint16_t)pp) };
        if (inet_pton(AF_INET, ip, &e.sin_addr) == 1) N.extra[N.nextra++] = e;
    }
    nlog("UDP %d MAC %02X:%02X:%02X:%02X:%02X:%02X nombre=\"%s\" peers=%d", port,
         N.mac[0], N.mac[1], N.mac[2], N.mac[3], N.mac[4], N.mac[5], N.name, N.nextra);
    return 0;
}

static int net_open(void) {
    pthread_mutex_lock(&open_mu);
    const int r = net_open_locked();
    pthread_mutex_unlock(&open_mu);
    return r;
}

static int find_peer(const uint8_t *mac) {
    for (int i = 0; i < MAX_PEERS; i++)
        if (N.peers[i].seen && !memcmp(N.peers[i].mac, mac, 6)) return i;
    return -1;
}

/* Los grupos de adhocctl separan salas (LOBBY) y partidas (GAME9C7): los paquetes
 * de PDP/Matching solo se entregan y envían dentro del mismo grupo. */
static int same_group(const peer *p) {
    return !memcmp(p->group, N.group, 8);
}

static size_t header(uint8_t *b, int type) {
    memcpy(b, NET_MAGIC, 4);
    b[4] = (uint8_t)type;
    memcpy(b + 5, N.mac, 6);
    return 11;
}

static void send_hello(void) {
    uint8_t b[64];
    size_t n = header(b, 1);
    memset(b + n, 0, 8);
    memcpy(b + n, N.group, strnlen(N.group, 8));
    n += 8;
    net_name_init();
    uint8_t nm[NAME_MAX];
    memset(nm, 0, sizeof nm);
    memcpy(nm, N.name, strnlen(N.name, NAME_MAX));
    memcpy(b + n, nm, NAME_MAX);
    n += NAME_MAX;
    struct sockaddr_in bc = { .sin_family = AF_INET, .sin_port = htons((uint16_t)N.port),
                              .sin_addr.s_addr = htonl(INADDR_BROADCAST) };
    sendto(N.sock, b, n, 0, (struct sockaddr *)&bc, sizeof bc);
    int known = 0;
    for (int i = 0; i < MAX_PEERS; i++) known |= N.peers[i].seen != 0;
    const uint64_t now = wall_usec();
    const int sweep = !known && now - N.last_sweep >= SWEEP_USEC;
    if (sweep) N.last_sweep = now;
    struct ifaddrs *ifs = NULL;
    if (getifaddrs(&ifs) == 0) {
        for (const struct ifaddrs *f = ifs; f; f = f->ifa_next) {
            if (!f->ifa_addr || f->ifa_addr->sa_family != AF_INET || (f->ifa_flags & IFF_LOOPBACK) ||
                !(f->ifa_flags & IFF_UP)) continue;
            const uint32_t self = ntohl(((const struct sockaddr_in *)f->ifa_addr)->sin_addr.s_addr);
            const uint32_t mask = f->ifa_netmask ? ntohl(((const struct sockaddr_in *)f->ifa_netmask)->sin_addr.s_addr)
                                                 : 0xFFFFFF00u;
            struct sockaddr_in d = { .sin_family = AF_INET, .sin_port = htons((uint16_t)N.port) };
            d.sin_addr.s_addr = htonl((self & mask) | ~mask);
            sendto(N.sock, b, n, 0, (struct sockaddr *)&d, sizeof d);
            if (!sweep) continue;
            for (uint32_t host = 1; host < 255; host++) {
                const uint32_t a = (self & 0xFFFFFF00u) | host;
                if (a == self) continue;
                d.sin_addr.s_addr = htonl(a);
                sendto(N.sock, b, n, 0, (struct sockaddr *)&d, sizeof d);
            }
        }
        freeifaddrs(ifs);
    }
    for (int i = 0; i < N.nextra; i++) sendto(N.sock, b, n, 0, (struct sockaddr *)&N.extra[i], sizeof N.extra[i]);
    for (int i = 0; i < MAX_PEERS; i++)
        if (N.peers[i].seen) sendto(N.sock, b, n, 0, (struct sockaddr *)&N.peers[i].addr, sizeof N.peers[i].addr);
}

/* ---- Matching (lobby) --------------------------------------------------- */
enum { M_HELLO = 1, M_JOIN, M_ACCEPT, M_CANCEL, M_COMPLETE, M_BYE, M_DATA };
enum { EV_HELLO = 1, EV_JOIN = 2, EV_LEFT = 3, EV_REJECT = 4, EV_CANCEL = 5, EV_ACCEPT = 6,
       EV_COMPLETE = 7, EV_TIMEOUT = 8, EV_DATA = 11, EV_DATA_CONFIRM = 12 };
enum { P_NONE = 0, P_THEY_ASKED, P_WE_ASKED, P_JOINED };
typedef struct { int event; uint8_t mac[6]; uint16_t optlen; uint8_t opt[MATCH_OPT_MAX]; } m_event;
static struct {
    int used, started, mode;
    uint16_t port;
    uint32_t callback, hello_usec, ping_usec;
    uint8_t hello[MATCH_OPT_MAX];
    uint16_t hello_len;
    uint64_t last_hello;
    struct { uint8_t mac[6]; int state; uint64_t seen; } peer[MAX_PEERS];
    m_event ev[MATCH_EVENTS];
    int ev_head, ev_count;
} M;

static void m_queue(int event, const uint8_t *mac, const void *opt, size_t optlen) {
    if (M.ev_count == MATCH_EVENTS) return;
    m_event *e = &M.ev[(M.ev_head + M.ev_count++) % MATCH_EVENTS];
    e->event = event;
    memcpy(e->mac, mac, 6);
    e->optlen = (uint16_t)(optlen > MATCH_OPT_MAX ? MATCH_OPT_MAX : optlen);
    if (e->optlen && opt) memcpy(e->opt, opt, e->optlen);
}

static void send_match_to(const struct sockaddr_in *to, int op, const void *opt, size_t optlen) {
    if (N.sock < 0) return;
    uint8_t b[MATCH_OPT_MAX + 16];
    size_t n = header(b, 3);
    b[n++] = (uint8_t)op;
    b[n++] = (uint8_t)optlen; b[n++] = (uint8_t)(optlen >> 8);
    b[n++] = (uint8_t)M.port; b[n++] = (uint8_t)(M.port >> 8);
    if (optlen) { memcpy(b + n, opt, optlen); n += optlen; }
    sendto(N.sock, b, n, 0, (const struct sockaddr *)to, sizeof *to);
}

static void m_send(const uint8_t *dmac, int op, const void *opt, size_t optlen) {
    const int bcast = !memcmp(dmac, "\xFF\xFF\xFF\xFF\xFF\xFF", 6);
    for (int i = 0; i < MAX_PEERS; i++) {
        const peer *p = &N.peers[i];
        if (!p->seen || !same_group(p)) continue;
        if (!bcast && memcmp(p->mac, dmac, 6)) continue;
        send_match_to(&p->addr, op, opt, optlen);
    }
}

static int m_peer(const uint8_t *mac, int create) {
    int free_slot = -1;
    for (int i = 0; i < MAX_PEERS; i++) {
        if (M.peer[i].seen && !memcmp(M.peer[i].mac, mac, 6)) return i;
        if (!M.peer[i].seen && free_slot < 0) free_slot = i;
    }
    if (!create || free_slot < 0) return -1;
    memcpy(M.peer[free_slot].mac, mac, 6);
    M.peer[free_slot].state = P_NONE;
    return free_slot;
}

static void match_packet(const uint8_t *smac, uint16_t port, const uint8_t *data, size_t len) {
    if (!M.used || !M.started || port != M.port || len < 5) return;
    const int op = data[0];
    size_t optlen = (size_t)(data[1] | (data[2] << 8));
    if (optlen > len - 5) optlen = len - 5;
    const uint8_t *opt = data + 5;
    const int i = m_peer(smac, 1);
    if (i < 0) return;
    M.peer[i].seen = wall_usec();
    switch (op) {
    case M_HELLO: m_queue(EV_HELLO, smac, opt, optlen); break;
    case M_JOIN:
        M.peer[i].state = P_THEY_ASKED;
        m_queue(EV_JOIN, smac, opt, optlen);
        break;
    case M_ACCEPT:
        if (M.peer[i].state != P_WE_ASKED) break;
        M.peer[i].state = P_JOINED;
        m_queue(EV_ACCEPT, smac, opt, optlen);
        m_queue(EV_COMPLETE, smac, opt, optlen);
        m_send(smac, M_COMPLETE, NULL, 0);
        break;
    case M_COMPLETE:
        M.peer[i].state = P_JOINED;
        m_queue(EV_COMPLETE, smac, opt, optlen);
        break;
    case M_DATA:
        m_queue(EV_DATA, smac, opt, optlen);
        break;
    case M_CANCEL: case M_BYE:
        if (M.peer[i].state == P_NONE && op == M_BYE) break;
        m_queue(M.peer[i].state == P_WE_ASKED ? EV_REJECT : M.peer[i].state == P_JOINED ? EV_LEFT : EV_CANCEL,
                smac, opt, optlen);
        M.peer[i].state = P_NONE;
        break;
    default: break;
    }
}

static void matching_tick(uint64_t now) {
    if (!M.used || !M.started) return;
    if (now - M.last_hello >= (M.hello_usec ? M.hello_usec : 1000000u)) {
        M.last_hello = now;
        m_send((const uint8_t *)"\xFF\xFF\xFF\xFF\xFF\xFF", M_HELLO, M.hello, M.hello_len);
    }
    for (int i = 0; i < MAX_PEERS; i++)
        if (M.peer[i].seen && now > M.peer[i].seen + 6000000u) {
            if (M.peer[i].state != P_NONE) m_queue(EV_TIMEOUT, M.peer[i].mac, NULL, 0);
            M.peer[i].seen = 0; M.peer[i].state = P_NONE;
        }
}

static int matching_deliver(void) {
    if (!M.ev_count || !M.callback) return 0;
    const m_event *e = &M.ev[M.ev_head];
    guest_write(SCRATCH, e->mac, 6);
    if (e->optlen) guest_write(SCRATCH + 16, e->opt, e->optlen);
    const int event = e->event;
    const uint32_t optlen = e->optlen;
    M.ev_head = (M.ev_head + 1) % MATCH_EVENTS;
    M.ev_count--;
    if (event != EV_HELLO) nlog("matching event %d opt=%u", event, optlen);
    call_guest(M.callback, 1, (uint32_t)event, SCRATCH, optlen, optlen ? SCRATCH + 16 : 0);
    return 1;
}

/* ---- socket receive ------------------------------------------------------ */
static void pdp_deliver(const uint8_t *smac, uint16_t sport, uint16_t dport, const uint8_t *data, size_t len) {
    int got = 0;
    for (int i = 0; i < MAX_PDP; i++) {
        pdp_socket *s = &N.pdp[i];
        if (!s->used || s->port != dport) continue;
        if (s->count == PDP_QUEUE) continue;
        pdp_packet *q = &s->q[(s->head + s->count++) % PDP_QUEUE];
        memcpy(q->mac, smac, 6);
        q->sport = sport;
        q->len = (uint16_t)len;
        memcpy(q->data, data, len);
        got = 1;
    }
    if (got) {
        N.pdp_rx++;
        if (N.pdp_rx <= 2) nlog("PDP rx %u (puerto %u, %zu B)", (unsigned)N.pdp_rx, dport, len);
    }
}

static void net_pump(void) {
    if (N.sock < 0) return;
    pthread_mutex_lock(&rx_mu);
    const uint64_t now = wall_usec();
    if ((N.connected || M.started) && now - N.last_hello >= HELLO_USEC) { N.last_hello = now; send_hello(); }
    for (;;) {
        uint8_t b[MAX_PACKET + 64];
        struct sockaddr_in from;
        socklen_t fl = sizeof from;
        const ssize_t n = recvfrom(N.sock, b, sizeof b, 0, (struct sockaddr *)&from, &fl);
        if (n < 0) break;
        if (n < 11 || memcmp(b, NET_MAGIC, 4) || !memcmp(b + 5, N.mac, 6)) continue;
        const int type = b[4];
        int pi = find_peer(b + 5), fresh = 0;
        if (pi < 0) {
            for (int i = 0; i < MAX_PEERS && pi < 0; i++) if (!N.peers[i].seen) pi = i;
            if (pi < 0) continue;
            memset(&N.peers[pi], 0, sizeof N.peers[pi]);
            memcpy(N.peers[pi].mac, b + 5, 6);
            fresh = 1;
        }
        peer *p = &N.peers[pi];
        p->addr = from;
        p->seen = 1;
        p->seen_us = now;
        if (type == 1 && n >= 19) {
            char og[9], on[NAME_MAX + 1];
            memcpy(og, p->group, 9); memcpy(on, p->name, sizeof on);
            memcpy(p->group, b + 11, 8); p->group[8] = 0;
            if (n >= 11 + 8 + NAME_MAX) {
                memcpy(p->name, b + 19, NAME_MAX); p->name[NAME_MAX] = 0;
            }
            if (fresh || memcmp(og, p->group, 8) || strcmp(on, p->name))
                nlog("par \"%s\" %02X:%02X:%02X:%02X:%02X:%02X en %s:%u grupo=%s",
                     p->name[0] ? p->name : "?", b[5], b[6], b[7], b[8], b[9], b[10],
                     inet_ntoa(from.sin_addr), ntohs(from.sin_port), p->group);
        } else if (type == 2 && n >= 24) {
            if (!same_group(p)) continue;
            if (memcmp(b + 11, N.mac, 6)) continue;
            const uint16_t sport = (uint16_t)(b[17] | (b[18] << 8));
            const uint16_t dport = (uint16_t)(b[19] | (b[20] << 8));
            const uint16_t len = (uint16_t)(b[21] | (b[22] << 8));
            if (len > MAX_PACKET || (size_t)24 + len > (size_t)n) continue;
            if (M.used && M.port && dport == M.port && sport == M.port) continue;
            pdp_deliver(b + 5, sport, dport, b + 24, len);
        } else if (type == 3 && n >= 16) {
            if (!same_group(p)) continue;
            const uint16_t mport = (uint16_t)(b[14] | (b[15] << 8));
            match_packet(b + 5, mport, b + 11, (size_t)n - 11);
        }
    }
    matching_tick(now);
    const int ctl_ev = N.pending_event;
    const uint32_t ctl_fn = N.handler, ctl_arg = N.handler_arg;
    if (ctl_ev) N.pending_event = 0;
    pthread_mutex_unlock(&rx_mu);
    if (matching_deliver()) return;
    if (ctl_ev && ctl_fn) {
        nlog("adhocctl evento %d", ctl_ev);
        call_guest(ctl_fn, (uint32_t)ctl_ev, 0, ctl_arg, 0, 0);
    }
}

/* ---- HLE: sceWlan / sceNet ----------------------------------------------- */
static void hle_WlanSwitch(void) { psp_ret(1); }
static void hle_WlanEtherAddr(void) {
    net_open();
    guest_write(psp_arg(0), N.mac, 6);
    nlog("WlanGetEtherAddr -> %02X:%02X:%02X:%02X:%02X:%02X", N.mac[0], N.mac[1], N.mac[2], N.mac[3], N.mac[4], N.mac[5]);
    psp_ret(0);
}
static void hle_ok(void) { psp_ret(0); }
static void hle_NetInit(void) { nlog("sceNetInit"); psp_ret(net_open() == 0 ? 0 : 0x80410001u); }
static void hle_NetGetEther(void) {
    net_open();
    guest_write(psp_arg(0), N.mac, 6);
    nlog("sceNetGetLocalEtherAddr -> %02X:%02X:%02X:%02X:%02X:%02X", N.mac[0], N.mac[1], N.mac[2], N.mac[3], N.mac[4], N.mac[5]);
    psp_ret(0);
}
static void hle_EtherNtostr(void) {
    uint8_t m[6]; char s[18];
    guest_read(m, psp_arg(0), 6);
    snprintf(s, sizeof s, "%02x:%02x:%02x:%02x:%02x:%02x", m[0], m[1], m[2], m[3], m[4], m[5]);
    guest_write(psp_arg(1), s, 18);
    psp_ret(0);
}

/* ---- HLE: sceNetAdhocctl ------------------------------------------------ */
static void hle_CtlInit(void) { psp_ret(0); }
static void hle_CtlTerm(void) { psp_ret(0); }
static void hle_CtlConnect(void) {
    net_open();
    memset(N.group, 0, sizeof N.group);
    if (psp_arg(0)) guest_read(N.group, psp_arg(0), 8);
    N.group[8] = 0;
    N.connected = 1;
    N.pending_event = 1;
    N.last_hello = 0;
    nlog("AdhocctlConnect(\"%s\")", N.group);
    psp_ret(0);
}
static void hle_CtlDisconnect(void) {
    N.connected = 0;
    N.pending_event = 2;
    psp_ret(0);
}
static void hle_CtlGetState(void) {
    net_pump();
    if (psp_arg(0)) psp_write32(psp_arg(0), (uint32_t)(N.connected ? 1 : 0));
    psp_ret(0);
}
static void hle_CtlAddHandler(void) {
    N.handler = psp_arg(0); N.handler_arg = psp_arg(1);
    nlog("AdhocctlAddHandler fn=%08X arg=%08X", N.handler, N.handler_arg);
    psp_ret(1);
}
static void hle_CtlDelHandler(void) { N.handler = 0; nlog("AdhocctlDelHandler"); psp_ret(0); }

/* ---- HLE: sceNetAdhoc PDP ----------------------------------------------- */
static pdp_socket *pdp_arg(void) {
    const uint32_t id = psp_arg(0);
    return id >= 1 && id <= MAX_PDP && N.pdp[id - 1].used ? &N.pdp[id - 1] : NULL;
}
static void hle_PdpCreate(void) {
    net_open();
    for (int i = 0; i < MAX_PDP; i++) {
        pdp_socket *s = &N.pdp[i];
        if (s->used) continue;
        if (!s->q && !(s->q = (pdp_packet *)calloc(PDP_QUEUE, sizeof *s->q))) break;
        s->used = 1; s->port = (uint16_t)psp_arg(1); s->head = s->count = 0;
        nlog("PdpCreate port %u -> %d", s->port, i + 1);
        psp_ret((uint32_t)(i + 1));
        return;
    }
    psp_ret(ERR_ADHOC_INVALID_ARG);
}
static void hle_PdpDelete(void) {
    pdp_socket *s = pdp_arg();
    if (!s) { psp_ret(ERR_ADHOC_INVALID_ID); return; }
    nlog("PdpDelete %u (puerto %u)", psp_arg(0), s->port);
    s->used = 0; psp_ret(0);
}
static void hle_PdpSend(void) {
    pdp_socket *s = pdp_arg();
    const uint32_t len = psp_arg(4);
    if (!s) { psp_ret(ERR_ADHOC_INVALID_ID); return; }
    if (len > MAX_PACKET) { psp_ret(ERR_ADHOC_INVALID_ARG); return; }
    uint8_t dmac[6], data[MAX_PACKET];
    guest_read(dmac, psp_arg(1), 6);
    guest_read(data, psp_arg(3), len);
    const uint16_t dport = (uint16_t)psp_arg(2);
    const int bcast = !memcmp(dmac, "\xFF\xFF\xFF\xFF\xFF\xFF", 6);
    uint8_t b[24 + MAX_PACKET];
    size_t n = header(b, 2);
    memcpy(b + 11, dmac, 6);
    b[17] = (uint8_t)s->port; b[18] = (uint8_t)(s->port >> 8);
    b[19] = (uint8_t)dport; b[20] = (uint8_t)(dport >> 8);
    b[21] = (uint8_t)len; b[22] = (uint8_t)(len >> 8);
    memcpy(b + 24, data, len); n = 24 + len;
    int sent = 0;
    for (int i = 0; i < MAX_PEERS; i++) {
        peer *p = &N.peers[i];
        if (!p->seen || !same_group(p)) continue;
        if (!bcast && memcmp(p->mac, dmac, 6)) continue;
        sendto(N.sock, b, n, 0, (struct sockaddr *)&p->addr, sizeof p->addr);
        sent++;
    }
    if (sent) {
        N.pdp_tx++;
        if (N.pdp_tx <= 2) nlog("PDP tx %u (puerto %u, %zu B, %d pares)", (unsigned)N.pdp_tx, dport, (size_t)len, sent);
    }
    net_pump();
    psp_ret(0);
}
static void hle_PdpRecv(void) {
    pdp_socket *s = pdp_arg();
    const uint32_t smac = psp_arg(1), sport = psp_arg(2), buf = psp_arg(3), len_ptr = psp_arg(4);
    const uint32_t timeout = psp_arg(5), nonblock = psp_arg(6);
    if (!s || !len_ptr) { psp_ret(s ? ERR_ADHOC_INVALID_ARG : ERR_ADHOC_INVALID_ID); return; }
    const uint64_t deadline = psp_time_usec() + (timeout ? timeout : 0xFFFFFFFFull * 1000);
    int timed_out = 0;
    for (;;) {
        net_pump();
        if (s->count) break;
        if (nonblock) { psp_ret(ERR_ADHOC_WOULD_BLOCK); return; }
        if (psp_time_usec() >= deadline) { timed_out = 1; break; }
        psp_thread_sleep_usec(1000);
    }
    if (timed_out) { psp_ret(ERR_ADHOC_TIMEOUT); return; }
    pdp_packet *q = &s->q[s->head];
    const uint32_t cap = psp_read32(len_ptr);
    if (cap < q->len) { psp_write32(len_ptr, q->len); psp_ret(ERR_ADHOC_NOT_ENOUGH); return; }
    if (smac) guest_write(smac, q->mac, 6);
    if (sport) psp_write16(sport, q->sport);
    guest_write(buf, q->data, q->len);
    psp_write32(len_ptr, q->len);
    s->head = (s->head + 1) % PDP_QUEUE; s->count--;
    psp_ret(0);
}
static void hle_PdpStat(void) {
    nlog("GetPdpStat size=%u buf=%08X", psp_arg(0) ? psp_read32(psp_arg(0)) : 0, psp_arg(1));
    psp_ret(0);
}

/* ---- HLE: sceNetAdhocMatching ------------------------------------------ */
static int m_id_ok(void) { return M.used ? 1 : 0; }
static void hle_MatchingInit(void) { psp_ret(0); }
static void hle_MatchingTerm(void) { memset(&M, 0, sizeof M); psp_ret(0); }
static void hle_MatchingCreate(void) {
    net_open();
    memset(&M, 0, sizeof M);
    M.used = 1;
    M.mode = (int)psp_arg(0);
    M.port = (uint16_t)psp_arg(2);
    M.hello_usec = psp_arg(4);
    M.ping_usec = psp_arg(5);
    M.callback = 0;
    {
        /* El 9.º argumento (callback) llega en la pila del llamador: el
         * envoltorio del juego en EBOOT (0x08A90624) hace sw $v0,0($sp) justo
         * antes del jal al stub de MatchingCreate. Se prueban los dos diseños
         * de marco y se acepta solo un destino que sea entrada de función. */
        const uint32_t sp = psp_cpu.r[PSP_REG_SP];
        const uint32_t cand[4] = { psp_read32(sp), psp_arg(8), psp_read32(sp + 16), psp_read32(sp + 0x10) };
        for (int k = 0; k < 4 && !M.callback; k++)
            if (cand[k] >= 0x08800000u && cand[k] < 0x0A000000u && psp_lookup(cand[k])) M.callback = cand[k];
        nlog("MatchingCreate stack %08X %08X %08X %08X -> callback %08X",
             cand[0], cand[1], cand[2], cand[3], M.callback);
    }
    nlog("MatchingCreate modo=%d maxpeers=%d port=%u bufsize=%u hello=%u ping=%u init=%d msg=%u callback=%08X",
         M.mode, (int)psp_arg(1), M.port, psp_arg(3), M.hello_usec, M.ping_usec, (int)psp_arg(6), psp_arg(7), M.callback);
    psp_ret(1);
}
static void hle_MatchingDelete(void) { nlog("MatchingDelete"); M.used = 0; psp_ret(0); }
static void set_hello(uint32_t optlen, uint32_t opt) {
    M.hello_len = (uint16_t)(optlen > MATCH_OPT_MAX ? MATCH_OPT_MAX : optlen);
    if (M.hello_len && opt) guest_read(M.hello, opt, M.hello_len);
}
static void hle_MatchingStart(void) {
    const uint32_t rawlen = psp_arg(5);
    set_hello(rawlen, psp_arg(6));
    M.started = 1; M.last_hello = 0;
    nlog("MatchingStart id=%d pri=%d/%d stack=%d/%d optlen=%u (guardado %u) optdata=%08X",
         (int)psp_arg(0), (int)psp_arg(1), (int)psp_arg(3), (int)psp_arg(2), (int)psp_arg(4),
         rawlen, M.hello_len, psp_arg(6));
    psp_ret(0);
}
static void hle_MatchingStop(void) {
    nlog("MatchingStop");
    /* No se anuncia BYE a los pares: al iniciar el partido el anfitrion para el
     * matching del lobby y pasa al grupo GAMExxx; los clientes cambian con el
     * mensaje de sincronizacion previo. Un LEAVE aqui les hacia abortar. */
    M.started = 0; M.ev_count = 0;
    psp_ret(0);
}
static void hle_MatchingSelectTarget(void) {
    uint8_t mac[6], opt[MATCH_OPT_MAX];
    const uint32_t optlen = psp_arg(2) > MATCH_OPT_MAX ? MATCH_OPT_MAX : psp_arg(2);
    guest_read(mac, psp_arg(1), 6);
    if (optlen && psp_arg(3)) guest_read(opt, psp_arg(3), optlen);
    const int i = m_peer(mac, 1);
    if (i < 0) { psp_ret(ERR_ADHOC_INVALID_ARG); return; }
    nlog("MatchingSelectTarget %02X:%02X:%02X:%02X:%02X:%02X opt=%u estado=%d", mac[0], mac[1], mac[2], mac[3],
         mac[4], mac[5], optlen, M.peer[i].state);
    if (M.peer[i].state == P_THEY_ASKED) {
        m_send(mac, M_ACCEPT, opt, optlen);
        M.peer[i].state = P_JOINED;
    } else {
        m_send(mac, M_JOIN, opt, optlen);
        M.peer[i].state = P_WE_ASKED;
    }
    psp_ret(0);
}
static void hle_MatchingCancelOpt(void) {
    uint8_t mac[6], opt[MATCH_OPT_MAX];
    const uint32_t optlen = psp_arg(2) > MATCH_OPT_MAX ? MATCH_OPT_MAX : psp_arg(2);
    guest_read(mac, psp_arg(1), 6);
    if (optlen && psp_arg(3)) guest_read(opt, psp_arg(3), optlen);
    nlog("MatchingCancelTarget %02X:%02X:%02X:%02X:%02X:%02X opt=%u", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], optlen);
    m_send(mac, M_CANCEL, opt, optlen);
    const int i = m_peer(mac, 0);
    if (i >= 0) M.peer[i].state = P_NONE;
    psp_ret(0);
}
static void hle_MatchingSetHello(void) {
    set_hello(psp_arg(1), psp_arg(2));
    nlog("MatchingSetHello opt=%u", M.hello_len);
    psp_ret(0);
}
static void hle_MatchingSendData(void) {
    uint8_t mac[6], buf[MATCH_OPT_MAX];
    const uint32_t len = psp_arg(2) > MATCH_OPT_MAX ? MATCH_OPT_MAX : psp_arg(2);
    guest_read(mac, psp_arg(1), 6);
    guest_read(buf, psp_arg(3), len);
    nlog("MatchingSendData %02X:%02X:%02X:%02X:%02X:%02X len=%u", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5], len);
    m_send(mac, M_DATA, buf, len);
    m_queue(EV_DATA_CONFIRM, mac, NULL, 0);
    psp_ret(0);
}
static void hle_MatchingAbortData(void) {
    uint8_t mac[6];
    guest_read(mac, psp_arg(1), 6);
    nlog("MatchingAbortSendData %02X:%02X:%02X:%02X:%02X:%02X", mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    psp_ret(0);
}
static void hle_MatchingGetMembers(void) {
    const uint32_t lenp = psp_arg(1), buf = psp_arg(2);
    if (!lenp) { psp_ret(ERR_ADHOC_INVALID_ARG); return; }
    const uint32_t inlen = psp_read32(lenp);
    const int maxn = (int)(inlen / 12u);
    /* La lista de miembros de PSP incluye primero la propia consola y luego los
     * pares unidos; cada entrada es { next (puntero en memoria huésped), mac[6], pad[2] }. */
    uint8_t macs[9][6]; int total = 0;
    memcpy(macs[total++], N.mac, 6);
    for (int i = 0; i < MAX_PEERS && total < 9; i++)
        if (M.peer[i].seen && M.peer[i].state == P_JOINED) { memcpy(macs[total], M.peer[i].mac, 6); total++; }
    if (buf && total > maxn) {
        psp_write32(lenp, (uint32_t)total * 12u);
        psp_ret(ERR_ADHOC_NOT_ENOUGH);
        return;
    }
    for (int i = 0; i < total && i < maxn; i++) {
        uint8_t e[12] = {0};
        const uint32_t next = (i + 1 < total) ? buf + (uint32_t)(i + 1) * 12u : 0;
        e[0] = (uint8_t)next; e[1] = (uint8_t)(next >> 8); e[2] = (uint8_t)(next >> 16); e[3] = (uint8_t)(next >> 24);
        memcpy(e + 4, macs[i], 6);
        if (buf) guest_write(buf + (uint32_t)i * 12u, e, 12);
    }
    psp_write32(lenp, (uint32_t)(total < maxn ? total : maxn) * 12u);
    psp_ret(0);
}

/* ---- HLE: Inet / Apctl / PTP (segunda fase) ----------------------------- */
static void hle_InetStub(void) {
    nlog("Inet/Apctl stub a0=%u a1=%u a2=%u a3=%u t0=%u t1=%u t2=%u t3=%u",
         psp_arg(0), psp_arg(1), psp_arg(2), psp_arg(3), psp_arg(4), psp_arg(5), psp_arg(6), psp_arg(7));
    psp_ret(0xFFFFFFFFu);
}
static void hle_ApctlInit(void) { nlog("ApctlInit"); psp_ret(0); }
static void hle_ApctlState(void) {
    nlog("ApctlGetState -> 4");
    if (psp_arg(0)) psp_write32(psp_arg(0), 4);
    psp_ret(0);
}
static void hle_ApctlOk(void) { nlog("Apctl ok"); psp_ret(0); }
static void hle_PtpStub(void) {
    nlog("PTP pendiente: id=%u a1=%u a2=%u a3=%u t0=%u t1=%u t2=%u t3=%u",
         psp_arg(0), psp_arg(1), psp_arg(2), psp_arg(3), psp_arg(4), psp_arg(5), psp_arg(6), psp_arg(7));
    psp_ret(ERR_ADHOC_INVALID_ID);
}

void pes11_net_init(void) {
    const char *e = getenv("PES11_NET_LOG");
    N.log = e && *e && *e != '0';
    psp_hle_register(0xD7763699, "sceWlanDrv", "sceWlanGetSwitchState", hle_WlanSwitch);
    psp_hle_register(0x0C622081, "sceWlanDrv", "sceWlanGetEtherAddr", hle_WlanEtherAddr);
    psp_hle_register(0x39AF39A6, "sceNet", "sceNetInit", hle_NetInit);
    psp_hle_register(0x281928A9, "sceNet", "sceNetTerm", hle_ok);
    psp_hle_register(0x0BF0A3AE, "sceNet", "sceNetGetLocalEtherAddr", hle_NetGetEther);
    psp_hle_register(0x89360950, "sceNet", "sceNetEtherNtostr", hle_EtherNtostr);
    psp_hle_register(0xE1D621D7, "sceNetAdhoc", "sceNetAdhocInit", hle_ok);
    psp_hle_register(0xA62C6F57, "sceNetAdhoc", "sceNetAdhocTerm", hle_ok);
    psp_hle_register(0x6F92741B, "sceNetAdhoc", "sceNetAdhocPdpCreate", hle_PdpCreate);
    psp_hle_register(0x7F27BB5E, "sceNetAdhoc", "sceNetAdhocPdpDelete", hle_PdpDelete);
    psp_hle_register(0xABED3790, "sceNetAdhoc", "sceNetAdhocPdpSend", hle_PdpSend);
    psp_hle_register(0xDFE53E03, "sceNetAdhoc", "sceNetAdhocPdpRecv", hle_PdpRecv);
    psp_hle_register(0xC7C1FC57, "sceNetAdhoc", "sceNetAdhocGetPdpStat", hle_PdpStat);
    psp_hle_register(0x877F6D66, "sceNetAdhoc", "sceNetAdhocPtpOpen", hle_PtpStub);
    psp_hle_register(0xFC6FC07B, "sceNetAdhoc", "sceNetAdhocPtpConnect", hle_PtpStub);
    psp_hle_register(0xE08BDAC1, "sceNetAdhoc", "sceNetAdhocPtpListen", hle_PtpStub);
    psp_hle_register(0x9DF81198, "sceNetAdhoc", "sceNetAdhocPtpAccept", hle_PtpStub);
    psp_hle_register(0x4DA4C788, "sceNetAdhoc", "sceNetAdhocPtpSend", hle_PtpStub);
    psp_hle_register(0x8BEA2B3E, "sceNetAdhoc", "sceNetAdhocPtpRecv", hle_PtpStub);
    psp_hle_register(0x157E6225, "sceNetAdhoc", "sceNetAdhocPtpClose", hle_PtpStub);
    psp_hle_register(0xE26F226E, "sceNetAdhocctl", "sceNetAdhocctlInit", hle_CtlInit);
    psp_hle_register(0x9D689E13, "sceNetAdhocctl", "sceNetAdhocctlTerm", hle_CtlTerm);
    psp_hle_register(0x0AD043ED, "sceNetAdhocctl", "sceNetAdhocctlConnect", hle_CtlConnect);
    psp_hle_register(0x34401D65, "sceNetAdhocctl", "sceNetAdhocctlDisconnect", hle_CtlDisconnect);
    psp_hle_register(0x75ECD386, "sceNetAdhocctl", "sceNetAdhocctlGetState", hle_CtlGetState);
    psp_hle_register(0x20B317A0, "sceNetAdhocctl", "sceNetAdhocctlAddHandler", hle_CtlAddHandler);
    psp_hle_register(0x6402490B, "sceNetAdhocctl", "sceNetAdhocctlDelHandler", hle_CtlDelHandler);
    psp_hle_register(0x2A2A1E07, "sceNetAdhocMatching", "sceNetAdhocMatchingInit", hle_MatchingInit);
    psp_hle_register(0x7945ECDA, "sceNetAdhocMatching", "sceNetAdhocMatchingTerm", hle_MatchingTerm);
    psp_hle_register(0xCA5EDA6F, "sceNetAdhocMatching", "sceNetAdhocMatchingCreate", hle_MatchingCreate);
    psp_hle_register(0xF16EAF4F, "sceNetAdhocMatching", "sceNetAdhocMatchingDelete", hle_MatchingDelete);
    psp_hle_register(0x93EF3843, "sceNetAdhocMatching", "sceNetAdhocMatchingStart", hle_MatchingStart);
    psp_hle_register(0x32B156B3, "sceNetAdhocMatching", "sceNetAdhocMatchingStop", hle_MatchingStop);
    psp_hle_register(0x5E3D4B79, "sceNetAdhocMatching", "sceNetAdhocMatchingSelectTarget", hle_MatchingSelectTarget);
    psp_hle_register(0x8F58BEDF, "sceNetAdhocMatching", "sceNetAdhocMatchingCancelTargetWithOpt", hle_MatchingCancelOpt);
    psp_hle_register(0xB58E61B7, "sceNetAdhocMatching", "sceNetAdhocMatchingSetHelloOpt", hle_MatchingSetHello);
    psp_hle_register(0xC58BCD9E, "sceNetAdhocMatching", "sceNetAdhocMatchingGetMembers", hle_MatchingGetMembers);
    psp_hle_register(0xF79472D7, "sceNetAdhocMatching", "sceNetAdhocMatchingSendData", hle_MatchingSendData);
    psp_hle_register(0xEC19337D, "sceNetAdhocMatching", "sceNetAdhocMatchingAbortSendData", hle_MatchingAbortData);
    psp_hle_register(0xE2F91F9B, "sceNetApctl", "sceNetApctlInit", hle_ApctlInit);
    psp_hle_register(0xB3EDD0EC, "sceNetApctl", "sceNetApctlTerm", hle_ApctlOk);
    psp_hle_register(0x5DEAC81B, "sceNetApctl", "sceNetApctlGetState", hle_ApctlState);
    psp_hle_register(0x8ABADD51, "sceNetApctl", "sceNetApctlAddHandler", hle_ApctlOk);
    psp_hle_register(0x5963991B, "sceNetApctl", "sceNetApctlDelHandler", hle_ApctlOk);
    psp_hle_register(0x24FE91A1, "sceNetApctl", "sceNetApctlDisconnect", hle_ApctlOk);
    psp_hle_register(0x17943399, "sceNetInet", "sceNetInetInit", hle_ApctlInit);
    psp_hle_register(0xA9ED66B9, "sceNetInet", "sceNetInetTerm", hle_ApctlOk);
    psp_hle_register(0x8CA3A97E, "sceNetInet", "sceNetInetGetPspError", hle_ApctlOk);
    psp_hle_register(0x8B7B220F, "sceNetInet", "sceNetInetSocket", hle_InetStub);
    psp_hle_register(0x1A33F9AE, "sceNetInet", "sceNetInetBind", hle_InetStub);
    psp_hle_register(0x05038FC7, "sceNetInet", "sceNetInetSendto", hle_InetStub);
    psp_hle_register(0xC91142E4, "sceNetInet", "sceNetInetRecvfrom", hle_InetStub);
    psp_hle_register(0x8D7284EA, "sceNetInet", "sceNetInetClose", hle_InetStub);
    psp_hle_register(0xB75D5B0A, "sceNetInet", "sceNetInetInetAddr", hle_InetStub);
}

void pes11_net_tick(void) {
    if (N.sock >= 0 || N.connected) net_pump();
}

void pes11_net_report(FILE *out) {
    int peers = 0;
    for (int i = 0; i < MAX_PEERS; i++) peers += N.peers[i].seen != 0;
    fprintf(out, "net11: puerto=%d mac=%02X:%02X:%02X:%02X:%02X:%02X nombre=%s peers=%d sock=%d pdp_tx=%llu pdp_rx=%llu\n",
            N.port, N.mac[0], N.mac[1], N.mac[2], N.mac[3], N.mac[4], N.mac[5], N.name, peers, N.sock,
            (unsigned long long)N.pdp_tx, (unsigned long long)N.pdp_rx);
}
