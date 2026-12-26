#pragma once

#include "dhcpv6_state_machine.hpp"
#include "netlink_manager.hpp"
#include "system_guard.hpp"

#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <sys/types.h>
#include <vector>

namespace kanodhcpv6 {

struct DaemonConfig {
    std::string work_dir;
    uid_t allowed_app_uid = 0;
    std::vector<std::string> watch_dirs;
};

class Dhcpv6Daemon {
public:
    static constexpr const char* kDaemonVersion = "2.1.0";

    explicit Dhcpv6Daemon(DaemonConfig config);
    ~Dhcpv6Daemon();

    int run(int ready_notify_fd = -1);

private:
    struct ClientConn {
        int fd = -1;
        bool subscribed = false;
        std::string recv_buf;
    };

    bool setup_epoll_and_sockets(std::string& out_error);
    int open_dhcpv6_udp_socket(bool& out_is_raw, std::string& out_error);
    int open_ipc_unix_socket(std::string& out_error);
    void load_persisted_policy();
    void save_persisted_policy() const;
    void write_last_error(const std::string& err) const;

    uint64_t now_boottime_ms() const;
    void append_log(const std::string& level, const std::string& text);

    bool is_transport_enabled(TransportKind kind) const;
    void reconcile_interfaces();
    void dispatch_effects(InterfaceStateMachine& sm, const EngineEffects& effects);
    bool send_dhcpv6_multicast(int ifindex, const Ipv6Bytes& src_link_local, const std::vector<uint8_t>& packet);

    void handle_dhcpv6_readable();
    void handle_ra_readable();
    void handle_timer_readable();
    void handle_ipc_accept();
    void handle_ipc_client_readable(int client_fd);
    void disconnect_client(int client_fd);
    void process_ipc_command(ClientConn& client, const std::string& line);

    void rearm_next_timer();
    std::string build_status_json() const;
    void broadcast_status_if_dirty();
    void perform_graceful_cleanup(bool send_releases);

    DaemonConfig config_;
    NetlinkManager netlink_;
    SystemGuard guard_;
    PolicySettings policy_;

    int epoll_fd_ = -1;
    int timer_fd_ = -1;
    int dhcp_udp_fd_ = -1;
    bool dhcp_is_raw_ = false;
    int ra_icmp_fd_ = -1;
    int ipc_listen_fd_ = -1;
    int signal_fd_ = -1;

    bool running_ = false;
    bool status_dirty_ = false;
    uint64_t started_at_ms_ = 0;
    uint64_t timer_wakeups_ = 0;

    std::map<int, std::unique_ptr<InterfaceStateMachine>> machines_;
    std::map<int, TransportKind> machine_transports_;
    std::map<int, ClientConn> clients_;
    std::deque<std::string> logs_;
};

// Runs a lightweight stdio <-> Unix socket proxy so the unprivileged app can talk to dhcpv6d
// through a single persistent su stream even on custom SELinux policies without connectto rules.
int run_ipc_stdio_client(const std::string& sock_path);

} // namespace kanodhcpv6
