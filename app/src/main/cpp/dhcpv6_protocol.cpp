#include "dhcpv6_protocol.hpp"

#include <arpa/inet.h>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <random>
#include <unistd.h>

namespace kanodhcpv6 {

namespace {

constexpr uint64_t kSecondsFrom1970To2000 = 946684800ULL;

void fill_random_bytes(uint8_t* out, size_t len) {
    int fd = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        size_t total = 0;
        while (total < len) {
            ssize_t r = read(fd, out + total, len - total);
            if (r <= 0) break;
            total += static_cast<size_t>(r);
        }
        close(fd);
        if (total == len) return;
    }
    std::random_device rd;
    for (size_t i = 0; i < len; ++i) {
        out[i] = static_cast<uint8_t>(rd() & 0xFF);
    }
}

void write_u16(std::vector<uint8_t>& buf, uint16_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

void write_u32(std::vector<uint8_t>& buf, uint32_t v) {
    buf.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    buf.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    buf.push_back(static_cast<uint8_t>(v & 0xFF));
}

uint16_t read_u16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t read_u32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

void append_option(std::vector<uint8_t>& pkt, OptionCode code, const uint8_t* payload, size_t len) {
    if (len > 0xFFFF) return;
    write_u16(pkt, static_cast<uint16_t>(code));
    write_u16(pkt, static_cast<uint16_t>(len));
    if (len > 0 && payload != nullptr) {
        pkt.insert(pkt.end(), payload, payload + len);
    }
}

void append_option_vec(std::vector<uint8_t>& pkt, OptionCode code, const std::vector<uint8_t>& payload) {
    append_option(pkt, code, payload.data(), payload.size());
}

void append_header(std::vector<uint8_t>& pkt, MsgType type, uint32_t xid) {
    pkt.push_back(static_cast<uint8_t>(type));
    pkt.push_back(static_cast<uint8_t>((xid >> 16) & 0xFF));
    pkt.push_back(static_cast<uint8_t>((xid >> 8) & 0xFF));
    pkt.push_back(static_cast<uint8_t>(xid & 0xFF));
}

void append_elapsed_time(std::vector<uint8_t>& pkt, uint16_t elapsed_centisec) {
    std::vector<uint8_t> opt;
    write_u16(opt, elapsed_centisec);
    append_option_vec(pkt, OptionCode::ELAPSED_TIME, opt);
}

void append_oro(std::vector<uint8_t>& pkt, bool stateless) {
    std::vector<uint8_t> oro;
    write_u16(oro, static_cast<uint16_t>(OptionCode::DNS_SERVERS));
    write_u16(oro, static_cast<uint16_t>(OptionCode::DOMAIN_LIST));
    write_u16(oro, static_cast<uint16_t>(OptionCode::NTP_SERVER));
    write_u16(oro, static_cast<uint16_t>(OptionCode::SNTP_SERVERS));
    if (stateless) {
        write_u16(oro, static_cast<uint16_t>(OptionCode::INF_MAX_RT));
        write_u16(oro, static_cast<uint16_t>(OptionCode::INFORMATION_REFRESH_TIME));
    } else {
        write_u16(oro, static_cast<uint16_t>(OptionCode::SOL_MAX_RT));
    }
    append_option_vec(pkt, OptionCode::ORO, oro);
}

void append_ia_na(std::vector<uint8_t>& pkt, uint32_t iaid, const std::vector<IaAddress>& addrs) {
    std::vector<uint8_t> ia;
    write_u32(ia, iaid);
    write_u32(ia, 0); // T1 = 0 (let server choose)
    write_u32(ia, 0); // T2 = 0 (let server choose)
    for (const auto& a : addrs) {
        std::vector<uint8_t> iaaddr;
        iaaddr.insert(iaaddr.end(), a.address.begin(), a.address.end());
        write_u32(iaaddr, a.preferred_lifetime);
        write_u32(iaaddr, a.valid_lifetime);
        append_option_vec(ia, OptionCode::IAADDR, iaaddr);
    }
    append_option_vec(pkt, OptionCode::IA_NA, ia);
}

void append_ia_pd(std::vector<uint8_t>& pkt, uint32_t iaid, const std::vector<IaPrefix>& prefixes) {
    std::vector<uint8_t> pd;
    write_u32(pd, iaid ^ 0x50440000U);
    write_u32(pd, 0);
    write_u32(pd, 0);
    for (const auto& p : prefixes) {
        std::vector<uint8_t> pfx;
        write_u32(pfx, p.preferred_lifetime);
        write_u32(pfx, p.valid_lifetime);
        pfx.push_back(p.prefix_length);
        pfx.insert(pfx.end(), p.prefix.begin(), p.prefix.end());
        append_option_vec(pd, OptionCode::IAPREFIX, pfx);
    }
    append_option_vec(pkt, OptionCode::IA_PD, pd);
}

std::vector<std::string> decode_domain_list(const uint8_t* data, size_t len) {
    std::vector<std::string> domains;
    size_t pos = 0;
    while (pos < len) {
        std::string current;
        bool valid = true;
        while (pos < len) {
            uint8_t label_len = data[pos++];
            if (label_len == 0) {
                break;
            }
            // RFC 3646 / RFC 8415 domain search list must not use DNS compression pointers
            if ((label_len & 0xC0) != 0 || label_len > 63 || pos + label_len > len) {
                valid = false;
                break;
            }
            if (!current.empty()) current.push_back('.');
            for (size_t i = 0; i < label_len; ++i) {
                char c = static_cast<char>(data[pos + i]);
                if (std::isalnum(static_cast<unsigned char>(c)) || c == '-' || c == '_') {
                    current.push_back(c);
                } else {
                    valid = false;
                }
            }
            pos += label_len;
            if (!valid || current.size() > 253) {
                valid = false;
                break;
            }
        }
        if (!valid) break;
        if (!current.empty()) {
            domains.push_back(std::move(current));
        }
    }
    return domains;
}

void parse_status_option(const uint8_t* payload, size_t len, DhcpStatus& out_code, std::string& out_msg) {
    if (len < 2) return;
    out_code = static_cast<DhcpStatus>(read_u16(payload));
    if (len > 2) {
        out_msg.assign(reinterpret_cast<const char*>(payload + 2), len - 2);
    }
}

IaNaData parse_ia_na(const uint8_t* payload, size_t len) {
    IaNaData ia;
    if (len < 12) return ia;
    ia.iaid = read_u32(payload);
    ia.t1 = read_u32(payload + 4);
    ia.t2 = read_u32(payload + 8);

    size_t pos = 12;
    while (pos + 4 <= len) {
        uint16_t sub_code = read_u16(payload + pos);
        uint16_t sub_len = read_u16(payload + pos + 2);
        pos += 4;
        if (pos + sub_len > len) break;
        const uint8_t* sub_data = payload + pos;

        if (sub_code == static_cast<uint16_t>(OptionCode::IAADDR) && sub_len >= 24) {
            IaAddress addr;
            std::memcpy(addr.address.data(), sub_data, 16);
            addr.preferred_lifetime = read_u32(sub_data + 16);
            addr.valid_lifetime = read_u32(sub_data + 20);
            size_t nested = 24;
            while (nested + 4 <= sub_len) {
                uint16_t n_code = read_u16(sub_data + nested);
                uint16_t n_len = read_u16(sub_data + nested + 2);
                nested += 4;
                if (nested + n_len > sub_len) break;
                if (n_code == static_cast<uint16_t>(OptionCode::STATUS_CODE) && n_len >= 2) {
                    addr.status = static_cast<DhcpStatus>(read_u16(sub_data + nested));
                }
                nested += n_len;
            }
            ia.addresses.push_back(addr);
        } else if (sub_code == static_cast<uint16_t>(OptionCode::STATUS_CODE)) {
            parse_status_option(sub_data, sub_len, ia.status, ia.status_message);
        }
        pos += sub_len;
    }
    return ia;
}

IaPdData parse_ia_pd(const uint8_t* payload, size_t len) {
    IaPdData pd;
    if (len < 12) return pd;
    pd.iaid = read_u32(payload);
    pd.t1 = read_u32(payload + 4);
    pd.t2 = read_u32(payload + 8);

    size_t pos = 12;
    while (pos + 4 <= len) {
        uint16_t sub_code = read_u16(payload + pos);
        uint16_t sub_len = read_u16(payload + pos + 2);
        pos += 4;
        if (pos + sub_len > len) break;
        const uint8_t* sub_data = payload + pos;

        if (sub_code == static_cast<uint16_t>(OptionCode::IAPREFIX) && sub_len >= 25) {
            IaPrefix pfx;
            pfx.preferred_lifetime = read_u32(sub_data);
            pfx.valid_lifetime = read_u32(sub_data + 4);
            pfx.prefix_length = sub_data[8];
            std::memcpy(pfx.prefix.data(), sub_data + 9, 16);
            size_t nested = 25;
            while (nested + 4 <= sub_len) {
                uint16_t n_code = read_u16(sub_data + nested);
                uint16_t n_len = read_u16(sub_data + nested + 2);
                nested += 4;
                if (nested + n_len > sub_len) break;
                if (n_code == static_cast<uint16_t>(OptionCode::STATUS_CODE) && n_len >= 2) {
                    pfx.status = static_cast<DhcpStatus>(read_u16(sub_data + nested));
                }
                nested += n_len;
            }
            pd.prefixes.push_back(pfx);
        } else if (sub_code == static_cast<uint16_t>(OptionCode::STATUS_CODE)) {
            parse_status_option(sub_data, sub_len, pd.status, pd.status_message);
        }
        pos += sub_len;
    }
    return pd;
}

std::vector<uint8_t> build_stateful_common(
    MsgType type,
    const RequestBuildParams& params,
    bool include_server_id,
    bool include_oro
) {
    std::vector<uint8_t> pkt;
    pkt.reserve(160);
    append_header(pkt, type, params.transaction_id);
    append_option_vec(pkt, OptionCode::CLIENTID, params.client_duid);
    if (include_server_id && !params.server_duid.empty()) {
        append_option_vec(pkt, OptionCode::SERVERID, params.server_duid);
    }
    append_elapsed_time(pkt, params.elapsed_centisec);
    if (params.request_ia_na) {
        append_ia_na(pkt, params.iaid, params.addresses);
    }
    if (params.request_ia_pd) {
        append_ia_pd(pkt, params.iaid, params.prefixes);
    }
    if (type == MsgType::SOLICIT && params.rapid_commit) {
        append_option(pkt, OptionCode::RAPID_COMMIT, nullptr, 0);
    }
    if (include_oro) {
        append_oro(pkt, false);
    }
    return pkt;
}

} // namespace

std::string ipv6_to_string(const Ipv6Bytes& addr) {
    char buf[INET6_ADDRSTRLEN]{};
    if (inet_ntop(AF_INET6, addr.data(), buf, sizeof(buf)) == nullptr) {
        return "::";
    }
    return std::string(buf);
}

std::optional<Ipv6Bytes> string_to_ipv6(const std::string& text) {
    Ipv6Bytes out{};
    if (inet_pton(AF_INET6, text.c_str(), out.data()) != 1) {
        return std::nullopt;
    }
    return out;
}

bool is_global_unicast_ipv6(const Ipv6Bytes& addr) {
    // 2000::/3 global unicast or fc00::/7 ULA (routable non-link-local enterprise addresses)
    if ((addr[0] & 0xE0) == 0x20) return true;
    if ((addr[0] & 0xFE) == 0xFC) return true;
    return false;
}

bool is_link_local_ipv6(const Ipv6Bytes& addr) {
    return addr[0] == 0xFE && (addr[1] & 0xC0) == 0x80;
}

std::string bytes_to_hex(const std::vector<uint8_t>& bytes) {
    std::string out;
    if (bytes.empty()) return out;
    out.reserve(bytes.size() * 3 - 1);
    char tmp[4];
    for (size_t i = 0; i < bytes.size(); ++i) {
        if (i > 0) out.push_back(':');
        std::snprintf(tmp, sizeof(tmp), "%02x", bytes[i]);
        out.append(tmp);
    }
    return out;
}

std::optional<std::vector<uint8_t>> hex_to_bytes(const std::string& hex) {
    std::vector<uint8_t> clean_nibbles;
    for (char c : hex) {
        if (c == ':' || c == '-' || c == ' ') continue;
        int val = -1;
        if (c >= '0' && c <= '9') val = c - '0';
        else if (c >= 'a' && c <= 'f') val = 10 + (c - 'a');
        else if (c >= 'A' && c <= 'F') val = 10 + (c - 'A');
        else return std::nullopt;
        clean_nibbles.push_back(static_cast<uint8_t>(val));
    }
    if (clean_nibbles.empty() || (clean_nibbles.size() % 2) != 0) {
        return std::nullopt;
    }
    std::vector<uint8_t> out;
    out.reserve(clean_nibbles.size() / 2);
    for (size_t i = 0; i < clean_nibbles.size(); i += 2) {
        out.push_back(static_cast<uint8_t>((clean_nibbles[i] << 4) | clean_nibbles[i + 1]));
    }
    return out;
}

uint32_t generate_transaction_id() {
    uint8_t b[3]{};
    fill_random_bytes(b, sizeof(b));
    uint32_t xid = (static_cast<uint32_t>(b[0]) << 16) |
                   (static_cast<uint32_t>(b[1]) << 8) |
                   static_cast<uint32_t>(b[2]);
    return xid == 0 ? 1U : xid;
}

uint32_t compute_iaid_for_mac(const MacBytes& mac, uint32_t salt) {
    uint32_t iaid = (static_cast<uint32_t>(mac[2]) << 24) |
                    (static_cast<uint32_t>(mac[3]) << 16) |
                    (static_cast<uint32_t>(mac[4]) << 8) |
                    static_cast<uint32_t>(mac[5]);
    iaid ^= salt;
    return iaid == 0 ? 1U : iaid;
}

std::vector<uint8_t> generate_duid_uuid() {
    std::vector<uint8_t> duid;
    duid.reserve(18);
    write_u16(duid, 4); // DUID-UUID (RFC 6355)
    uint8_t uuid[16]{};
    fill_random_bytes(uuid, sizeof(uuid));
    uuid[6] = static_cast<uint8_t>((uuid[6] & 0x0F) | 0x40); // Version 4
    uuid[8] = static_cast<uint8_t>((uuid[8] & 0x3F) | 0x80); // RFC 4122 variant
    duid.insert(duid.end(), uuid, uuid + 16);
    return duid;
}

std::vector<uint8_t> generate_duid_llt(const MacBytes& mac, uint64_t unix_epoch_sec) {
    std::vector<uint8_t> duid;
    duid.reserve(14);
    write_u16(duid, 1); // DUID-LLT
    write_u16(duid, 1); // ARPHRD_ETHER
    uint32_t dhcp_time = unix_epoch_sec > kSecondsFrom1970To2000
        ? static_cast<uint32_t>((unix_epoch_sec - kSecondsFrom1970To2000) & 0xFFFFFFFFULL)
        : 0U;
    write_u32(duid, dhcp_time);
    duid.insert(duid.end(), mac.begin(), mac.end());
    return duid;
}

std::vector<uint8_t> generate_duid_ll(const MacBytes& mac) {
    std::vector<uint8_t> duid;
    duid.reserve(10);
    write_u16(duid, 3); // DUID-LL
    write_u16(duid, 1); // ARPHRD_ETHER
    duid.insert(duid.end(), mac.begin(), mac.end());
    return duid;
}

std::vector<uint8_t> derive_privacy_network_duid(
    const std::vector<uint8_t>& secret_seed,
    const std::string& network_identity
) {
    // Two independent 64-bit SipHash/FNV-style keyed mixing rounds to derive a stable per-network UUIDv4 DUID
    uint64_t h1 = 0xcbf29ce484222325ULL;
    uint64_t h2 = 0x9e3779b97f4a7c15ULL;
    auto mix = [&](uint8_t byte) {
        h1 ^= byte;
        h1 *= 0x100000001b3ULL;
        h1 ^= (h2 >> 29);
        h2 ^= static_cast<uint64_t>(byte) + 0x9e3779b97f4a7c15ULL + (h2 << 6) + (h2 >> 2);
        h2 *= 0xbf58476d1ce4e5b9ULL;
    };
    for (uint8_t b : secret_seed) mix(b);
    mix(0xFF);
    for (unsigned char c : network_identity) mix(c);
    for (int round = 0; round < 8; ++round) {
        mix(static_cast<uint8_t>(round * 37 + 11));
    }

    std::vector<uint8_t> duid;
    duid.reserve(18);
    write_u16(duid, 4); // DUID-UUID
    uint8_t uuid[16]{};
    for (int i = 0; i < 8; ++i) {
        uuid[i] = static_cast<uint8_t>((h1 >> (i * 8)) & 0xFF);
        uuid[8 + i] = static_cast<uint8_t>((h2 >> (i * 8)) & 0xFF);
    }
    uuid[6] = static_cast<uint8_t>((uuid[6] & 0x0F) | 0x40);
    uuid[8] = static_cast<uint8_t>((uuid[8] & 0x3F) | 0x80);
    duid.insert(duid.end(), uuid, uuid + 16);
    return duid;
}

std::vector<uint8_t> build_solicit(const RequestBuildParams& params) {
    return build_stateful_common(MsgType::SOLICIT, params, false, true);
}

std::vector<uint8_t> build_request(const RequestBuildParams& params) {
    return build_stateful_common(MsgType::REQUEST, params, true, true);
}

std::vector<uint8_t> build_renew(const RequestBuildParams& params) {
    return build_stateful_common(MsgType::RENEW, params, true, true);
}

std::vector<uint8_t> build_rebind(const RequestBuildParams& params) {
    return build_stateful_common(MsgType::REBIND, params, false, true);
}

std::vector<uint8_t> build_release(const RequestBuildParams& params) {
    return build_stateful_common(MsgType::RELEASE, params, true, false);
}

std::vector<uint8_t> build_information_request(const RequestBuildParams& params) {
    std::vector<uint8_t> pkt;
    pkt.reserve(96);
    append_header(pkt, MsgType::INFORMATION_REQUEST, params.transaction_id);
    if (!params.client_duid.empty()) {
        append_option_vec(pkt, OptionCode::CLIENTID, params.client_duid);
    }
    append_elapsed_time(pkt, params.elapsed_centisec);
    append_oro(pkt, true);
    return pkt;
}

std::optional<Dhcpv6Message> parse_dhcpv6_packet(const uint8_t* data, size_t len) {
    if (data == nullptr || len < 4) {
        return std::nullopt;
    }
    uint8_t raw_type = data[0];
    if (raw_type < 1 || raw_type > 11) {
        return std::nullopt;
    }

    Dhcpv6Message msg;
    msg.msg_type = static_cast<MsgType>(raw_type);
    msg.transaction_id = (static_cast<uint32_t>(data[1]) << 16) |
                         (static_cast<uint32_t>(data[2]) << 8) |
                         static_cast<uint32_t>(data[3]);

    size_t pos = 4;
    while (pos + 4 <= len) {
        uint16_t code = read_u16(data + pos);
        uint16_t opt_len = read_u16(data + pos + 2);
        pos += 4;
        if (pos + opt_len > len) {
            return std::nullopt; // Truncated/malformed TLV
        }
        const uint8_t* payload = data + pos;

        switch (static_cast<OptionCode>(code)) {
            case OptionCode::CLIENTID:
                msg.client_duid.assign(payload, payload + opt_len);
                break;
            case OptionCode::SERVERID:
                msg.server_duid.assign(payload, payload + opt_len);
                break;
            case OptionCode::PREFERENCE:
                if (opt_len == 1) {
                    msg.preference = payload[0];
                    msg.has_preference = true;
                }
                break;
            case OptionCode::RAPID_COMMIT:
                msg.rapid_commit = true;
                break;
            case OptionCode::STATUS_CODE:
                parse_status_option(payload, opt_len, msg.status_code, msg.status_message);
                break;
            case OptionCode::IA_NA:
                if (opt_len >= 12) {
                    msg.ia_na_list.push_back(parse_ia_na(payload, opt_len));
                }
                break;
            case OptionCode::IA_PD:
                if (opt_len >= 12) {
                    msg.ia_pd_list.push_back(parse_ia_pd(payload, opt_len));
                }
                break;
            case OptionCode::DNS_SERVERS:
                if (opt_len >= 16 && (opt_len % 16) == 0) {
                    for (size_t off = 0; off < opt_len; off += 16) {
                        Ipv6Bytes dns{};
                        std::memcpy(dns.data(), payload + off, 16);
                        msg.dns_servers.push_back(dns);
                    }
                }
                break;
            case OptionCode::DOMAIN_LIST: {
                auto domains = decode_domain_list(payload, opt_len);
                msg.domain_list.insert(msg.domain_list.end(), domains.begin(), domains.end());
                break;
            }
            case OptionCode::SNTP_SERVERS:
                if (opt_len >= 16 && (opt_len % 16) == 0) {
                    for (size_t off = 0; off < opt_len; off += 16) {
                        Ipv6Bytes ntp{};
                        std::memcpy(ntp.data(), payload + off, 16);
                        msg.ntp_servers.push_back(ntp);
                    }
                }
                break;
            case OptionCode::NTP_SERVER: {
                size_t sub = 0;
                while (sub + 4 <= opt_len) {
                    uint16_t sc = read_u16(payload + sub);
                    uint16_t sl = read_u16(payload + sub + 2);
                    sub += 4;
                    if (sub + sl > opt_len) break;
                    if ((sc == 1 || sc == 2) && sl == 16) {
                        Ipv6Bytes ntp{};
                        std::memcpy(ntp.data(), payload + sub, 16);
                        msg.ntp_servers.push_back(ntp);
                    }
                    sub += sl;
                }
                break;
            }
            case OptionCode::SOL_MAX_RT:
                if (opt_len == 4) {
                    uint32_t v = read_u32(payload);
                    if (v >= 60 && v <= 86400) msg.sol_max_rt = v;
                }
                break;
            case OptionCode::INF_MAX_RT:
                if (opt_len == 4) {
                    uint32_t v = read_u32(payload);
                    if (v >= 60 && v <= 86400) msg.inf_max_rt = v;
                }
                break;
            case OptionCode::INFORMATION_REFRESH_TIME:
                if (opt_len == 4) {
                    uint32_t v = read_u32(payload);
                    msg.info_refresh_time = v < 600 ? 600U : v; // RFC 4242 IRT_MINIMUM = 600s
                }
                break;
            default:
                break;
        }
        pos += opt_len;
    }

    return msg;
}

const char* msg_type_name(MsgType type) {
    switch (type) {
        case MsgType::SOLICIT: return "SOLICIT";
        case MsgType::ADVERTISE: return "ADVERTISE";
        case MsgType::REQUEST: return "REQUEST";
        case MsgType::CONFIRM: return "CONFIRM";
        case MsgType::RENEW: return "RENEW";
        case MsgType::REBIND: return "REBIND";
        case MsgType::REPLY: return "REPLY";
        case MsgType::RELEASE: return "RELEASE";
        case MsgType::DECLINE: return "DECLINE";
        case MsgType::RECONFIGURE: return "RECONFIGURE";
        case MsgType::INFORMATION_REQUEST: return "INFORMATION-REQUEST";
    }
    return "UNKNOWN";
}

} // namespace kanodhcpv6
