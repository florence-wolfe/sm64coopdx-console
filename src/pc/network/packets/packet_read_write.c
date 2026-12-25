#include "../network.h"
#include "game/area.h"
#include "pc/debuglog.h"

#define PACKET_FLAG_BUFFER_OFFSET        3
#define PACKET_ORDERED_SEQ_ID_OFFSET     8

static u16 sNextSeqNum = 1;

static bool sOrderedPackets = false;
static u16 sCurrentOrderedGroupId = 0;
static u16 sCurrentOrderedSeqId = 0;

void packet_init(struct Packet* packet, enum PacketType packetType, bool reliable, enum PacketLevelMatchType levelAreaMustMatch) {
#ifndef TARGET_N64 // (PACKET_NEW)
    memset(packet->buffer, 0, PACKET_LENGTH);
#endif
    packet->packetType = packetType;
    packet->cursor = 0;
    packet->dataLength = 0;
    packet->error = false;
    packet->writeError = false;
    packet->reliable = reliable;
    packet->levelAreaMustMatch = (levelAreaMustMatch == PLMT_AREA);
    packet->levelMustMatch     = (levelAreaMustMatch == PLMT_LEVEL);
    packet->requestBroadcast = false;
    packet->sent = false;
    packet->orderedFromGlobalId = sOrderedPackets ? gNetworkPlayerLocal->globalIndex : 0;
    packet->orderedGroupId      = sOrderedPackets ? sCurrentOrderedGroupId : 0;
    packet->orderedSeqId        = 0;
    packet->keepSendingAfterDisconnect = false;

    u8 type = packetType; // a byte of it, whichever end the platform's int has its low byte at
    packet_write(packet, &type, sizeof(u8));

    // write seq number
    if (reliable) {
        packet_write(packet, &sNextSeqNum, sizeof(u16));
        packet->seqId = sNextSeqNum;
        sNextSeqNum++;
        if (sNextSeqNum == 0) { sNextSeqNum++;  }
    } else {
        u16 nullSeqNum = 0;
        packet_write(packet, &nullSeqNum, sizeof(u16));
    }

    // write packet flags
    u8 flags = 0;
    packet_write(packet, &flags, sizeof(u8)); // fill in the byte
    packet_set_flags(packet);

    // write destination
    u8 destination = PACKET_DESTINATION_BROADCAST;
    packet_write(packet, &destination, sizeof(u8));

    // write ordered packet information
    if (sOrderedPackets) {
        packet_write(packet, &packet->orderedFromGlobalId, sizeof(u8));
        packet_write(packet, &packet->orderedGroupId,      sizeof(u16));
        packet_write(packet, &packet->orderedSeqId,        sizeof(u16));
    }

    // write location
    u8 courseNum = gCurrCourseNum, actNum = gCurrActStarNum, areaIndex = gCurrAreaIndex;
    if (packet->levelAreaMustMatch) {
        packet_write(packet, &courseNum,       sizeof(u8));
        packet_write(packet, &actNum,          sizeof(u8));
        packet_write(packet, &gCurrLevelNum,   sizeof(s16));
        packet_write(packet, &areaIndex,       sizeof(u8));
        packet->courseNum = gCurrCourseNum;
        packet->actNum    = gCurrActStarNum;
        packet->levelNum  = gCurrLevelNum;
        packet->areaIndex = gCurrAreaIndex;
    } else if (packet->levelMustMatch) {
        packet_write(packet, &courseNum,       sizeof(u8));
        packet_write(packet, &actNum,          sizeof(u8));
        packet_write(packet, &gCurrLevelNum,   sizeof(s16));
        packet->courseNum = gCurrCourseNum;
        packet->actNum    = gCurrActStarNum;
        packet->levelNum  = gCurrLevelNum;
    }
}

