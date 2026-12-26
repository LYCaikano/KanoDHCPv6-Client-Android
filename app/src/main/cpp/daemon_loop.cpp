#include "daemon_loop.hpp"
#include "ipc_json.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <fstream>
#include <linux/filter.h>
#include <netinet/in.h>
#include <sstream>
#include <sys/epoll.h>
#include <sys/signalfd.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/timerfd.h>
#include <sys/un.h>
#include <unistd.h>

#ifdef __ANDROID__
#include <android/log.h>
#endif

namespace kanodhcpv6 {

namespace {

constexpr uint16_t kDhcpv6ClientPort = 546;
constexpr uint16_t kDhcpv6ServerPort = 547;
constexpr size_t kMaxLogEntries = 180;

uint64_t read_self_rss_kb() {
    std::ifstream in("/proc/self/statm");
    uint64_t total_pages = 0;
    uint64_t rss_pages = 0;
    if (!(in >> total_pages >> rss_pages)) return 0;
    long page_size = sysconf(_SC_PAGESIZE);
    if (page_size <= 0) page_size = 4096;
    return (rss_pages * static_cast<uint64_t>(page_size)) / 1024ULL;
}

std::string current_wall_time_hms() {
    std::time_t t = std::time(nullptr);
    struct tm tm_buf {};
    localtime_r(&t, &tm_buf);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%02d:%02d:%02d", tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec);
    return std::string(buf);
}

bool send_all_nonblocking(int fd, const char* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = send(fd, data + sent, len - sent, MSG_NOSIGNAL);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

} // namespace

Dhcpv6Daemon::Dhcpv6Daemon(DaemonConfig config)
    : config_(std::move(config)),
      netlink_(config_.work_dir + "/lease_ledger.txt"),
      guard_(config_.work_dir, config_.watch_dirs) {}

Dhcpv6Daemon::~Dhcpv6Daemon() {
    for (auto& [fd, _] : clients_) {
        close(fd);
    }
    clients_.clear();
    if (ipc_listen_fd_ >= 0) {
        close(ipc_listen_fd_);
        unlink((config_.work_dir + "/dhcpv6d.sock").c_str());
    }
    if (dhcp_udp_fd_ >= 0) close(dhcp_udp_fd_);
    if (ra_icmp_fd_ >= 0) close(ra_icmp_fd_);
    if (timer_fd_ >= 0) close(timer_fd_);
    if (signal_fd_ >= 0) close(signal_fd_);
    if (epoll_fd_ >= 0) close(epoll_fd_);
}

uint64_t Dhcpv6Daemon::now_boottime_ms() const {
    struct timespec ts {};
#ifdef CLOCK_BOOTTIME
    if (clock_gettime(CLOCK_BOOTTIME, &ts) == 0) {
        return static_cast<uint64_t>(ts.tv_sec) * 1000ULL + static_cast<uint64_t>(ts.tv_nsec / 1000000L);
    }
#endif
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return static_cast<uint64_t>(ts.tv_sec) * 1000ULL + static_cast<uint64_t>(ts.tv_nsec / 1000000L);
}

void Dhcpv6Daemon::append_log(const std::string& level, const std::string& text) {
    if (!policy_.enable_logs) return;
    std::string entry = current_wall_time_hms() + " [" + level + "] " + text;
    logs_.push_back(entry);
    while (logs_.size() > kMaxLogEntries) {
        logs_.pop_front();
    }
#ifdef __ANDROID__
    int prio = (level == "WARN" || level == "ERR") ? ANDROID_LOG_WARN : ANDROID_LOG_INFO;
    __android_log_print(prio, "KanoDHCPv6d", "%s", text.c_str());
#endif
    status_dirty_ = true;
}

void Dhcpv6Daemon::load_persisted_policy() {
    policy_.base_duid = generate_duid_uuid();
    policy_.privacy_seed = generate_duid_uuid();

    std::ifstream in(config_.work_dir + "/daemon_policy.json");
    if (!in.is_open()) {
        save_persisted_policy();
        return;
    }
    std::stringstream ss;
    ss << in.rdbuf();
    std::string content = ss.str();

    if (auto v = json_get_bool(content, "enabled")) policy_.enabled = *v;
    if (auto v = json_get_int(content, "mode")) {
        if (*v >= 0 && *v <= 2) policy_.mode = static_cast<AcquisitionMode>(*v);
    }
    if (auto v = json_get_bool(content, "fallback_slaac")) policy_.fallback_when_missing_slaac = *v;
    if (auto v = json_get_bool(content, "wifi")) policy_.enable_wifi = *v;
    if (auto v = json_get_bool(content, "ethernet")) policy_.enable_ethernet = *v;
    if (auto v = json_get_bool(content, "cellular")) policy_.enable_cellular = *v;
    if (auto v = json_get_bool(content, "rapid_commit")) policy_.rapid_commit = *v;
    if (auto v = json_get_bool(content, "request_pd")) policy_.request_prefix_delegation = *v;
    if (auto v = json_get_bool(content, "firewall_guard")) policy_.firewall_guard = *v;
    if (auto v = json_get_bool(content, "enable_logs")) policy_.enable_logs = *v;
    if (auto v = json_get_int(content, "max_solicit")) {
        if (*v >= 2 && *v <= 10) policy_.max_solicit_attempts = static_cast<uint32_t>(*v);
    }
    if (auto v = json_get_int(content, "duid_mode")) {
        if (*v >= 0 && *v <= 4) policy_.duid_mode = static_cast<DuidMode>(*v);
    }
    if (auto v = json_get_string(content, "base_duid")) {
        if (auto b = hex_to_bytes(*v)) policy_.base_duid = *b;
    }
    if (auto v = json_get_string(content, "privacy_seed")) {
        if (auto b = hex_to_bytes(*v)) policy_.privacy_seed = *b;
    }
}

void Dhcpv6Daemon::save_persisted_policy() const {
    std::string path = config_.work_dir + "/daemon_policy.json";
    std::string tmp = path + ".tmp";
    std::ofstream out(tmp, std::ios::trunc);
    if (!out.is_open()) return;
    out << "{"
        << "\"enabled\":" << (policy_.enabled ? "true" : "false") << ","
        << "\"mode\":" << static_cast<int>(policy_.mode) << ","
        << "\"fallback_slaac\":" << (policy_.fallback_when_missing_slaac ? "true" : "false") << ","
        << "\"wifi\":" << (policy_.enable_wifi ? "true" : "false") << ","
        << "\"ethernet\":" << (policy_.enable_ethernet ? "true" : "false") << ","
        << "\"cellular\":" << (policy_.enable_cellular ? "true" : "false") << ","
        << "\"rapid_commit\":" << (policy_.rapid_commit ? "true" : "false") << ","
        << "\"request_pd\":" << (policy_.request_prefix_delegation ? "true" : "false") << ","
        << "\"firewall_guard\":" << (policy_.firewall_guard ? "true" : "false") << ","
        << "\"enable_logs\":" << (policy_.enable_logs ? "true" : "false") << ","
        << "\"max_solicit\":" << policy_.max_solicit_attempts << ","
        << "\"duid_mode\":" << static_cast<int>(policy_.duid_mode) << ","
        << "\"base_duid\":\"" << bytes_to_hex(policy_.base_duid) << "\","
        << "\"privacy_seed\":\"" << bytes_to_hex(policy_.privacy_seed) << "\""
        << "}\n";
    out.close();
    if (config_.allowed_app_uid > 0) {
        (void)chown(tmp.c_str(), config_.allowed_app_uid, config_.allowed_app_uid);
    }
    chmod(tmp.c_str(), 0600);
    std::rename(tmp.c_str(), path.c_str());
}

void Dhcpv6Daemon::write_last_error(const std::string& err) const {
    std::string path = config_.work_dir + "/last_error.txt";
    std::ofstream out(path, std::ios::trunc);
    if (out.is_open()) {
        out << err << "\n";
        out.close();
        if (config_.allowed_app_uid > 0) {
            (void)chown(path.c_str(), config_.allowed_app_uid, config_.allowed_app_uid);
        }
        chmod(path.c_str(), 0600);
    }
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_ERROR, "KanoDHCPv6d", "%s", err.c_str());
#endif
}

int Dhcpv6Daemon::open_dhcpv6_udp_socket(bool& out_is_raw, std::string& out_error) {
    out_is_raw = false;

    // 1. Primary path: standard bound IPv6 UDP socket on port 546
    int fd = socket(AF_INET6, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
    if (fd >= 0) {
        int on = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof(on));
#ifdef SO_REUSEPORT
        setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &on, sizeof(on));
#endif
        setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof(on));
        setsockopt(fd, IPPROTO_IPV6, IPV6_RECVPKTINFO, &on, sizeof(on));

