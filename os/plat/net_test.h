// The network code against a made-up internet: one router that is also the name server and a web
// server, over a line that loses, repeats and swaps packets.
#include "../kernel/net.c"

static uint64_t clock_us;
static uint32_t dice = 1, loss;
uint64_t now_us(void) { return clock_us; }
void klog(const char *f, ...) { (void)f; }
static uint32_t told_time;
void time_is(uint32_t utc) { told_time = utc; }
static uint32_t roll(void) { return (dice = dice * 1103515245 + 12345) >> 16 & 0x7fff; }
void random_bytes(void *out, uint32_t n) { while (n) ((uint8_t *)out)[--n] = (uint8_t)roll(); }

enum { LINE = 512, ANSWER = 200000, ASK = 40000, ROUTER = 0x0a000001, MINE = 0x0a00004d, SERVER = 0x5db8d822 };
static struct { uint64_t at; int type, n; uint8_t b[1500]; } line[LINE]; // on its way to us
static const uint8_t ROUTER_MAC[6] = {4, 4, 4, 4, 4, 4}, MY_MAC[6] = {2, 1, 2, 3, 4, 5};
static uint32_t s_iss = 0xfffff000, s_una, s_nxt, s_rcv, s_win, s_port, s_bad, s_got, s_fin, s_full, s_syns, s_late;
static uint64_t s_timer;

static void deliver(int type, const uint8_t *p, int n) {
    for (int copies = roll() % 100 < loss ? 0 : roll() % 100 < loss ? 2 : 1; copies--;)
        for (int i = 0; i < LINE; i++) if (!line[i].at) {
            line[i].at = clock_us + 5000 + (loss ? roll() % 3000 : 0), line[i].type = type, line[i].n = n;
            __builtin_memcpy(line[i].b, p, (size_t)n);
            break;
        }
}

static void server_ip(int kind, uint32_t from, uint32_t to, uint8_t *p, uint32_t n) { // p has 20 bytes free in front
    __builtin_memset(p, 0, 20);
    p[0] = 0x45, set16(p + 2, 20 + n), p[8] = 60, p[9] = (uint8_t)kind, set32(p + 12, from), set32(p + 16, to);
    set16(p + 10, ~sum(p, 20, 0));
    if (roll() % 100 < loss / 4) p[20 + roll() % n] ^= 0x10; // damaged
    deliver(0x800, p, (int)(20 + n));
}

static void server_tcp(int flags, uint32_t seq, uint32_t n) {
    uint8_t p[1500];
    uint8_t *h = p + 20;
    __builtin_memset(h, 0, 24);
    uint32_t head = flags & SYN ? 24 : 20;
    set16(h, 80), set16(h + 2, s_port), set32(h + 4, seq), set32(h + 8, s_rcv), h[12] = (uint8_t)(head << 2), h[13] = (uint8_t)flags;
    set16(h + 14, s_full ? 0 : 3000);
    if (flags & SYN) h[20] = 2, h[21] = 4, set16(h + 22, 1460);
    for (uint32_t i = 0; i < n; i++) h[head + i] = (uint8_t)((seq + i - s_iss - 1) * 31 >> 3);
    set16(h + 16, ~sum_with(SERVER, MINE, TCP, h, head + n));
    server_ip(TCP, SERVER, MINE, p, head + n);
}

static void server_push(void) {
    uint32_t end = s_iss + 1 + ANSWER;
    if (s_got < ASK) return;
    while ((int32_t)(end - s_nxt) > 0 && s_nxt - s_una < s_win) {
        uint32_t n = end - s_nxt;
        if (n > 1400) n = 1400;
        if (n > s_win - (s_nxt - s_una)) n = s_win - (s_nxt - s_una);
        server_tcp(ACK, s_nxt, n), s_nxt += n;
    }
    if (s_nxt == end) server_tcp(ACK | FIN, end, 0), s_nxt++;
}

