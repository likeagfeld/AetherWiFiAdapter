/* SPDX-License-Identifier: GPL-3.0-only
 * Aether WiFi Adapter, Part 2: the links to the other helpers. Rudger's helper's Links (sbhelper.py: _datagram,
 * _on_hello, _establish, _info, _on_info, _on_intro, _mesh, _relink, _update_door, tick) as a state machine in
 * C99 on p2_crypto, p2_dgram and p2_body. The reference is the helper at 369c47ca; two rules are taken from its
 * later version 23d80d6, marked (n:N) in the code: the two-introductions rule and the
 * call that goes on after an introduced helper was heard.
 *
 * No allocation, no globals, no clock, no socket: the caller owns one p2_links_t, passes the time (milliseconds
 * on any steady clock) into every call, and gives three functions: send a datagram, fill random bytes, hear an
 * event. Not in here: the matchmaker and STUN (the caller hands in candidates and our public address), rooms,
 * games and the lockstep game (their datagrams come out as P2_LK_DGRAM and go in through p2_links_send).
 *
 * The home network is in here as the helper has it: the LAN announce while in the lobby, first contact from an
 * announce, the LAN copy of a call and of an introduction's call, and the "Saturns in this house link over"
 * setting with its three values (Automatic's 5 s for the public address, the record of a public address that
 * does not answer from inside, tried again after a day). Ours where C cannot do as the helper: a first contact's
 * key takes time here (p2_links_work), so a held HELLO let go while another key is being made waits for the next
 * tick, and a strike is judged by what was known when the HELLO came. The caller's part of it: allow broadcasts on
 * the socket, call p2_links_join_lobby / p2_links_leave_lobby, pass the wall clock and whether STUN is configured,
 * answer P2_LK_STUN by asking STUN, and store with the recent peers: house, our public IP, has_dead, dead_ip,
 * dead_wall (give them back into the fields before the first tick).
 *
 * The caller's part, which the helper does inside its own datagram handler: when the peer our console asked or
 * was ready for ends (P2_LK_GONE, P2_LK_LOST), clear local.has_ask / has_ready / want (and count the epoch on) and
 * call p2_links_local_changed (h:3201-3207, h:2970); ask a peer for its game list when its INFO shows a new one. */
#ifndef P2_LINKS_H
#define P2_LINKS_H
#include <stddef.h>
#include <stdint.h>
#include "p2_body.h"
#include "p2_crypto.h"
#include "p2_dgram.h"

#define P2_HELPER_VERSION 8          /* VERSION, h:45: Per player's entries. A Per player start goes to 8 and later only */

/* Table sizes: the helper's own cap where it has one, else above what was seen (ARCHITECTURE 1.4, 1.6). */
#define P2_MAX_PEERS 20              /* MAX_PEERS */
#define P2_RECENT_MAX 16             /* RECENT_MAX */
#define P2_CANDS_MAX 24              /* the helper: no cap of its own (LAN_CAND_MAX 24) */
#define P2_VOUCH_MAX 20              /* the helper keeps MAX_PEERS - 1 and the new one */
#define P2_HS_MAX 48                 /* handshakes: one per helper id we exchange HELLOs with */
#define P2_FIRST_MAX 24              /* of those, first contacts waiting: one 10 s window of the helper's rate (DH_GLOBAL_MAX) */
#define P2_IDS_MAX 64                /* helper ids the peers' member lists name */
#define P2_STRIKES_MAX 64            /* STRIKE_ADDRS_MAX 4096 */
#define P2_HUNG_MAX 20               /* players we hung up on in the last hour (the helper: no cap) */
#define P2_DH_GLOBAL_MAX 24          /* DH_GLOBAL_MAX */
#define P2_DH_IP_MAX 9               /* DH_IP_MAX */
#define P2_INTROS_MAX 64             /* introductions taken in 30 s, all peers (the helper: 19 a peer) */
#define P2_INTROS_PER_PEER 19
#define P2_RTT_RING 64
#define P2_HOUSE_TRY_MAX 24          /* DH_GLOBAL_MAX: home-network HELLOs held while the public address is tried */
#define P2_LAN_PORTS_MAX 16          /* LAN_PORTS has 9 */
#define P2_BCAST_PORTS_MAX 4
#define P2_LAN_TRIES_MAX 80          /* 4 * MAX_PEERS */
#define P2_LAN_CAND_IP_MAX 9         /* LAN_CAND_IP_MAX */
#define P2_LAN_CAND_MAX 24           /* LAN_CAND_MAX */
#define P2_PAIRS (P2_MAX_PEERS * (P2_MAX_PEERS - 1) / 2)

