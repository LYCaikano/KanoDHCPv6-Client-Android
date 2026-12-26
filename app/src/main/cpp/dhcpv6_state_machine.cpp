#include "dhcpv6_state_machine.hpp"

#include <algorithm>
#include <ctime>

namespace kanodhcpv6 {

namespace {

constexpr uint64_t kRaProbeIntervalMs = 900;
constexpr uint32_t kMaxRaProbes = 2;
constexpr uint64_t kSlaacGraceWaitMs = 1100;

// RFC 8415 Section 7.6 timing constants
constexpr uint64_t kSolTimeoutMs = 1000;
constexpr uint64_t kReqTimeoutMs = 1000;
constexpr uint64_t kReqMaxRtMs = 30000;
constexpr uint32_t kReqMaxRc = 6;
constexpr uint64_t kRenTimeoutMs = 10000;
constexpr uint64_t kRenMaxRtMs = 600000;
constexpr uint64_t kRebTimeoutMs = 10000;
constexpr uint64_t kRebMaxRtMs = 600000;
constexpr uint64_t kInfTimeoutMs = 1000;

// Minimum floor against misconfigured campus routers sending 5-second T1s that would drain battery
constexpr uint32_t kMinSafeT1Sec = 60;
constexpr uint32_t kDefaultRefreshSec = 86400; // 24 hours for stateless options

bool has_usable_addresses(const Dhcpv6Message& m) {
    for (const auto& ia : m.ia_na_list) {
        if (ia.status != DhcpStatus::SUCCESS) continue;
        for (const auto& a : ia.addresses) {
            if (a.status == DhcpStatus::SUCCESS && a.valid_lifetime > 0) return true;
        }
    }
    return false;
}

bool has_usable_prefixes(const Dhcpv6Message& m) {
    for (const auto& pd : m.ia_pd_list) {
        if (pd.status != DhcpStatus::SUCCESS) continue;
        for (const auto& p : pd.prefixes) {
            if (p.status == DhcpStatus::SUCCESS && p.valid_lifetime > 0) return true;
        }
    }
    return false;
}

} // namespace

InterfaceStateMachine::InterfaceStateMachine(int ifindex, std::string ifname, MacBytes mac)
    : ifindex_(ifindex),
      ifname_(std::move(ifname)),
      mac_(mac),
      iaid_(compute_iaid_for_mac(mac)) {
    rng_state_ ^= (static_cast<uint64_t>(ifindex) << 32) ^ iaid_;
}

const char* InterfaceStateMachine::phase_name(InterfacePhase p) {
    switch (p) {
        case InterfacePhase::IDLE: return "IDLE";
        case InterfacePhase::WAIT_LINK_LOCAL: return "WAIT_LINK_LOCAL";
        case InterfacePhase::PROBING_RA: return "PROBING_RA";
        case InterfacePhase::STANDBY_SLAAC: return "STANDBY_SLAAC";
        case InterfacePhase::SOLICITING: return "SOLICITING";
        case InterfacePhase::REQUESTING: return "REQUESTING";
        case InterfacePhase::STATELESS_INFO: return "STATELESS_INFO";
        case InterfacePhase::BOUND: return "BOUND";
        case InterfacePhase::STATELESS_BOUND: return "STATELESS_BOUND";
        case InterfacePhase::RENEWING: return "RENEWING";
        case InterfacePhase::REBINDING: return "REBINDING";
        case InterfacePhase::DORMANT_NO_IPV6: return "DORMANT_NO_IPV6";
        case InterfacePhase::DORMANT_NO_SERVER: return "DORMANT_NO_SERVER";
    }
    return "UNKNOWN";
}

uint64_t InterfaceStateMachine::compute_jittered_rt_ms(uint64_t base_ms, uint64_t max_ms, bool first_attempt) {
    // Fast xorshift64* PRNG for RFC 8415 RAND in [-0.09, +0.09] (strictly > 1.0s on first Solicit when needed)
    rng_state_ ^= rng_state_ >> 12;
    rng_state_ ^= rng_state_ << 25;
    rng_state_ ^= rng_state_ >> 27;
    uint64_t r = rng_state_ * 0x2545F4914F6CDD1DULL;

    int64_t permille = first_attempt
        ? static_cast<int64_t>(10 + (r % 90))            // +1% .. +9.9% per RFC 8415 Section 18.2.1 first Solicit
        : static_cast<int64_t>((r % 181)) - 90;          // -9% .. +9%

    uint64_t candidate = first_attempt ? base_ms : (base_ms * 2);
    int64_t jitter = (static_cast<int64_t>(candidate) * permille) / 1000;
    uint64_t rt = static_cast<uint64_t>(std::max<int64_t>(500, static_cast<int64_t>(candidate) + jitter));

    if (max_ms > 0 && rt > max_ms) {
        int64_t max_jitter = (static_cast<int64_t>(max_ms) * permille) / 1000;
        rt = static_cast<uint64_t>(std::max<int64_t>(1000, static_cast<int64_t>(max_ms) + max_jitter));
    }
    return rt;
}

void InterfaceStateMachine::refresh_active_duid(const PolicySettings& policy) {
    switch (policy.duid_mode) {
        case DuidMode::PRIVACY_PER_NETWORK: {
            std::string net_key = ifname_;
            if (last_ra_.has_value()) {
                net_key += ":" + last_ra_->router_identity_key();
            }
            const auto& seed = !policy.privacy_seed.empty() ? policy.privacy_seed : policy.base_duid;
            active_duid_ = derive_privacy_network_duid(seed, net_key);
            break;
        }
        case DuidMode::LLT:
            if (!policy.base_duid.empty()) {
                active_duid_ = policy.base_duid;
            } else {
                active_duid_ = generate_duid_llt(mac_, static_cast<uint64_t>(std::time(nullptr)));
            }
            break;
        case DuidMode::LL:
            active_duid_ = generate_duid_ll(mac_);
            break;
        case DuidMode::UUID_V4:
        case DuidMode::CUSTOM_HEX:
        default:
            active_duid_ = !policy.base_duid.empty() ? policy.base_duid : generate_duid_uuid();
            break;
    }
}

uint16_t InterfaceStateMachine::elapsed_centiseconds(uint64_t now_ms) const {
    if (now_ms <= txn_started_ms_) return 0;
    uint64_t cs = (now_ms - txn_started_ms_) / 10;
    return cs > 0xFFFFULL ? 0xFFFFU : static_cast<uint16_t>(cs);
}

void InterfaceStateMachine::update_link_state(
    bool is_up_running,
    std::optional<Ipv6Bytes> link_local_addr,
    bool has_external_global_slaac,
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    bool was_up = link_up_;
    auto prev_ll = link_local_;
    link_up_ = is_up_running;
    link_local_ = link_local_addr;
    has_external_slaac_ = has_external_global_slaac;

    if (!policy.enabled || !link_up_) {
        if (was_up || phase_ != InterfacePhase::IDLE) {
            if (!lease_.addresses.empty() || !lease_.dns_servers.empty()) {
                effects.clear_lease = true;
            }
            lease_ = ActiveLease{};
            last_ra_.reset();
            best_advertise_.reset();
            phase_ = InterfacePhase::IDLE;
            next_deadline_ms_ = 0;
            effects.logs.push_back("[" + ifname_ + "] Link down or disabled -> cleaned state & 0-CPU IDLE");
        }
        return;
    }

    if (!link_local_.has_value()) {
        if (phase_ != InterfacePhase::WAIT_LINK_LOCAL) {
            phase_ = InterfacePhase::WAIT_LINK_LOCAL;
            next_deadline_ms_ = 0; // Wait purely on NETLINK_ROUTE RTM_NEWADDR event (0 polling!)
            effects.logs.push_back("[" + ifname_ + "] Waiting for non-tentative fe80:: link-local address");
        }
        return;
    }

    // Link just came up with a ready non-tentative link-local address, or link-local changed
    if (!was_up || !prev_ll.has_value() || prev_ll.value() != link_local_.value() ||
        phase_ == InterfacePhase::IDLE || phase_ == InterfacePhase::WAIT_LINK_LOCAL) {
        start_entry_flow(now_ms, policy, effects);
    }
}

void InterfaceStateMachine::start_entry_flow(
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    refresh_active_duid(policy);
    best_advertise_.reset();

    if (policy.mode == AcquisitionMode::ALWAYS_STATEFUL) {
        begin_solicit(now_ms, policy, effects);
    } else if (policy.mode == AcquisitionMode::STATELESS_ONLY) {
        begin_stateless_info(now_ms, policy, effects);
    } else {
        begin_ra_probe(now_ms, policy, effects);
    }
}

void InterfaceStateMachine::begin_ra_probe(
    uint64_t now_ms,
    const PolicySettings& /*policy*/,
    EngineEffects& effects
) {
    phase_ = InterfacePhase::PROBING_RA;
    ra_attempts_ = 1;
    effects.send_router_solicitation = true;
    next_deadline_ms_ = now_ms + kRaProbeIntervalMs;
    effects.logs.push_back("[" + ifname_ + "] Probing ICMPv6 Router Advertisement (M/O/A flags)...");
}

void InterfaceStateMachine::on_router_advertisement(
    const RouterAdvertisementInfo& ra,
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    bool router_changed = !last_ra_.has_value() ||
                          last_ra_->router_identity_key() != ra.router_identity_key() ||
                          last_ra_->managed_flag != ra.managed_flag ||
                          last_ra_->other_flag != ra.other_flag;
    last_ra_ = ra;

    if (!policy.enabled || !link_up_ || !link_local_.has_value()) return;

    if (policy.duid_mode == DuidMode::PRIVACY_PER_NETWORK && router_changed) {
        refresh_active_duid(policy);
    }

    if (phase_ == InterfacePhase::PROBING_RA ||
        phase_ == InterfacePhase::DORMANT_NO_IPV6 ||
        (router_changed && (phase_ == InterfacePhase::STANDBY_SLAAC || phase_ == InterfacePhase::DORMANT_NO_SERVER))) {
        effects.logs.push_back(
            "[" + ifname_ + "] RA from " + ipv6_to_string(ra.router_address) +
            " [M=" + (ra.managed_flag ? "1" : "0") +
            " O=" + (ra.other_flag ? "1" : "0") +
            " A=" + (ra.has_slaac_prefix() ? "1" : "0") +
            " RDNSS=" + std::to_string(ra.rdnss_servers.size()) + "]"
        );
        if (policy.mode == AcquisitionMode::SMART_RA) {
            evaluate_ra_decision(now_ms, policy, effects);
        }
    }
}

void InterfaceStateMachine::evaluate_ra_decision(
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    if (!last_ra_.has_value()) {
        if (has_external_slaac_) {
            phase_ = InterfacePhase::STANDBY_SLAAC;
            next_deadline_ms_ = 0;
            effects.logs.push_back("[" + ifname_ + "] Global SLAAC present (no RA reply) -> 0-power STANDBY_SLAAC");
            return;
        }
        if (policy.fallback_when_missing_slaac) {
            effects.logs.push_back(
                "[" + ifname_ + "] No solicited RA reply on active link -> probing bounded DHCPv6 fallback"
            );
            begin_solicit(now_ms, policy, effects);
            return;
        }
        phase_ = InterfacePhase::DORMANT_NO_IPV6;
        next_deadline_ms_ = 0; // Zero wakeups on IPv4-only networks!
        effects.logs.push_back("[" + ifname_ + "] No IPv6 RA detected -> entering 0-power DORMANT_NO_IPV6");
        return;
    }

    const auto& ra = last_ra_.value();
    if (ra.managed_flag) {
        begin_solicit(now_ms, policy, effects);
        return;
    }

    bool slaac_ok = ra.has_slaac_prefix() || has_external_slaac_;
    if (!slaac_ok && policy.fallback_when_missing_slaac) {
        effects.logs.push_back(
            "[" + ifname_ + "] RA has M=0 and no SLAAC prefix (A=0) -> probing stateful DHCPv6 fallback"
        );
        begin_solicit(now_ms, policy, effects);
        return;
    }

    if (ra.other_flag) {
        begin_stateless_info(now_ms, policy, effects);
        return;
    }

    // M=0, O=0, SLAAC works -> enter zero-power standby!
    if (!lease_.addresses.empty() || !lease_.dns_servers.empty()) {
        effects.clear_lease = true;
        lease_ = ActiveLease{};
    }
    phase_ = InterfacePhase::STANDBY_SLAAC;
    next_deadline_ms_ = 0; // ZERO timers running!
    effects.logs.push_back("[" + ifname_ + "] SLAAC sufficient (M=0, O=0, A=1) -> 0-power STANDBY_SLAAC");
}

void InterfaceStateMachine::begin_solicit(
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    refresh_active_duid(policy);
    phase_ = InterfacePhase::SOLICITING;
    current_xid_ = generate_transaction_id();
    txn_started_ms_ = now_ms;
    txn_attempts_ = 0;
    best_advertise_.reset();
    send_current_transaction_packet(now_ms, policy, effects);
}

void InterfaceStateMachine::begin_request_from_offer(
    const Dhcpv6Message& offer,
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    phase_ = InterfacePhase::REQUESTING;
    current_xid_ = generate_transaction_id();
    txn_started_ms_ = now_ms;
    txn_attempts_ = 0;

    lease_.server_duid = offer.server_duid;
    lease_.server_preference = offer.preference;
    lease_.addresses.clear();
    for (const auto& ia : offer.ia_na_list) {
        for (const auto& a : ia.addresses) {
            if (a.status == DhcpStatus::SUCCESS && a.valid_lifetime > 0) {
                lease_.addresses.push_back(a);
            }
        }
    }
    lease_.prefixes.clear();
    for (const auto& pd : offer.ia_pd_list) {
        for (const auto& p : pd.prefixes) {
            if (p.status == DhcpStatus::SUCCESS && p.valid_lifetime > 0) {
                lease_.prefixes.push_back(p);
            }
        }
    }

    send_current_transaction_packet(now_ms, policy, effects);
}

void InterfaceStateMachine::begin_stateless_info(
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    refresh_active_duid(policy);
    phase_ = InterfacePhase::STATELESS_INFO;
    current_xid_ = generate_transaction_id();
    txn_started_ms_ = now_ms;
    txn_attempts_ = 0;
    send_current_transaction_packet(now_ms, policy, effects);
}

void InterfaceStateMachine::begin_renew(
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    phase_ = InterfacePhase::RENEWING;
    current_xid_ = generate_transaction_id();
    txn_started_ms_ = now_ms;
    txn_attempts_ = 0;
    effects.logs.push_back("[" + ifname_ + "] T1 reached -> starting DHCPv6 RENEW");
    send_current_transaction_packet(now_ms, policy, effects);
}

void InterfaceStateMachine::begin_rebind(
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    phase_ = InterfacePhase::REBINDING;
    current_xid_ = generate_transaction_id();
    txn_started_ms_ = now_ms;
    txn_attempts_ = 0;
    effects.logs.push_back("[" + ifname_ + "] T2 reached -> starting DHCPv6 REBIND");
    send_current_transaction_packet(now_ms, policy, effects);
}

void InterfaceStateMachine::send_current_transaction_packet(
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    RequestBuildParams params;
    params.transaction_id = current_xid_;
    params.client_duid = active_duid_;
    params.server_duid = lease_.server_duid;
    params.iaid = iaid_;
    params.elapsed_centisec = elapsed_centiseconds(now_ms);
    params.request_ia_na = (policy.mode != AcquisitionMode::STATELESS_ONLY);
    params.request_ia_pd = policy.request_prefix_delegation && params.request_ia_na;
    params.rapid_commit = policy.rapid_commit;
    params.addresses = lease_.addresses;
    params.prefixes = lease_.prefixes;

    bool first = (txn_attempts_ == 0);
    ++txn_attempts_;

    switch (phase_) {
        case InterfacePhase::SOLICITING:
            params.addresses.clear();
            params.prefixes.clear();
            effects.outbound_dhcpv6 = build_solicit(params);
            current_rt_ms_ = compute_jittered_rt_ms(
                first ? kSolTimeoutMs : current_rt_ms_,
                static_cast<uint64_t>(sol_max_rt_sec_) * 1000ULL,
                first
            );
            next_deadline_ms_ = now_ms + current_rt_ms_;
            ++tx_packets_;
            effects.logs.push_back(
                "[" + ifname_ + "] TX SOLICIT #" + std::to_string(txn_attempts_) +
                " (timeout " + std::to_string(current_rt_ms_) + "ms)"
            );
            break;

        case InterfacePhase::REQUESTING:
            effects.outbound_dhcpv6 = build_request(params);
            current_rt_ms_ = compute_jittered_rt_ms(
                first ? kReqTimeoutMs : current_rt_ms_,
                kReqMaxRtMs,
                first
            );
            next_deadline_ms_ = now_ms + current_rt_ms_;
            ++tx_packets_;
            effects.logs.push_back("[" + ifname_ + "] TX REQUEST #" + std::to_string(txn_attempts_));
            break;

        case InterfacePhase::STATELESS_INFO:
            effects.outbound_dhcpv6 = build_information_request(params);
            current_rt_ms_ = compute_jittered_rt_ms(
                first ? kInfTimeoutMs : current_rt_ms_,
                static_cast<uint64_t>(inf_max_rt_sec_) * 1000ULL,
                first
            );
            next_deadline_ms_ = now_ms + current_rt_ms_;
            ++tx_packets_;
            effects.logs.push_back("[" + ifname_ + "] TX INFORMATION-REQUEST #" + std::to_string(txn_attempts_));
            break;

        case InterfacePhase::RENEWING: {
            effects.outbound_dhcpv6 = build_renew(params);
            current_rt_ms_ = compute_jittered_rt_ms(
                first ? kRenTimeoutMs : current_rt_ms_,
                kRenMaxRtMs,
                first
            );
            uint64_t candidate_deadline = now_ms + current_rt_ms_;
            next_deadline_ms_ = (lease_.t2_deadline_ms > now_ms && candidate_deadline > lease_.t2_deadline_ms)
                ? lease_.t2_deadline_ms
                : candidate_deadline;
            ++tx_packets_;
            effects.logs.push_back("[" + ifname_ + "] TX RENEW #" + std::to_string(txn_attempts_));
            break;
        }

        case InterfacePhase::REBINDING: {
            effects.outbound_dhcpv6 = build_rebind(params);
            current_rt_ms_ = compute_jittered_rt_ms(
                first ? kRebTimeoutMs : current_rt_ms_,
                kRebMaxRtMs,
                first
            );
            uint64_t candidate_deadline = now_ms + current_rt_ms_;
            next_deadline_ms_ = (lease_.valid_deadline_ms > now_ms && candidate_deadline > lease_.valid_deadline_ms)
                ? lease_.valid_deadline_ms
                : candidate_deadline;
            ++tx_packets_;
            effects.logs.push_back("[" + ifname_ + "] TX REBIND #" + std::to_string(txn_attempts_));
            break;
        }

        default:
            break;
    }
}

void InterfaceStateMachine::on_dhcpv6_packet(
    const Dhcpv6Message& msg,
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    if (msg.transaction_id != current_xid_) {
        return;
    }
    if (!msg.client_duid.empty() && !active_duid_.empty() && msg.client_duid != active_duid_) {
        return;
    }
    ++rx_packets_;

    if (msg.sol_max_rt.has_value()) sol_max_rt_sec_ = msg.sol_max_rt.value();
    if (msg.inf_max_rt.has_value()) inf_max_rt_sec_ = msg.inf_max_rt.value();

    if (phase_ == InterfacePhase::SOLICITING) {
        // Rapid Commit direct REPLY
        if (msg.msg_type == MsgType::REPLY && policy.rapid_commit && msg.rapid_commit &&
            msg.status_code == DhcpStatus::SUCCESS &&
            (has_usable_addresses(msg) || has_usable_prefixes(msg))) {
            effects.logs.push_back("[" + ifname_ + "] RX Rapid-Commit REPLY");
            commit_reply(msg, now_ms, policy, effects);
            return;
        }

        if (msg.msg_type == MsgType::ADVERTISE && !msg.server_duid.empty() &&
            msg.status_code == DhcpStatus::SUCCESS &&
            (has_usable_addresses(msg) || has_usable_prefixes(msg))) {
            effects.logs.push_back(
                "[" + ifname_ + "] RX ADVERTISE (pref=" + std::to_string(msg.preference) + ")"
            );

            bool better = !best_advertise_.has_value() ||
                          msg.preference > best_advertise_->preference ||
                          (msg.preference == best_advertise_->preference &&
                           msg.dns_servers.size() > best_advertise_->dns_servers.size());
            if (better) {
                best_advertise_ = msg;
            }

            // RFC 8415 Section 18.2.1: select immediately if preference == 255 or after first RT
            if ((msg.has_preference && msg.preference == 255) || txn_attempts_ > 1) {
                begin_request_from_offer(best_advertise_.value(), now_ms, policy, effects);
            }
        }
        return;
    }

    if (msg.msg_type != MsgType::REPLY) {
        return;
    }

    if (phase_ == InterfacePhase::STATELESS_INFO) {
        if (msg.status_code == DhcpStatus::SUCCESS) {
            lease_ = ActiveLease{};
            lease_.server_duid = msg.server_duid;
            lease_.dns_servers = msg.dns_servers;
            lease_.domain_list = msg.domain_list;
            lease_.ntp_servers = msg.ntp_servers;
            lease_.bound_at_ms = now_ms;
            uint32_t refresh_sec = msg.info_refresh_time.value_or(kDefaultRefreshSec);
            lease_.t1_sec = refresh_sec;
            lease_.t1_deadline_ms = now_ms + static_cast<uint64_t>(refresh_sec) * 1000ULL;

            phase_ = InterfacePhase::STATELESS_BOUND;
            next_deadline_ms_ = lease_.t1_deadline_ms; // Sleep 24h in kernel timerfd with 0 CPU!
            effects.apply_lease = true;
            effects.logs.push_back(
                "[" + ifname_ + "] Stateless DHCPv6 complete (" +
                std::to_string(lease_.dns_servers.size()) + " DNS servers, refresh in " +
                std::to_string(refresh_sec) + "s)"
            );
        }
        return;
    }

    if (phase_ == InterfacePhase::REQUESTING ||
        phase_ == InterfacePhase::RENEWING ||
        phase_ == InterfacePhase::REBINDING) {
        // RFC 8415 Section 18.2.10.1 error handling
        bool has_nobinding = (msg.status_code == DhcpStatus::NO_BINDING);
        bool has_notonlink = (msg.status_code == DhcpStatus::NOT_ON_LINK);
        for (const auto& ia : msg.ia_na_list) {
            if (ia.status == DhcpStatus::NO_BINDING) has_nobinding = true;
            if (ia.status == DhcpStatus::NOT_ON_LINK) has_notonlink = true;
        }

        if (has_notonlink) {
            effects.logs.push_back("[" + ifname_ + "] Server reported NotOnLink -> restarting SOLICIT");
            begin_solicit(now_ms, policy, effects);
            return;
        }
        if (has_nobinding && (phase_ == InterfacePhase::RENEWING || phase_ == InterfacePhase::REBINDING)) {
            effects.logs.push_back("[" + ifname_ + "] Server reported NoBinding -> sending REQUEST");
            phase_ = InterfacePhase::REQUESTING;
            current_xid_ = generate_transaction_id();
            txn_started_ms_ = now_ms;
            txn_attempts_ = 0;
            send_current_transaction_packet(now_ms, policy, effects);
            return;
        }

        if (msg.status_code == DhcpStatus::SUCCESS &&
            (has_usable_addresses(msg) || has_usable_prefixes(msg))) {
            commit_reply(msg, now_ms, policy, effects);
        }
    }
}

void InterfaceStateMachine::commit_reply(
    const Dhcpv6Message& reply,
    uint64_t now_ms,
    const PolicySettings& /*policy*/,
    EngineEffects& effects
) {
    ActiveLease updated;
    updated.server_duid = !reply.server_duid.empty() ? reply.server_duid : lease_.server_duid;
    updated.server_preference = reply.has_preference ? reply.preference : lease_.server_preference;
    updated.dns_servers = !reply.dns_servers.empty() ? reply.dns_servers : lease_.dns_servers;
    updated.domain_list = !reply.domain_list.empty() ? reply.domain_list : lease_.domain_list;
    updated.ntp_servers = !reply.ntp_servers.empty() ? reply.ntp_servers : lease_.ntp_servers;

    uint32_t server_t1 = 0;
    uint32_t server_t2 = 0;
    uint32_t min_pref = UINT32_MAX;
    uint32_t max_valid = 0;

    for (const auto& ia : reply.ia_na_list) {
        if (ia.status != DhcpStatus::SUCCESS) continue;
        if (ia.t1 > 0 && (server_t1 == 0 || ia.t1 < server_t1)) server_t1 = ia.t1;
        if (ia.t2 > 0 && (server_t2 == 0 || ia.t2 < server_t2)) server_t2 = ia.t2;
        for (const auto& a : ia.addresses) {
            if (a.status != DhcpStatus::SUCCESS || a.valid_lifetime == 0) continue;
            IaAddress clean = a;
            if (clean.preferred_lifetime > clean.valid_lifetime) {
                clean.preferred_lifetime = clean.valid_lifetime;
            }
            updated.addresses.push_back(clean);
            uint32_t basis = clean.preferred_lifetime > 0 ? clean.preferred_lifetime : clean.valid_lifetime;
            min_pref = std::min(min_pref, basis);
            max_valid = std::max(max_valid, clean.valid_lifetime);
        }
    }

    for (const auto& pd : reply.ia_pd_list) {
        if (pd.status != DhcpStatus::SUCCESS) continue;
        if (pd.t1 > 0 && (server_t1 == 0 || pd.t1 < server_t1)) server_t1 = pd.t1;
        if (pd.t2 > 0 && (server_t2 == 0 || pd.t2 < server_t2)) server_t2 = pd.t2;
        for (const auto& p : pd.prefixes) {
            if (p.status != DhcpStatus::SUCCESS || p.valid_lifetime == 0) continue;
            IaPrefix clean = p;
            if (clean.preferred_lifetime > clean.valid_lifetime) {
                clean.preferred_lifetime = clean.valid_lifetime;
            }
            updated.prefixes.push_back(clean);
            uint32_t basis = clean.preferred_lifetime > 0 ? clean.preferred_lifetime : clean.valid_lifetime;
            min_pref = std::min(min_pref, basis);
            max_valid = std::max(max_valid, clean.valid_lifetime);
        }
    }

    if (min_pref == UINT32_MAX) min_pref = 3600;
    if (max_valid == 0) max_valid = 7200;

    // RFC 8415 Section 18.2.4 default T1=0.5*pref, T2=0.8*pref + battery protection floor
    uint32_t t1 = server_t1 > 0 ? server_t1 : std::max(1U, min_pref / 2);
    uint32_t t2 = server_t2 > 0 ? server_t2 : std::max(t1 + 1, (min_pref * 4) / 5);
    if (max_valid >= 120 && t1 < kMinSafeT1Sec) {
        t1 = kMinSafeT1Sec;
    }
    if (t2 <= t1) {
        t2 = std::min(max_valid, t1 + std::max(30U, t1 / 2));
    }
    if (t2 >= max_valid && max_valid > t1 + 10) {
        t2 = max_valid - 5;
    }

    updated.t1_sec = t1;
    updated.t2_sec = t2;
    updated.bound_at_ms = now_ms;
    updated.t1_deadline_ms = now_ms + static_cast<uint64_t>(t1) * 1000ULL;
    updated.t2_deadline_ms = now_ms + static_cast<uint64_t>(t2) * 1000ULL;
    updated.valid_deadline_ms = now_ms + static_cast<uint64_t>(max_valid) * 1000ULL;

    lease_ = std::move(updated);
    phase_ = InterfacePhase::BOUND;
    next_deadline_ms_ = lease_.t1_deadline_ms; // Sleep silently until T1 with zero wakeups!
    effects.apply_lease = true;

    std::string addr_summary = !lease_.addresses.empty()
        ? ipv6_to_string(lease_.addresses.front().address)
        : "prefix-only";
    effects.logs.push_back(
        "[" + ifname_ + "] Lease BOUND: " + addr_summary +
        " (T1=" + std::to_string(lease_.t1_sec) + "s, T2=" + std::to_string(lease_.t2_sec) +
        "s, valid=" + std::to_string(max_valid) + "s) -> sleeping 0% CPU until T1"
    );
}

void InterfaceStateMachine::on_timer(
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    if (next_deadline_ms_ == 0 || now_ms < next_deadline_ms_) {
        return;
    }

    switch (phase_) {
        case InterfacePhase::PROBING_RA:
            if (last_ra_.has_value()) {
                evaluate_ra_decision(now_ms, policy, effects);
            } else if (ra_attempts_ < kMaxRaProbes) {
                ++ra_attempts_;
                effects.send_router_solicitation = true;
                next_deadline_ms_ = now_ms + kSlaacGraceWaitMs;
            } else {
                evaluate_ra_decision(now_ms, policy, effects);
            }
            break;

        case InterfacePhase::SOLICITING:
            if (best_advertise_.has_value()) {
                begin_request_from_offer(best_advertise_.value(), now_ms, policy, effects);
            } else if (txn_attempts_ >= std::max(2U, policy.max_solicit_attempts)) {
                phase_ = InterfacePhase::DORMANT_NO_SERVER;
                next_deadline_ms_ = 0; // Stop multicast radio wakeups completely!
                effects.logs.push_back(
                    "[" + ifname_ + "] No DHCPv6 server answered after " +
                    std::to_string(txn_attempts_) + " probes -> entering 0-power DORMANT_NO_SERVER"
                );
            } else {
                send_current_transaction_packet(now_ms, policy, effects);
            }
            break;

        case InterfacePhase::REQUESTING:
            if (txn_attempts_ >= kReqMaxRc) {
                effects.logs.push_back("[" + ifname_ + "] REQUEST timed out -> falling back to SOLICIT");
                begin_solicit(now_ms, policy, effects);
            } else {
                send_current_transaction_packet(now_ms, policy, effects);
            }
            break;

        case InterfacePhase::STATELESS_INFO:
            if (txn_attempts_ >= std::max(2U, policy.max_solicit_attempts)) {
                phase_ = InterfacePhase::DORMANT_NO_SERVER;
                next_deadline_ms_ = 0;
                effects.logs.push_back("[" + ifname_ + "] No Stateless DHCPv6 server responded -> 0-power DORMANT");
            } else {
                send_current_transaction_packet(now_ms, policy, effects);
            }
            break;

        case InterfacePhase::BOUND:
            begin_renew(now_ms, policy, effects);
            break;

        case InterfacePhase::STATELESS_BOUND:
            begin_stateless_info(now_ms, policy, effects);
            break;

        case InterfacePhase::RENEWING:
            if (now_ms >= lease_.t2_deadline_ms) {
                begin_rebind(now_ms, policy, effects);
            } else {
                send_current_transaction_packet(now_ms, policy, effects);
            }
            break;

        case InterfacePhase::REBINDING:
            if (now_ms >= lease_.valid_deadline_ms) {
                effects.logs.push_back("[" + ifname_ + "] Lease expired without response -> clearing & re-soliciting");
                effects.clear_lease = true;
                lease_ = ActiveLease{};
                begin_solicit(now_ms, policy, effects);
            } else {
                send_current_transaction_packet(now_ms, policy, effects);
            }
            break;

        default:
            next_deadline_ms_ = 0;
            break;
    }
}

void InterfaceStateMachine::manual_renew(
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    if (!link_up_ || !link_local_.has_value()) return;
    if (phase_ == InterfacePhase::BOUND) {
        begin_renew(now_ms, policy, effects);
    } else if (phase_ == InterfacePhase::STATELESS_BOUND || policy.mode == AcquisitionMode::STATELESS_ONLY) {
        begin_stateless_info(now_ms, policy, effects);
    } else {
        begin_solicit(now_ms, policy, effects);
    }
}

void InterfaceStateMachine::manual_probe_ra(
    uint64_t now_ms,
    const PolicySettings& policy,
    EngineEffects& effects
) {
    if (!link_up_ || !link_local_.has_value()) return;
    last_ra_.reset();
    begin_ra_probe(now_ms, policy, effects);
}

void InterfaceStateMachine::release_and_reset(
    uint64_t now_ms,
    EngineEffects& effects
) {
    if ((phase_ == InterfacePhase::BOUND ||
         phase_ == InterfacePhase::RENEWING ||
         phase_ == InterfacePhase::REBINDING) &&
        !lease_.addresses.empty() && !lease_.server_duid.empty()) {
        RequestBuildParams params;
        params.transaction_id = generate_transaction_id();
        params.client_duid = active_duid_;
        params.server_duid = lease_.server_duid;
        params.iaid = iaid_;
        params.elapsed_centisec = 0;
        params.request_ia_na = !lease_.addresses.empty();
        params.request_ia_pd = !lease_.prefixes.empty();
        params.addresses = lease_.addresses;
        params.prefixes = lease_.prefixes;
        effects.outbound_dhcpv6 = build_release(params);
        ++tx_packets_;
        effects.logs.push_back("[" + ifname_ + "] TX DHCPv6 RELEASE (graceful non-destructive cleanup)");
    }

    if (!lease_.addresses.empty() || !lease_.dns_servers.empty() || !lease_.prefixes.empty()) {
        effects.clear_lease = true;
    }
    lease_ = ActiveLease{};
    best_advertise_.reset();
    phase_ = link_up_ ? (link_local_.has_value() ? InterfacePhase::IDLE : InterfacePhase::WAIT_LINK_LOCAL)
                      : InterfacePhase::IDLE;
    next_deadline_ms_ = 0;
    (void)now_ms;
}

} // namespace kanodhcpv6