        int hops = 1;
        setsockopt(fd, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &hops, sizeof(hops));
        int loop = 0;
        setsockopt(fd, IPPROTO_IPV6, IPV6_MULTICAST_LOOP, &loop, sizeof(loop));

        struct sockaddr_in6 sin6 {};
        sin6.sin6_family = AF_INET6;
        sin6.sin6_port = htons(kDhcpv6ClientPort);
        sin6.sin6_addr = in6addr_any;

        if (bind(fd, reinterpret_cast<struct sockaddr*>(&sin6), sizeof(sin6)) == 0) {
            return fd;
        }
        int bind_err = errno;
        close(fd);

        // On Android 15/16+, com.android.networkstack.process (UID 1073) holds UDP port 546
        // for RFC 9686 DHCPv6 Address Registration. Instead of killing or disturbing system
        // networking, seamlessly fall back to a BPF-filtered raw IPPROTO_UDP socket!
        if (bind_err != EADDRINUSE && bind_err != EACCES) {
            out_error = std::string("UDP 546 bind failed: ") + std::strerror(bind_err);
            return -1;
        }
    }

    // 2. Coexistence path: AF_INET6 SOCK_RAW IPPROTO_UDP with kernel-space BPF filter (dst_port == 546)
    int raw_fd = socket(AF_INET6, SOCK_RAW | SOCK_NONBLOCK | SOCK_CLOEXEC, IPPROTO_UDP);
    if (raw_fd < 0) {
        out_error = std::string("UDP 546 occupied by system NetworkStack and raw IPPROTO_UDP fallback failed: ") +
                    std::strerror(errno);
        return -1;
    }

    int on = 1;
    int hops = 1;
    int loop = 0;
    int csum_offset = 6; // UDP checksum field offset within the UDP header (RFC 3542 Section 3.1)
    setsockopt(raw_fd, IPPROTO_IPV6, IPV6_RECVPKTINFO, &on, sizeof(on));
    setsockopt(raw_fd, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &hops, sizeof(hops));
    setsockopt(raw_fd, IPPROTO_IPV6, IPV6_MULTICAST_LOOP, &loop, sizeof(loop));
    if (setsockopt(raw_fd, IPPROTO_IPV6, IPV6_CHECKSUM, &csum_offset, sizeof(csum_offset)) < 0) {
        int e = errno;
        close(raw_fd);
        out_error = std::string("IPV6_CHECKSUM failed on raw UDP socket: ") + std::strerror(e);
        return -1;
    }

    // Kernel BPF filter: inspect UDP destination port at byte offset 2, drop everything != 546.
    // Ensures 0% CPU wakeups from unrelated UDP traffic (QUIC, DNS, VoIP, gaming).
    struct sock_filter dhcp6_bpf[] = {
        BPF_STMT(BPF_LD | BPF_H | BPF_ABS, 2),
        BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, kDhcpv6ClientPort, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, 0x0000FFFF),
        BPF_STMT(BPF_RET | BPF_K, 0),
    };
    struct sock_fprog fprog {};
    fprog.len = static_cast<unsigned short>(sizeof(dhcp6_bpf) / sizeof(dhcp6_bpf[0]));
    fprog.filter = dhcp6_bpf;
    if (setsockopt(raw_fd, SOL_SOCKET, SO_ATTACH_FILTER, &fprog, sizeof(fprog)) < 0) {
        // Non-fatal fallback: userspace also strictly checks dst_port == 546
    }

    out_is_raw = true;
    return raw_fd;
}

int Dhcpv6Daemon::open_ipc_unix_socket(std::string& out_error) {
    std::string sock_path = config_.work_dir + "/dhcpv6d.sock";
    unlink(sock_path.c_str());

    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        out_error = std::string("IPC socket() failed: ") + std::strerror(errno);
        return -1;
    }

    struct sockaddr_un sun {};
    sun.sun_family = AF_UNIX;
    if (sock_path.size() >= sizeof(sun.sun_path)) {
        out_error = "IPC socket path exceeds sun_path limit: " + sock_path;
        close(fd);
        return -1;
    }
    std::snprintf(sun.sun_path, sizeof(sun.sun_path), "%s", sock_path.c_str());

    if (bind(fd, reinterpret_cast<struct sockaddr*>(&sun), sizeof(sun)) < 0) {
        out_error = std::string("IPC bind() failed: ") + std::strerror(errno);
        close(fd);
        return -1;
    }

    if (config_.allowed_app_uid > 0) {
        (void)chown(sock_path.c_str(), config_.allowed_app_uid, config_.allowed_app_uid);
    }
    chmod(sock_path.c_str(), 0600);

    if (listen(fd, 8) < 0) {
        out_error = std::string("IPC listen() failed: ") + std::strerror(errno);
        close(fd);
        unlink(sock_path.c_str());
        return -1;
    }
    return fd;
}

