// The internet: an address from the router (DHCP), who is where on this network (ARP), names (DNS),
// and connections (TCP), all for IPv4. We only call out; nobody can connect to the frame. It does answer a ping.
#include "net.h"
#include "../core/plat.h"

#define memcpy __builtin_memcpy
#define memset __builtin_memset
#define memcmp __builtin_memcmp

#define LOCAL 0xe00000fbu // everything in the house that knows its own name listens here (mDNS)
enum { ICMP = 1, TCP = 6, UDP = 17 };
enum { CALLS = 5, IN = 32768, OUT = 16384, BIG = 536, THEIRS = 1400 }; // BIG: most we put in a packet, THEIRS: most we take

static uint32_t get16(const uint8_t *p) { return (uint32_t)p[0] << 8 | p[1]; }
static uint32_t get32(const uint8_t *p) { return get16(p) << 16 | get16(p + 2); }
static void set16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)(v >> 8), p[1] = (uint8_t)v; }
static void set32(uint8_t *p, uint32_t v) { set16(p, v >> 16), set16(p + 2, v); }

static uint8_t us[6];
static int up, bound;
static uint32_t addr, mask, router, names[2]; // names: who knows them
static uint8_t packet[20 + 20 + BIG];         // being made

static uint32_t sum(const uint8_t *p, uint32_t n, uint32_t s) {
    for (; n > 1; n -= 2, p += 2) s += get16(p);
    if (n) s += (uint32_t)*p << 8;
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return s;
}

static uint32_t sum_with(uint32_t from, uint32_t to, int kind, const uint8_t *p, uint32_t n) { // UDP and TCP include the addresses
    return sum(p, n, (from >> 16) + (from & 0xffff) + (to >> 16) + (to & 0xffff) + (uint32_t)kind + n);
}

// ---- who is where --------------------------------------------------------

static struct { uint32_t ip; uint8_t mac[6]; uint64_t at; } near[8];
static uint32_t near_n;

static void arp(int answer, const uint8_t *to, uint32_t ip) {
    static const uint8_t all[6] = {255, 255, 255, 255, 255, 255};
    uint8_t p[28] = {0, 1, 8, 0, 6, 4, 0, (uint8_t)(1 + answer)};
    memcpy(p + 8, us, 6), set32(p + 14, addr), set32(p + 24, ip);
    if (answer) memcpy(p + 18, to, 6);
    net_out(answer ? to : all, 0x806, p, 28);
}

static const uint8_t *where(uint32_t ip) { // 0: asked for it, try again later
    static uint64_t asked;
    static uint32_t about;
    if ((ip ^ addr) & mask) ip = router;
    for (int i = 0; i < 8; i++) if (near[i].ip == ip && ip && now_us() - near[i].at < 600000000) return near[i].mac;
    if (about != ip || now_us() - asked > 300000) about = ip, asked = now_us(), arp(0, 0, ip);
    return 0;
}

static void arp_in(const uint8_t *p, uint32_t n) {
    if (n < 28 || get32(p) != 0x00010800 || get16(p + 4) != 0x0604 || !bound) return;
    uint32_t ip = get32(p + 14), i = 0;
    if (get32(p + 24) != addr || !ip || (ip ^ addr) & mask || ip == addr) return;
    while (i < 8 && near[i].ip != ip) i++;
    if (i == 8) i = near_n++ % 8;
    near[i].ip = ip, near[i].at = now_us();
    memcpy(near[i].mac, p + 8, 6);
    if (p[7] == 1) arp(1, p + 8, ip);
}

// Sends what is in packet after the first 20 bytes.
static int ip_out(int kind, uint32_t to, uint32_t n) {
    static const uint8_t all[6] = {255, 255, 255, 255, 255, 255};
    static uint32_t id;
    static const uint8_t group[6] = {1, 0, 0x5e, 0, 0, 251};
    const uint8_t *mac = to == 0xffffffff ? all : to == LOCAL ? group : bound ? where(to) : 0;
    if (!up || !mac) return 0;
    memset(packet, 0, 20);
    packet[0] = 0x45, set16(packet + 2, 20 + n), set16(packet + 4, ++id), packet[6] = 0x40, packet[8] = 64, packet[9] = (uint8_t)kind;
    set32(packet + 12, bound ? addr : 0), set32(packet + 16, to);
    set16(packet + 10, ~sum(packet, 20, 0));
    return net_out(mac, 0x800, packet, 20 + n);
}

