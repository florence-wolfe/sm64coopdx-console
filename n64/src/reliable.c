/* The packets that must arrive, the console's src/pc/network/packets/packet_reliable.c, by the same rules: each is kept until those it was
 * sent to have said that they have it (an acknowledgement), and sent again to one that hasn't in time. coopdx keeps a copy of it for each
 * player, all of them in one list, which is gone through whole for every packet of acknowledgements and once a frame: with five players 260
 * of them in the host's, half of its network's time. Here one is kept once for all it was sent to, and each player has a list of its own of
 * those it hasn't acknowledged, the oldest first: what's acknowledged is found near the beginning, and a list is gone through only when one
 * of its packets may be due again. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pc/network/network.h"
#include "pc/utils/misc.h"
#include "pc/debuglog.h"

#define RELIABLE_RESEND_RATE 0.07f /* these two as coopdx has them */
#define MAX_RESEND_ATTEMPTS 15

/* One that a player hasn't acknowledged: a line of the data cache. */
struct Waiting {
    struct Waiting *next;
    f32 due, lastSend;    /* by clock_elapsed: it's not sent again before the first */
    u16 seqId;            /* the packet's */
    u8 attempts;          /* how many times it has been sent */
    u8 nth;               /* which of its packet's players this is */
};

struct Kept {
    struct Packet *p;     /* past the players: its buffer's only as long as what's in it */
    u32 waiting;          /* how many of them haven't acknowledged it: with the last it goes */
    u32 unused[2];
    struct Waiting players[];
};

static struct Kept *kept_of(struct Waiting *w) {
    return (struct Kept *) ((u8 *) (w - w->nth) - offsetof(struct Kept, players));
}

static struct List {
    struct Waiting *first, **end; /* where the next one goes: the last one's `next`; not kept up while there's none */
    f32 due;                      /* none of them is due before then */
    u32 syncTables;               /* how many of them are mods' changes, which the player isn't sent more of from some number on */
} sLists[MAX_PLAYERS];

/* The one that `at` points to is no longer waited for. */
static void let_go(struct List *list, struct Waiting **at) {
    struct Waiting *w = *at;
    struct Kept *kept = kept_of(w);
    *at = w->next;
    if (list->end == &w->next) { list->end = at; }
    if (kept->p->packetType == PACKET_LUA_SYNC_TABLE) { list->syncTables--; }
    if (--kept->waiting == 0) {
        free(kept->p->addr);
        free(kept);
    }
}

static void forget(struct List *list) {
    for (struct Waiting **at = &list->first; *at != NULL;) {
        if (kept_of(*at)->p->keepSendingAfterDisconnect) {
            at = &(*at)->next;
        } else {
            let_go(list, at);
        }
    }
}

void network_forget_all_reliable(void) {
    LOG_INFO("Clearing all reliable!");
    for (u32 i = 0; i < MAX_PLAYERS; i++) { forget(&sLists[i]); }
}

void network_forget_all_reliable_from(u8 localIndex) {
    if (localIndex == 0) { return; }
    LOG_INFO("Clearing all reliable from %u", localIndex);
    forget(&sLists[localIndex]);
}

/* The answers wait until all that came has been read (n64/src/net.c's ns_update), those to one player then in one packet, a number
 * after the other: one each were over half of what a host was sent, each as much work as any packet. */
#define ACKS 32
static u16 sAcks[ACKS];
static u8 sAckCount;

void network_send_acks(void) {
    if (sAckCount == 0) { return; }
    if (gNetworkType == NT_NONE) { sAckCount = 0; return; } /* (one of the packets ended the game) */
    PACKET_NEW(ack);
    packet_init(&ack, PACKET_ACK, false, PLMT_NONE);
    packet_write(&ack, sAcks, sAckCount * sizeof(u16));
    network_send_to(0, &ack);
    sAckCount = 0;
}

void network_send_ack(struct Packet *p) {
    u16 seqId = 0;
    memcpy(&seqId, &p->buffer[1], 2);
    p->seqId = seqId;
    p->reliable = (seqId != 0);
    if (seqId == 0) { return; }
    sAcks[sAckCount++] = seqId;
    if (sAckCount == ACKS) { network_send_acks(); }
}

/* All of a packet's numbers in one look through the list of the player it's from. A host's packet to several has one number for all of
 * them, so another's list isn't looked through; a guest's are all to its host, whom it may not know as a player yet. */
