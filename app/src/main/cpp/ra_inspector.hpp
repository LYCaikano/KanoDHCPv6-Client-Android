#pragma once

#include "dhcpv6_protocol.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kanodhcpv6 {

struct RaPrefixInfo {
    Ipv6Bytes prefix{};
    uint8_t prefix_length = 64;
    bool on_link = false;
    bool autonomous_slaac = false;
    uint32_t valid_lifetime = 0;
    uint32_t preferred_lifetime = 0;
};

struct RouterAdvertisementInfo {
    Ipv6Bytes router_address{};
    bool managed_flag = false; // M bit (Stateful DHCPv6)
    bool other_flag = false;   // O bit (Stateless DHCPv6 DNS/options)
    uint16_t router_lifetime_sec = 0;
    uint32_t mtu = 0;
    std::vector<RaPrefixInfo> prefixes;
    std::vector<Ipv6Bytes> rdnss_servers;
    uint32_t rdnss_lifetime_sec = 0;

    bool has_slaac_prefix() const {
        for (const auto& p : prefixes) {
            if (p.autonomous_slaac && p.valid_lifetime > 0) return true;
        }
        return false;
    }

    std::string router_identity_key() const;
};

std::vector<uint8_t> build_router_solicitation(const std::optional<MacBytes>& src_mac);

std::optional<RouterAdvertisementInfo> parse_router_advertisement(
    const uint8_t* data,
    size_t len,
    const Ipv6Bytes& sender_addr
);

// Opens an ICMPv6 raw socket filtered in kernel space to ONLY wake up on ND_ROUTER_ADVERT (Type 134).
int open_ra_monitor_socket();

bool send_router_solicitation_packet(
    int icmp6_fd,
    int ifindex,
    const std::optional<Ipv6Bytes>& src_link_local,
    const std::optional<MacBytes>& src_mac
);

// Sends a single RFC 4861 Unsolicited Neighbor Advertisement for our own link-local address
// so SAVI / ND-Snooping campus switches (e.g. CERNET2) refresh the (MAC, fe80::) binding on already-connected Wi-Fi.
bool send_savi_neighbor_advertisement(
    int icmp6_fd,
    int ifindex,
    const Ipv6Bytes& src_link_local,
    const MacBytes& src_mac
);

} // namespace kanodhcpv6