static int udp_out(uint32_t to, int from_port, int to_port, uint32_t n) { // what is in packet after the first 28
    uint8_t *u = packet + 20;
    set16(u, (uint32_t)from_port), set16(u + 2, (uint32_t)to_port), set16(u + 4, 8 + n), set16(u + 6, 0);
    uint32_t s = ~sum_with(bound ? addr : 0, to, UDP, u, 8 + n) & 0xffff;
    set16(u + 6, s ? s : 0xffff);
    return ip_out(UDP, to, 8 + n);
}

// ---- an address ----------------------------------------------------------

static uint32_t ticket, offered, server, lease; // ticket: marks the answers meant for us
static uint64_t ask_at, bound_at;
static int asks;

static void calls_end(const char *why);

static void ask_address(void) {
    uint8_t *b = packet + 28, *o = b + 240;
    memset(b, 0, 300);
    b[0] = 1, b[1] = 1, b[2] = 6;
    if (!bound) b[10] = 0x80; // answer to everyone: we have no address yet
    set32(b + 4, ticket), memcpy(b + 28, us, 6), set32(b + 236, 0x63825363);
    if (bound) set32(b + 12, addr);
    *o++ = 53, *o++ = 1, *o++ = offered || bound ? 3 : 1;
    if (offered && !bound) *o++ = 50, *o++ = 4, set32(o, offered), o += 4;
    if (server && !bound) *o++ = 54, *o++ = 4, set32(o, server), o += 4;
    *o++ = 55, *o++ = 4, *o++ = 1, *o++ = 3, *o++ = 6, *o++ = 51;
    *o = 255;
    udp_out(0xffffffff, 68, 67, 300);
}

static void address_in(const uint8_t *b, uint32_t n) {
    if (n < 241 || b[0] != 2 || get32(b + 4) != ticket || memcmp(b + 28, us, 6) || get32(b + 236) != 0x63825363) return;
    uint32_t kind = 0, m = 0, r = 0, d[2] = {0, 0}, l = 3600, s = 0, got = get32(b + 16);
    for (uint32_t i = 240; i + 1 < n && b[i] != 255;) {
        if (!b[i]) { i++; continue; }
        const uint8_t *v = b + i + 2;
        uint32_t len = b[i + 1];
        if (i + 2 + len > n) break;
        if (b[i] == 53 && len) kind = v[0];
        if (len >= 4) {
            if (b[i] == 1) m = get32(v);
            if (b[i] == 3) r = get32(v);
            if (b[i] == 6) d[0] = get32(v), d[1] = len >= 8 ? get32(v + 4) : 0;
            if (b[i] == 51) l = get32(v);
            if (b[i] == 54) s = get32(v);
        }
        i += 2 + len;
    }
    if (kind == 2 && !bound && !server) offered = got, server = s, asks = 0, ask_at = 0; // yes please
    else if (kind == 6) klog("net: the router wants us to start over"), bound = 0, offered = server = 0, ask_at = 0;
    else if (kind == 5 && got && (offered || bound)) {
        if (got != addr) calls_end("our address changed");
        if (!bound || got != addr)
            klog("net: address %d.%d.%d.%d, router %d.%d.%d.%d", got >> 24, got >> 16 & 255, got >> 8 & 255, got & 255, r >> 24, r >> 16 & 255, r >> 8 & 255, r & 255);
        addr = offered = got, mask = m ? m : 0xffffff00, router = r;
        names[0] = d[0] ? d[0] : r, names[1] = d[1] ? d[1] : names[0];
        lease = l < 60 ? 60 : l > 86400 ? 86400 : l;
        bound = 1, bound_at = now_us(), ask_at = bound_at + lease * 500000ull;
        where(router); // it will be needed
    }
}

