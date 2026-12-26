#include "netlink_manager.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <linux/if_addr.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <net/if.h>
#include <sstream>
#include <sys/socket.h>
#include <unistd.h>

#ifndef IFA_FLAGS
#define IFA_FLAGS 8
#endif

#ifndef IFA_F_NOPREFIXROUTE
#define IFA_F_NOPREFIXROUTE 0x200
#endif

namespace kanodhcpv6 {

namespace {

bool starts_with(const std::string& s, const char* prefix) {
    size_t n = std::strlen(prefix);
    return s.size() >= n && s.compare(0, n, prefix) == 0;
}

void add_rtattr(struct nlmsghdr* nlh, size_t maxlen, int type, const void* data, size_t alen) {
    size_t len = RTA_LENGTH(alen);
    size_t aligned_cur = NLMSG_ALIGN(nlh->nlmsg_len);
    if (aligned_cur + RTA_ALIGN(len) > maxlen) return;
    auto* rta = reinterpret_cast<struct rtattr*>(reinterpret_cast<char*>(nlh) + aligned_cur);
    rta->rta_type = static_cast<unsigned short>(type);
    rta->rta_len = static_cast<unsigned short>(len);
    if (alen > 0 && data != nullptr) {
        std::memcpy(RTA_DATA(rta), data, alen);
    }
    nlh->nlmsg_len = static_cast<uint32_t>(aligned_cur + RTA_ALIGN(len));
}

} // namespace

NetlinkManager::NetlinkManager(std::string ledger_path)
    : ledger_path_(std::move(ledger_path)) {}

NetlinkManager::~NetlinkManager() {
    close_sockets();
}

TransportKind NetlinkManager::classify_interface_name(const std::string& ifname, unsigned int ifi_flags) {
    if (ifname.empty() || (ifi_flags & IFF_LOOPBACK) != 0) {
        return TransportKind::EXCLUDED;
    }
    // Strictly exclude VPNs, CLAT464, Wi-Fi P2P/Direct, tunnels, bridges, and virtual interfaces
    const char* excluded_prefixes[] = {
        "lo", "tun", "tap", "ppp", "wg", "utun", "v4-", "clat", "dummy",
        "sit", "ip6tnl", "ip6gre", "p2p", "aware", "nan", "wifi-aware", "wifi_aware",
        "wlan_p2p", "softap", "ap", "swlan_ap", "ovnet",
        "docker", "veth", "br-", "virbr", "ifb", "epdg", "ims", "oem"
    };
    for (const char* p : excluded_prefixes) {
        if (starts_with(ifname, p)) {
            return TransportKind::EXCLUDED;
        }
    }
    if ((ifi_flags & IFF_POINTOPOINT) != 0 &&
        !starts_with(ifname, "rmnet") && !starts_with(ifname, "ccmni") && !starts_with(ifname, "wwan")) {
        return TransportKind::EXCLUDED;
    }

    if (starts_with(ifname, "wlan") || starts_with(ifname, "swlan") || starts_with(ifname, "wifi")) {
        return TransportKind::WIFI;
    }
    if (starts_with(ifname, "eth") || starts_with(ifname, "usb") || starts_with(ifname, "rndis") ||
        starts_with(ifname, "ncm") || starts_with(ifname, "enx") || starts_with(ifname, "enp")) {
        return TransportKind::ETHERNET;
    }
    if (starts_with(ifname, "rmnet") || starts_with(ifname, "ccmni") ||
        starts_with(ifname, "wwan") || starts_with(ifname, "seth_w")) {
        return TransportKind::CELLULAR;
    }
    return TransportKind::OTHER;
}

const char* NetlinkManager::transport_kind_name(TransportKind kind) {
    switch (kind) {
        case TransportKind::EXCLUDED: return "EXCLUDED";
        case TransportKind::WIFI: return "WIFI";
        case TransportKind::ETHERNET: return "ETHERNET";
        case TransportKind::CELLULAR: return "CELLULAR";
        case TransportKind::OTHER: return "OTHER";
    }
    return "OTHER";
}

bool NetlinkManager::open_sockets() {
    close_sockets();

    event_fd_ = socket(AF_NETLINK, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (event_fd_ < 0) return false;

    int rcvbuf = 256 * 1024;
    setsockopt(event_fd_, SOL_SOCKET, SO_RCVBUF, &rcvbuf, sizeof(rcvbuf));

    struct sockaddr_nl addr {};
    addr.nl_family = AF_NETLINK;
    addr.nl_groups = RTMGRP_LINK | RTMGRP_IPV6_IFADDR;
    if (bind(event_fd_, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        close_sockets();
        return false;
    }

    req_fd_ = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE);
    if (req_fd_ < 0) {
        close_sockets();
        return false;
    }
    struct sockaddr_nl req_addr {};
    req_addr.nl_family = AF_NETLINK;
    if (bind(req_fd_, reinterpret_cast<struct sockaddr*>(&req_addr), sizeof(req_addr)) < 0) {
        close_sockets();
        return false;
    }

    return true;
}

void NetlinkManager::close_sockets() {
    if (event_fd_ >= 0) {
        close(event_fd_);
        event_fd_ = -1;
    }
    if (req_fd_ >= 0) {
        close(req_fd_);
        req_fd_ = -1;
    }
}

bool NetlinkManager::drain_events() {
    if (event_fd_ < 0) return false;
    bool relevant = false;
    alignas(4) char buf[16384];

    while (true) {
        ssize_t n = recv(event_fd_, buf, sizeof(buf), MSG_DONTWAIT);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }
        auto* nlh = reinterpret_cast<struct nlmsghdr*>(buf);
        size_t rem = static_cast<size_t>(n);
        for (; NLMSG_OK(nlh, rem); nlh = NLMSG_NEXT(nlh, rem)) {
            if (nlh->nlmsg_type == RTM_NEWLINK || nlh->nlmsg_type == RTM_DELLINK ||
                nlh->nlmsg_type == RTM_NEWADDR || nlh->nlmsg_type == RTM_DELADDR) {
                relevant = true;
            }
        }
    }
    return relevant;
}

std::map<int, KernelInterfaceSnapshot> NetlinkManager::query_interfaces() const {
    std::map<int, KernelInterfaceSnapshot> result;
    if (req_fd_ < 0) return result;

    auto send_dump = [&](uint16_t type, uint8_t family) -> bool {
        struct {
            struct nlmsghdr nlh;
            struct rtgenmsg g;
        } req{};
        req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(struct rtgenmsg));
        req.nlh.nlmsg_type = type;
        req.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP;
        req.nlh.nlmsg_seq = ++nl_seq_;
        req.g.rtgen_family = family;
        return send(req_fd_, &req, req.nlh.nlmsg_len, 0) == static_cast<ssize_t>(req.nlh.nlmsg_len);
    };