bool Dhcpv6Daemon::setup_epoll_and_sockets(std::string& out_error) {
    epoll_fd_ = epoll_create1(EPOLL_CLOEXEC);
    if (epoll_fd_ < 0) {
        out_error = std::string("epoll_create1() failed: ") + std::strerror(errno);
        return false;
    }

    auto register_fd = [&](int fd, const char* name) -> bool {
        if (fd < 0) return false;
        struct epoll_event ev {};
        ev.events = EPOLLIN;
        ev.data.fd = fd;
        if (epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, fd, &ev) != 0) {
            out_error = std::string("epoll_ctl ADD ") + name + " failed: " + std::strerror(errno);
            return false;
        }
        return true;
    };

    if (!netlink_.open_sockets()) {
        out_error = std::string("NETLINK_ROUTE open failed: ") + std::strerror(errno);
        return false;
    }
    netlink_.recover_stale_ledger();
    if (!register_fd(netlink_.event_fd(), "netlink")) return false;

#ifdef CLOCK_BOOTTIME
    timer_fd_ = timerfd_create(CLOCK_BOOTTIME, TFD_NONBLOCK | TFD_CLOEXEC);
#endif
    if (timer_fd_ < 0) {
        timer_fd_ = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
    }
    if (timer_fd_ < 0) {
        out_error = std::string("timerfd_create() failed: ") + std::strerror(errno);
        return false;
    }
    if (!register_fd(timer_fd_, "timerfd")) return false;

    dhcp_udp_fd_ = open_dhcpv6_udp_socket(dhcp_is_raw_, out_error);
    if (dhcp_udp_fd_ < 0 || !register_fd(dhcp_udp_fd_, "dhcpv6_sock")) return false;

    ra_icmp_fd_ = open_ra_monitor_socket();
    if (ra_icmp_fd_ >= 0) {
        (void)register_fd(ra_icmp_fd_, "icmp6_ra");
    }

    ipc_listen_fd_ = open_ipc_unix_socket(out_error);
    if (ipc_listen_fd_ < 0 || !register_fd(ipc_listen_fd_, "ipc_sock")) return false;

    int inotify_fd = guard_.open_uninstall_watchdog();
    if (inotify_fd >= 0) {
        (void)register_fd(inotify_fd, "inotify");
    }

    sigset_t mask;
    sigemptyset(&mask);
    sigaddset(&mask, SIGINT);
    sigaddset(&mask, SIGTERM);
    sigaddset(&mask, SIGHUP);
    sigprocmask(SIG_BLOCK, &mask, nullptr);
    signal_fd_ = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
    if (signal_fd_ >= 0) {
        (void)register_fd(signal_fd_, "signalfd");
    }

    return true;
}

bool Dhcpv6Daemon::is_transport_enabled(TransportKind kind) const {
    switch (kind) {
        case TransportKind::WIFI: return policy_.enable_wifi;
        case TransportKind::ETHERNET: return policy_.enable_ethernet;
        case TransportKind::CELLULAR: return policy_.enable_cellular;
        case TransportKind::EXCLUDED:
        case TransportKind::OTHER:
        default:
            return false;
    }
}

bool Dhcpv6Daemon::send_dhcpv6_multicast(
    int ifindex,
    const Ipv6Bytes& src_link_local,
    const std::vector<uint8_t>& packet
) {
    if (dhcp_udp_fd_ < 0 || ifindex <= 0 || packet.empty()) return false;

    struct sockaddr_in6 dst {};
    dst.sin6_family = AF_INET6;
    // Linux raw IPv6 sockets require sin6_port == 0 (non-zero is interpreted as protocol override -> EINVAL)
    dst.sin6_port = dhcp_is_raw_ ? 0 : htons(kDhcpv6ServerPort);
    inet_pton(AF_INET6, "ff02::1:2", &dst.sin6_addr);
    dst.sin6_scope_id = static_cast<uint32_t>(ifindex);

    std::vector<uint8_t> raw_frame;
    const uint8_t* tx_ptr = packet.data();
    size_t tx_len = packet.size();
    if (dhcp_is_raw_) {
        size_t total_len = 8 + packet.size();
        if (total_len > 65535) return false;
        raw_frame.resize(total_len);
        raw_frame[0] = static_cast<uint8_t>((kDhcpv6ClientPort >> 8) & 0xFF);
        raw_frame[1] = static_cast<uint8_t>(kDhcpv6ClientPort & 0xFF);
        raw_frame[2] = static_cast<uint8_t>((kDhcpv6ServerPort >> 8) & 0xFF);
        raw_frame[3] = static_cast<uint8_t>(kDhcpv6ServerPort & 0xFF);
        raw_frame[4] = static_cast<uint8_t>((total_len >> 8) & 0xFF);
        raw_frame[5] = static_cast<uint8_t>(total_len & 0xFF);
        raw_frame[6] = 0; // Checksum populated by kernel via IPV6_CHECKSUM = 6
        raw_frame[7] = 0;
        std::memcpy(raw_frame.data() + 8, packet.data(), packet.size());
        tx_ptr = raw_frame.data();
        tx_len = raw_frame.size();
    }

    char cmsg_buf[CMSG_SPACE(sizeof(struct in6_pktinfo))]{};
    struct iovec iov {};
    iov.iov_base = const_cast<uint8_t*>(tx_ptr);
    iov.iov_len = tx_len;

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

    return sendmsg(dhcp_udp_fd_, &msg, 0) == static_cast<ssize_t>(tx_len);
}