static void address_poll(uint64_t t) {
    if (bound && t - bound_at > lease * 1000000ull) klog("net: our address ran out"), bound = 0, offered = server = 0, ask_at = 0;
    if (t < ask_at) return;
    if (!bound && offered && ++asks > 3) offered = server = 0, asks = 0; // no answer about that one: any will do
    ask_at = t + (bound ? 60000000 : 1500000);
    ask_address();
}

// ---- connections ---------------------------------------------------------
// Sequence numbers count bytes, and the place of a byte in a buffer is its number modulo the size.

enum { NOTHING, LOOKUP, GREET, OPEN, DEAD, ASK_TIME };
typedef struct {
    int state, left, ended;      // left: the app is done with it; ended: the other side has said all
    char name[128];
    uint32_t ip, port, here;
    uint32_t una, nxt, top, n;   // the first unconfirmed byte, the next to send, the furthest sent, and how many wait
    uint32_t room, flight, most; // what they can take, what we dare to have on its way, and the most in a packet
    int fin, fin_done, repeats;  // fin: say goodbye after the last byte
    uint32_t rcv, rd, told;      // expected next, the app has read up to, and the end of the room we told them of
    uint32_t hole, hole_end;     // came early: bytes after a gap
    int owe;                     // packets not confirmed yet
    uint64_t owe_at, again_at, limit;
    uint32_t wait;               // before sending again, in us
    uint8_t in[IN], out[OUT];
} Call;
static Call calls[CALLS];
static struct { char name[128]; uint32_t ip; uint64_t at; } known[4];
static uint32_t known_n;
static int time_call = -1; // the one that asks for the time

static int same(const char *a, const char *b) {
    while (*a && *a == *b) a++, b++;
    return *a == *b;
}

static void dead(Call *c, const char *why) {
    klog("net: %s: %s", c->name, why);
    c->state = c->left ? NOTHING : DEAD;
}

static void calls_end(const char *why) { for (Call *c = calls; c < calls + CALLS; c++) if (c->state == GREET || c->state == OPEN) dead(c, why); }

enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16 };

static int tcp_out(Call *c, int flags, uint32_t seq, uint32_t n) {
    uint8_t *h = packet + 20;
    uint32_t head = flags & SYN ? 24 : 20, room = IN - (c->rcv - c->rd);
    memset(h, 0, head);
    set16(h, c->here), set16(h + 2, c->port), set32(h + 4, seq);
    if (flags & ACK) set32(h + 8, c->rcv);
    h[12] = (uint8_t)(head << 2), h[13] = (uint8_t)flags, set16(h + 14, room);
    if (flags & SYN) h[20] = 2, h[21] = 4, set16(h + 22, THEIRS);
    for (uint32_t i = 0; i < n; i++) h[head + i] = c->out[(seq + i) % OUT];
    set16(h + 16, ~sum_with(addr, c->ip, TCP, h, head + n));
    if (!ip_out(TCP, c->ip, head + n)) return 0;
    if (flags & ACK) c->owe = 0, c->told = c->rcv + room;
    return 1;
}

static void push(Call *c) { // sends what may be sent
    uint32_t end = c->una + c->n, may = c->room < c->flight ? c->room : c->flight;
    if (c->state != OPEN) return;
    while ((int32_t)(end - c->nxt) > 0 && c->nxt - c->una < may) {
        uint32_t n = end - c->nxt, k = may - (c->nxt - c->una);
        if (n > c->most) n = c->most;
        if (n > k) n = k;
        if (!tcp_out(c, ACK | PSH, c->nxt, n)) return;
        if (c->nxt == c->una) c->again_at = now_us() + c->wait;
        c->nxt += n;
        if ((int32_t)(c->nxt - c->top) > 0) c->top = c->nxt;
    }
    if (c->fin && !c->fin_done && c->nxt == end && tcp_out(c, ACK | FIN, end, 0)) {
        if (c->nxt == c->una) c->again_at = now_us() + c->wait;
        c->nxt = end + 1;
        if ((int32_t)(c->nxt - c->top) > 0) c->top = c->nxt;
    }
}