/* The helper's timers, ms. */
#define P2_INFO_MS 1000
#define P2_LOSS_MS 15000
#define P2_HELLO_MS 500
#define P2_CANDIDATE_MS 10000
#define P2_LOST_KEEP_MS 60000
#define P2_GONE_KEEP_MS 30000
#define P2_RECENT_MS 3600000
#define P2_RELINK_FAST_MS 2000
#define P2_RELINK_SLOW_MS 10000
#define P2_RELINK_FAST_FOR_MS 60000
#define P2_SAVE_MS 30000
#define P2_VOUCH_MS 30000
#define P2_PENDING_MS 30000
#define P2_INTRO_WINDOW_MS 30000
#define P2_MESH_SETTLE_MS 2000
#define P2_MESH_RETRY_MS 30000
#define P2_DOOR_QUIET_MS 4000
#define P2_DOOR_SETTLE_MS 5000
#define P2_HOUSE_BLOCK_S 150
#define P2_HOUSE_PUBLIC_MS 5000      /* HOUSE_PUBLIC_S: Automatic tries the public address alone this long */
#define P2_HOUSE_RETRY_S 86400       /* HOUSE_RETRY_S, on the wall clock */
#define P2_LAN_FAST_MS 5000
#define P2_LAN_SLOW_MS 60000
#define P2_LAN_FAST_FOR_MS 60000
#define P2_LAN_HELLO_MS 2000         /* an introduction's LAN copy: a broadcast, so slow and few */
#define P2_LAN_HELLO_ROUNDS 5
#define P2_LAN_HELLO_TARGETS 2
#define P2_LAN_HELLO_MAX 15
#define P2_LAN_CAND_WINDOW_MS 10000

/* "Saturns in this house link over" (HOUSE_MODES, h:1136) */
enum { P2_HOUSE_AUTO = 0, P2_HOUSE_INTERNET, P2_HOUSE_HOME };
#define P2_STRIKES 5
#define P2_STRIKE_WINDOW_MS 60000
#define P2_STRIKE_BLOCK_MS 600000
#define P2_DH_WINDOW_MS 10000
#define P2_REKEY_AT 0xF0000000u      /* a link whose counter, ours or its, reaches this gets a new session */
#define P2_REPLY_TRIES 20            /* our session's last HELLO is said again this often while the peer is silent */

typedef struct { uint8_t ip[4]; uint16_t port; } p2_addr_t;

enum { P2_PS_FREE = 0, P2_PS_LINKED, P2_PS_LOST, P2_PS_GONE };

/* peer flags */
#define P2_PF_SESS 0x01              /* it has a session */
#define P2_PF_MEMBERS 0x02           /* its INFO has the lobby fields (version 6 or later) */
#define P2_PF_FOUND 0x04             /* first contact through a candidate */
#define P2_PF_PLAYED 0x08
#define P2_PF_RTT 0x10               /* rtt is measured */
#define P2_PF_EXT_IP 0x20            /* ext_ip is its claim, and one we may believe */
#define P2_PF_THEY 0x40              /* its ready ids name us */
#define P2_PF_DOOR_SEEN 0x80

