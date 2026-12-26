#pragma once

#include "dhcpv6_protocol.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace kanodhcpv6 {

enum class TransportKind : uint8_t {
    EXCLUDED = 0, // Loopback, VPN tun/wg/ppp, clat, p2p, virtual bridges
    WIFI = 1,
    ETHERNET = 2, // Ethernet & USB RNDIS/NCM tethering
    CELLULAR = 3,
    OTHER = 4,
};

struct KernelInterfaceSnapshot {
    int ifindex = 0;
    std::string ifname;
    TransportKind transport = TransportKind::EXCLUDED;
    bool is_up_running = false;
    MacBytes mac{};
    std::optional<Ipv6Bytes> link_local;
    std::vector<Ipv6Bytes> global_addresses;
};

struct ManagedAddressRecord {
    int ifindex = 0;
    std::string ifname;
    Ipv6Bytes address{};

    bool operator<(const ManagedAddressRecord& other) const {
        if (ifindex != other.ifindex) return ifindex < other.ifindex;
        return address < other.address;
    }
};

class NetlinkManager {
public:
    explicit NetlinkManager(std::string ledger_path);
    ~NetlinkManager();

    bool open_sockets();
    void close_sockets();
    int event_fd() const { return event_fd_; }

    // Drains pending kernel netlink notifications; returns true if link or IPv6 addr state changed.
    bool drain_events();

    // Queries current kernel links & IPv6 addresses atomically.
    std::map<int, KernelInterfaceSnapshot> query_interfaces() const;

    // Installs/updates a /128 IPv6 address with kernel-enforced preferred & valid lifetimes and NOPREFIXROUTE.
    bool install_managed_address(
        int ifindex,
        const std::string& ifname,
        const Ipv6Bytes& addr,
        uint32_t preferred_lft_sec,
        uint32_t valid_lft_sec
    );

    // Removes ONLY addresses installed by KanoDHCPv6 on the specified interface.
    void remove_managed_addresses_for_ifindex(int ifindex);

    // Removes ALL addresses installed by KanoDHCPv6 across all interfaces.
    void remove_all_managed_addresses();

    // Crash-recovery: cleans any leftover addresses recorded in a previous daemon session's ledger.
    void recover_stale_ledger();

    bool is_managed_address(int ifindex, const Ipv6Bytes& addr) const;
    const std::set<ManagedAddressRecord>& managed_records() const { return managed_; }

    static TransportKind classify_interface_name(const std::string& ifname, unsigned int ifi_flags);
    static const char* transport_kind_name(TransportKind kind);

private:
    bool send_addr_modify(uint16_t nlmsg_type, uint16_t nlmsg_flags, int ifindex, const Ipv6Bytes& addr,
                          uint32_t preferred_lft, uint32_t valid_lft);
    void save_ledger() const;

    std::string ledger_path_;
    int event_fd_ = -1;
    int req_fd_ = -1;
    mutable uint32_t nl_seq_ = 1;
    std::set<ManagedAddressRecord> managed_;
};

} // namespace kanodhcpv6
