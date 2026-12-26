#pragma once

#include "dhcpv6_protocol.hpp"
#include "ra_inspector.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kanodhcpv6 {

enum class AcquisitionMode : uint8_t {
    SMART_RA = 0,         // Follow RA M/O flags + optional fallback when no SLAAC prefix
    ALWAYS_STATEFUL = 1,  // Always run stateful IA_NA negotiation
    STATELESS_ONLY = 2,   // Only send INFORMATION-REQUEST for DNS/domain
};

enum class DuidMode : uint8_t {
    UUID_V4 = 0,
    LLT = 1,
    LL = 2,
    PRIVACY_PER_NETWORK = 3,
    CUSTOM_HEX = 4,
};

enum class InterfacePhase : uint8_t {
    IDLE = 0,
    WAIT_LINK_LOCAL = 1,
    PROBING_RA = 2,
    STANDBY_SLAAC = 3,      // Zero-power passive standby: SLAAC/RDNSS already sufficient
    SOLICITING = 4,
    REQUESTING = 5,
    STATELESS_INFO = 6,
    BOUND = 7,              // Zero-CPU epoll/timerfd sleep until T1
    STATELESS_BOUND = 8,    // Zero-CPU sleep until Information Refresh Time
    RENEWING = 9,
    REBINDING = 10,
    DORMANT_NO_IPV6 = 11,   // Zero-power sleep: IPv4-only link (no RA observed)
    DORMANT_NO_SERVER = 12, // Zero-power sleep: bounded Solicit completed without server response
};

struct PolicySettings {
    bool enabled = true;
    AcquisitionMode mode = AcquisitionMode::SMART_RA;
    bool fallback_when_missing_slaac = true;
    bool enable_wifi = true;
    bool enable_ethernet = true;
    bool enable_cellular = false;
    bool rapid_commit = true;
    bool request_prefix_delegation = false;
    bool firewall_guard = true;
    bool enable_logs = false;
    uint32_t max_solicit_attempts = 5;
    DuidMode duid_mode = DuidMode::UUID_V4;
    std::vector<uint8_t> base_duid;
    std::vector<uint8_t> privacy_seed;
};

struct ActiveLease {
    std::vector<IaAddress> addresses;
    std::vector<IaPrefix> prefixes;
    std::vector<Ipv6Bytes> dns_servers;
    std::vector<std::string> domain_list;
    std::vector<Ipv6Bytes> ntp_servers;
    std::vector<uint8_t> server_duid;
    uint8_t server_preference = 0;
    uint32_t t1_sec = 0;
    uint32_t t2_sec = 0;
    uint64_t bound_at_ms = 0;
    uint64_t t1_deadline_ms = 0;
    uint64_t t2_deadline_ms = 0;
    uint64_t valid_deadline_ms = 0;
};

struct EngineEffects {
    bool send_router_solicitation = false;
    std::optional<std::vector<uint8_t>> outbound_dhcpv6;
    bool apply_lease = false;
    bool clear_lease = false;
    std::vector<std::string> logs;
};

class InterfaceStateMachine {
public:
    InterfaceStateMachine(int ifindex, std::string ifname, MacBytes mac);

    void update_link_state(
        bool is_up_running,
        std::optional<Ipv6Bytes> link_local_addr,
        bool has_external_global_slaac,
        uint64_t now_ms,
        const PolicySettings& policy,
        EngineEffects& effects
    );

    void on_router_advertisement(
        const RouterAdvertisementInfo& ra,
        uint64_t now_ms,
        const PolicySettings& policy,
        EngineEffects& effects
    );

    void on_dhcpv6_packet(
        const Dhcpv6Message& msg,
        uint64_t now_ms,
        const PolicySettings& policy,
        EngineEffects& effects
    );

    void on_timer(
        uint64_t now_ms,
        const PolicySettings& policy,
        EngineEffects& effects
    );

    void manual_renew(
        uint64_t now_ms,
        const PolicySettings& policy,
        EngineEffects& effects
    );