void network_receive_ack(struct Packet *p) {
    u16 seqIds[ACKS], count = 0;
    while (count < ACKS && p->cursor + sizeof(u16) <= p->dataLength) { packet_read(p, &seqIds[count++], sizeof(u16)); }
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        if (gNetworkType == NT_SERVER && p->localIndex != UNKNOWN_LOCAL_INDEX && i != p->localIndex) { continue; }
        for (struct Waiting **at = &sLists[i].first; *at != NULL && count != 0;) {
            u32 k = 0;
            while (k < count && seqIds[k] != (*at)->seqId) { k++; }
            if (k == count) {
                at = &(*at)->next;
            } else {
                seqIds[k] = seqIds[--count];
                let_go(&sLists[i], at);
            }
        }
    }
}

/* how many of mods' changes the player hasn't said it has yet */
u32 network_sync_tables_waiting(u8 localIndex) {
    return sLists[localIndex].syncTables;
}

/* how long after it was last sent it's sent again, whatever the ping */
static f32 max_elapsed(struct Packet *p, u8 attempts) {
    f32 elapsed = attempts * RELIABLE_RESEND_RATE;
    return p->packetType == PACKET_LUA_SYNC_TABLE ? 0.5f + elapsed * 2.0f : elapsed;
}

/* One about to be sent to these players for the first time (its hash, after what's in it, is network_send_to's to add). */
void network_remember_reliable_to(struct Packet *p, const u8 *localIndices, u8 count) {
    if (!p->reliable || p->writeError || count == 0) { return; }
    u32 size = offsetof(struct Packet, buffer) + p->dataLength;
    struct Kept *kept = malloc(offsetof(struct Kept, players) + count * sizeof(struct Waiting) + size + sizeof(u32));
    kept->p = (struct Packet *) &kept->players[count];
    kept->waiting = count;
    memcpy(kept->p, p, size);
    kept->p->sent = true;
    /* its address, for those that ns_send sends by it: someone who isn't a player yet, or no longer */
    kept->p->addr = localIndices[0] == 0 || p->keepSendingAfterDisconnect ? network_duplicate_address(localIndices[0]) : NULL;
    f32 now = clock_elapsed(), due = now + max_elapsed(p, 1);
    for (u32 k = 0; k < count; k++) {
        struct List *list = &sLists[localIndices[k]];
        struct Waiting *w = &kept->players[k];
        *w = (struct Waiting) { .next = NULL, .due = due, .lastSend = now, .seqId = p->seqId, .attempts = 1, .nth = k };
        if (list->first == NULL) {
            list->end = &list->first;
            list->due = due;
        }
        *list->end = w;
        list->end = &w->next;
        list->due = MIN(list->due, due);
        if (p->packetType == PACKET_LUA_SYNC_TABLE) { list->syncTables++; }
    }
}

void network_remember_reliable(struct Packet *p) {
    if (!p->sent) { network_remember_reliable_to(p, &p->localIndex, 1); }
}

/* One that's due: sent again, unless it takes longer than that to the player and back. False if it has been sent enough. */
static bool send_again(struct Waiting *w, u8 to, f32 now) {
    struct Packet *p = kept_of(w)->p;
    /* (a guest's asking to join was to no player yet, its host by now) */
    if (p->packetType == PACKET_JOIN_REQUEST && gNetworkPlayerServer != NULL) { to = gNetworkPlayerServer->localIndex; }
    f32 ping = MIN(gNetworkPlayers[to].ping / 1000.0f, 1.0f) * 1.25f;
    f32 elapsed = MAX(max_elapsed(p, w->attempts), ping);
    if (now - w->lastSend > elapsed) {
        network_send_to(to, p);
        w->lastSend = now;
        if (++w->attempts >= MAX_RESEND_ATTEMPTS) { return false; }
        elapsed = max_elapsed(p, w->attempts);
    }
    w->due = w->lastSend + elapsed;
    return true;
}

void network_update_reliable(void) {
    f32 now = clock_elapsed();
    for (u32 i = 0; i < MAX_PLAYERS; i++) {
        struct List *list = &sLists[i];
        if (list->first == NULL || now < list->due) { continue; }
        list->due = now + 1;
        for (struct Waiting **at = &list->first; *at != NULL;) {
            struct Waiting *w = *at;
            if (now >= w->due && !send_again(w, i, now)) {
                LOG_ERROR("giving up on reliable packet");
                let_go(list, at);
                continue;
            }
            list->due = MIN(list->due, w->due);
            at = &w->next;
        }
    }
}