typedef struct {
    uint8_t  hid[P2_HID];
    uint8_t  state, flags, idx, ver;
    p2_addr_t addr;
    uint16_t ext_port;
    uint8_t  ext_ip[4];
    uint8_t  token[P2_KEY_LEN];
    p2_session_t s;
    uint8_t  n_theirs[P2_NONCE_LEN], n_mine[P2_NONCE_LEN];      /* of the HELLOs that made the session */
    uint8_t  reply_left, rekey, sfx, where;
    uint8_t  house_late;             /* the home network took over from its public address (HOUSE_LATE) */
    uint8_t  intro_due;              /* our call found it: on its first INFO an older helper is introduced (h:2404) */
    uint8_t  lflags, xflags, games_gen, name_len;
    uint8_t  name[P2_NAME_MAX];
    uint16_t absent;
    uint16_t rtt_ring[P2_RTT_RING];  /* each round trip, ms, newest at (rtt_at - 1) % P2_RTT_RING */
    uint8_t  conn, line4;            /* how its console is connected; its line in 4 ms, 0 not known */
    uint8_t  rtt_n, rtt_at;          /* held; ever taken, going round at 256 */
    uint32_t last_rx, since, next_info, echo, echo_at, door_seen, reply_next, rekey_next;
    uint32_t game, epoch, pick, want, want_t;
    uint32_t small_for;              /* the room's game its P2_X_NO_MEMORY was said of (the core's); 0 none */
    uint8_t  partner[P2_HID], ask[P2_HID];
    uint64_t members;                /* a bit per row of ids[] */
    double   rtt;                    /* s, smoothed as the helper's */
} p2_lpeer_t;

typedef struct {
    uint8_t  used, played;
    uint8_t  hid[P2_HID];
    p2_addr_t addr;
    uint16_t ext_port;
    uint8_t  token[P2_KEY_LEN];
    uint8_t  name_len, name[P2_NAME_MAX];
    uint32_t seen, relink_next;
    uint8_t  has_next;
} p2_recent_t;

typedef struct {
    uint8_t  used;
    p2_addr_t addr;
    uint8_t  n[P2_NONCE_LEN];
    uint32_t deadline, next_hello, since;
    uint16_t lan_target;             /* it is at our own public address: its port there, for the call's LAN copy */
} p2_cand_t;

typedef struct {
    uint8_t  used, has_hid, name_len;
    uint8_t  token[P2_KEY_LEN], n[P2_NONCE_LEN], hid[P2_HID], by[P2_HID];
    uint8_t  name[P2_NAME_MAX];
    p2_addr_t addr;
    uint32_t until, next_hello, order, lan_next;
    uint8_t  lan_rounds;
} p2_vouch_t;

#define P2_HS_USED 0x01
#define P2_HS_PUB 0x02               /* a first contact's: key from the group power */
#define P2_HS_VOUCH 0x04             /* an introduction's */
#define P2_HS_UNTIL 0x08
#define P2_HS_OLD 0x10               /* the last first contact with it, which another exchange has replaced (firsts) */
#define P2_HS_KEEP_MS 2000           /* HS_KEEP_S */
typedef struct {
    uint8_t  flags;
    uint8_t  hid[P2_HID], key[P2_KEY_LEN], n[P2_NONCE_LEN];
    uint8_t  pub_tag[16];            /* a hash of the public value the key was agreed with, cut */
    p2_addr_t vaddr;                 /* an introduction's: the address it named */
    uint16_t t, age;                 /* when a pending one began, ms (it lives 30 s) */
    uint32_t until;
} p2_hs_t;

typedef struct { uint8_t used, n, has_until, ip[4]; uint32_t first, until; } p2_strike_t;

/* What our own INFO says, set by the layers above (p2_links_local_changed after a change). */
typedef struct {
    uint8_t  name_len, name[P2_NAME_MAX];
    uint8_t  title_len, title[P2_TITLE_MAX];
    uint8_t  where;
    uint32_t game, epoch, pick;
    uint8_t  has_ready, ready[P2_HID];   /* the one peer our console chose to start with */
    uint8_t  has_ask, ask[P2_HID];
    uint8_t  partner[P2_HID];
    uint8_t  lflags;                 /* P2_L_ bits but FULL, which is worked out here */
    uint16_t absent;                 /* P2_ABSENT_NEVER, 0 (the console is here), or with away_counts unused */
    uint8_t  away_counts;            /* the console went away at away_since: INFO says the whole seconds since (h:1683) */
    uint32_t away_since;
    uint32_t want, want_t;
    uint8_t  games_gen, xflags;
    uint8_t  conn;                   /* P2_CONN_WIFI */
    uint16_t line_ms;                /* our console's own line there and back, as it said on this call, 0: it did not */
} p2_local_t;

