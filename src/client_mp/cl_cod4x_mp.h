// CoD4x client protocol helpers for KisakCOD-mp.
//
// This header covers only the unauthenticated sv_noauth 1 path:
//   * challengeResponse xproto detection,
//   * protocol-21 connect userinfo construction,
//   * reliable command framing (i32 length, i32 command, body) and dispatch hints.
//
// It performs no engine calls and owns no global game state. The connection
// struct owns one ReliableInbox, and the target's existing OOB code keeps
// owning address/challenge validation. Nothing here touches netchan, sockets,
// the legacy protocol-6 path, or any binary code patch.

#ifndef KISAK_CL_COD4X_MP_H
#define KISAK_CL_COD4X_MP_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace xproto {

inline constexpr std::uint32_t kJoinProtocol = 21u;
inline constexpr const char* kDefaultXver = "21.3";
inline constexpr std::size_t kMaxXverLength = 7;          // server stores xversion[8]
inline constexpr std::size_t kMaxUserInfoLength = 1024;   // target's connect buffer
inline constexpr std::uint32_t kCmdGamestate = 1u;
inline constexpr std::uint32_t kCmdSteamAuth = 8u;
inline constexpr std::uint32_t kCmdStats = 9u;
inline constexpr std::size_t kCommandHeaderSize = 8;      // length field + command id
inline constexpr std::size_t kMaxCommandBodySize = 64u * 1024u;
inline constexpr std::size_t kMaxInboxStreamSize = 256u * 1024u;
inline constexpr std::size_t kMaxInboxReadyMessages = 256;

struct XProtoChallenge {
    bool isXProto = false;
    std::uint32_t level = 0; // 0 means the server sent a bare `xproto` token
};

// Parses a challengeResponse line. `line` must start with the ASCII command
// (four 0xff bytes already removed by the caller) and need not be NUL-terminated;
// `length` bounds every read. Additional trailing tokens and omitted optional
// tokens are tolerated. The command must be exactly "challengeResponse".
bool ParseXProtoChallenge(const char* line, std::size_t length, XProtoChallenge* out);

// Validates an xver string: 1..7 ASCII letters, digits, '.', '_' or '-'.
bool SanitizeXver(const char* configured, std::string* out);

// Resolves the xver cvar value. Empty, null, oversized or otherwise invalid
// values fall back to kDefaultXver. `usedFallback` may be null.
bool ResolveXver(const char* configured, std::string* out, bool* usedFallback = nullptr);

// Sets one key in a backslash-separated userinfo string. Existing keys are
// updated in place, new keys are appended, and duplicates are collapsed.
// Returns false for malformed base strings, invalid keys or overflow.
bool SetUserInfoKey(std::string& userinfo, const char* key, const char* value);

// Copies `base` and forces protocol=21, challenge, xver and qport. Existing
// keys such as name/rate/snaps/cl_wwwDownload are preserved. This must only be
// called for connections whose mode was set by ParseXProtoChallenge().
bool BuildXProtoConnectUserInfo(const std::string& base, std::int32_t challenge, std::uint32_t qport,
                                const char* configuredXver, std::string* out);

enum class JoinAction : std::uint8_t {
    PassToProtocol21 = 0, // command 1: feed the body to the protocol-21 gamestate reader
    ReplyStatsNone,       // command 9: send BuildStatsNoneReply()
    FailAuthUnsupported,  // command 8: close immediately; never send a ticket
    Unknown               // ignore or surface for diagnostics
};

JoinAction ClassifyReliableCommand(std::uint32_t command) noexcept;

// Builds the bytes that are handed to net_reliable::Channel::QueueMessage().
// Frame: u32 (4 + bodyLength), u32 command, body. An empty result signals
// invalid input or allocation failure.
std::vector<std::uint8_t> BuildReliableCommand(std::uint32_t command, const std::uint8_t* body,
                                                std::size_t bodyLength);

// Convenience wrapper for the sv_noauth 1 stats gate: len=5, cmd=9, type=0.
std::vector<std::uint8_t> BuildStatsNoneReply();

// Reassembles the reliable byte stream into framed commands. One inbox belongs
// to one connection. On a framing violation it becomes failed() and emits
// nothing further, so the caller can close the connection.
class ReliableInbox {
public:
    void Reset() noexcept;
    bool Append(const std::uint8_t* data, std::size_t length);
    bool Next(std::uint32_t* command, std::vector<std::uint8_t>* body);
    bool failed() const noexcept { return failed_; }
    bool HasBufferedPartial() const noexcept { return !stream_.empty(); }
    void Fail() noexcept;

private:
    std::vector<std::uint8_t> stream_;
    std::vector<std::pair<std::uint32_t, std::vector<std::uint8_t>>> ready_;
    bool failed_ = false;
};

} // namespace xproto

#endif // KISAK_CL_COD4X_MP_H
