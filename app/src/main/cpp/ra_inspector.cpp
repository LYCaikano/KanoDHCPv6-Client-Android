#include "ra_inspector.hpp"

#include <arpa/inet.h>
#include <cstring>
#include <netinet/icmp6.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

namespace kanodhcpv6 {

namespace {

uint16_t read_be16(const uint8_t* p) {
    return static_cast<uint16_t>((static_cast<uint16_t>(p[0]) << 8) | p[1]);
}

uint32_t read_be32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

} // namespace

std::string RouterAdvertisementInfo::router_identity_key() const {
    std::string key = ipv6_to_string(router_address);
    for (const auto& p : prefixes) {
        key += "|" + ipv6_to_string(p.prefix) + "/" + std::to_string(p.prefix_length);
    }
    return key;
}

std::vector<uint8_t> build_router_solicitation(const std::optional<MacBytes>& src_mac) {
    std::vector<uint8_t> pkt;
    pkt.reserve(16);
    pkt.push_back(ND_ROUTER_SOLICIT); // Type 133
    pkt.push_back(0);                 // Code 0
    pkt.push_back(0);                 // Checksum (filled by kernel for IPPROTO_ICMPV6)
    pkt.push_back(0);
    // 4-byte reserved field
    pkt.insert(pkt.end(), {0, 0, 0, 0});

    if (src_mac.has_value()) {
        // Check MAC isn't all-zero (e.g. cellular point-to-point interface)
        bool non_zero = false;
        for (uint8_t b : src_mac.value()) {
            if (b != 0) non_zero = true;
        }
        if (non_zero) {
            pkt.push_back(ND_OPT_SOURCE_LINKADDR); // Option 1
            pkt.push_back(1);                      // Length in 8-octet units = 8 bytes
            pkt.insert(pkt.end(), src_mac->begin(), src_mac->end());
        }
    }
    return pkt;
}

std::optional<RouterAdvertisementInfo> parse_router_advertisement(
    const uint8_t* data,
    size_t len,
    const Ipv6Bytes& sender_addr
) {
    // RFC 4861 Section 4.2: RA fixed header is 16 bytes
    if (data == nullptr || len < 16) {
        return std::nullopt;
    }
    if (data[0] != ND_ROUTER_ADVERT || data[1] != 0) {
        return std::nullopt;
    }

    RouterAdvertisementInfo ra;
    ra.router_address = sender_addr;
    uint8_t flags = data[5];
    ra.managed_flag = (flags & ND_RA_FLAG_MANAGED) != 0;
    ra.other_flag = (flags & ND_RA_FLAG_OTHER) != 0;
    ra.router_lifetime_sec = read_be16(data + 6);

    size_t pos = 16;
    while (pos + 2 <= len) {
        uint8_t opt_type = data[pos];
        uint8_t opt_len8 = data[pos + 1];
        if (opt_len8 == 0) {
            // RFC 4861 Section 4.6: nodes MUST silently discard an ND packet that contains an option with length zero
            return std::nullopt;
        }
        size_t opt_bytes = static_cast<size_t>(opt_len8) * 8;
        if (pos + opt_bytes > len) {
            return std::nullopt;
        }
        const uint8_t* opt = data + pos;

        if (opt_type == ND_OPT_PREFIX_INFORMATION && opt_bytes == 32) {
            RaPrefixInfo pfx;
            pfx.prefix_length = opt[2];
            pfx.on_link = (opt[3] & ND_OPT_PI_FLAG_ONLINK) != 0;
            pfx.autonomous_slaac = (opt[3] & ND_OPT_PI_FLAG_AUTO) != 0;
            pfx.valid_lifetime = read_be32(opt + 4);
            pfx.preferred_lifetime = read_be32(opt + 8);
            std::memcpy(pfx.prefix.data(), opt + 16, 16);
            ra.prefixes.push_back(pfx);
        } else if (opt_type == ND_OPT_MTU && opt_bytes == 8) {
            ra.mtu = read_be32(opt + 4);
        } else if (opt_type == 25 && opt_bytes >= 24) { // RFC 8106 RDNSS Option (Type 25)
            uint32_t lifetime = read_be32(opt + 4);
            if (lifetime > 0) {
                ra.rdnss_lifetime_sec = lifetime;
                size_t addr_off = 8;
                while (addr_off + 16 <= opt_bytes) {
                    Ipv6Bytes dns{};
                    std::memcpy(dns.data(), opt + addr_off, 16);
                    ra.rdnss_servers.push_back(dns);
                    addr_off += 16;
                }
            }
        }
        pos += opt_bytes;
    }

    return ra;
}

int open_ra_monitor_socket() {
    int fd = socket(AF_INET6, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_ICMPV6);
    if (fd < 0) return -1;

    struct icmp6_filter filter {};
    ICMP6_FILTER_SETBLOCKALL(&filter);
    ICMP6_FILTER_SETPASS(ND_ROUTER_ADVERT, &filter);
    setsockopt(fd, IPPROTO_ICMPV6, ICMP6_FILTER, &filter, sizeof(filter));

    int hops = 255;
    setsockopt(fd, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &hops, sizeof(hops));
    setsockopt(fd, IPPROTO_IPV6, IPV6_UNICAST_HOPS, &hops, sizeof(hops));

    int on = 1;
    setsockopt(fd, IPPROTO_IPV6, IPV6_RECVPKTINFO, &on, sizeof(on));
    setsockopt(fd, IPPROTO_IPV6, IPV6_RECVHOPLIMIT, &on, sizeof(on));

    return fd;
}

bool send_router_solicitation_packet(
    int icmp6_fd,
    int ifindex,
    const std::optional<Ipv6Bytes>& src_link_local,
    const std::optional<MacBytes>& src_mac
) {
    if (icmp6_fd < 0 || ifindex <= 0) return false;

    // RFC 4861 Section 4.1: SLLA MUST NOT be included if source is unspecified (::), SHOULD be included otherwise.
    auto pkt = build_router_solicitation(src_link_local.has_value() ? src_mac : std::nullopt);

    struct sockaddr_in6 dst {};
    dst.sin6_family = AF_INET6;
    inet_pton(AF_INET6, "ff02::2", &dst.sin6_addr);
    dst.sin6_scope_id = static_cast<uint32_t>(ifindex);

    char cmsg_buf[CMSG_SPACE(sizeof(struct in6_pktinfo))]{};
    struct iovec iov {};
    iov.iov_base = pkt.data();
    iov.iov_len = pkt.size();

    struct msghdr msg {};
    msg.msg_name = &dst;
    msg.msg_namelen = sizeof(dst);
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cmsg_buf;
    msg.msg_controllen = sizeof(cmsg_buf);

    struct cmsghdr* cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = IPPROTO_IPV6;
    cmsg->cmsg_type = IPV6_PKTINFO;
    cmsg->cmsg_len = CMSG_LEN(sizeof(struct in6_pktinfo));
    auto* pktinfo = reinterpret_cast<struct in6_pktinfo*>(CMSG_DATA(cmsg));
    pktinfo->ipi6_ifindex = static_cast<unsigned int>(ifindex);
    if (src_link_local.has_value()) {
        std::memcpy(&pktinfo->ipi6_addr, src_link_local->data(), 16);
    }

    int hops = 255;
    setsockopt(icmp6_fd, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &hops, sizeof(hops));

    return sendmsg(icmp6_fd, &msg, 0) == static_cast<ssize_t>(pkt.size());
}

bool send_savi_neighbor_advertisement(
    int icmp6_fd,
    int ifindex,
    const Ipv6Bytes& src_link_local,
    const MacBytes& src_mac
) {
    if (icmp6_fd < 0 || ifindex <= 0) return false;
    bool has_mac = false;
    for (uint8_t b : src_mac) {
        if (b != 0) has_mac = true;
    }
    if (!has_mac) return false;

    // RFC 4861 Section 4.4 Neighbor Advertisement (24-byte header + 8-byte Target Link-Layer Address option)
    std::vector<uint8_t> pkt(32, 0);
    pkt[0] = ND_NEIGHBOR_ADVERT; // Type 136
    pkt[1] = 0;                 // Code 0
    // Checksum at [2..3] is computed by kernel for IPPROTO_ICMPV6
    pkt[4] = 0x20;              // Override flag (O=1, R=0, S=0)
    std::memcpy(pkt.data() + 8, src_link_local.data(), 16);
    pkt[24] = ND_OPT_TARGET_LINKADDR; // Option 2
    pkt[25] = 1;                      // 8 bytes (1 * 8)
    std::memcpy(pkt.data() + 26, src_mac.data(), 6);

    struct sockaddr_in6 dst {};
    dst.sin6_family = AF_INET6;
    inet_pton(AF_INET6, "ff02::1", &dst.sin6_addr);
    dst.sin6_scope_id = static_cast<uint32_t>(ifindex);

    char cmsg_buf[CMSG_SPACE(sizeof(struct in6_pktinfo))]{};
    struct iovec iov {};
    iov.iov_base = pkt.data();
    iov.iov_len = pkt.size();

    struct msghdr msg {};
    msg.msg_name = &dst;
    msg.msg_namelen = sizeof(dst);
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cmsg_buf;
    msg.msg_controllen = sizeof(cmsg_buf);

    struct cmsghdr* cmsg = CMSG_FIRSTHDR(&msg);
    cmsg->cmsg_level = IPPROTO_IPV6;
    cmsg->cmsg_type = IPV6_PKTINFO;
    cmsg->cmsg_len = CMSG_LEN(sizeof(struct in6_pktinfo));
    auto* pktinfo = reinterpret_cast<struct in6_pktinfo*>(CMSG_DATA(cmsg));
    pktinfo->ipi6_ifindex = static_cast<unsigned int>(ifindex);
    std::memcpy(&pktinfo->ipi6_addr, src_link_local.data(), 16);

    int hops = 255;
    setsockopt(icmp6_fd, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &hops, sizeof(hops));

    return sendmsg(icmp6_fd, &msg, 0) == static_cast<ssize_t>(pkt.size());
}

} // namespace kanodhcpv6
