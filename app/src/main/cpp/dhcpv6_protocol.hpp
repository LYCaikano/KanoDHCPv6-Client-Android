#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kanodhcpv6 {

using Ipv6Bytes = std::array<uint8_t, 16>;
using MacBytes = std::array<uint8_t, 6>;

enum class MsgType : uint8_t {
    SOLICIT = 1,
    ADVERTISE = 2,
    REQUEST = 3,
    CONFIRM = 4,
    RENEW = 5,
    REBIND = 6,
    REPLY = 7,
    RELEASE = 8,
    DECLINE = 9,
    RECONFIGURE = 10,
    INFORMATION_REQUEST = 11,
};

enum class OptionCode : uint16_t {
    CLIENTID = 1,
    SERVERID = 2,
    IA_NA = 3,
    IA_TA = 4,
    IAADDR = 5,
    ORO = 6,
    PREFERENCE = 7,
    ELAPSED_TIME = 8,
    RELAY_MSG = 9,
    AUTH = 11,
    UNICAST = 12,
    STATUS_CODE = 13,
    RAPID_COMMIT = 14,
    DNS_SERVERS = 23,
    DOMAIN_LIST = 24,
    IA_PD = 25,
    IAPREFIX = 26,
    SNTP_SERVERS = 31,
    INFORMATION_REFRESH_TIME = 32,
    NTP_SERVER = 56,
    SOL_MAX_RT = 82,
    INF_MAX_RT = 83,
};

enum class DhcpStatus : uint16_t {
    SUCCESS = 0,
    UNSPEC_FAIL = 1,
    NO_ADDRS_AVAIL = 2,
    NO_BINDING = 3,
    NOT_ON_LINK = 4,
    USE_MULTICAST = 5,
    NO_PREFIX_AVAIL = 6,
};

struct IaAddress {
    Ipv6Bytes address{};
    uint32_t preferred_lifetime = 0;
    uint32_t valid_lifetime = 0;
    DhcpStatus status = DhcpStatus::SUCCESS;
};

struct IaPrefix {
    Ipv6Bytes prefix{};
    uint8_t prefix_length = 64;
    uint32_t preferred_lifetime = 0;
    uint32_t valid_lifetime = 0;
    DhcpStatus status = DhcpStatus::SUCCESS;
};

struct IaNaData {
    uint32_t iaid = 0;
    uint32_t t1 = 0;
    uint32_t t2 = 0;
    DhcpStatus status = DhcpStatus::SUCCESS;
    std::string status_message;
    std::vector<IaAddress> addresses;
};

struct IaPdData {
    uint32_t iaid = 0;
    uint32_t t1 = 0;
    uint32_t t2 = 0;
    DhcpStatus status = DhcpStatus::SUCCESS;
    std::string status_message;
    std::vector<IaPrefix> prefixes;
};

struct Dhcpv6Message {
    MsgType msg_type = MsgType::SOLICIT;
    uint32_t transaction_id = 0; // 24-bit wire value
    std::vector<uint8_t> client_duid;
    std::vector<uint8_t> server_duid;
    uint8_t preference = 0;
    bool has_preference = false;
    bool rapid_commit = false;
    DhcpStatus status_code = DhcpStatus::SUCCESS;
    std::string status_message;
    std::vector<IaNaData> ia_na_list;
    std::vector<IaPdData> ia_pd_list;
    std::vector<Ipv6Bytes> dns_servers;
    std::vector<std::string> domain_list;
    std::vector<Ipv6Bytes> ntp_servers;
    std::optional<uint32_t> sol_max_rt;
    std::optional<uint32_t> inf_max_rt;
    std::optional<uint32_t> info_refresh_time;
};

struct RequestBuildParams {
    uint32_t transaction_id = 0;
    std::vector<uint8_t> client_duid;
    std::vector<uint8_t> server_duid;
    uint32_t iaid = 1;
    uint16_t elapsed_centisec = 0;
    bool request_ia_na = true;
    bool request_ia_pd = false;
    bool rapid_commit = false;
    std::vector<IaAddress> addresses;
    std::vector<IaPrefix> prefixes;
};

std::string ipv6_to_string(const Ipv6Bytes& addr);
std::optional<Ipv6Bytes> string_to_ipv6(const std::string& text);
bool is_global_unicast_ipv6(const Ipv6Bytes& addr);
bool is_link_local_ipv6(const Ipv6Bytes& addr);

std::string bytes_to_hex(const std::vector<uint8_t>& bytes);
std::optional<std::vector<uint8_t>> hex_to_bytes(const std::string& hex);

uint32_t generate_transaction_id();
uint32_t compute_iaid_for_mac(const MacBytes& mac, uint32_t salt = 0);

// RFC 8415 Section 11 DUID generators
std::vector<uint8_t> generate_duid_uuid();
std::vector<uint8_t> generate_duid_llt(const MacBytes& mac, uint64_t unix_epoch_sec);
std::vector<uint8_t> generate_duid_ll(const MacBytes& mac);
std::vector<uint8_t> derive_privacy_network_duid(
    const std::vector<uint8_t>& secret_seed,
    const std::string& network_identity
);

// Wire builders
std::vector<uint8_t> build_solicit(const RequestBuildParams& params);
std::vector<uint8_t> build_request(const RequestBuildParams& params);
std::vector<uint8_t> build_renew(const RequestBuildParams& params);
std::vector<uint8_t> build_rebind(const RequestBuildParams& params);
std::vector<uint8_t> build_release(const RequestBuildParams& params);
std::vector<uint8_t> build_information_request(const RequestBuildParams& params);

// Wire parser
std::optional<Dhcpv6Message> parse_dhcpv6_packet(const uint8_t* data, size_t len);

const char* msg_type_name(MsgType type);

} // namespace kanodhcpv6