void packet_duplicate(struct Packet* srcPacket, struct Packet* dstPacket) {
#ifndef TARGET_N64 // (PACKET_NEW)
    memset(dstPacket->buffer, 0, PACKET_LENGTH);
#endif
    dstPacket->packetType = srcPacket->packetType;
    dstPacket->cursor = 0;
    dstPacket->dataLength = 0;
    dstPacket->error = srcPacket->error;
    dstPacket->writeError = srcPacket->writeError;
    dstPacket->reliable = srcPacket->reliable;
    dstPacket->levelAreaMustMatch = srcPacket->levelAreaMustMatch;
    dstPacket->levelMustMatch = srcPacket->levelMustMatch;
    dstPacket->requestBroadcast = srcPacket->requestBroadcast;
    dstPacket->destGlobalId = srcPacket->destGlobalId;
    dstPacket->sent = false;
    dstPacket->orderedGroupId = srcPacket->orderedGroupId;
    dstPacket->orderedSeqId = srcPacket->orderedSeqId;
    dstPacket->courseNum = srcPacket->courseNum;
    dstPacket->actNum    = srcPacket->actNum;
    dstPacket->levelNum  = srcPacket->levelNum;
    dstPacket->areaIndex = srcPacket->areaIndex;

#ifdef DEBUG
    assert(srcPacket->dataLength <= PACKET_LENGTH);
#endif
    memcpy(&dstPacket->buffer[0], &srcPacket->buffer[0], srcPacket->dataLength);

    if (dstPacket->reliable) {
        dstPacket->seqId = sNextSeqNum;
        sNextSeqNum++;
        if (sNextSeqNum == 0) { sNextSeqNum++; }
    } else {
        dstPacket->seqId = 0;
    }
    memcpy(&dstPacket->buffer[1], &dstPacket->seqId, 2);

    dstPacket->dataLength = srcPacket->dataLength;
    dstPacket->cursor = dstPacket->dataLength;
}

#ifdef TARGET_N64
// A received packet made one to send on, as packet_duplicate's copy of it is, without the copy (packet.c's packet_receive)
void packet_send_on(struct Packet* packet) {
    packet->sent = false;
    packet->cursor = packet->dataLength;
    packet->seqId = 0;
    if (packet->reliable) {
        packet->seqId = sNextSeqNum;
        sNextSeqNum++;
        if (sNextSeqNum == 0) { sNextSeqNum++; }
    }
    memcpy(&packet->buffer[1], &packet->seqId, 2);
}
#endif

void packet_set_flags(struct Packet* packet) {
    u8 flags = 0;
    flags |= SET_BIT(packet->levelAreaMustMatch,  0);
    flags |= SET_BIT(packet->requestBroadcast,    1);
    flags |= SET_BIT(packet->orderedGroupId != 0, 2);
    flags |= SET_BIT(packet->levelMustMatch,      3);
    packet->buffer[PACKET_FLAG_BUFFER_OFFSET] = flags;
}

void packet_set_destination(struct Packet* packet, u8 destGlobalId) {
    packet->buffer[PACKET_DESTINATION_BUFFER_OFFSET] = destGlobalId;
}

#ifdef TARGET_N64
#undef packet_write // the functions themselves (packet.h)
#undef packet_read
#endif
void packet_write(struct Packet* packet, void* data, u16 length) {
    if (data == NULL) { packet->error = true; return; }
#ifdef DEBUG
    assert(packet->dataLength + length <= PACKET_LENGTH);
#endif

    if (packet->cursor + length >= PACKET_LENGTH) {
        SOFT_ASSERT(packet->cursor + length < PACKET_LENGTH);
        packet->writeError = true;
    }
    memcpy(&packet->buffer[packet->cursor], data, length);
    packet->dataLength += length;
    packet->cursor     += length;
}