enum { P2_LK_LINKED = 1,   /* a new link. arg: const int *: P2_HOW_ */
       P2_LK_SESSION,      /* a link we had got a new session (a restart there, or a new key) */
       P2_LK_LOST,         /* silent for 15 s, or its helper said it is stopping */
       P2_LK_BACK,         /* a lost one is heard again */
       P2_LK_GONE,         /* it hung up */
       P2_LK_FORGOT,       /* its row is freed after this call */
       P2_LK_INFO,         /* arg: const p2_info_t *, pointing into the datagram */
       P2_LK_DGRAM,        /* a tagged datagram of a type not handled here. arg: const p2_lk_dgram_t * */
       P2_LK_INTRO,        /* an introduction was taken. arg: const p2_addr_t *: the look may stop waiting for it */
       P2_LK_CAND_DEAD,    /* a candidate did not answer in 10 s. arg: const p2_addr_t * */
       P2_LK_SAVE,         /* the recent peers changed: store them */
       P2_LK_DOOR,         /* we became, or stopped being, the lobby's door. arg: const int * */
       P2_LK_STUN };       /* ask STUN for our public address now (a relink on the home network waits for it, h:3368) */
enum { P2_HOW_FIRST = 1, P2_HOW_VOUCH, P2_HOW_RELINK };

typedef struct { uint8_t type; const uint8_t *body; size_t len; uint32_t ctr; } p2_lk_dgram_t;

typedef struct {
    void *ctx;
    void (*send)(void *ctx, const p2_addr_t *to, const uint8_t *d, size_t n);
    void (*rand)(void *ctx, uint8_t *out, size_t n);
    void (*event)(void *ctx, int what, int peer, const void *arg);   /* peer: its row, or -1 */
} p2_links_cb_t;

typedef struct {
    uint32_t rx, ignored, bad_tag, replayed, struck, blocked, refused, dh_capped, dh_busy, first_full,
             info_tx, info_rx, intro_tx, intro_rx, hello_tx, bye_tx, relinks, ids_full, intros_full, rekeys,
             lan_capped, held, lan_tx;
} p2_links_stats_t;