void Dhcpv6Daemon::dispatch_effects(InterfaceStateMachine& sm, const EngineEffects& effects) {
    for (const auto& log_line : effects.logs) {
        append_log("INFO", log_line);
    }

    if (effects.clear_lease) {
        netlink_.remove_managed_addresses_for_ifindex(sm.ifindex());
        status_dirty_ = true;
    }

    if (effects.send_router_solicitation && ra_icmp_fd_ >= 0) {
        if (sm.link_local().has_value()) {
            (void)send_savi_neighbor_advertisement(ra_icmp_fd_, sm.ifindex(), *sm.link_local(), sm.mac());
        }
        (void)send_router_solicitation_packet(ra_icmp_fd_, sm.ifindex(), sm.link_local(), sm.mac());
    }

    if (effects.outbound_dhcpv6.has_value() && sm.link_local().has_value()) {
        if (!send_dhcpv6_multicast(sm.ifindex(), sm.link_local().value(), effects.outbound_dhcpv6.value())) {
            append_log("WARN", "[" + sm.ifname() + "] Failed to send DHCPv6 packet: " + std::strerror(errno));
        }
        status_dirty_ = true;
    }

    if (effects.apply_lease) {
        // First remove any superseded addresses on this interface not present in the new lease
        const auto& lease = sm.lease();
        std::set<Ipv6Bytes> keep;
        for (const auto& a : lease.addresses) {
            keep.insert(a.address);
            if (!netlink_.install_managed_address(
                    sm.ifindex(),
                    sm.ifname(),
                    a.address,
                    a.preferred_lifetime,
                    a.valid_lifetime
                )) {
                append_log("WARN", "[" + sm.ifname() + "] RTM_NEWADDR failed for " + ipv6_to_string(a.address));
            }
        }
        // Clean obsolete addresses if server rotated IA_NA
        std::vector<Ipv6Bytes> to_remove;
        for (const auto& rec : netlink_.managed_records()) {
            if (rec.ifindex == sm.ifindex() && keep.find(rec.address) == keep.end()) {
                to_remove.push_back(rec.address);
            }
        }
        if (!to_remove.empty()) {
            netlink_.remove_managed_addresses_for_ifindex(sm.ifindex());
            for (const auto& a : lease.addresses) {
                (void)netlink_.install_managed_address(
                    sm.ifindex(), sm.ifname(), a.address, a.preferred_lifetime, a.valid_lifetime
                );
            }
        }
        if (effects.apply_lease && !sm.last_ra().has_value() && ra_icmp_fd_ >= 0 && sm.link_local().has_value()) {
            // Ensure default router route is refreshed if AP throttled initial RS
            (void)send_router_solicitation_packet(ra_icmp_fd_, sm.ifindex(), sm.link_local(), sm.mac());
        }
        status_dirty_ = true;
    }
}

void Dhcpv6Daemon::reconcile_interfaces() {
    uint64_t now_ms = now_boottime_ms();
    auto snapshots = netlink_.query_interfaces();

    // Update firewall guard state cleanly
    bool want_fw = policy_.enabled && policy_.firewall_guard;
    if (want_fw != guard_.is_firewall_guard_active()) {
        guard_.set_firewall_guard(want_fw);
        status_dirty_ = true;
    }

    // Remove vanished or excluded/disabled interfaces cleanly
    for (auto it = machines_.begin(); it != machines_.end();) {
        int idx = it->first;
        auto snap_it = snapshots.find(idx);
        bool keep = (snap_it != snapshots.end()) && is_transport_enabled(snap_it->second.transport);
        if (!keep) {
            EngineEffects fx;
            it->second->release_and_reset(now_ms, fx);
            dispatch_effects(*it->second, fx);
            machine_transports_.erase(idx);
            it = machines_.erase(it);
            status_dirty_ = true;
        } else {
            ++it;
        }
    }

    // Reconcile eligible interfaces
    for (const auto& [idx, snap] : snapshots) {
        if (!is_transport_enabled(snap.transport)) continue;

        auto it = machines_.find(idx);
        if (it == machines_.end()) {
            auto sm = std::make_unique<InterfaceStateMachine>(idx, snap.ifname, snap.mac);
            it = machines_.emplace(idx, std::move(sm)).first;
            machine_transports_[idx] = snap.transport;
            status_dirty_ = true;
        }

        // Check whether interface has a non-managed (external SLAAC) global IPv6 address
        bool external_slaac = false;
        for (const auto& g : snap.global_addresses) {
            if (!netlink_.is_managed_address(idx, g)) {
                external_slaac = true;
                break;
            }
        }

        EngineEffects fx;
        it->second->update_link_state(
            snap.is_up_running,
            snap.link_local,
            external_slaac,
            now_ms,
            policy_,
            fx
        );
        dispatch_effects(*it->second, fx);
    }

    rearm_next_timer();
}

void Dhcpv6Daemon::rearm_next_timer() {
    if (timer_fd_ < 0) return;

    uint64_t earliest = 0;
    for (const auto& [_, sm] : machines_) {
        uint64_t dl = sm->next_deadline_ms();
        if (dl > 0 && (earliest == 0 || dl < earliest)) {
            earliest = dl;
        }
    }

    struct itimerspec its {};
    if (earliest > 0) {
        uint64_t now_ms = now_boottime_ms();
        uint64_t delta_ms = earliest > now_ms ? (earliest - now_ms) : 1ULL;
        its.it_value.tv_sec = static_cast<time_t>(delta_ms / 1000ULL);
        its.it_value.tv_nsec = static_cast<long>((delta_ms % 1000ULL) * 1000000ULL);
    }
    // When earliest == 0, its.it_value is {0, 0}, completely disarming kernel timerfd (0% CPU, 0 wakeups!)
    timerfd_settime(timer_fd_, 0, &its, nullptr);
}

void Dhcpv6Daemon::handle_dhcpv6_readable() {
    uint64_t now_ms = now_boottime_ms();
    uint8_t buf[2048];
    char cmsg_buf[CMSG_SPACE(sizeof(struct in6_pktinfo))]{};

    while (true) {
        struct sockaddr_in6 src {};
        struct iovec iov {buf, sizeof(buf)};
        struct msghdr msg {};
        msg.msg_name = &src;
        msg.msg_namelen = sizeof(src);
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        msg.msg_control = cmsg_buf;
        msg.msg_controllen = sizeof(cmsg_buf);

        ssize_t n = recvmsg(dhcp_udp_fd_, &msg, MSG_DONTWAIT);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }

        int rx_ifindex = static_cast<int>(src.sin6_scope_id);
        for (struct cmsghdr* cmsg = CMSG_FIRSTHDR(&msg); cmsg != nullptr; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
            if (cmsg->cmsg_level == IPPROTO_IPV6 && cmsg->cmsg_type == IPV6_PKTINFO) {
                auto* pi = reinterpret_cast<struct in6_pktinfo*>(CMSG_DATA(cmsg));
                rx_ifindex = static_cast<int>(pi->ipi6_ifindex);
            }
        }

        const uint8_t* payload_ptr = buf;
        size_t payload_len = static_cast<size_t>(n);
        if (dhcp_is_raw_) {
            if (payload_len <= 8) continue;
            uint16_t dst_port = static_cast<uint16_t>((static_cast<uint16_t>(buf[2]) << 8) | buf[3]);
            if (dst_port != kDhcpv6ClientPort) continue;
            payload_ptr = buf + 8;
            payload_len -= 8;
        }

        auto parsed = parse_dhcpv6_packet(payload_ptr, payload_len);
        if (!parsed.has_value()) continue;

        auto it = machines_.find(rx_ifindex);
        if (it != machines_.end()) {
            EngineEffects fx;
            it->second->on_dhcpv6_packet(parsed.value(), now_ms, policy_, fx);
            dispatch_effects(*it->second, fx);
        }
    }
    rearm_next_timer();
}