int net_out(const uint8_t *to, int type, const uint8_t *p, uint32_t n) {
    uint8_t q[700];
    if (n > 576) s_bad++;
    if (roll() % 100 < loss) return roll() & 1; // lost on the way, or no room
    if (type == 0x806) {
        if (get32(p + 24) != ROUTER) return s_bad++, 1;
        __builtin_memcpy(q, p, 28), q[7] = 2, __builtin_memcpy(q + 8, ROUTER_MAC, 6), set32(q + 14, ROUTER), __builtin_memcpy(q + 18, MY_MAC, 6), set32(q + 24, MINE);
        return deliver(0x806, q, 28), 1;
    }
    const uint8_t *b = p + 20;
    if (sum(p, 20, 0) != 0xffff || get16(p + 2) != n || sum_with(get32(p + 12), get32(p + 16), p[9], b, n - 20) != 0xffff) return s_bad++, 1;
    if (p[9] == UDP && b[3] == 67) {
        __builtin_memcpy(q, p, n);
        uint8_t *d = q + 28;
        if (d[242] == 3 && !(get32(d + 12) == MINE || get32(d + 245) == MINE)) s_bad++;
        static const uint8_t options[] = {1, 4, 255, 255, 255, 0, 3, 4, 10, 0, 0, 1, 6, 4, 10, 0, 0, 1, 51, 4, 0, 0, 2, 0, 54, 4, 10, 0, 0, 1, 255};
        d[0] = 2, set32(d + 16, MINE), d[242] = d[242] == 1 ? 2 : 5;
        __builtin_memcpy(d + 243, options, sizeof options);
        set16(q + 20, 67), set16(q + 22, 68), set16(q + 26, 0);
        return server_ip(UDP, ROUTER, 0xffffffff, q, n - 20), 1;
    }
    if (get32(p + 16) == 0xe00000fb) { // a Hue Bridge answers for itself: its name, where, about, and its address at the end
        static const uint8_t asked[] = {4, '_', 'h', 'u', 'e', 4, '_', 't', 'c', 'p', 5, 'l', 'o', 'c', 'a', 'l', 0, 0, 12, 0, 1};
        static const uint8_t is[] = {0xc0, 12, 0, 12, 0, 1, 0, 0, 0, 10, 0, 4, 1, 'H', 0xc0, 12, 0xc0, 45, 0, 16, 0, 1, 0, 0, 0, 10, 0, 1, 0,
                                     1, 'h', 0xc0, 22, 0, 1, 0x80, 1, 0, 0, 0, 10, 0, 4, 9, 9, 9, 9, 1, 'h', 0xc0, 22, 0, 1, 0x80, 1, 0, 0, 0, 10, 0, 4, 10, 0, 0, 1};
        if (__builtin_memcmp(to, "\1\0\x5e\0\0\xfb", 6) || get16(b + 2) != 5353 || n != 40 + sizeof asked || __builtin_memcmp(p + 40, asked, sizeof asked)) return s_bad++, 1;
        __builtin_memcpy(q, p, n), __builtin_memcpy(q + n, is, sizeof is), n += sizeof is;
        q[30] = 0x84, q[35] = 1, q[39] = 3;
        set16(q + 20, 5353), set16(q + 22, get16(b)), set16(q + 24, n - 20), set16(q + 26, 0);
        return server_ip(UDP, ROUTER, MINE, q, n - 20), 1;
    }
    if (__builtin_memcmp(to, ROUTER_MAC, 6) || get32(p + 12) != MINE) return s_bad++, 1;
    if (p[9] == UDP && b[3] == 53) {
        static const uint8_t asked[] = {3, 'w', 'w', 'w', 4, 't', 'e', 's', 't', 0, 0, 1, 0, 1};
        static const uint8_t alias[] = {0xc0, 12, 0, 5, 0, 1, 0, 0, 0, 9, 0, 4, 1, 'x', 0xc0, 16, 0xc0, 32, 0, 1, 0, 1, 0, 0, 0, 9, 0, 4, 0x5d, 0xb8, 0xd8, 0x22};
        __builtin_memcpy(q, p, n);
        q[30] = 0x81, q[31] = 0x80;
        if (q[40] == 4 && q[41] == 'p') q[35] = 1, __builtin_memcpy(q + n, "\xc0\x0c\0\1\0\1\0\0\0\x9\0\4\x5d\xb8\xd8\x22", 16), n += 16; // the time server
        else if (__builtin_memcmp(q + 40, asked, 14)) q[31] = 0x83;
        else q[35] = 2, __builtin_memcpy(q + n, alias, sizeof alias), n += sizeof alias;
        set16(q + 20, 53), set16(q + 22, get16(b)), set16(q + 24, n - 20), set16(q + 26, 0);
        return server_ip(UDP, ROUTER, MINE, q, n - 20), 1;
    }
    if (p[9] == UDP && b[3] == 123) {
        __builtin_memcpy(q, p, n);
        uint8_t *d = q + 28;
        d[0] = 0x24, d[1] = 2, __builtin_memcpy(d + 24, d + 40, 8), set32(d + 40, 2208988800u + 1800000000u);
        set16(q + 20, 123), set16(q + 22, get16(b)), set16(q + 26, 0);
        return server_ip(UDP, SERVER, MINE, q, n - 20), 1;
    }
    if (p[9] == TCP && get32(p + 16) == ROUTER && get16(b + 2) == 80) return 1; // the bridge does not pick up
    if (p[9] != TCP || get32(p + 16) != SERVER) return s_bad++, 1;
    uint32_t seq = get32(b + 4), len = n - 20 - (b[12] >> 4) * 4u;
    if (b[13] & RST) return s_late++, 1;
    if (b[13] & SYN) {
        if (get16(b) != s_port) s_syns++, s_port = get16(b), s_rcv = seq + 1, s_una = s_iss, s_nxt = s_iss + 1, s_got = s_fin = 0;
        return server_tcp(SYN | ACK, s_iss, 0), 1;
    }
    if (get16(b) != s_port) return 1;
    uint32_t ack = get32(b + 8);
    s_win = get16(b + 14);
    if (ack - s_una <= s_nxt - s_una && ack != s_una) s_una = ack, s_timer = clock_us + 300000;
    if (seq == s_rcv && len && !s_full) {
        for (uint32_t i = 0; i < len; i++) if (b[20 + i] != (uint8_t)((s_got + i) * 7 >> 2)) s_bad++;
        s_rcv += len, s_got += len;
    }
    if (b[13] & FIN && seq + len == s_rcv && !s_fin) s_rcv++, s_fin = 1;
    if (len || b[13] & FIN) server_tcp(ACK, s_nxt, 0);
    server_push();
    return 1;
}