typedef struct {
    p2_links_cb_t cb;
    uint8_t  hid[P2_HID];
    uint8_t  dh_x[P2_DH_EXP_LEN];    /* our private value, for as long as we run */
    uint8_t  dh_pub[P2_DH_LEN];
    uint8_t  have_pub, has_ext, in_game, decline, door, next_idx, n_order, pow_job, pow_out;
    p2_addr_t ext;                   /* our public address, as STUN saw it */
    uint8_t  has_bound;
    p2_addr_t bound;                 /* our socket's own address: an introduction to it is not taken */
    p2_local_t local;
    uint32_t info_seq, started, next_save, rekey_at, age, vouch_order;
    p2_lpeer_t peers[P2_MAX_PEERS];
    uint8_t  order[P2_MAX_PEERS];    /* the rows in the order the links were made (the helper's dict order) */
    uint8_t  ids[P2_IDS_MAX][P2_HID];
    uint64_t ids_used;
    p2_recent_t recent[P2_RECENT_MAX];
    p2_cand_t cands[P2_CANDS_MAX];
    p2_vouch_t vouch[P2_VOUCH_MAX];
    p2_hs_t  hs[P2_HS_MAX];
    p2_strike_t strikes[P2_STRIKES_MAX];
    struct { uint8_t used, hid[P2_HID]; uint32_t until, order; } hung[P2_HUNG_MAX];
    struct { uint8_t used, ip[4]; uint32_t t; } dh_starts[P2_DH_GLOBAL_MAX];
    struct { uint8_t used, peer; uint32_t t; } intros[P2_INTROS_MAX];
    uint32_t pair_seen[P2_PAIRS], pair_sent[P2_PAIRS];           /* by two rows: when first seen unlinked, when */
    uint8_t  pair_flags[P2_PAIRS];                               /* last introduced; 1 seen, 2 sent */
    /* the one group power that runs at a time, and the HELLO that waits for it */
    p2_pow_t pow;
    uint8_t  shared[P2_DH_LEN];
    uint8_t  held[P2_HELLO_FIRST_LEN];
    p2_addr_t held_from;
    uint8_t  held_n[P2_NONCE_LEN];
    uint32_t held_until;
    uint8_t  reentry;                /* p2_links_work is handing that HELLO back in */
    uint8_t  held_was_known, held_known;   /* its address was one we never strike when it came (a candidate may end meanwhile) */
    uint8_t  body[P2_INFO_MAX], tx[P2_DGRAM_OVERHEAD + P2_INFO_MAX];
    /* the home network. To store with the recent peers (P2_LK_SAVE) and give back at start: house, our public IP
     * (house_ip, has_house_ip: Home network only needs it before STUN answers), has_dead, dead_ip, dead_wall. */
    uint8_t  house;                  /* P2_HOUSE_ */
    uint8_t  house_forced;           /* Automatic whatever house says (the helper's --lan-addr) */
    uint8_t  in_lobby, stun_host, mm_busy, has_house_ip, has_dead, has_house_stun;
    uint8_t  house_ip[4], dead_ip[4];
    uint32_t dead_wall;              /* when our public address did not answer from inside, s on the wall clock */
    uint32_t wall;                   /* the wall clock, s (p2_links_set_wall) */
    uint32_t house_stun, lan_since, lan_next;
    uint8_t  lan_n[P2_NONCE_LEN];
    uint8_t  lan_addr[4];            /* 255.255.255.255 */
    uint16_t lan_ports[P2_LAN_PORTS_MAX], bcast_ports[P2_BCAST_PORTS_MAX];
    uint8_t  n_lan_ports, n_bcast_ports;
    struct { uint8_t used, tried, has_body, known; uint8_t hid[P2_HID]; p2_addr_t addr; uint32_t since;
             uint8_t body[P2_HELLO_FIRST_LEN]; uint16_t len; } house_try[P2_HOUSE_TRY_MAX];
    struct { uint8_t used, ip[4]; uint32_t t; } lan_starts[P2_LAN_CAND_MAX];
    struct { uint16_t port; uint8_t used, n; } lan_tries[P2_LAN_TRIES_MAX];
    p2_links_stats_t stats;
} p2_links_t;

/* dh_x: 32 random bytes. Our public value is worked out by p2_links_work before the first candidate is called. */
void p2_links_init(p2_links_t *l, const p2_links_cb_t *cb, const uint8_t hid[P2_HID],
                   const uint8_t dh_x[P2_DH_EXP_LEN], uint64_t now);
/* At most max_bits of the group power that is waiting (256 for one whole). Returns 1 while there is more. When a
 * first contact's power ends, its key is made, the power's state and the shared value are wiped, and the HELLO
 * that asked for it is handled. */
int  p2_links_work(p2_links_t *l, uint64_t now, int max_bits);
/* The same power made elsewhere (a worker with the chip's hardware unit). take: 0 none waits (or it is
 * handed out); 1 base ^ exp, 2 generator ^ exp (base untouched) mod the group's prime: exp is our secret,
 * to be wiped by the taker; p2_links_work does none of it from now. done: out the 256-byte result, big-endian,
 * or NULL when the worker could not: p2_links_work makes it then. */
int  p2_links_pow_take(p2_links_t *l, uint8_t base[P2_DH_LEN], uint8_t exp[P2_DH_EXP_LEN]);
void p2_links_pow_done(p2_links_t *l, uint64_t now, const uint8_t *out);
void p2_links_rx(p2_links_t *l, uint64_t now, const p2_addr_t *from, const uint8_t *d, size_t n);
void p2_links_tick(p2_links_t *l, uint64_t now);