void Dhcpv6Daemon::handle_ra_readable() {
    if (ra_icmp_fd_ < 0) return;
    uint64_t now_ms = now_boottime_ms();
    uint8_t buf[2048];
    char cmsg_buf[CMSG_SPACE(sizeof(struct in6_pktinfo)) + CMSG_SPACE(sizeof(int))]{};

    while (true) {
        struct sockaddr_in6 src {};
        struct iovec iov {buf, sizeof(buf)};
        struct msghdr msg {};
        msg.msg_name = &src;
        msg.msg_namelen = sizeof(src);
        msg.msg_iov = &iov;
        msg.msg_iovlen = 1;
        msg.msg_control = cmsg_buf;
        msg.msg_controllen = sizeof(cmsg_buf);

        ssize_t n = recvmsg(ra_icmp_fd_, &msg, MSG_DONTWAIT);
        if (n <= 0) {
            if (n < 0 && errno == EINTR) continue;
            break;
        }

        int rx_ifindex = static_cast<int>(src.sin6_scope_id);
        int hoplimit = 255;
        for (struct cmsghdr* cmsg = CMSG_FIRSTHDR(&msg); cmsg != nullptr; cmsg = CMSG_NXTHDR(&msg, cmsg)) {
            if (cmsg->cmsg_level == IPPROTO_IPV6 && cmsg->cmsg_type == IPV6_PKTINFO) {
                auto* pi = reinterpret_cast<struct in6_pktinfo*>(CMSG_DATA(cmsg));
                rx_ifindex = static_cast<int>(pi->ipi6_ifindex);
            } else if (cmsg->cmsg_level == IPPROTO_IPV6 && cmsg->cmsg_type == IPV6_HOPLIMIT) {
                std::memcpy(&hoplimit, CMSG_DATA(cmsg), sizeof(int));
            }
        }
        // RFC 4861 Section 6.1.2: Hop Limit MUST be 255 and source MUST be link-local
        if (hoplimit != 255) continue;
        Ipv6Bytes sender{};
        std::memcpy(sender.data(), &src.sin6_addr, 16);
        if (!is_link_local_ipv6(sender)) continue;

        auto ra = parse_router_advertisement(buf, static_cast<size_t>(n), sender);
        if (!ra.has_value()) continue;

        auto it = machines_.find(rx_ifindex);
        if (it != machines_.end()) {
            EngineEffects fx;
            it->second->on_router_advertisement(ra.value(), now_ms, policy_, fx);
            dispatch_effects(*it->second, fx);
        }
    }
    rearm_next_timer();
}

void Dhcpv6Daemon::handle_timer_readable() {
    uint64_t expirations = 0;
    while (read(timer_fd_, &expirations, sizeof(expirations)) > 0) {}
    ++timer_wakeups_;

    uint64_t now_ms = now_boottime_ms();
    for (auto& [_, sm] : machines_) {
        EngineEffects fx;
        sm->on_timer(now_ms, policy_, fx);
        dispatch_effects(*sm, fx);
    }
    rearm_next_timer();
}

void Dhcpv6Daemon::handle_ipc_accept() {
    while (true) {
        int cfd = accept4(ipc_listen_fd_, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (cfd < 0) {
            if (errno == EINTR) continue;
            break;
        }

        // Authenticate caller UID using SO_PEERCRED (only root=0 or our own app UID allowed)
        struct ucred cred {};
        socklen_t cred_len = sizeof(cred);
        if (getsockopt(cfd, SOL_SOCKET, SO_PEERCRED, &cred, &cred_len) < 0 ||
            (cred.uid != 0 && (config_.allowed_app_uid == 0 || cred.uid != config_.allowed_app_uid))) {
            close(cfd);
            continue;
        }

        struct epoll_event ev {};
        ev.events = EPOLLIN | EPOLLRDHUP;
        ev.data.fd = cfd;
        if (epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, cfd, &ev) < 0) {
            close(cfd);
            continue;
        }

        clients_[cfd] = ClientConn{cfd, false, ""};
    }
}

void Dhcpv6Daemon::disconnect_client(int client_fd) {
    epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, client_fd, nullptr);
    close(client_fd);
    clients_.erase(client_fd);
}

void Dhcpv6Daemon::handle_ipc_client_readable(int client_fd) {
    auto it = clients_.find(client_fd);
    if (it == clients_.end()) return;

    char buf[4096];
    while (true) {
        ssize_t n = recv(client_fd, buf, sizeof(buf), MSG_DONTWAIT);
        if (n == 0) {
            disconnect_client(client_fd);
            return;
        }
        if (n < 0) {
            if (errno == EINTR) continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) break;
            disconnect_client(client_fd);
            return;
        }
        it->second.recv_buf.append(buf, static_cast<size_t>(n));
        if (it->second.recv_buf.size() > 65536) {
            disconnect_client(client_fd);
            return;
        }
    }

    while (true) {
        size_t nl = it->second.recv_buf.find('\n');
        if (nl == std::string::npos) break;
        std::string line = it->second.recv_buf.substr(0, nl);
        it->second.recv_buf.erase(0, nl + 1);
        if (!line.empty()) {
            process_ipc_command(it->second, line);
            if (!running_ || clients_.find(client_fd) == clients_.end()) return;
        }
    }
}