static void run_net(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++) {
        clock_us += 1000;
        for (int k = 0; k < LINE; k++) if (line[k].at && line[k].at <= clock_us) line[k].at = 0, net_in(ROUTER_MAC, line[k].type, line[k].b, (uint32_t)line[k].n);
        if (s_una != s_nxt && clock_us > s_timer) {
            s_timer = clock_us + 300000;
            if (s_nxt != s_iss + 1) s_nxt = s_una == s_iss ? s_iss + 1 : s_una;
            server_push();
        }
        net_poll();
    }
}

static void test_net(void) {
    static uint8_t got[4096];
    clock_us = 1000000;
    net_up(MY_MAC);
    run_net(200);
    CHECK(bound && addr == MINE && router == ROUTER && names[0] == ROUTER && lease == 512);
    CHECK(told_time == 1800000000 && calls[0].state == NOTHING);
    run_net(300000);
    CHECK(bound && clock_us - bound_at < 100000000); // renewed halfway
    int n = plat_open("nowhere.test", 80);
    run_net(100);
    CHECK(plat_state(n) == CALL_FAILED && plat_state(plat_open("10.9.8.7", 1)) == CALL_WAIT);
    plat_close(n), plat_close(0), plat_close(1);
    n = plat_open("_hue._tcp.local", 80);
    run_net(20);
    CHECK(lookup("_hue._tcp.local") == ROUTER && calls[n].ip == ROUTER && !s_bad); // not the address elsewhere that came first
    calls[n].state = NOTHING;
    CHECK(local("a.local") && !local(".local") && !local("local") && !local("a.localx") && !local("www.test"));
    CHECK(plat_open("", 80) < 0 && plat_open(".a", 80) < 0);
    for (int round = 0; round < 40; round++) {
        loss = round < 2 ? 0 : (uint32_t)round / 4;
        uint32_t sent_n = 0, read_n = 0, wrong = 0, ms = 0;
        int c = plat_open("www.test", 80), slow = round & 1;
        s_full = 0;
        while (ms < 120000 && c >= 0 && !(plat_state(c) == CALL_FAILED) && !(plat_state(c) == CALL_ENDED && read_n >= ANSWER)) {
            uint8_t part[900];
            for (int i = 0; i < 900; i++) part[i] = (uint8_t)((sent_n + (uint32_t)i) * 7 >> 2);
            if (sent_n < ASK) sent_n += (uint32_t)plat_write(c, part, ASK - sent_n < 900 ? (int)(ASK - sent_n) : 900);
            if (round == 1) s_full = ms > 60 && ms < 4000; // the server has no room for a while
            if (!slow || ms % 50 == 0) {
                int k = plat_read(c, got, sizeof got);
                for (int i = 0; i < k; i++) wrong += got[i] != (uint8_t)((read_n + (uint32_t)i) * 31 >> 3);
                read_n += (uint32_t)k;
            }
            run_net(1), ms++;
        }
        if (round == 0) printf("net: %u bytes there and %u back in %u ms with 5 ms each way\n", ASK, ANSWER, ms);
        CHECK(!wrong && read_n == ANSWER && s_got == ASK && !s_bad);
        if (read_n != ANSWER) printf("  round %d: sent %u read %u after %u ms, state %d\n", round, s_got, read_n, ms, c < 0 ? -1 : calls[c].state);
        if (c >= 0) plat_close(c);
        run_net(6000);
        CHECK(calls[0].state == NOTHING && (loss || s_fin));
    }
    loss = 100;
    int c = plat_open("www.test", 80);
    run_net(40000);
    CHECK(plat_state(c) == CALL_FAILED);
    plat_close(c);
    loss = 0;
    for (int i = 0; i < 200000; i++) { // rubbish does no harm
        static uint8_t junk[600];
        uint32_t len = roll() % 600;
        random_bytes(junk, len);
        junk[0] = 0x45, set16(junk + 2, len), junk[6] = junk[7] = 0, junk[9] = i & 1 ? UDP : TCP, set32(junk + 16, MINE), set32(junk + 12, ROUTER);
        if (i & 2) set16(junk + 20, i & 4 ? 53 : 67), set16(junk + 22, i & 4 ? calls[0].here : 68), set16(junk + 26, 0), set16(junk + 24, len - 20), set32(junk + 32, ticket), junk[28] = 2, __builtin_memcpy(junk + 56, MY_MAC, 6), set32(junk + 264, 0x63825363);
        if (i & 8 && i & 4) set16(junk + 20, 5353);
        if (i % 1000 == 0) plat_close(0), plat_open(i % 2000 ? "other.test" : "_x._tcp.local", 80);
        if (i & 4) set16(junk + 28, calls[0].una), junk[30] |= 0x80, junk[31] = 0, junk[32] = junk[34] = 0;
        set16(junk + 10, 0), set16(junk + 10, ~sum(junk, 20, 0));
        net_in(ROUTER_MAC, i % 50 ? 0x800 : 0x806, junk, len);
    }
    CHECK(1);
}

#undef memcpy
#undef memset
#undef memcmp
