// CoD4x xproto reliable transport for KisakCOD-mp. See net_reliable_mp.h.

#include "net_reliable_mp.h"

#include <algorithm>
#include <cstring>
#include <new>

namespace net_reliable {
namespace {

inline std::uint16_t ReadU16(const std::uint8_t* p) noexcept {
    return static_cast<std::uint16_t>(static_cast<std::uint16_t>(p[0]) |
                                      (static_cast<std::uint16_t>(p[1]) << 8));
}

inline std::uint32_t ReadU32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

inline void WriteU16(std::uint8_t* p, std::uint16_t value) noexcept {
    p[0] = static_cast<std::uint8_t>(value & 0xffu);
    p[1] = static_cast<std::uint8_t>((value >> 8) & 0xffu);
}

inline void WriteU32(std::uint8_t* p, std::uint32_t value) noexcept {
    p[0] = static_cast<std::uint8_t>(value & 0xffu);
    p[1] = static_cast<std::uint8_t>((value >> 8) & 0xffu);
    p[2] = static_cast<std::uint8_t>((value >> 16) & 0xffu);
    p[3] = static_cast<std::uint8_t>((value >> 24) & 0xffu);
}

} // namespace

const char* StatusName(Status status) noexcept {
    switch (status) {
    case Status::Ok: return "Ok";
    case Status::NotInitialized: return "NotInitialized";
    case Status::InvalidConfig: return "InvalidConfig";
    case Status::WrongMagic: return "WrongMagic";
    case Status::WrongQport: return "WrongQport";
    case Status::TooShort: return "TooShort";
    case Status::TooLarge: return "TooLarge";
    case Status::ReservedFlags: return "ReservedFlags";
    case Status::BadSackCount: return "BadSackCount";
    case Status::BadAck: return "BadAck";
    case Status::BadSackRange: return "BadSackRange";
    case Status::BadSequence: return "BadSequence";
    case Status::BadLength: return "BadLength";
    case Status::TxFull: return "TxFull";
    case Status::MessageTooLarge: return "MessageTooLarge";
    case Status::RxOverflow: return "RxOverflow";
    case Status::SendFailed: return "SendFailed";
    }
    return "Unknown";
}

Status Channel::Init(const Config& config) noexcept {
    if (config.qport > 0xffffu) {
        return Status::InvalidConfig;
    }
    if (config.txWindow == 0 || config.txWindow > kSlotCount) {
        return Status::InvalidConfig;
    }
    if (config.rxWindow == 0 || config.rxWindow > kSlotCount) {
        return Status::InvalidConfig;
    }
    if (config.maxDatagramSize < kBaseHeaderSize || config.maxDatagramSize > kMaxDatagramSize) {
        return Status::InvalidConfig;
    }
    if (config.maxFragmentSize == 0 || config.maxFragmentSize > kMaxFragmentSize) {
        return Status::InvalidConfig;
    }
    // Reserve room for the largest possible SACK list so BuildPacket never
    // has to silently drop a receipt report.
    const std::size_t worstCase = kBaseHeaderSize + (kMaxSackPairs * 4u) +
                                  static_cast<std::size_t>(config.maxFragmentSize);
    if (worstCase > config.maxDatagramSize) {
        return Status::InvalidConfig;
    }
    if (config.retransmitMs == 0 || config.ackIntervalMs == 0) {
        return Status::InvalidConfig;
    }

    cfg_ = config;
    txNext_ = 0;
    txAck_ = 0;
    rxNext_ = 0;
    tx_.fill(TxSlot{});
    rx_.fill(RxSlot{});
    rxStream_.clear();
    ackPending_ = true;
    nextAckMs_ = 0;
    stats_ = Stats{};
    initialized_ = true;
    return Status::Ok;
}

void Channel::Reset() noexcept {
    cfg_ = Config{};
    initialized_ = false;
    txNext_ = 0;
    txAck_ = 0;
    rxNext_ = 0;
    tx_.fill(TxSlot{});
    rx_.fill(RxSlot{});
    rxStream_.clear();
    ackPending_ = true;
    nextAckMs_ = 0;
    stats_ = Stats{};
}

Status Channel::QueueMessage(const std::uint8_t* data, std::size_t length) noexcept {
    if (!initialized_) {
        return Status::NotInitialized;
    }
    if (data == nullptr || length == 0) {
        return Status::BadLength;
    }
    const std::size_t fragmentSize = cfg_.maxFragmentSize;
    const std::size_t fragmentCount = (length + fragmentSize - 1u) / fragmentSize;
    if (fragmentCount > kSlotCount) {
        return Status::MessageTooLarge;
    }
    const std::size_t inFlight = static_cast<std::size_t>(txNext_ - txAck_);
    if (inFlight + fragmentCount > kSlotCount) {
        return Status::TxFull;
    }

    for (std::size_t i = 0; i < fragmentCount; ++i) {
        const std::size_t offset = i * fragmentSize;
        const std::size_t remaining = length - offset;
        const std::size_t chunk = std::min(remaining, fragmentSize);
        TxSlot& slot = tx_[txNext_ % kSlotCount];
        slot = TxSlot{};
        slot.used = true;
        slot.length = static_cast<std::uint16_t>(chunk);
        if (chunk != 0) {
            std::memcpy(slot.data.data(), data + offset, chunk);
        }
        ++txNext_;
    }
    return Status::Ok;
}

std::size_t Channel::CollectSack(std::uint16_t* starts, std::uint16_t* lengths,
                                 std::size_t pairLimit) const noexcept {
    if (!cfg_.emitSack || starts == nullptr || lengths == nullptr || pairLimit == 0) {
        return 0;
    }

    std::size_t pairs = 0;
    std::uint16_t runStart = 0;
    std::uint16_t runLength = 0;
    bool inRun = false;

    // Offset 0 is the contiguous next sequence (already carried by `ack`).
    for (std::uint32_t offset = 1; offset < cfg_.rxWindow; ++offset) {
        const std::uint32_t sequence = rxNext_ + offset;
        const RxSlot& slot = rx_[sequence % kSlotCount];
        const bool have = slot.present && slot.received && slot.sequence == sequence;
        if (have) {
            if (!inRun) {
                if (pairs >= pairLimit) {
                    break;
                }
                inRun = true;
                runStart = static_cast<std::uint16_t>(offset);
                runLength = 0;
            }
            ++runLength;
            continue;
        }
        if (inRun) {
            starts[pairs] = runStart;
            lengths[pairs] = runLength;
            ++pairs;
            inRun = false;
            if (pairs >= pairLimit) {
                break;
            }
        }
    }
    if (inRun && pairs < pairLimit) {
        starts[pairs] = runStart;
        lengths[pairs] = runLength;
        ++pairs;
    }
    return pairs;
}

std::size_t Channel::BuildPacket(std::uint32_t sequence, const std::uint8_t* data,
                                 std::size_t dataLength, std::uint8_t flags, std::uint8_t* out,
                                 std::size_t outCapacity) const noexcept {
    if (out == nullptr || dataLength > cfg_.maxFragmentSize) {
        return 0;
    }
    if (dataLength != 0 && data == nullptr) {
        return 0;
    }

    std::uint16_t sackStarts[kMaxSackPairs] = {};
    std::uint16_t sackLengths[kMaxSackPairs] = {};
    const std::size_t sackPairs = CollectSack(sackStarts, sackLengths, kMaxSackPairs);

    const std::size_t headerLength = kBaseHeaderSize + (sackPairs * 4u);
    const std::size_t totalLength = headerLength + dataLength;
    if (totalLength > cfg_.maxDatagramSize || totalLength > outCapacity) {
        return 0;
    }

    WriteU32(out + 0, kMagic);
    WriteU16(out + 4, static_cast<std::uint16_t>(cfg_.qport));
    WriteU32(out + 6, sequence);
    WriteU32(out + 10, rxNext_);
    out[14] = flags;
    out[15] = static_cast<std::uint8_t>(sackPairs);
    std::size_t cursor = 16;
    for (std::size_t i = 0; i < sackPairs; ++i) {
        WriteU16(out + cursor, sackStarts[i]);
        cursor += 2;
        WriteU16(out + cursor, sackLengths[i]);
        cursor += 2;
    }
    WriteU16(out + cursor, static_cast<std::uint16_t>(cfg_.txWindow));
    cursor += 2;
    WriteU16(out + cursor, static_cast<std::uint16_t>(dataLength));
    cursor += 2;

    if (dataLength != 0) {
        std::memcpy(out + cursor, data, dataLength);
    }
    return totalLength;
}

Status Channel::Pump(std::uint64_t nowMs, std::uint32_t maxPackets, SendSink sink,
                     Stats* stats) noexcept {
    if (!initialized_) {
        return Status::NotInitialized;
    }
    if (sink.send == nullptr) {
        return Status::SendFailed;
    }

    std::uint8_t packet[kMaxDatagramSize] = {};
    std::uint32_t sent = 0;
    bool sentData = false;

    for (std::uint32_t offset = 0; offset < cfg_.txWindow && sent < maxPackets; ++offset) {
        const std::uint32_t sequence = txAck_ + offset;
        if (sequence >= txNext_) {
            break;
        }
        TxSlot& slot = tx_[sequence % kSlotCount];
        if (!slot.used || slot.acked) {
            continue;
        }
        const bool firstTransmission = !slot.sent;
        const bool due = firstTransmission || (nowMs >= slot.lastSentMs &&
                                               nowMs - slot.lastSentMs >= cfg_.retransmitMs);
        if (!due) {
            continue;
        }
        const std::size_t packetLength =
            BuildPacket(sequence, slot.data.data(), slot.length, 0, packet, sizeof(packet));
        if (packetLength == 0) {
            return Status::SendFailed;
        }
        if (!sink.send(sink.user, packet, packetLength)) {
            return Status::SendFailed;
        }
        if (firstTransmission) {
            slot.sent = true;
            ++stats_.fragmentsSent;
        } else {
            ++stats_.fragmentsRetransmitted;
        }
        slot.lastSentMs = nowMs;
        ++stats_.packetsSent;
        stats_.bytesSent += packetLength;
        ++sent;
        sentData = true;

        // Any reliable packet carries the current acknowledgement; count it as
        // an ACK so the periodic ACK-only path does not duplicate it.
        ackPending_ = false;
        nextAckMs_ = nowMs + cfg_.ackIntervalMs;
    }

    if (!sentData && sent < maxPackets && ackPending_ && nowMs >= nextAckMs_) {
        const std::size_t packetLength =
            BuildPacket(kAckOnlySequence, nullptr, 0, 0, packet, sizeof(packet));
        if (packetLength == 0) {
            return Status::SendFailed;
        }
        if (!sink.send(sink.user, packet, packetLength)) {
            return Status::SendFailed;
        }
        ++stats_.packetsSent;
        ++stats_.ackOnlySent;
        stats_.bytesSent += packetLength;
        ackPending_ = false;
        nextAckMs_ = nowMs + cfg_.ackIntervalMs;
        ++sent;
    }

    if (stats != nullptr) {
        *stats = stats_;
    }
    return Status::Ok;
}

Status Channel::Receive(const std::uint8_t* packet, std::size_t length, std::uint64_t nowMs,
                        ReceiveInfo* info) noexcept {
    if (!initialized_) {
        return Status::NotInitialized;
    }
    if (info != nullptr) {
        *info = ReceiveInfo{};
    }
    if (packet == nullptr || length < kBaseHeaderSize) {
        return Status::TooShort;
    }
    if (length > cfg_.maxDatagramSize) {
        return Status::TooLarge;
    }

    // ---- Read and validate every field before mutating any state. ----
    if (ReadU32(packet + 0) != kMagic) {
        return Status::WrongMagic;
    }
    if (ReadU16(packet + 4) != static_cast<std::uint16_t>(cfg_.qport)) {
        return Status::WrongQport;
    }
    const std::uint32_t sequence = ReadU32(packet + 6);
    const std::uint32_t acknowledge = ReadU32(packet + 10);
    const std::uint32_t flags = packet[14];
    if ((flags & ~1u) != 0) {
        return Status::ReservedFlags;
    }
    const std::uint32_t sackCount = packet[15];
    if (sackCount > kMaxSackPairs) {
        return Status::BadSackCount;
    }
    const std::size_t tailOffset = 16u + (static_cast<std::size_t>(sackCount) * 4u) + 4u;
    if (tailOffset > length) {
        return Status::TooShort;
    }

    struct SackPair {
        std::uint16_t start;
        std::uint16_t length;
    };
    SackPair pairs[kMaxSackPairs] = {};
    std::size_t cursor = 16;
    for (std::uint32_t i = 0; i < sackCount; ++i) {
        pairs[i].start = ReadU16(packet + cursor);
        pairs[i].length = ReadU16(packet + cursor + 2);
        cursor += 4;
    }
    // `window` is the sender's send window; retained for protocol completeness.
    const std::uint16_t advertisedWindow = ReadU16(packet + cursor);
    (void)advertisedWindow;
    const std::uint16_t dataLength = ReadU16(packet + cursor + 2);
    cursor += 4;

    if (dataLength != length - cursor) {
        return Status::BadLength;
    }
    if (dataLength > cfg_.maxFragmentSize) {
        return Status::TooLarge;
    }

    if (sequence == kAckOnlySequence) {
        if (dataLength != 0) {
            return Status::BadLength;
        }
    } else if (sequence >= rxNext_ && (sequence - rxNext_) >= cfg_.rxWindow) {
        return Status::BadSequence;
    }

    if (acknowledge > txNext_) {
        return Status::BadAck;
    }

    std::uint32_t sackBegin[kMaxSackPairs] = {};
    std::uint32_t sackEnd[kMaxSackPairs] = {};
    for (std::uint32_t i = 0; i < sackCount; ++i) {
        const std::uint32_t start = pairs[i].start;
        const std::uint32_t pairLength = pairs[i].length;
        if (start == 0 || pairLength == 0 || start > kSlotCount || pairLength > kSlotCount ||
            start + pairLength > kSlotCount) {
            return Status::BadSackRange;
        }
        if (acknowledge >= txNext_) {
            // A SACK beyond the peer's contiguous acknowledge cannot describe
            // anything this channel has sent.
            return Status::BadSackRange;
        }
        const std::uint32_t begin = acknowledge + start;
        if (begin < acknowledge || begin > txNext_) {
            return Status::BadSackRange;
        }
        if (begin == txNext_) {
            return Status::BadSackRange;
        }
        const std::uint32_t end = begin + pairLength;
        if (end < begin || end > txNext_) {
            return Status::BadSackRange;
        }
        sackBegin[i] = begin;
        sackEnd[i] = end;
    }

    // ---- Apply contiguous acknowledge. ----
    if (acknowledge > txAck_) {
        const std::uint32_t previousAck = txAck_;
        for (std::uint32_t seq = txAck_; seq < acknowledge; ++seq) {
            tx_[seq % kSlotCount] = TxSlot{};
        }
        stats_.fragmentsAcked += acknowledge - previousAck;
        txAck_ = acknowledge;
        if (info != nullptr) {
            info->ackAdvanced = true;
            info->ackAdvancedBy = acknowledge - previousAck;
        }
    }

    // ---- Apply selective acknowledgements (ranges relative to `acknowledge`). ----
    for (std::uint32_t i = 0; i < sackCount; ++i) {
        std::uint32_t begin = sackBegin[i];
        const std::uint32_t end = sackEnd[i];
        if (begin < txAck_) {
            begin = txAck_;
        }
        if (end <= txAck_ || begin >= end) {
            continue;
        }
        for (std::uint32_t seq = begin; seq < end; ++seq) {
            TxSlot& slot = tx_[seq % kSlotCount];
            if (slot.used && seq < txNext_) {
                slot.acked = true;
            }
        }
    }

    ++stats_.packetsReceived;

    // ---- Apply data. ----
    bool dataAdvanced = false;
    if (sequence != kAckOnlySequence) {
        ackPending_ = true;
        if ((flags & 1u) != 0) {
            nextAckMs_ = nowMs;
            if (info != nullptr) {
                info->forceAckRequested = true;
            }
        }

        if (sequence >= rxNext_) {
            RxSlot& slot = rx_[sequence % kSlotCount];
            const bool duplicate = slot.present && slot.received && slot.sequence == sequence;
            if (duplicate) {
                ++stats_.duplicateFragments;
            } else {
                slot = RxSlot{};
                slot.present = true;
                slot.received = true;
                slot.sequence = sequence;
                slot.length = dataLength;
                if (dataLength != 0) {
                    std::memcpy(slot.data.data(), packet + cursor, dataLength);
                }
                ++stats_.fragmentsReceived;

                while (true) {
                    RxSlot& next = rx_[rxNext_ % kSlotCount];
                    if (!(next.present && next.received && next.sequence == rxNext_)) {
                        break;
                    }
                    if (next.length != 0 &&
                        (rxStream_.capacity() - rxStream_.size()) < static_cast<std::size_t>(next.length)) {
                        if (rxStream_.size() + static_cast<std::size_t>(next.length) > kMaxRxStreamSize) {
                            return Status::RxOverflow;
                        }
                        try {
                            rxStream_.reserve(std::min(kMaxRxStreamSize, rxStream_.capacity() * 2u + next.length));
                        } catch (const std::bad_alloc&) {
                            return Status::RxOverflow;
                        }
                    }
                    if (next.length != 0) {
                        rxStream_.insert(rxStream_.end(), next.data.begin(),
                                         next.data.begin() + static_cast<std::ptrdiff_t>(next.length));
                    }
                    next.present = false;
                    next.received = false;
                    next.sequence = 0;
                    next.length = 0;
                    ++rxNext_;
                    dataAdvanced = true;
                    if (info != nullptr) {
                        ++info->fragmentsMadeContiguous;
                    }
                }
            }
        } else {
            // Already delivered; re-ACK it but never re-append it.
            ++stats_.duplicateFragments;
        }
    } else if ((flags & 1u) != 0) {
        nextAckMs_ = nowMs;
        if (info != nullptr) {
            info->forceAckRequested = true;
        }
    }
    (void)dataAdvanced;

    if (info != nullptr) {
        info->dataAdvanced = dataAdvanced;
    }
    return Status::Ok;
}

std::size_t Channel::Drain(std::uint8_t* out, std::size_t capacity) noexcept {
    if (out == nullptr || capacity == 0 || rxStream_.empty()) {
        return 0;
    }
    const std::size_t count = std::min(capacity, rxStream_.size());
    std::memcpy(out, rxStream_.data(), count);
    rxStream_.erase(rxStream_.begin(), rxStream_.begin() + static_cast<std::ptrdiff_t>(count));
    return count;
}

} // namespace net_reliable