void Dhcpv6Daemon::process_ipc_command(ClientConn& client, const std::string& line) {
    auto cmd_opt = json_get_string(line, "cmd");
    if (!cmd_opt.has_value()) return;
    const std::string& cmd = cmd_opt.value();
    uint64_t now_ms = now_boottime_ms();

    if (cmd == "subscribe") {
        client.subscribed = true;
        std::string snap = build_status_json() + "\n";
        if (!send_all_nonblocking(client.fd, snap.data(), snap.size())) {
            disconnect_client(client.fd);
        }
        return;
    }

    if (cmd == "get_status") {
        std::string snap = build_status_json() + "\n";
        if (!send_all_nonblocking(client.fd, snap.data(), snap.size())) {
            disconnect_client(client.fd);
        }
        return;
    }

    if (cmd == "update_policy") {
        bool was_enabled = policy_.enabled;
        auto prev_mode = policy_.mode;
        auto prev_duid_mode = policy_.duid_mode;
        auto prev_duid = policy_.base_duid;
        bool prev_pd = policy_.request_prefix_delegation;

        if (auto v = json_get_bool(line, "enabled")) policy_.enabled = *v;
        if (auto v = json_get_int(line, "mode")) {
            if (*v >= 0 && *v <= 2) policy_.mode = static_cast<AcquisitionMode>(*v);
        }
        if (auto v = json_get_bool(line, "fallback_slaac")) policy_.fallback_when_missing_slaac = *v;
        if (auto v = json_get_bool(line, "wifi")) policy_.enable_wifi = *v;
        if (auto v = json_get_bool(line, "ethernet")) policy_.enable_ethernet = *v;
        if (auto v = json_get_bool(line, "cellular")) policy_.enable_cellular = *v;
        if (auto v = json_get_bool(line, "rapid_commit")) policy_.rapid_commit = *v;
        if (auto v = json_get_bool(line, "request_pd")) policy_.request_prefix_delegation = *v;
        if (auto v = json_get_bool(line, "firewall_guard")) policy_.firewall_guard = *v;
        if (auto v = json_get_bool(line, "enable_logs")) {
            bool prev_logs = policy_.enable_logs;
            policy_.enable_logs = *v;
            if (!policy_.enable_logs) {
                logs_.clear();
            } else if (!prev_logs) {
                append_log("INFO", "Runtime logging enabled");
            }
        }
        if (auto v = json_get_int(line, "max_solicit")) {
            if (*v >= 2 && *v <= 10) policy_.max_solicit_attempts = static_cast<uint32_t>(*v);
        }
        if (auto v = json_get_int(line, "duid_mode")) {
            if (*v >= 0 && *v <= 4) policy_.duid_mode = static_cast<DuidMode>(*v);
        }
        if (auto v = json_get_string(line, "base_duid")) {
            if (auto b = hex_to_bytes(*v)) policy_.base_duid = *b;
        }
        if (json_get_bool(line, "regenerate_duid").value_or(false)) {
            policy_.base_duid = generate_duid_uuid();
            policy_.privacy_seed = generate_duid_uuid();
            append_log("INFO", "Regenerated fresh DUID & privacy seed");
        }

        save_persisted_policy();

        if (was_enabled && !policy_.enabled) {
            for (auto& [_, sm] : machines_) {
                EngineEffects fx;
                sm->release_and_reset(now_ms, fx);
                dispatch_effects(*sm, fx);
            }
            netlink_.remove_all_managed_addresses();
            guard_.set_firewall_guard(false);
            append_log("INFO", "Engine paused -> released active leases & entered 0-CPU standby");
        } else if (policy_.enabled &&
                   (!was_enabled || prev_mode != policy_.mode ||
                    prev_duid_mode != policy_.duid_mode || prev_duid != policy_.base_duid ||
                    prev_pd != policy_.request_prefix_delegation)) {
            for (auto& [_, sm] : machines_) {
                EngineEffects fx;
                sm->release_and_reset(now_ms, fx);
                dispatch_effects(*sm, fx);
            }
        }
        reconcile_interfaces();
        status_dirty_ = true;
    } else if (cmd == "renew") {
        std::string target = json_get_string(line, "ifname").value_or("all");
        for (auto& [_, sm] : machines_) {
            if (target == "all" || sm->ifname() == target) {
                EngineEffects fx;
                sm->manual_renew(now_ms, policy_, fx);
                dispatch_effects(*sm, fx);
            }
        }
        rearm_next_timer();
        status_dirty_ = true;
    } else if (cmd == "probe_ra") {
        std::string target = json_get_string(line, "ifname").value_or("all");
        for (auto& [_, sm] : machines_) {
            if (target == "all" || sm->ifname() == target) {
                EngineEffects fx;
                sm->manual_probe_ra(now_ms, policy_, fx);
                dispatch_effects(*sm, fx);
            }
        }
        rearm_next_timer();
        status_dirty_ = true;
    } else if (cmd == "release") {
        std::string target = json_get_string(line, "ifname").value_or("all");
        for (auto& [_, sm] : machines_) {
            if (target == "all" || sm->ifname() == target) {
                EngineEffects fx;
                sm->release_and_reset(now_ms, fx);
                dispatch_effects(*sm, fx);
            }
        }
        rearm_next_timer();
        status_dirty_ = true;
    } else if (cmd == "clear_logs") {
        logs_.clear();
        if (policy_.enable_logs) {
            append_log("INFO", "Diagnostic log cleared");
        }
        status_dirty_ = true;
    } else if (cmd == "emergency_clean") {
        perform_graceful_cleanup(true);
        policy_.enabled = false;
        save_persisted_policy();
        append_log("INFO", "Emergency zero-residue rollback completed: all leases released & rules removed");
        status_dirty_ = true;
    } else if (cmd == "shutdown") {
        perform_graceful_cleanup(true);
        std::string ack = "{\"type\":\"shutdown_ok\"}\n";
        (void)send_all_nonblocking(client.fd, ack.data(), ack.size());
        running_ = false;
        return;
    }

    std::string snap = build_status_json() + "\n";
    (void)send_all_nonblocking(client.fd, snap.data(), snap.size());
}