static void confirmed(Call *c, uint32_t ack, uint32_t room, int plain) {
    uint32_t k = ack - c->una;
    if (k > c->top - c->una) return; // old, or about something never sent
    if (!k) {
        if (plain && room == c->room && c->nxt != c->una && ++c->repeats == 3) { // it misses one: send that again now
            c->flight = c->flight / 2 > 2 * c->most ? c->flight / 2 : 2 * c->most;
            tcp_out(c, ACK | PSH, c->una, c->n < c->most ? c->n : c->most);
        }
        c->room = room;
        return;
    }
    if (k > c->n) c->fin_done = 1, k = c->n;
    c->n -= k, c->una += k;
    if ((int32_t)(c->nxt - ack) < 0) c->nxt = ack;
    if (c->fin_done) c->una = ack;
    c->room = room, c->repeats = 0, c->wait = 600000;
    if (c->flight < OUT) c->flight += c->most;
    c->again_at = now_us() + c->wait, c->limit = now_us() + 20000000;
}

static void take(Call *c, uint32_t seq, const uint8_t *p, uint32_t n, int fin) {
    int32_t early = (int32_t)(seq - c->rcv);
    uint32_t end = seq + n, limit = c->rd + IN;
    if (early < 0) { // had some of it already
        if ((uint32_t)-early > n) { c->owe = 2; return; }
        p -= early, n -= (uint32_t)-early, seq = c->rcv, early = 0;
        if (!n && !fin) { c->owe = 2; return; }
    }
    if ((int32_t)(limit - seq) < 0) { c->owe = 2; return; }
    if (n > limit - seq) n = limit - seq, fin = 0;
    for (uint32_t i = 0; i < n; i++) c->in[(seq + i) % IN] = p[i];
    if (early) { // after a gap. Remember one stretch, the others will be sent again
        if (c->hole == c->hole_end) c->hole = seq, c->hole_end = seq + n;
        else if (seq == c->hole_end) c->hole_end += n;
        else if (seq + n == c->hole) c->hole = seq;
        c->owe = 2;
        return;
    }
    c->rcv = seq + n;
    if (c->hole != c->hole_end && (int32_t)(c->rcv - c->hole) >= 0) {
        if ((int32_t)(c->hole_end - c->rcv) > 0) c->rcv = c->hole_end;
        c->hole = c->hole_end, c->owe = 2;
    } else if (c->hole != c->hole_end) c->owe = 2;
    if (fin && c->rcv == end && !c->ended) c->rcv++, c->ended = 1, c->owe = 2;
    else if (n && !c->owe++) c->owe_at = now_us() + 40000;
    if (c->left) c->rd = c->rcv;
    c->limit = now_us() + 20000000;
}

static void tcp_in(uint32_t from, const uint8_t *h, uint32_t n) {
    if (n < 20 || sum_with(from, addr, TCP, h, n) != 0xffff) return;
    uint32_t head = (h[12] >> 4) * 4u, seq = get32(h + 4), ack = get32(h + 8), f = h[13];
    Call *c = calls;
    while (c < calls + CALLS && !((c->state == GREET || c->state == OPEN) && c->ip == from && c->port == get16(h) && c->here == get16(h + 2))) c++;
    if (c == calls + CALLS || head < 20 || head > n) return;
    if (c->state == GREET) {
        if (!(f & ACK) || ack != c->una + 1) return;
        if (f & RST) return dead(c, "refused");
        if (!(f & SYN)) return;
        for (uint32_t i = 20; i + 1 < head && h[i];) {
            if (h[i] == 1) { i++; continue; }
            if (h[i] == 2 && h[i + 1] == 4 && i + 4 <= head) c->most = get16(h + i + 2);
            if (h[i + 1] < 2) break;
            i += h[i + 1];
        }
        if (c->most > BIG || c->most < 64) c->most = BIG;
        c->una = c->nxt = c->top = ack, c->room = get16(h + 14), c->flight = 4 * c->most;
        c->rcv = c->rd = c->hole = c->hole_end = seq + 1;
        c->state = OPEN, c->wait = 600000, c->limit = now_us() + 20000000;
        tcp_out(c, ACK, c->nxt, 0);
        return push(c);
    }
    if (f & RST) {
        if (seq == c->rcv) dead(c, "cut off");
        return;
    }
    if (f & SYN || !(f & ACK)) return;
    confirmed(c, ack, get16(h + 14), n == head && !(f & FIN));
    if (n > head || f & FIN) take(c, seq, h + head, n - head, f & FIN);
    push(c);
    if (c->owe >= 2) tcp_out(c, ACK, c->nxt, 0);
}

