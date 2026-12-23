// CoD4x client protocol helpers for KisakCOD-mp. See cl_cod4x_mp.h.

#include "cl_cod4x_mp.h"

#include <cstring>
#include <limits>
#include <new>

namespace xproto {
namespace {

inline bool IsAsciiSpace(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\v' || c == '\f';
}

inline char LowerAscii(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool EqualsIgnoreCase(const std::string& a, const char* b) noexcept {
    if (b == nullptr) {
        return false;
    }
    std::size_t i = 0;
    for (; i < a.size() && b[i] != '\0'; ++i) {
        if (LowerAscii(a[i]) != LowerAscii(b[i])) {
            return false;
        }
    }
    return i == a.size() && b[i] == '\0';
}

bool TokenEquals(const char* token, std::size_t length, const char* literal) noexcept {
    std::size_t i = 0;
    for (; i < length && literal[i] != '\0'; ++i) {
        if (token[i] != literal[i]) {
            return false;
        }
    }
    return i == length && literal[i] == '\0';
}

bool ParseUnsignedDecimal(const char* token, std::size_t length, std::uint32_t* out) noexcept {
    if (token == nullptr || length == 0 || out == nullptr) {
        return false;
    }
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < length; ++i) {
        const char c = token[i];
        if (c < '0' || c > '9') {
            return false;
        }
        value = (value * 10u) + static_cast<std::uint64_t>(c - '0');
        if (value > std::numeric_limits<std::uint32_t>::max()) {
            return false;
        }
    }
    *out = static_cast<std::uint32_t>(value);
    return true;
}

bool IsValidKeyChar(char c) noexcept {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_' || c == '-';
}

bool ValidateKey(const char* key) noexcept {
    if (key == nullptr || key[0] == '\0') {
        return false;
    }
    for (std::size_t i = 0; key[i] != '\0'; ++i) {
        if (!IsValidKeyChar(key[i])) {
            return false;
        }
    }
    return true;
}

bool ValidateValue(const char* value) noexcept {
    if (value == nullptr) {
        return false;
    }
    for (std::size_t i = 0; value[i] != '\0'; ++i) {
        const unsigned char c = static_cast<unsigned char>(value[i]);
        if (c < 0x20u || c > 0x7eu || value[i] == '\\') {
            return false;
        }
    }
    return true;
}

struct KeyValue {
    std::string key;
    std::string value;
};

bool ParseUserInfo(const std::string& info, std::vector<KeyValue>* out) {
    out->clear();
    if (info.empty()) {
        return true;
    }
    if (info.size() > kMaxUserInfoLength || info[0] != '\\') {
        return false;
    }
    std::size_t pos = 1;
    while (pos < info.size()) {
        const std::size_t keyEnd = info.find('\\', pos);
        if (keyEnd == std::string::npos || keyEnd == pos) {
            return false;
        }
        std::string key = info.substr(pos, keyEnd - pos);
        pos = keyEnd + 1;
        const std::size_t valueEnd = info.find('\\', pos);
        if (valueEnd == std::string::npos) {
            out->push_back(KeyValue{std::move(key), info.substr(pos)});
            pos = info.size();
        } else {
            out->push_back(KeyValue{std::move(key), info.substr(pos, valueEnd - pos)});
            pos = valueEnd + 1;
        }
    }
    return true;
}

inline void WriteU32(std::uint8_t* p, std::uint32_t value) noexcept {
    p[0] = static_cast<std::uint8_t>(value & 0xffu);
    p[1] = static_cast<std::uint8_t>((value >> 8) & 0xffu);
    p[2] = static_cast<std::uint8_t>((value >> 16) & 0xffu);
    p[3] = static_cast<std::uint8_t>((value >> 24) & 0xffu);
}

inline std::uint32_t ReadU32(const std::uint8_t* p) noexcept {
    return static_cast<std::uint32_t>(p[0]) |
           (static_cast<std::uint32_t>(p[1]) << 8) |
           (static_cast<std::uint32_t>(p[2]) << 16) |
           (static_cast<std::uint32_t>(p[3]) << 24);
}

inline std::ptrdiff_t ToOffset(std::size_t value) noexcept {
    return static_cast<std::ptrdiff_t>(value);
}

} // namespace

bool ParseXProtoChallenge(const char* line, std::size_t length, XProtoChallenge* out) {
    if (out == nullptr) {
        return false;
    }
    *out = XProtoChallenge{};
    if (line == nullptr || length == 0) {
        return false;
    }

    bool commandOk = false;
    bool found = false;
    bool expectLevel = false;
    std::uint32_t level = 0;
    std::size_t pos = 0;
    std::size_t tokenIndex = 0;

    while (pos < length) {
        while (pos < length && (line[pos] == '\0' || IsAsciiSpace(line[pos]))) {
            if (line[pos] == '\0') {
                break;
            }
            ++pos;
        }
        if (pos >= length || line[pos] == '\0') {
            break;
        }
        const std::size_t start = pos;
        while (pos < length && line[pos] != '\0' && !IsAsciiSpace(line[pos])) {
            ++pos;
        }
        const std::size_t tokenLength = pos - start;

        if (tokenIndex == 0) {
            if (!TokenEquals(line + start, tokenLength, "challengeResponse")) {
                return false;
            }
            commandOk = true;
        } else {
            if (expectLevel) {
                expectLevel = false;
                std::uint32_t parsed = 0;
                if (ParseUnsignedDecimal(line + start, tokenLength, &parsed)) {
                    level = parsed;
                }
            }
            if (TokenEquals(line + start, tokenLength, "xproto")) {
                found = true;
                expectLevel = true;
            }
        }
        ++tokenIndex;
    }

    if (!commandOk || !found) {
        return false;
    }
    out->isXProto = true;
    out->level = level;
    return true;
}

bool SanitizeXver(const char* configured, std::string* out) {
    if (out == nullptr) {
        return false;
    }
    out->clear();
    if (configured == nullptr || configured[0] == '\0') {
        return false;
    }
    std::string candidate;
    for (std::size_t i = 0; configured[i] != '\0'; ++i) {
        if (i >= kMaxXverLength) {
            return false;
        }
        const char c = configured[i];
        const bool allowed = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
                             (c >= 'A' && c <= 'Z') || c == '.' || c == '_' || c == '-';
        if (!allowed) {
            return false;
        }
        candidate.push_back(c);
    }
    if (candidate.empty()) {
        return false;
    }
    *out = std::move(candidate);
    return true;
}

bool ResolveXver(const char* configured, std::string* out, bool* usedFallback) {
    if (out == nullptr) {
        return false;
    }
    std::string candidate;
    if (configured != nullptr && SanitizeXver(configured, &candidate)) {
        *out = std::move(candidate);
        if (usedFallback != nullptr) {
            *usedFallback = false;
        }
        return true;
    }
    *out = kDefaultXver;
    if (usedFallback != nullptr) {
        *usedFallback = configured != nullptr && configured[0] != '\0';
    }
    return true;
}

bool SetUserInfoKey(std::string& userinfo, const char* key, const char* value) {
    if (!ValidateKey(key) || !ValidateValue(value)) {
        return false;
    }
    std::vector<KeyValue> pairs;
    if (!ParseUserInfo(userinfo, &pairs)) {
        return false;
    }

    std::vector<KeyValue> output;
    output.reserve(pairs.size() + 1u);
    bool replaced = false;
    for (KeyValue& pair : pairs) {
        if (EqualsIgnoreCase(pair.key, key)) {
            if (!replaced) {
                output.push_back(KeyValue{key, value});
                replaced = true;
            }
            continue;
        }
        output.push_back(std::move(pair));
    }
    if (!replaced) {
        output.push_back(KeyValue{key, value});
    }

    std::string rebuilt;
    for (const KeyValue& pair : output) {
        rebuilt.push_back('\\');
        rebuilt.append(pair.key);
        rebuilt.push_back('\\');
        rebuilt.append(pair.value);
    }
    if (rebuilt.size() > kMaxUserInfoLength) {
        return false;
    }
    userinfo.swap(rebuilt);
    return true;
}

bool BuildXProtoConnectUserInfo(const std::string& base, std::int32_t challenge, std::uint32_t qport,
                                const char* configuredXver, std::string* out) {
    if (out == nullptr) {
        return false;
    }
    if (qport == 0 || qport > 0xffffu) {
        return false;
    }
    if (base.size() > kMaxUserInfoLength) {
        return false;
    }

    std::string xver;
    bool usedFallback = false;
    if (!ResolveXver(configuredXver, &xver, &usedFallback)) {
        return false;
    }
    (void)usedFallback;

    std::string info = base;
    if (!SetUserInfoKey(info, "protocol", "21") ||
        !SetUserInfoKey(info, "challenge", std::to_string(challenge).c_str()) ||
        !SetUserInfoKey(info, "qport", std::to_string(qport).c_str()) ||
        !SetUserInfoKey(info, "xver", xver.c_str())) {
        return false;
    }
    *out = std::move(info);
    return true;
}

JoinAction ClassifyReliableCommand(std::uint32_t command) noexcept {
    switch (command) {
    case kCmdGamestate: return JoinAction::PassToProtocol21;
    case kCmdSteamAuth: return JoinAction::FailAuthUnsupported;
    case kCmdStats: return JoinAction::ReplyStatsNone;
    default: return JoinAction::Unknown;
    }
}

std::vector<std::uint8_t> BuildReliableCommand(std::uint32_t command, const std::uint8_t* body,
                                                std::size_t bodyLength) {
    std::vector<std::uint8_t> frame;
    if (bodyLength > kMaxCommandBodySize || (bodyLength != 0 && body == nullptr)) {
        return frame;
    }
    if (bodyLength > (std::numeric_limits<std::uint32_t>::max() - 4u)) {
        return frame;
    }
    try {
        frame.resize(kCommandHeaderSize + bodyLength);
    } catch (const std::bad_alloc&) {
        frame.clear();
        return frame;
    }
    WriteU32(frame.data(), static_cast<std::uint32_t>(4u + bodyLength));
    WriteU32(frame.data() + 4, command);
    if (bodyLength != 0) {
        std::memcpy(frame.data() + kCommandHeaderSize, body, bodyLength);
    }
    return frame;
}

std::vector<std::uint8_t> BuildStatsNoneReply() {
    const std::uint8_t none = 0;
    return BuildReliableCommand(kCmdStats, &none, 1u);
}

void ReliableInbox::Reset() noexcept {
    stream_.clear();
    ready_.clear();
    failed_ = false;
}

void ReliableInbox::Fail() noexcept {
    failed_ = true;
    stream_.clear();
    ready_.clear();
}

bool ReliableInbox::Append(const std::uint8_t* data, std::size_t length) {
    if (failed_) {
        return false;
    }
    if (length == 0) {
        return true;
    }
    if (data == nullptr || stream_.size() > kMaxInboxStreamSize ||
        length > kMaxInboxStreamSize - stream_.size()) {
        Fail();
        return false;
    }
    try {
        stream_.insert(stream_.end(), data, data + length);

        while (stream_.size() >= 4u) {
            const std::uint32_t lengthField = ReadU32(stream_.data());
            if (lengthField < 4u || lengthField > (kMaxCommandBodySize + 4u)) {
                Fail();
                return false;
            }
            const std::size_t totalLength = 4u + static_cast<std::size_t>(lengthField);
            if (stream_.size() < totalLength) {
                break;
            }
            if (ready_.size() >= kMaxInboxReadyMessages) {
                Fail();
                return false;
            }
            std::uint32_t command = ReadU32(stream_.data() + 4u);
            std::vector<std::uint8_t> body(stream_.begin() + ToOffset(kCommandHeaderSize),
                                           stream_.begin() + ToOffset(totalLength));
            ready_.emplace_back(command, std::move(body));
            stream_.erase(stream_.begin(), stream_.begin() + ToOffset(totalLength));
        }
    } catch (const std::bad_alloc&) {
        Fail();
        return false;
    }
    return true;
}

bool ReliableInbox::Next(std::uint32_t* command, std::vector<std::uint8_t>* body) {
    if (failed_ || ready_.empty() || command == nullptr || body == nullptr) {
        return false;
    }
    *command = ready_.front().first;
    *body = std::move(ready_.front().second);
    ready_.erase(ready_.begin());
    return true;
}

} // namespace xproto