std::string Dhcpv6Daemon::build_status_json() const {
    uint64_t now_ms = now_boottime_ms();
    uint64_t uptime_sec = now_ms >= started_at_ms_ ? (now_ms - started_at_ms_) / 1000ULL : 0;

    uint64_t next_timer_sec = 0;
    for (const auto& [_, sm] : machines_) {
        uint64_t dl = sm->next_deadline_ms();
        if (dl > now_ms) {
            uint64_t rem = (dl - now_ms) / 1000ULL;
            if (next_timer_sec == 0 || rem < next_timer_sec) next_timer_sec = rem;
        }
    }

    std::ostringstream os;
    os << "{"
       << "\"type\":\"status\","
       << "\"version\":\"" << kDaemonVersion << "\","
       << "\"pid\":" << static_cast<int>(getpid()) << ","
       << "\"uptime_sec\":" << uptime_sec << ","
       << "\"rss_kb\":" << read_self_rss_kb() << ","
       << "\"timer_wakeups\":" << timer_wakeups_ << ","
       << "\"next_wakeup_sec\":" << next_timer_sec << ","
       << "\"firewall_guard_active\":" << (guard_.is_firewall_guard_active() ? "true" : "false") << ","
       << "\"policy\":{"
       << "\"enabled\":" << (policy_.enabled ? "true" : "false") << ","
       << "\"mode\":" << static_cast<int>(policy_.mode) << ","
       << "\"fallback_slaac\":" << (policy_.fallback_when_missing_slaac ? "true" : "false") << ","
       << "\"wifi\":" << (policy_.enable_wifi ? "true" : "false") << ","
       << "\"ethernet\":" << (policy_.enable_ethernet ? "true" : "false") << ","
       << "\"cellular\":" << (policy_.enable_cellular ? "true" : "false") << ","
       << "\"rapid_commit\":" << (policy_.rapid_commit ? "true" : "false") << ","
       << "\"request_pd\":" << (policy_.request_prefix_delegation ? "true" : "false") << ","
       << "\"firewall_guard\":" << (policy_.firewall_guard ? "true" : "false") << ","
       << "\"enable_logs\":" << (policy_.enable_logs ? "true" : "false") << ","
       << "\"max_solicit\":" << policy_.max_solicit_attempts << ","
       << "\"duid_mode\":" << static_cast<int>(policy_.duid_mode) << ","
       << "\"base_duid\":\"" << json_escape(bytes_to_hex(policy_.base_duid)) << "\""
       << "},"
       << "\"interfaces\":[";

    bool first_if = true;
    for (const auto& [idx, sm] : machines_) {
        if (!first_if) os << ",";
        first_if = false;

        TransportKind tk = TransportKind::OTHER;
        auto tk_it = machine_transports_.find(idx);
        if (tk_it != machine_transports_.end()) tk = tk_it->second;

        const auto& lease = sm->lease();
        uint64_t t1_rem = lease.t1_deadline_ms > now_ms ? (lease.t1_deadline_ms - now_ms) / 1000ULL : 0;
        uint64_t t2_rem = lease.t2_deadline_ms > now_ms ? (lease.t2_deadline_ms - now_ms) / 1000ULL : 0;
        uint64_t valid_rem = lease.valid_deadline_ms > now_ms ? (lease.valid_deadline_ms - now_ms) / 1000ULL : 0;

        os << "{"
           << "\"ifindex\":" << idx << ","
           << "\"ifname\":\"" << json_escape(sm->ifname()) << "\","
           << "\"transport\":\"" << NetlinkManager::transport_kind_name(tk) << "\","
           << "\"phase\":\"" << InterfaceStateMachine::phase_name(sm->phase()) << "\","
           << "\"link_local\":\"" << (sm->link_local() ? ipv6_to_string(*sm->link_local()) : "") << "\","
           << "\"active_duid\":\"" << json_escape(bytes_to_hex(sm->active_duid())) << "\","
           << "\"server_duid\":\"" << json_escape(bytes_to_hex(lease.server_duid)) << "\","
           << "\"server_pref\":" << static_cast<int>(lease.server_preference) << ","
           << "\"t1_sec\":" << lease.t1_sec << ","
           << "\"t2_sec\":" << lease.t2_sec << ","
           << "\"t1_remaining_sec\":" << t1_rem << ","
           << "\"t2_remaining_sec\":" << t2_rem << ","
           << "\"valid_remaining_sec\":" << valid_rem << ","
           << "\"tx_packets\":" << sm->tx_packets() << ","
           << "\"rx_packets\":" << sm->rx_packets() << ",";

        if (sm->last_ra().has_value()) {
            const auto& ra = sm->last_ra().value();
            os << "\"ra\":{"
               << "\"present\":true,"
               << "\"router\":\"" << ipv6_to_string(ra.router_address) << "\","
               << "\"managed\":" << (ra.managed_flag ? "true" : "false") << ","
               << "\"other\":" << (ra.other_flag ? "true" : "false") << ","
               << "\"slaac\":" << (ra.has_slaac_prefix() ? "true" : "false") << ","
               << "\"rdnss_count\":" << ra.rdnss_servers.size()
               << "},";
        } else {
            os << "\"ra\":{\"present\":false,\"router\":\"\",\"managed\":false,\"other\":false,\"slaac\":false,\"rdnss_count\":0},";
        }

        os << "\"addresses\":[";
        for (size_t i = 0; i < lease.addresses.size(); ++i) {
            if (i > 0) os << ",";
            os << "{"
               << "\"ip\":\"" << ipv6_to_string(lease.addresses[i].address) << "\","
               << "\"preferred_sec\":" << lease.addresses[i].preferred_lifetime << ","
               << "\"valid_sec\":" << lease.addresses[i].valid_lifetime
               << "}";
        }
        os << "],";

        os << "\"prefixes\":[";
        for (size_t i = 0; i < lease.prefixes.size(); ++i) {
            if (i > 0) os << ",";
            os << "{"
               << "\"prefix\":\"" << ipv6_to_string(lease.prefixes[i].prefix) << "/"
               << static_cast<int>(lease.prefixes[i].prefix_length) << "\","
               << "\"preferred_sec\":" << lease.prefixes[i].preferred_lifetime << ","
               << "\"valid_sec\":" << lease.prefixes[i].valid_lifetime
               << "}";
        }
        os << "],";

        os << "\"dns_servers\":[";
        for (size_t i = 0; i < lease.dns_servers.size(); ++i) {
            if (i > 0) os << ",";
            os << "\"" << ipv6_to_string(lease.dns_servers[i]) << "\"";
        }
        os << "],";

        os << "\"domains\":[";
        for (size_t i = 0; i < lease.domain_list.size(); ++i) {
            if (i > 0) os << ",";
            os << "\"" << json_escape(lease.domain_list[i]) << "\"";
        }
        os << "]";

        os << "}";
    }

    os << "],\"logs\":[";
    bool first_log = true;
    for (const auto& l : logs_) {
        if (!first_log) os << ",";
        first_log = false;
        os << "\"" << json_escape(l) << "\"";
    }
    os << "]}";
    return os.str();
}

void Dhcpv6Daemon::broadcast_status_if_dirty() {
    if (!status_dirty_) return;
    status_dirty_ = false;
    if (clients_.empty()) return;

    std::string payload;
    std::vector<int> dead;
    for (auto& [fd, c] : clients_) {
        if (!c.subscribed) continue;
        if (payload.empty()) {
            payload = build_status_json() + "\n";
        }
        if (!send_all_nonblocking(fd, payload.data(), payload.size())) {
            dead.push_back(fd);
        }
    }
    for (int fd : dead) {
        disconnect_client(fd);
    }
}