// ---- names ---------------------------------------------------------------

static uint32_t lookup(const char *name) { // 0: not known. Also reads addresses written as numbers
    uint32_t ip = 0, v = 0, dots = 0, digits = 0;
    const char *s = name;
    for (; (*s >= '0' && *s <= '9') || *s == '.'; s++) {
        if (*s == '.') ip = ip << 8 | v, v = 0, dots++;
        else v = v * 10 + (uint32_t)(*s - '0'), digits++;
    }
    if (!*s && dots == 3 && digits) return ip << 8 | (v & 255);
    for (int i = 0; i < 4; i++) if (known[i].ip && same(known[i].name, name) && now_us() - known[i].at < 300000000) return known[i].ip;
    return 0;
}

// Names that end in .local are not asked of the router but of everyone on this network. One that
// starts with _ is a kind of thing, such as _hue._tcp.local, and gets us the address of one.
static int local(const char *s) {
    const char *end = s;
    while (*end) end++;
    return end - s > 6 && same(end - 6, ".local");
}

static void ask_name(Call *c, int which) {
    int near = local(c->name);
    uint8_t *q = packet + 28, *p = q + 12, *len = p++;
    memset(q, 0, 12);
    set16(q, c->una), q[2] = 1, q[5] = 1;
    for (const char *s = c->name; *s; s++) {
        if (*s == '.') *len = (uint8_t)(p - len - 1), len = p++;
        else *p++ = (uint8_t)*s;
    }
    *len = (uint8_t)(p - len - 1), *p++ = 0;
    *p++ = 0, *p++ = c->name[0] == '_' ? 12 : 1, *p++ = 0, *p++ = 1; // things of that kind, or an address
    if (udp_out(near ? LOCAL : names[which & 1], (int)c->here, near ? 5353 : 53, (uint32_t)(p - q))) c->wait++, c->again_at = now_us() + 1000000;
}

static uint32_t skip_name(const uint8_t *q, uint32_t n, uint32_t i) {
    while (i < n && q[i]) {
        if (q[i] >= 0xc0) return i + 2;
        i += q[i] + 1u;
    }
    return i + 1;
}

static void name_in(uint32_t from, uint32_t port, const uint8_t *q, uint32_t n, int near) {
    Call *c = calls;
    while (c < calls + CALLS && !(c->state == LOOKUP && c->here == port)) c++;
    if (c == calls + CALLS || n < 12 || get16(q) != (c->una & 0xffff) || !(q[2] & 0x80)) return;
    if (near != local(c->name) || (near ? (from ^ addr) & mask : from != names[0] && from != names[1])) return;
    if (!near && (q[3] & 15) == 3) return dead(c, "no such name");
    uint32_t i = 12;
    for (uint32_t k = get16(q + 4); k; k--) i = skip_name(q, n, i) + 4;
    // A thing nearby adds its address at the end, after the answer itself.
    for (uint32_t k = get16(q + 6) + (near ? get16(q + 8) + get16(q + 10) : 0); k; k--) {
        i = skip_name(q, n, i);
        if (i + 10 > n) return;
        uint32_t len = get16(q + i + 8);
        if (get16(q + i) == 1 && len == 4 && i + 14 <= n && (!near || !((get32(q + i + 10) ^ addr) & mask))) {
            uint32_t e = known_n++ % 4;
            memcpy(known[e].name, c->name, sizeof c->name);
            known[e].ip = get32(q + i + 10), known[e].at = now_us();
            return;
        }
        i += 10 + len;
    }
    if (!near && (q[3] & 15) == 0) dead(c, "has no address we can use");
}

// ---- the time (SNTP) -----------------------------------------------------
// Uses a Call for the name, then asks once a second until there is an answer.

static uint64_t time_at;

static void ask_time(Call *c) {
    uint8_t *p = packet + 28;
    memset(p, 0, 48);
    p[0] = 0x23, set32(p + 40, c->una), set32(p + 44, c->nxt); // comes back, so we know whose answer it is
    if (udp_out(c->ip, (int)c->here, 123, 48)) c->again_at = now_us() + 1000000;
}