    alignas(4) char buf[32768];

    // 1. Dump Links
    if (send_dump(RTM_GETLINK, AF_UNSPEC)) {
        bool done = false;
        while (!done) {
            ssize_t n = recv(req_fd_, buf, sizeof(buf), 0);
            if (n <= 0) break;
            auto* nlh = reinterpret_cast<struct nlmsghdr*>(buf);
            size_t rem = static_cast<size_t>(n);
            for (; NLMSG_OK(nlh, rem); nlh = NLMSG_NEXT(nlh, rem)) {
                if (nlh->nlmsg_type == NLMSG_DONE) {
                    done = true;
                    break;
                }
                if (nlh->nlmsg_type == NLMSG_ERROR) {
                    done = true;
                    break;
                }
                if (nlh->nlmsg_type == RTM_NEWLINK) {
                    auto* ifi = reinterpret_cast<struct ifinfomsg*>(NLMSG_DATA(nlh));
                    KernelInterfaceSnapshot snap;
                    snap.ifindex = ifi->ifi_index;
                    snap.is_up_running = ((ifi->ifi_flags & IFF_UP) != 0) && ((ifi->ifi_flags & IFF_RUNNING) != 0);

                    struct rtattr* rta = IFLA_RTA(ifi);
                    size_t rta_len = IFLA_PAYLOAD(nlh);
                    for (; RTA_OK(rta, rta_len); rta = RTA_NEXT(rta, rta_len)) {
                        if (rta->rta_type == IFLA_IFNAME) {
                            snap.ifname.assign(reinterpret_cast<const char*>(RTA_DATA(rta)));
                        } else if (rta->rta_type == IFLA_ADDRESS && RTA_PAYLOAD(rta) == 6) {
                            std::memcpy(snap.mac.data(), RTA_DATA(rta), 6);
                        }
                    }
                    snap.transport = classify_interface_name(snap.ifname, ifi->ifi_flags);
                    result[snap.ifindex] = std::move(snap);
                }
            }
        }
    }

