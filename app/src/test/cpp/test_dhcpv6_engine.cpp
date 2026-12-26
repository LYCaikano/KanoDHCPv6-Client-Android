#include "daemon_loop.hpp"
#include "dhcpv6_protocol.hpp"
#include "dhcpv6_state_machine.hpp"
#include "ipc_json.hpp"
#include "netlink_manager.hpp"
#include "ra_inspector.hpp"
#include "system_guard.hpp"

#include <cassert>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <net/if.h>
#include <netinet/icmp6.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

using namespace kanodhcpv6;

namespace {

void write_u16_be(std::vector<uint8_t>& b, uint16_t v) {
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}

void write_u32_be(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
    b.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
    b.push_back(static_cast<uint8_t>(v & 0xFF));
}

std::vector<uint8_t> build_mock_server_message(
    MsgType type,
    uint32_t xid,
    const std::vector<uint8_t>& client_duid,
    const std::vector<uint8_t>& server_duid,
    uint32_t iaid,
    const std::string& ipv6_offer,
    uint32_t pref_lft,
    uint32_t valid_lft,
    uint32_t t1,
    uint32_t t2,
    uint8_t preference,
    const std::string& dns_ip
) {
    std::vector<uint8_t> pkt;
    pkt.push_back(static_cast<uint8_t>(type));
    pkt.push_back(static_cast<uint8_t>((xid >> 16) & 0xFF));
    pkt.push_back(static_cast<uint8_t>((xid >> 8) & 0xFF));
    pkt.push_back(static_cast<uint8_t>(xid & 0xFF));

    // CLIENTID
    write_u16_be(pkt, 1);
    write_u16_be(pkt, static_cast<uint16_t>(client_duid.size()));
    pkt.insert(pkt.end(), client_duid.begin(), client_duid.end());

    // SERVERID
    write_u16_be(pkt, 2);
    write_u16_be(pkt, static_cast<uint16_t>(server_duid.size()));
    pkt.insert(pkt.end(), server_duid.begin(), server_duid.end());

    // PREFERENCE
    write_u16_be(pkt, 7);
    write_u16_be(pkt, 1);
    pkt.push_back(preference);

    // IA_NA with IAADDR
    if (!ipv6_offer.empty()) {
        auto ip = string_to_ipv6(ipv6_offer).value();
        std::vector<uint8_t> ia;
        write_u32_be(ia, iaid);
        write_u32_be(ia, t1);
        write_u32_be(ia, t2);
        // IAADDR option (5), len 24
        write_u16_be(ia, 5);
        write_u16_be(ia, 24);
        ia.insert(ia.end(), ip.begin(), ip.end());
        write_u32_be(ia, pref_lft);
        write_u32_be(ia, valid_lft);

        write_u16_be(pkt, 3);
        write_u16_be(pkt, static_cast<uint16_t>(ia.size()));
        pkt.insert(pkt.end(), ia.begin(), ia.end());
    }

    // DNS_SERVERS (23)
    if (!dns_ip.empty()) {
        auto dns = string_to_ipv6(dns_ip).value();
        write_u16_be(pkt, 23);
        write_u16_be(pkt, 16);
        pkt.insert(pkt.end(), dns.begin(), dns.end());
    }

    // DOMAIN_LIST (24): "campus.edu.cn"
    const uint8_t domain_wire[] = {
        6, 'c', 'a', 'm', 'p', 'u', 's',
        3, 'e', 'd', 'u',
        2, 'c', 'n',
        0
    };
    write_u16_be(pkt, 24);
    write_u16_be(pkt, sizeof(domain_wire));
    pkt.insert(pkt.end(), domain_wire, domain_wire + sizeof(domain_wire));

    return pkt;
}

std::vector<uint8_t> build_mock_ra_packet(bool m_flag, bool o_flag, bool slaac_a_flag, bool include_rdnss) {
    std::vector<uint8_t> pkt(16, 0);
    pkt[0] = ND_ROUTER_ADVERT;
    pkt[1] = 0;
    pkt[4] = 64; // cur hop limit
    pkt[5] = (m_flag ? ND_RA_FLAG_MANAGED : 0) | (o_flag ? ND_RA_FLAG_OTHER : 0);
    pkt[6] = 0x07;
    pkt[7] = 0x08; // router lifetime = 1800s

    // Prefix Information Option (Type 3, Len 4 -> 32 bytes)
    std::vector<uint8_t> pio(32, 0);
    pio[0] = ND_OPT_PREFIX_INFORMATION;
    pio[1] = 4;
    pio[2] = 64;
    pio[3] = ND_OPT_PI_FLAG_ONLINK | (slaac_a_flag ? ND_OPT_PI_FLAG_AUTO : 0);
    pio[7] = 0xFF; // valid_lifetime > 0
    pio[11] = 0xFF;
    auto pfx = string_to_ipv6("2001:da8:8000:1::").value();
    std::memcpy(pio.data() + 16, pfx.data(), 16);
    pkt.insert(pkt.end(), pio.begin(), pio.end());

    if (include_rdnss) {
        std::vector<uint8_t> rdnss(24, 0);
        rdnss[0] = 25;
        rdnss[1] = 3;
        rdnss[7] = 0xFF; // lifetime > 0
        auto dns = string_to_ipv6("2400:3200::1").value();
        std::memcpy(rdnss.data() + 8, dns.data(), 16);
        pkt.insert(pkt.end(), rdnss.begin(), rdnss.end());
    }
    return pkt;
}

void test_duid_and_codec() {
    auto uuid_duid = generate_duid_uuid();
    assert(uuid_duid.size() == 18);
    assert(uuid_duid[0] == 0x00 && uuid_duid[1] == 0x04);

    std::string hex = bytes_to_hex(uuid_duid);
    auto decoded = hex_to_bytes(hex);
    assert(decoded.has_value() && decoded.value() == uuid_duid);

    // Per-network privacy DUID must isolate across networks while remaining deterministic per router
    auto seed = generate_duid_uuid();
    auto net_a1 = derive_privacy_network_duid(seed, "wlan0:fe80::1|2001:da8:1::/64");
    auto net_a2 = derive_privacy_network_duid(seed, "wlan0:fe80::1|2001:da8:1::/64");
    auto net_b = derive_privacy_network_duid(seed, "wlan0:fe80::99|2408:8207::/64");
    assert(net_a1 == net_a2);
    assert(net_a1 != net_b);

    // Malformed / truncated packet rejection
    const uint8_t bad_pkt[] = {1, 0x12, 0x34, 0x56, 0x00, 0x01, 0x00, 0x99, 0xAA};
    assert(!parse_dhcpv6_packet(bad_pkt, sizeof(bad_pkt)).has_value());
    std::printf("[PASS] DUID & RFC 8415 wire codec + fuzz bounds tests\n");
}

void test_ra_parser_and_cve_protection() {
    auto router = string_to_ipv6("fe80::1").value();
    auto pkt = build_mock_ra_packet(true, true, false, true);
    auto parsed = parse_router_advertisement(pkt.data(), pkt.size(), router);
    assert(parsed.has_value());
    assert(parsed->managed_flag);
    assert(parsed->other_flag);
    assert(!parsed->has_slaac_prefix());
    assert(parsed->rdnss_servers.size() == 1);
    assert(ipv6_to_string(parsed->rdnss_servers[0]) == "2400:3200::1");

    // Zero-length ND option must be rejected cleanly (infinite-loop protection)
    pkt.push_back(3);
    pkt.push_back(0);
    assert(!parse_router_advertisement(pkt.data(), pkt.size(), router).has_value());
    std::printf("[PASS] RFC 4861 Router Advertisement parser & zero-len option guard\n");
}

void test_interface_classifier_vpn_safety() {
    assert(NetlinkManager::classify_interface_name("lo", IFF_LOOPBACK) == TransportKind::EXCLUDED);
    assert(NetlinkManager::classify_interface_name("tun0", IFF_UP | IFF_POINTOPOINT) == TransportKind::EXCLUDED);
    assert(NetlinkManager::classify_interface_name("wg0", IFF_UP) == TransportKind::EXCLUDED);
    assert(NetlinkManager::classify_interface_name("ppp0", IFF_UP) == TransportKind::EXCLUDED);
    assert(NetlinkManager::classify_interface_name("v4-wlan0", IFF_UP) == TransportKind::EXCLUDED);
    assert(NetlinkManager::classify_interface_name("p2p-wlan0-0", IFF_UP) == TransportKind::EXCLUDED);
    assert(NetlinkManager::classify_interface_name("wifi-aware0", IFF_UP) == TransportKind::EXCLUDED);
    assert(NetlinkManager::classify_interface_name("ovnet0", IFF_UP) == TransportKind::EXCLUDED);
    assert(NetlinkManager::classify_interface_name("wlan0", IFF_UP | IFF_RUNNING) == TransportKind::WIFI);
    assert(NetlinkManager::classify_interface_name("eth0", IFF_UP | IFF_RUNNING) == TransportKind::ETHERNET);
    assert(NetlinkManager::classify_interface_name("rndis0", IFF_UP | IFF_RUNNING) == TransportKind::ETHERNET);
    assert(NetlinkManager::classify_interface_name("rmnet_data0", IFF_UP | IFF_RUNNING) == TransportKind::CELLULAR);
    std::printf("[PASS] Interface transport classifier & VPN isolation safety\n");
}

void test_low_power_slaac_and_ipv4_only_standby() {
    MacBytes mac{0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    InterfaceStateMachine sm(3, "wlan0", mac);
    PolicySettings policy;
    policy.mode = AcquisitionMode::SMART_RA;
    policy.base_duid = generate_duid_uuid();

    auto ll = string_to_ipv6("fe80::1122:3344:5566").value();
    auto router = string_to_ipv6("fe80::1").value();

    // 1. Home Wi-Fi with working SLAAC (M=0, O=0, A=1) -> must enter 0-power STANDBY_SLAAC with NO timer!
    EngineEffects fx1;
    sm.update_link_state(true, ll, true, 1000, policy, fx1);
    assert(sm.phase() == InterfacePhase::PROBING_RA);
    assert(fx1.send_router_solicitation);

    auto slaac_ra_bytes = build_mock_ra_packet(false, false, true, true);
    auto slaac_ra = parse_router_advertisement(slaac_ra_bytes.data(), slaac_ra_bytes.size(), router).value();
    EngineEffects fx2;
    sm.on_router_advertisement(slaac_ra, 1100, policy, fx2);
    assert(sm.phase() == InterfacePhase::STANDBY_SLAAC);
    assert(sm.next_deadline_ms() == 0); // ZERO CPU / ZERO timer wakeups!
    assert(sm.tx_packets() == 0);       // ZERO DHCPv6 packets transmitted!

    // 2. IPv4-only Wi-Fi (no RA arrives, fallback disabled) -> enters 0-power DORMANT_NO_IPV6 after 2 RS probes;
    //    when fallback_when_missing_slaac is enabled (default), tries bounded Solicit then enters 0-power DORMANT_NO_SERVER!
    InterfaceStateMachine sm_v4(4, "wlan0", mac);
    PolicySettings v4_no_fb = policy;
    v4_no_fb.fallback_when_missing_slaac = false;
    EngineEffects vfx;
    sm_v4.update_link_state(true, ll, false, 1000, v4_no_fb, vfx);
    assert(sm_v4.phase() == InterfacePhase::PROBING_RA);
    EngineEffects vfx2;
    sm_v4.on_timer(3000, v4_no_fb, vfx2); // 2nd RS probe
    EngineEffects vfx3;
    sm_v4.on_timer(6000, v4_no_fb, vfx3); // Grace timeout -> DORMANT_NO_IPV6
    assert(sm_v4.phase() == InterfacePhase::DORMANT_NO_IPV6);
    assert(sm_v4.next_deadline_ms() == 0); // ZERO further wakeups!

    // 3. Already-connected Wi-Fi where AP suppresses solicited RA -> automatically falls back to SOLICIT!
    InterfaceStateMachine sm_existing_wifi(7, "wlan0", mac);
    EngineEffects efx1, efx2, efx3;
    sm_existing_wifi.update_link_state(true, ll, false, 1000, policy, efx1);
    sm_existing_wifi.on_timer(2000, policy, efx2);
    sm_existing_wifi.on_timer(3500, policy, efx3);
    assert(sm_existing_wifi.phase() == InterfacePhase::SOLICITING);
    assert(efx3.outbound_dhcpv6.has_value());
    std::printf("[PASS] Zero-power standby on SLAAC & IPv4-only networks\n");
}

void test_full_stateful_lifecycle_and_non_destructive_release() {
    MacBytes mac{0x02, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE};
    InterfaceStateMachine sm(5, "wlan0", mac);
    PolicySettings policy;
    policy.mode = AcquisitionMode::SMART_RA;
    policy.rapid_commit = false;
    policy.base_duid = generate_duid_uuid();

    auto ll = string_to_ipv6("fe80::aabb:ccdd:eeff").value();
    auto router = string_to_ipv6("fe80::1").value();
    std::vector<uint8_t> server_duid = {0x00, 0x03, 0x00, 0x01, 0x00, 0x16, 0x3e, 0x11, 0x22, 0x33};

    EngineEffects fx;
    sm.update_link_state(true, ll, false, 1000, policy, fx);

    // Receive Managed RA (M=1, O=1, A=0) -> triggers immediate SOLICIT
    auto m_ra_bytes = build_mock_ra_packet(true, true, false, false);
    auto m_ra = parse_router_advertisement(m_ra_bytes.data(), m_ra_bytes.size(), router).value();
    EngineEffects fx_ra;
    sm.on_router_advertisement(m_ra, 1050, policy, fx_ra);
    assert(sm.phase() == InterfacePhase::SOLICITING);
    assert(fx_ra.outbound_dhcpv6.has_value());

    auto solicit = parse_dhcpv6_packet(fx_ra.outbound_dhcpv6->data(), fx_ra.outbound_dhcpv6->size()).value();
    assert(solicit.msg_type == MsgType::SOLICIT);
    assert(solicit.ia_na_list.size() == 1);

    // Server sends ADVERTISE with preference 255 -> immediate REQUEST
    auto adv_raw = build_mock_server_message(
        MsgType::ADVERTISE, solicit.transaction_id, sm.active_duid(), server_duid,
        solicit.ia_na_list[0].iaid, "2001:da8:8000:1::8888", 3600, 7200, 1800, 2880, 255, "2001:da8:8000::53"
    );
    auto adv = parse_dhcpv6_packet(adv_raw.data(), adv_raw.size()).value();
    EngineEffects fx_adv;
    sm.on_dhcpv6_packet(adv, 1100, policy, fx_adv);
    assert(sm.phase() == InterfacePhase::REQUESTING);
    assert(fx_adv.outbound_dhcpv6.has_value());

    auto req = parse_dhcpv6_packet(fx_adv.outbound_dhcpv6->data(), fx_adv.outbound_dhcpv6->size()).value();
    assert(req.msg_type == MsgType::REQUEST);
    assert(req.server_duid == server_duid);

    // Server sends REPLY -> BOUND with next wakeup strictly at T1 (1800s = 1,800,000ms later!)
    auto rep_raw = build_mock_server_message(
        MsgType::REPLY, req.transaction_id, sm.active_duid(), server_duid,
        req.ia_na_list[0].iaid, "2001:da8:8000:1::8888", 3600, 7200, 1800, 2880, 255, "2001:da8:8000::53"
    );
    auto rep = parse_dhcpv6_packet(rep_raw.data(), rep_raw.size()).value();
    EngineEffects fx_rep;
    sm.on_dhcpv6_packet(rep, 1200, policy, fx_rep);
    assert(sm.phase() == InterfacePhase::BOUND);
    assert(fx_rep.apply_lease);
    assert(sm.lease().addresses.size() == 1);
    assert(ipv6_to_string(sm.lease().addresses[0].address) == "2001:da8:8000:1::8888");
    assert(sm.lease().dns_servers.size() == 1);
    assert(ipv6_to_string(sm.lease().dns_servers[0]) == "2001:da8:8000::53");
    assert(sm.lease().domain_list.size() == 1 && sm.lease().domain_list[0] == "campus.edu.cn");
    assert(sm.next_deadline_ms() == 1200 + 1800ULL * 1000ULL); // Exact 30-min sleep without polling!

    // Simulate T1 wakeup -> RENEW
    EngineEffects fx_t1;
    sm.on_timer(1200 + 1800ULL * 1000ULL, policy, fx_t1);
    assert(sm.phase() == InterfacePhase::RENEWING);
    assert(fx_t1.outbound_dhcpv6.has_value());
    auto ren = parse_dhcpv6_packet(fx_t1.outbound_dhcpv6->data(), fx_t1.outbound_dhcpv6->size()).value();
    assert(ren.msg_type == MsgType::RENEW);

    // Graceful shutdown / toggle off -> sends RFC 8415 RELEASE & clears managed kernel addresses
    EngineEffects fx_rel;
    sm.release_and_reset(1200 + 1805ULL * 1000ULL, fx_rel);
    assert(fx_rel.clear_lease);
    assert(fx_rel.outbound_dhcpv6.has_value());
    auto rel = parse_dhcpv6_packet(fx_rel.outbound_dhcpv6->data(), fx_rel.outbound_dhcpv6->size()).value();
    assert(rel.msg_type == MsgType::RELEASE);
    assert(sm.next_deadline_ms() == 0);
    std::printf("[PASS] Full Stateful SOLICIT->ADVERTISE->REQUEST->REPLY->T1 RENEW->RELEASE lifecycle\n");
}

void test_bounded_dormant_power_protection() {
    MacBytes mac{0x02, 0x10, 0x20, 0x30, 0x40, 0x50};
    InterfaceStateMachine sm(6, "wlan0", mac);
    PolicySettings policy;
    policy.mode = AcquisitionMode::ALWAYS_STATEFUL;
    policy.max_solicit_attempts = 3;
    policy.base_duid = generate_duid_uuid();

    auto ll = string_to_ipv6("fe80::1234").value();
    EngineEffects fx;
    sm.update_link_state(true, ll, false, 1000, policy, fx); // Attempt 1
    assert(sm.phase() == InterfacePhase::SOLICITING);

    uint64_t t = sm.next_deadline_ms();
    EngineEffects fx2;
    sm.on_timer(t, policy, fx2); // Attempt 2
    assert(sm.phase() == InterfacePhase::SOLICITING);

    t = sm.next_deadline_ms();
    EngineEffects fx3;
    sm.on_timer(t, policy, fx3); // Attempt 3
    assert(sm.phase() == InterfacePhase::SOLICITING);

    t = sm.next_deadline_ms();
    EngineEffects fx4;
    sm.on_timer(t, policy, fx4); // Exceeded 3 attempts -> enters DORMANT_NO_SERVER!
    assert(sm.phase() == InterfacePhase::DORMANT_NO_SERVER);
    assert(sm.next_deadline_ms() == 0); // Zero further multicast wakeups!
    std::printf("[PASS] Bounded Solicit backoff -> DORMANT_NO_SERVER battery protection\n");
}

void test_ipc_json_parser() {
    std::string cmd = R"({"cmd":"update_policy","enabled":true,"mode":1,"max_solicit":5,"base_duid":"00:04:aa:bb"})";
    assert(json_get_string(cmd, "cmd").value() == "update_policy");
    assert(json_get_bool(cmd, "enabled").value() == true);
    assert(json_get_int(cmd, "mode").value() == 1);
    assert(json_get_int(cmd, "max_solicit").value() == 5);
    assert(json_get_string(cmd, "base_duid").value() == "00:04:aa:bb");
    std::printf("[PASS] IPC JSON command parser & escaper\n");
}

void test_uninstall_watchdog() {
    std::string test_pkg_dir = "/tmp/kanodhcpv6_wd_test_pkg";
    std::string test_work_dir = test_pkg_dir + "/no_backup";
    mkdir(test_pkg_dir.c_str(), 0700);
    mkdir(test_work_dir.c_str(), 0700);

    std::string sock_file = test_work_dir + "/dhcpv6d.sock";
    std::string ledger_file = test_work_dir + "/lease_ledger.txt";
    close(open(sock_file.c_str(), O_CREAT | O_WRONLY, 0600));
    close(open(ledger_file.c_str(), O_CREAT | O_WRONLY, 0600));

    SystemGuard guard(test_work_dir, {test_pkg_dir});
    int ifd = guard.open_uninstall_watchdog();
    assert(ifd >= 0);
    assert(!guard.is_runtime_unlinked());

    // Routine unlink of lease_ledger.txt must NOT falsely trigger uninstall self-destruct
    unlink(ledger_file.c_str());
    assert(!guard.check_uninstall_triggered());
    assert(!guard.is_runtime_unlinked());

    // Simulated pm uninstall / pm clear unlinking dhcpv6d.sock MUST immediately trigger self-clean!
    unlink(sock_file.c_str());
    assert(guard.check_uninstall_triggered());
    assert(guard.is_runtime_unlinked());

    guard.close_uninstall_watchdog();
    rmdir(test_work_dir.c_str());
    rmdir(test_pkg_dir.c_str());
    std::printf("[PASS] Hardened inotify uninstall watchdog (0 false positives + instant sock unlink detection)\n");
}

} // namespace

int main() {
    test_duid_and_codec();
    test_ra_parser_and_cve_protection();
    test_interface_classifier_vpn_safety();
    test_low_power_slaac_and_ipv4_only_standby();
    test_full_stateful_lifecycle_and_non_destructive_release();
    test_bounded_dormant_power_protection();
    test_ipc_json_parser();
    test_uninstall_watchdog();
    std::printf("\nALL NATIVE DHCPv6 ENGINE TESTS PASSED SUCCESSFULLY!\n");
    return 0;
}