static void time_in(uint32_t from, uint32_t port, const uint8_t *p, uint32_t n) {
    Call *c = time_call < 0 ? 0 : &calls[time_call];
    if (!c || c->state != ASK_TIME || from != c->ip || port != c->here || n < 48 || get32(p + 24) != c->una || get32(p + 28) != c->nxt || !p[1] || p[1] > 15) return;
    uint32_t utc = get32(p + 40) - 2208988800u; // it counts from 1900
    if (utc < 1766000000) return;
    time_is(utc);
    c->state = NOTHING, time_call = -1, time_at = now_us() + 6 * 3600000000ull;
}

static void time_poll(uint64_t t) {
    if (time_call >= 0 && calls[time_call].state == DEAD) plat_close(time_call), time_call = -1, time_at = t + 30000000;
    if (time_call >= 0 || t < time_at) return;
    time_call = plat_open("pool.ntp.org", 123);
    if (time_call >= 0) random_bytes(&calls[time_call].nxt, 4);
}

// ---- for the apps --------------------------------------------------------

int plat_open(const char *name, int port) {
    Call *c = calls;
    uint32_t n = 0, part = 0;
    while (c < calls + CALLS && c->state != NOTHING) c++;
    for (; name[n]; n++) if (name[n] == '.' ? part = 0, !n : ++part > 63) return -1;
    if (c == calls + CALLS || !n || n >= sizeof c->name) return -1;
    memset(c, 0, __builtin_offsetof(Call, in));
    memcpy(c->name, name, n + 1);
    random_bytes(&c->una, 4), random_bytes(&c->here, 4);
    c->here = 49152 + c->here % 16384, c->port = (uint32_t)port;
    c->state = LOOKUP, c->limit = now_us() + 15000000;
    return (int)(c - calls);
}

int plat_state(int i) {
    const Call *c = &calls[i];
    return c->state == DEAD || c->state == NOTHING ? CALL_FAILED : c->state != OPEN ? CALL_WAIT : c->ended ? CALL_ENDED : CALL_OPEN;
}

int plat_write(int i, const void *p, int n) {
    Call *c = &calls[i];
    if (c->state != OPEN || c->fin) return 0;
    if ((uint32_t)n > OUT - c->n) n = (int)(OUT - c->n);
    for (int k = 0; k < n; k++) c->out[(c->una + c->n + (uint32_t)k) % OUT] = ((const uint8_t *)p)[k];
    if (!c->n) c->limit = now_us() + 20000000;
    c->n += (uint32_t)n;
    push(c);
    return n;
}

int plat_read(int i, void *p, int n) {
    Call *c = &calls[i];
    uint32_t have = c->rcv - c->rd - (uint32_t)c->ended;
    if (c->state != OPEN && c->state != DEAD) return 0;
    if ((uint32_t)n > have) n = (int)have;
    for (int k = 0; k < n; k++) ((uint8_t *)p)[k] = c->in[(c->rd + (uint32_t)k) % IN];
    c->rd += (uint32_t)n;
    if (c->state == OPEN && !c->ended && c->rd + IN - c->told >= IN / 4) tcp_out(c, ACK, c->nxt, 0); // there is room again
    return n;
}

void plat_close(int i) {
    Call *c = &calls[i];
    if (c->state != OPEN) { c->state = NOTHING; return; }
    c->left = c->fin = 1, c->rd = c->rcv;
    c->limit = now_us() + 5000000;
    push(c);
}

// ---- in and out ----------------------------------------------------------