    // 2. Dump IPv6 Addresses
    if (send_dump(RTM_GETADDR, AF_INET6)) {
        bool done = false;
        while (!done) {
            ssize_t n = recv(req_fd_, buf, sizeof(buf), 0);
            if (n <= 0) break;
            auto* nlh = reinterpret_cast<struct nlmsghdr*>(buf);
            size_t rem = static_cast<size_t>(n);
            for (; NLMSG_OK(nlh, rem); nlh = NLMSG_NEXT(nlh, rem)) {
                if (nlh->nlmsg_type == NLMSG_DONE || nlh->nlmsg_type == NLMSG_ERROR) {
                    done = true;
                    break;
                }
                if (nlh->nlmsg_type == RTM_NEWADDR) {
                    auto* ifa = reinterpret_cast<struct ifaddrmsg*>(NLMSG_DATA(nlh));
                    if (ifa->ifa_family != AF_INET6) continue;
                    auto it = result.find(static_cast<int>(ifa->ifa_index));
                    if (it == result.end()) continue;

                    uint32_t ext_flags = ifa->ifa_flags;
                    std::optional<Ipv6Bytes> parsed_addr;

                    struct rtattr* rta = IFA_RTA(ifa);
                    size_t rta_len = IFA_PAYLOAD(nlh);
                    for (; RTA_OK(rta, rta_len); rta = RTA_NEXT(rta, rta_len)) {
                        if ((rta->rta_type == IFA_ADDRESS || rta->rta_type == IFA_LOCAL) &&
                            RTA_PAYLOAD(rta) == 16) {
                            Ipv6Bytes ip{};
                            std::memcpy(ip.data(), RTA_DATA(rta), 16);
                            parsed_addr = ip;
                        } else if (rta->rta_type == IFA_FLAGS && RTA_PAYLOAD(rta) == 4) {
                            std::memcpy(&ext_flags, RTA_DATA(rta), 4);
                        }
                    }

                    if (!parsed_addr.has_value()) continue;
                    // Ignore tentative (unfinished DAD) or failed-DAD addresses
                    if ((ext_flags & (IFA_F_TENTATIVE | IFA_F_DADFAILED)) != 0) {
                        continue;
                    }

                    const auto& ip = parsed_addr.value();
                    if (is_link_local_ipv6(ip)) {
                        if (!it->second.link_local.has_value()) {
                            it->second.link_local = ip;
                        }
                    } else if (is_global_unicast_ipv6(ip)) {
                        it->second.global_addresses.push_back(ip);
                    }
                }
            }
        }
    }

    return result;
}

bool NetlinkManager::is_managed_address(int ifindex, const Ipv6Bytes& addr) const {
    ManagedAddressRecord probe{ifindex, "", addr};
    return managed_.find(probe) != managed_.end();
}