void Dhcpv6Daemon::perform_graceful_cleanup(bool send_releases) {
    uint64_t now_ms = now_boottime_ms();
    if (send_releases) {
        for (auto& [_, sm] : machines_) {
            EngineEffects fx;
            sm->release_and_reset(now_ms, fx);
            dispatch_effects(*sm, fx);
        }
    }
    netlink_.remove_all_managed_addresses();
    guard_.set_firewall_guard(false);
    rearm_next_timer();
}

int Dhcpv6Daemon::run(int ready_notify_fd) {
    auto notify_parent = [&](const std::string& msg) {
        if (ready_notify_fd >= 0) {
            (void)write(ready_notify_fd, msg.data(), msg.size());
            close(ready_notify_fd);
            ready_notify_fd = -1;
        }
    };

    if (!guard_.acquire_pid_lock()) {
        notify_parent("OK:already_running\n");
        return 0;
    }

    started_at_ms_ = now_boottime_ms();
    load_persisted_policy();

    std::string init_error;
    if (!setup_epoll_and_sockets(init_error)) {
        write_last_error(init_error);
        notify_parent("ERR:" + init_error + "\n");
        std::fprintf(stderr, "KanoDHCPv6d startup failed: %s\n", init_error.c_str());
        return 1;
    }
    unlink((config_.work_dir + "/last_error.txt").c_str());

    append_log(
        "INFO",
        std::string("KanoDHCPv6 native engine v") + kDaemonVersion +
            (dhcp_is_raw_
                 ? " started (BPF raw UDP 546 coexistence + epoll + timerfd, 0% idle CPU)"
                 : " started (UDP 546 + epoll + timerfd, 0% idle CPU)")
    );

    notify_parent("OK:started\n");

    running_ = true;
    reconcile_interfaces();
    broadcast_status_if_dirty();

    struct epoll_event events[16];
    while (running_) {
        int nfds = epoll_wait(epoll_fd_, events, 16, -1);
        if (nfds < 0) {
            if (errno == EINTR) continue;
            break;
        }

        bool netlink_changed = false;
        for (int i = 0; i < nfds; ++i) {
            int fd = events[i].data.fd;
            if (fd == netlink_.event_fd()) {
                if (netlink_.drain_events()) netlink_changed = true;
            } else if (fd == dhcp_udp_fd_) {
                handle_dhcpv6_readable();
            } else if (fd == ra_icmp_fd_) {
                handle_ra_readable();
            } else if (fd == timer_fd_) {
                handle_timer_readable();
            } else if (fd == ipc_listen_fd_) {
                handle_ipc_accept();
            } else if (fd == signal_fd_) {
                struct signalfd_siginfo fdsi {};
                (void)read(signal_fd_, &fdsi, sizeof(fdsi));
                append_log("INFO", "Received termination signal -> releasing leases & cleaning up");
                perform_graceful_cleanup(true);
                running_ = false;
                break;
            } else if (clients_.find(fd) != clients_.end()) {
                handle_ipc_client_readable(fd);
            } else {
                // Uninstall inotify watchdog event
                if (guard_.check_uninstall_triggered()) {
                    perform_graceful_cleanup(true);
                    unlink((config_.work_dir + "/dhcpv6d.sock").c_str());
                    unlink((config_.work_dir + "/daemon_policy.json").c_str());
                    running_ = false;
                    break;
                }
            }
        }

        if (running_ && guard_.is_runtime_unlinked()) {
            perform_graceful_cleanup(true);
            unlink((config_.work_dir + "/dhcpv6d.sock").c_str());
            unlink((config_.work_dir + "/daemon_policy.json").c_str());
            running_ = false;
            break;
        }
        if (running_ && netlink_changed) {
            reconcile_interfaces();
        }
        if (running_) {
            broadcast_status_if_dirty();
        }
    }

    return 0;
}

int run_ipc_stdio_client(const std::string& sock_path) {
    int sock = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (sock < 0) return 1;

    struct sockaddr_un sun {};
    sun.sun_family = AF_UNIX;
    if (sock_path.size() >= sizeof(sun.sun_path)) {
        close(sock);
        return 1;
    }
    std::snprintf(sun.sun_path, sizeof(sun.sun_path), "%s", sock_path.c_str());

    if (connect(sock, reinterpret_cast<struct sockaddr*>(&sun), sizeof(sun)) < 0) {
        close(sock);
        return 2;
    }

    int ep = epoll_create1(EPOLL_CLOEXEC);
    if (ep < 0) {
        close(sock);
        return 1;
    }

    struct epoll_event ev {};
    ev.events = EPOLLIN | EPOLLRDHUP;
    ev.data.fd = STDIN_FILENO;
    epoll_ctl(ep, EPOLL_CTL_ADD, STDIN_FILENO, &ev);
    ev.data.fd = sock;
    epoll_ctl(ep, EPOLL_CTL_ADD, sock, &ev);

    char buf[8192];
    struct epoll_event events[4];
    bool active = true;
    bool stdin_eof = false;
    while (active) {
        int n = epoll_wait(ep, events, 4, stdin_eof ? 500 : -1);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0 && stdin_eof) {
            break;
        }
        for (int i = 0; i < n; ++i) {
            int fd = events[i].data.fd;
            if (fd == STDIN_FILENO) {
                ssize_t r = read(STDIN_FILENO, buf, sizeof(buf));
                if (r < 0) {
                    if (errno == EINTR) continue;
                    active = false;
                    break;
                }
                if (r == 0) {
                    epoll_ctl(ep, EPOLL_CTL_DEL, STDIN_FILENO, nullptr);
                    shutdown(sock, SHUT_WR);
                    stdin_eof = true;
                } else if (!send_all_nonblocking(sock, buf, static_cast<size_t>(r))) {
                    active = false;
                    break;
                }
            } else if (fd == sock) {
                ssize_t r = recv(sock, buf, sizeof(buf), 0);
                if (r <= 0) {
                    active = false;
                    break;
                }
                ssize_t written = 0;
                while (written < r) {
                    ssize_t w = write(STDOUT_FILENO, buf + written, static_cast<size_t>(r - written));
                    if (w <= 0) {
                        active = false;
                        break;
                    }
                    written += w;
                }
            }
        }
    }

    close(ep);
    close(sock);
    return 0;
}

} // namespace kanodhcpv6