void net_in(const uint8_t *from, int type, const uint8_t *p, uint32_t n) {
    (void)from;
    if (type == 0x806) return arp_in(p, n);
    if (type != 0x800 || n < 20 || p[0] >> 4 != 4) return;
    uint32_t head = (p[0] & 15) * 4u, all = get16(p + 2), src = get32(p + 12), dst = get32(p + 16);
    if (head < 20 || all < head || all > n || get16(p + 6) & 0x3fff || sum(p, head, 0) != 0xffff) return; // nor in pieces
    const uint8_t *b = p + head;
    n = all - head;
    if (p[9] == UDP) {
        if (n < 8 || get16(b + 4) < 8 || get16(b + 4) > n) return;
        n = get16(b + 4);
        if (get16(b + 6) && sum_with(src, dst, UDP, b, n) != 0xffff) return;
        if (get16(b) == 67 && get16(b + 2) == 68) return address_in(b + 8, n - 8);
        if (get16(b) == 123 && bound && dst == addr) time_in(src, get16(b + 2), b + 8, n - 8);
        if ((get16(b) == 53 || get16(b) == 5353) && bound && dst == addr) name_in(src, get16(b + 2), b + 8, n - 8, get16(b) == 5353);
        return;
    }
    if (!bound || dst != addr) return;
    if (p[9] == TCP) tcp_in(src, b, n);
    if (p[9] == ICMP && n >= 8 && n <= 512 && b[0] == 8) {
        memcpy(packet + 20, b, n);
        packet[20] = 0, set16(packet + 22, 0), set16(packet + 22, ~sum(packet + 20, n, 0));
        ip_out(ICMP, src, n);
    }
}

void net_up(const uint8_t *mac) {
    memcpy(us, mac, 6);
    up = 1, bound = 0, server = 0, asks = 0, ask_at = 0; // asks for the same address as last time first
    random_bytes(&ticket, 4);
}

void net_down(void) { up = bound = 0; }

void net_poll(void) {
    uint64_t t = now_us();
    if (up) address_poll(t);
    if (bound) time_poll(t);
    for (Call *c = calls; c < calls + CALLS; c++) {
        if (c->state == NOTHING || c->state == DEAD) continue;
        if (t > c->limit && (c->state != OPEN || c->left || c->n)) {
            if (c->state == OPEN) tcp_out(c, RST | ACK, c->nxt, 0);
            dead(c, c->left ? "closed without a goodbye" : c->state == LOOKUP ? "nobody knows this name" : "no answer");
            continue;
        }
        if (!bound) continue;
        if (c->state == LOOKUP) {
            if ((c->ip = lookup(c->name))) c->state = c - calls == time_call ? ASK_TIME : GREET, c->wait = 1000000, c->again_at = 0, c->rcv = c->rd = 0;
            else if (t >= c->again_at) ask_name(c, (int)c->wait);
        }
        if (c->state == GREET && t >= c->again_at && tcp_out(c, SYN, c->una, 0)) c->again_at = t + c->wait, c->wait *= 2;
        if (c->state == ASK_TIME && t >= c->again_at) ask_time(c);
        if (c->state != OPEN) continue;
        if (c->left && c->fin_done && c->ended) { c->state = NOTHING; continue; }
        if ((c->nxt != c->una || c->n) && t >= c->again_at) { // not confirmed in time: once more, and more carefully
            c->nxt = c->una, c->repeats = 0, c->flight = 2 * c->most;
            c->wait = c->wait < 2500000 ? c->wait * 2 : 5000000, c->again_at = t + c->wait;
            if (!c->room && c->n) tcp_out(c, ACK | PSH, c->una, 1), c->top = c->top == c->una ? c->una + 1 : c->top; // is there room yet?
        }
        push(c);
        if (c->owe >= 2 || (c->owe && t >= c->owe_at)) tcp_out(c, ACK, c->nxt, 0);
    }
}

static char *put_ip(char *p, uint32_t ip) {
    for (int i = 24; i >= 0; i -= 8) {
        uint32_t v = ip >> i & 255;
        if (v > 99) *p++ = (char)('0' + v / 100);
        if (v > 9) *p++ = (char)('0' + v / 10 % 10);
        *p++ = (char)('0' + v % 10);
        *p++ = i ? '.' : ' ';
    }
    return p;
}

void net_report(char *p) {
    static const char text[3][13] = {"address ", " router ", " names from "};
    const uint32_t ip[3] = {addr, router, names[0]};
    for (int i = 0; bound && i < 3; i++) {
        for (const char *s = text[i]; *s; s++) *p++ = *s;
        p = put_ip(p, ip[i]);
    }
    const char *s = bound ? "\n" : "no address\n";
    while ((*p++ = *s++)) {}
}
