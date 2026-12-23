// CoD4x xproto reliable transport for KisakCOD-mp.
//
// Standalone, dependency-free core. This file is written for the MP-split
// KisakCOD tree (src/qcommon/net_reliable_mp.h), but it deliberately pulls in
// no engine headers so that it can be unit-tested off-target on 32- and 64-bit
// hosts while the integration is being reviewed.
//
// Wire format (little-endian), from CoD4x_Client_pub src/net_reliabletransport.c:
//   u32 magic (0xfffffff0) | u16 qport | i32 sequence | i32 acknowledge |
//   u8 flags | u8 sackCount | sackCount * (u16 start, u16 length) |
//   u16 window | u16 length | length bytes of fragment data.
// A sequence of -1 (0xffffffff) marks an ACK-only packet.
//
// SACK pairs are offsets relative to the carried acknowledge value, matching
// the producer in ReliableMessageWriteSelectiveAcklist(). No binary hooks,
// fixed addresses, or x86 assumptions live anywhere in this module.

#ifndef KISAK_NET_RELIABLE_MP_H
#define KISAK_NET_RELIABLE_MP_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace net_reliable {

inline constexpr std::uint32_t kMagic = 0xfffffff0u;
inline constexpr std::uint32_t kAckOnlySequence = 0xffffffffu;
inline constexpr std::size_t kMaxDatagramSize = 1400;
inline constexpr std::size_t kMaxFragmentSize = 1200; // 1400-byte datagram cap - 200
inline constexpr std::size_t kSlotCount = 32;
inline constexpr std::size_t kMaxSackPairs = 3;
inline constexpr std::size_t kBaseHeaderSize = 20;
inline constexpr std::size_t kMaxRxStreamSize = 256u * 1024u;

enum class Status : std::uint8_t {
    Ok = 0,
    NotInitialized,
    InvalidConfig,
    WrongMagic,
    WrongQport,
    TooShort,
    TooLarge,
    ReservedFlags,
    BadSackCount,
    BadAck,
    BadSackRange,
    BadSequence,
    BadLength,
    TxFull,
    MessageTooLarge,
    RxOverflow,
    SendFailed
};

const char* StatusName(Status status) noexcept;

struct Config {
    std::uint32_t qport = 0;                 // 16-bit on the wire; both directions share it
    std::uint8_t txWindow = 4;               // fragments in flight (reference default)
    std::uint8_t rxWindow = 20;              // out-of-order fragments accepted (reference default)
    std::uint16_t maxDatagramSize = static_cast<std::uint16_t>(kMaxDatagramSize);
    std::uint16_t maxFragmentSize = static_cast<std::uint16_t>(kMaxFragmentSize);
    std::uint16_t ackIntervalMs = 350;       // unsolicited ACK cadence while data is pending
    std::uint16_t retransmitMs = 250;        // per-fragment retransmission timer
    bool emitSack = true;                    // advertise out-of-order receipts
};

struct Stats {
    std::uint32_t packetsSent = 0;
    std::uint32_t ackOnlySent = 0;
    std::uint32_t fragmentsSent = 0;         // first transmissions
    std::uint32_t fragmentsRetransmitted = 0;
    std::uint32_t packetsReceived = 0;
    std::uint32_t fragmentsReceived = 0;     // new, in-window fragments stored
    std::uint32_t duplicateFragments = 0;
    std::uint32_t fragmentsAcked = 0;        // retired by a contiguous acknowledge
    std::uint64_t bytesSent = 0;
};

struct SendSink {
    using Fn = bool (*)(void* user, const std::uint8_t* packet, std::size_t length);
    Fn send = nullptr;
    void* user = nullptr;
};

struct ReceiveInfo {
    bool ackAdvanced = false;
    std::uint32_t ackAdvancedBy = 0;
    bool dataAdvanced = false;
    std::uint32_t fragmentsMadeContiguous = 0;
    bool forceAckRequested = false;
};

// Windowed reliable transport. One instance per connection direction pair.
// The engine owns the object (inside clientConnection_t for the client) and
// must call Reset() on disconnect/reconnect. There is no global state.
class Channel {
public:
    Channel() noexcept = default;
    Channel(const Channel&) = delete;
    Channel& operator=(const Channel&) = delete;

    // Validates the configuration and wipes all queued/reassembly state.
    Status Init(const Config& config) noexcept;

    // Wipes all state and leaves the channel uninitialized.
    void Reset() noexcept;

    bool IsInitialized() const noexcept { return initialized_; }
    const Config& GetConfig() const noexcept { return cfg_; }

    // Appends one opaque reliable payload (normally one framed command) to the
    // send queue, splitting it into at most kMaxFragmentSize fragments. The
    // call fails when the 32-slot send buffer cannot hold every fragment.
    Status QueueMessage(const std::uint8_t* data, std::size_t length) noexcept;

    // Parses and applies one incoming reliable datagram. The packet is fully
    // validated before ACK state, SACK state or reassembly state is touched.
    // Contiguous payload bytes are exposed through Drain().
    Status Receive(const std::uint8_t* packet, std::size_t length, std::uint64_t nowMs,
                   ReceiveInfo* info = nullptr) noexcept;

    // Emits initial transmissions, timer-based retransmissions and ACK-only
    // packets. It sends at most maxPackets datagrams through sink. When there
    // is nothing due, it is a successful no-op.
    Status Pump(std::uint64_t nowMs, std::uint32_t maxPackets, SendSink sink,
                Stats* stats = nullptr) noexcept;

    // Copies contiguous, in-order payload bytes out of the reassembly stream.
    std::size_t Drain(std::uint8_t* out, std::size_t capacity) noexcept;

    bool HasPendingTx() const noexcept { return txAck_ != txNext_; }
    std::uint32_t UnackedFragmentCount() const noexcept { return txNext_ - txAck_; }
    std::uint32_t QueuedFragmentCount() const noexcept { return txNext_ - txAck_; }
    std::uint32_t NextExpectedRxSequence() const noexcept { return rxNext_; }
    const Stats& GetStats() const noexcept { return stats_; }

private:
    struct TxSlot {
        bool used = false;
        bool sent = false;
        bool acked = false; // SACKed, but not necessarily contiguous yet
        std::uint16_t length = 0;
        std::uint64_t lastSentMs = 0;
        std::array<std::uint8_t, kMaxFragmentSize> data{};
    };

    struct RxSlot {
        bool present = false;
        bool received = false;
        std::uint32_t sequence = 0;
        std::uint16_t length = 0;
        std::array<std::uint8_t, kMaxFragmentSize> data{};
    };

    std::size_t CollectSack(std::uint16_t* starts, std::uint16_t* lengths,
                            std::size_t pairLimit) const noexcept;
    std::size_t BuildPacket(std::uint32_t sequence, const std::uint8_t* data, std::size_t dataLength,
                            std::uint8_t flags, std::uint8_t* out, std::size_t outCapacity) const noexcept;

    Config cfg_{};
    bool initialized_ = false;

    std::uint32_t txNext_ = 0;
    std::uint32_t txAck_ = 0;
    std::uint32_t rxNext_ = 0;
    std::array<TxSlot, kSlotCount> tx_{};
    std::array<RxSlot, kSlotCount> rx_{};
    std::vector<std::uint8_t> rxStream_;

    bool ackPending_ = true;
    std::uint64_t nextAckMs_ = 0;
    Stats stats_{};
};

} // namespace net_reliable

#endif // KISAK_NET_RELIABLE_MP_H