    void manual_probe_ra(
        uint64_t now_ms,
        const PolicySettings& policy,
        EngineEffects& effects
    );

    void release_and_reset(
        uint64_t now_ms,
        EngineEffects& effects
    );

    int ifindex() const { return ifindex_; }
    const std::string& ifname() const { return ifname_; }
    const MacBytes& mac() const { return mac_; }
    InterfacePhase phase() const { return phase_; }
    uint64_t next_deadline_ms() const { return next_deadline_ms_; }
    const std::optional<Ipv6Bytes>& link_local() const { return link_local_; }
    const std::optional<RouterAdvertisementInfo>& last_ra() const { return last_ra_; }
    const ActiveLease& lease() const { return lease_; }
    const std::vector<uint8_t>& active_duid() const { return active_duid_; }
    uint64_t tx_packets() const { return tx_packets_; }
    uint64_t rx_packets() const { return rx_packets_; }
    bool has_bound_lease() const {
        return (phase_ == InterfacePhase::BOUND ||
                phase_ == InterfacePhase::RENEWING ||
                phase_ == InterfacePhase::REBINDING ||
                phase_ == InterfacePhase::STATELESS_BOUND) &&
               (!lease_.addresses.empty() || !lease_.prefixes.empty() || !lease_.dns_servers.empty());
    }

    static const char* phase_name(InterfacePhase p);

private:
    void start_entry_flow(uint64_t now_ms, const PolicySettings& policy, EngineEffects& effects);
    void begin_ra_probe(uint64_t now_ms, const PolicySettings& policy, EngineEffects& effects);
    void evaluate_ra_decision(uint64_t now_ms, const PolicySettings& policy, EngineEffects& effects);
    void begin_solicit(uint64_t now_ms, const PolicySettings& policy, EngineEffects& effects);
    void begin_request_from_offer(const Dhcpv6Message& offer, uint64_t now_ms, const PolicySettings& policy, EngineEffects& effects);
    void begin_stateless_info(uint64_t now_ms, const PolicySettings& policy, EngineEffects& effects);
    void begin_renew(uint64_t now_ms, const PolicySettings& policy, EngineEffects& effects);
    void begin_rebind(uint64_t now_ms, const PolicySettings& policy, EngineEffects& effects);
    void commit_reply(const Dhcpv6Message& reply, uint64_t now_ms, const PolicySettings& policy, EngineEffects& effects);

    void send_current_transaction_packet(uint64_t now_ms, const PolicySettings& policy, EngineEffects& effects);
    uint64_t compute_jittered_rt_ms(uint64_t base_ms, uint64_t max_ms, bool first_attempt);
    void refresh_active_duid(const PolicySettings& policy);
    uint16_t elapsed_centiseconds(uint64_t now_ms) const;

    int ifindex_;
    std::string ifname_;
    MacBytes mac_{};
    uint32_t iaid_ = 1;

    bool link_up_ = false;
    std::optional<Ipv6Bytes> link_local_;
    bool has_external_slaac_ = false;

    InterfacePhase phase_ = InterfacePhase::IDLE;
    uint64_t next_deadline_ms_ = 0; // 0 means ZERO wakeup (true 0-CPU sleep!)

    std::optional<RouterAdvertisementInfo> last_ra_;
    uint32_t ra_attempts_ = 0;

    uint32_t current_xid_ = 0;
    uint64_t txn_started_ms_ = 0;
    uint64_t current_rt_ms_ = 1000;
    uint32_t txn_attempts_ = 0;
    uint32_t sol_max_rt_sec_ = 120;
    uint32_t inf_max_rt_sec_ = 120;

    std::optional<Dhcpv6Message> best_advertise_;
    ActiveLease lease_;
    std::vector<uint8_t> active_duid_;

    uint64_t tx_packets_ = 0;
    uint64_t rx_packets_ = 0;
    uint64_t rng_state_ = 0x853c49e6748fea9bULL;
};

} // namespace kanodhcpv6