u8 packet_initial_read(struct Packet* packet) {
    // read packet type
    packet->packetType = packet->buffer[0];

    // read packet flags
    u8 flags = 0;
    packet_read(packet, &flags, sizeof(u8));
    packet->levelAreaMustMatch = GET_BIT(flags, 0);
    packet->requestBroadcast   = GET_BIT(flags, 1);
    bool packetIsOrdered       = GET_BIT(flags, 2);
    packet->levelMustMatch     = GET_BIT(flags, 3);

    // read destination
    packet_read(packet, &packet->destGlobalId, sizeof(u8));

    // read ordered packet information
    if (packetIsOrdered) {
        packet_read(packet, &packet->orderedFromGlobalId, sizeof(u8));
        packet_read(packet, &packet->orderedGroupId,      sizeof(u16));
        packet_read(packet, &packet->orderedSeqId,        sizeof(u16));
    }

    // read location
    if (packet->levelAreaMustMatch) {
        packet_read(packet, &packet->courseNum, sizeof(u8));
        packet_read(packet, &packet->actNum,    sizeof(u8));
        packet_read(packet, &packet->levelNum,  sizeof(s16));
        packet_read(packet, &packet->areaIndex, sizeof(u8));
    } else if (packet->levelMustMatch) {
        packet_read(packet, &packet->courseNum, sizeof(u8));
        packet_read(packet, &packet->actNum,    sizeof(u8));
        packet_read(packet, &packet->levelNum,  sizeof(s16));
    }

    // don't drop packet
    return TRUE;
}

void packet_read(struct Packet* packet, void* data, u16 length) {
    u16 cursor = packet->cursor;
    if (data == NULL) { packet->error = true; return; }
    if (cursor + length >= PACKET_LENGTH) { packet->error = true; return; }

    memcpy(data, &packet->buffer[cursor], length);
    packet->cursor = cursor + length;
}

u32 packet_hash(struct Packet* packet) {
#ifdef TARGET_N64
    // The same hash, in which byte i goes to bits 8 * (i % 4), but for the first and last few bytes from the words of memory
    // they're in, all of them XORed: then each of their four bytes goes where the bytes it's of do.
    const u8 *b = packet->buffer;
    u32 n = packet->dataLength, i = 0, hash = 0, words = 0;
    for (; i < n && ((uintptr_t) &b[i] & 3) != 0; i++) { hash ^= (u32) b[i] << (8 * (i % 4)); }
    u32 at = i;
    for (; i + 16 <= n; i += 16) {
        const u32 *w = (const u32 *) &b[i];
        words ^= w[0] ^ w[1] ^ w[2] ^ w[3];
    }
    for (; i + 4 <= n; i += 4) { words ^= *(const u32 *) &b[i]; }
    for (u32 k = 0; k < 4; k++) { hash ^= ((words >> (24 - 8 * k)) & 0xFF) << (8 * ((at + k) % 4)); }
    for (; i < n; i++) { hash ^= (u32) b[i] << (8 * (i % 4)); }
    return hash;
#else
    u32 hash = 0;
    u16 byte = 0;
    for (u16 i = 0; i < packet->dataLength; i++) {
        hash ^= ((u32)packet->buffer[i]) << (8 * byte);
        byte = (byte + 1) % sizeof(u32);
    }
    return hash;
#endif
}

bool packet_check_hash(struct Packet* packet) {
    u32 localHash = packet_hash(packet);
    u32 packetHash = 0;
    memcpy(&packetHash, &packet->buffer[packet->dataLength], sizeof(u32));
    return localHash == packetHash;
}

void packet_ordered_begin(void) {
    if (sOrderedPackets) { return; }
    sOrderedPackets = true;

    sCurrentOrderedGroupId++;
    if (sCurrentOrderedGroupId == 0) { sCurrentOrderedGroupId++; }
    sCurrentOrderedSeqId = 1;
}

void packet_ordered_end(void) {
    sOrderedPackets = false;
    sCurrentOrderedSeqId = 0;
}

void packet_set_ordered_data(struct Packet* packet) {
    if (packet->orderedGroupId == 0) { return; }
    if (packet->orderedSeqId != 0) { return; }
    packet->orderedSeqId = sCurrentOrderedSeqId++;
    // copied: the buffer's bytes needn't be aligned for a u16, which the console's CPU needs
    memcpy(&packet->buffer[PACKET_ORDERED_SEQ_ID_OFFSET], &packet->orderedSeqId, sizeof(u16));
}