void p2_links_set_ext(p2_links_t *l, const p2_addr_t *ext);        /* NULL: unknown */
/* The home network (h:1385-1490, h:3316-3334, h:3496-3509). Our lobby is joined: from now, every 5 s for a minute
 * and then once a minute, we announce ourselves on the home network (a broadcast to lan_ports and our own port),
 * and take the announces of others. p2_links_leave_lobby ends it. The socket must be allowed to broadcast. */
void p2_links_join_lobby(p2_links_t *l, uint64_t now);
/* The setting. Automatic: a helper of our own house is called at our public address first and on the home network
 * when that has not answered in 5 s (then at once, for a day). Internet only: never on the home network. Home
 * network only: never at our own public address. A link that is up stays. */
void p2_links_set_house(p2_links_t *l, uint64_t now, int mode);
void p2_links_set_wall(p2_links_t *l, uint32_t wall_s);            /* any clock that keeps counting over a restart */
/* host: a STUN server is configured; busy: the matchmaker's worker is busy (no P2_LK_STUN is asked meanwhile). */
void p2_links_set_stun(p2_links_t *l, int host, int busy);
/* A game has run between us and that peer (the helper's mark_played, h:2697): it may be introduced to an older
 * helper that our call found, and its introductions are taken. Kept with the recent peers. */
void p2_links_played(p2_links_t *l, uint64_t now, int peer);
void p2_links_local_changed(p2_links_t *l, uint64_t now);          /* INFO to everyone now */
/* Our console is in a game and we do not want the door's work (a matchmaker request every 3 s). Rudger's answer
 * (comment 8050378912, no new bit): INFO says "full" (P2_L_FULL) for as long as another member can be the door;
 * every helper's door rule then passes us over (h:3540). The price: a player who arrives meanwhile is introduced
 * to us only after the game (h:3824). With nobody else to be the door our INFO stays as it is, and so may we. */
void p2_links_set_game(p2_links_t *l, uint64_t now, int on);
/* The matchmaker's answer: say HELLO there for 10 s (_lobby_cand, h:3699). 0 taken, -1 no room, 1 not taken: we
 * hold a link there, or are being introduced to it. */
int  p2_links_candidate(p2_links_t *l, uint64_t now, const p2_addr_t *addr);
/* We hang up on a peer (its row), or on all with -1: BYE three times, forgotten, refused for an hour. */
int  p2_links_drop(p2_links_t *l, uint64_t now, int peer);
/* BYE to all but the helpers of our own house (h:3480); candidates and vouchers go. */
void p2_links_leave_lobby(p2_links_t *l, uint64_t now, const uint8_t *partner);   /* partner: of a relayed game, or NULL: not hung up on */
void p2_links_shutdown(p2_links_t *l, uint64_t now);               /* BYE "stopping" to all: they keep us to relink */
/* A tagged datagram on a peer's link. Returns its length on the wire, -1 when it has no session or the body does
 * not fit buf (cap: body + 25). */
int  p2_links_send(p2_links_t *l, int peer, uint8_t type, const uint8_t *body, size_t n, uint8_t *buf, size_t cap);
int  p2_links_full(const p2_links_t *l);
/* The household (the linked helpers behind our public address) and the matchmaker's entry, one per address:
 * house_ok: no console of the house left recently and we are the one that holds the entry (_house_ok, h:3555);
 * house_blocked: a console of the house left under P2_HOUSE_BLOCK_S ago (_house_blocked, h:3566). */
int  p2_links_house_ok(const p2_links_t *l);
int  p2_links_house_blocked(const p2_links_t *l);
int  p2_links_find(const p2_links_t *l, const uint8_t hid[P2_HID]);   /* its row, or -1 */
/* A stored recent peer back in (at start, before the first tick). */
int  p2_links_recent_put(p2_links_t *l, uint64_t now, const p2_recent_t *r);
/* The name the helper shows for a peer (a few id bytes after it once two names are the same). Returns its length. */
int  p2_links_shown_name(p2_links_t *l, int peer, uint8_t out[P2_NAME_MAX]);
/* The round trip in ms as the helper says it to the console; FFFFh unknown. */
uint16_t p2_links_ping_ms(const p2_links_t *l, int peer);
#endif