bool NetlinkManager::send_addr_modify(
    uint16_t nlmsg_type,
    uint16_t nlmsg_flags,
    int ifindex,
    const Ipv6Bytes& addr,
    uint32_t preferred_lft,
    uint32_t valid_lft
) {
    if (req_fd_ < 0 || ifindex <= 0) return false;

    struct {
        struct nlmsghdr nlh;
        struct ifaddrmsg ifa;
        char attrbuf[256];
    } req{};

    req.nlh.nlmsg_len = NLMSG_LENGTH(sizeof(struct ifaddrmsg));
    req.nlh.nlmsg_type = nlmsg_type;
    req.nlh.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK | nlmsg_flags;
    req.nlh.nlmsg_seq = ++nl_seq_;

    req.ifa.ifa_family = AF_INET6;
    req.ifa.ifa_prefixlen = 128;
    req.ifa.ifa_scope = RT_SCOPE_UNIVERSE;
    req.ifa.ifa_index = static_cast<unsigned int>(ifindex);

    add_rtattr(&req.nlh, sizeof(req), IFA_LOCAL, addr.data(), addr.size());
    add_rtattr(&req.nlh, sizeof(req), IFA_ADDRESS, addr.data(), addr.size());

    if (nlmsg_type == RTM_NEWADDR) {
        struct ifa_cacheinfo ci {};
        ci.ifa_prefered = preferred_lft;
        ci.ifa_valid = valid_lft;
        add_rtattr(&req.nlh, sizeof(req), IFA_CACHEINFO, &ci, sizeof(ci));

        uint32_t flags = IFA_F_NOPREFIXROUTE;
        add_rtattr(&req.nlh, sizeof(req), IFA_FLAGS, &flags, sizeof(flags));
    }

    if (send(req_fd_, &req, req.nlh.nlmsg_len, 0) != static_cast<ssize_t>(req.nlh.nlmsg_len)) {
        return false;
    }

    alignas(4) char resp[4096];
    ssize_t n = recv(req_fd_, resp, sizeof(resp), 0);
    if (n < static_cast<ssize_t>(sizeof(struct nlmsghdr))) return false;
    auto* rnlh = reinterpret_cast<struct nlmsghdr*>(resp);
    if (rnlh->nlmsg_type == NLMSG_ERROR && rnlh->nlmsg_len >= NLMSG_LENGTH(sizeof(struct nlmsgerr))) {
        auto* err = reinterpret_cast<struct nlmsgerr*>(NLMSG_DATA(rnlh));
        // error == 0 is ACK; EADDRNOTAVAIL / ENODEV on DELADDR means already gone (safe)
        if (err->error == 0) return true;
        if (nlmsg_type == RTM_DELADDR && (-err->error == EADDRNOTAVAIL || -err->error == ENODEV)) {
            return true;
        }
        return false;
    }
    return true;
}

bool NetlinkManager::install_managed_address(
    int ifindex,
    const std::string& ifname,
    const Ipv6Bytes& addr,
    uint32_t preferred_lft_sec,
    uint32_t valid_lft_sec
) {
    if (valid_lft_sec == 0) return false;
    uint32_t pref = std::min(preferred_lft_sec, valid_lft_sec);
    bool ok = send_addr_modify(
        RTM_NEWADDR,
        NLM_F_CREATE | NLM_F_REPLACE,
        ifindex,
        addr,
        pref,
        valid_lft_sec
    );
    if (ok) {
        managed_.insert(ManagedAddressRecord{ifindex, ifname, addr});
        save_ledger();
    }
    return ok;
}

void NetlinkManager::remove_managed_addresses_for_ifindex(int ifindex) {
    bool changed = false;
    for (auto it = managed_.begin(); it != managed_.end();) {
        if (it->ifindex == ifindex) {
            send_addr_modify(RTM_DELADDR, 0, it->ifindex, it->address, 0, 0);
            it = managed_.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed) save_ledger();
}

void NetlinkManager::remove_all_managed_addresses() {
    for (const auto& rec : managed_) {
        send_addr_modify(RTM_DELADDR, 0, rec.ifindex, rec.address, 0, 0);
    }
    managed_.clear();
    save_ledger();
}

void NetlinkManager::recover_stale_ledger() {
    if (ledger_path_.empty()) return;
    std::ifstream in(ledger_path_);
    if (!in.is_open()) return;

    std::string line;
    while (std::getline(in, line)) {
        std::istringstream iss(line);
        int idx = 0;
        std::string ifname;
        std::string ip_str;
        if (!(iss >> idx >> ifname >> ip_str)) continue;
        auto ip = string_to_ipv6(ip_str);
        if (!ip.has_value()) continue;
        int resolved_idx = static_cast<int>(if_nametoindex(ifname.c_str()));
        int target_idx = resolved_idx > 0 ? resolved_idx : idx;
        if (target_idx > 0) {
            send_addr_modify(RTM_DELADDR, 0, target_idx, ip.value(), 0, 0);
        }
    }
    in.close();
    unlink(ledger_path_.c_str());
}

void NetlinkManager::save_ledger() const {
    if (ledger_path_.empty()) return;
    if (managed_.empty()) {
        unlink(ledger_path_.c_str());
        return;
    }
    std::string tmp_path = ledger_path_ + ".tmp";
    std::ofstream out(tmp_path, std::ios::trunc);
    if (!out.is_open()) return;
    for (const auto& rec : managed_) {
        out << rec.ifindex << " " << rec.ifname << " " << ipv6_to_string(rec.address) << "\n";
    }
    out.close();
    std::rename(tmp_path.c_str(), ledger_path_.c_str());
}

} // namespace kanodhcpv6
