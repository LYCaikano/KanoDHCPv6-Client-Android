#pragma once

#include <string>
#include <vector>

namespace kanodhcpv6 {

class SystemGuard {
public:
    SystemGuard(std::string work_dir, std::vector<std::string> watch_dirs);
    ~SystemGuard();

    bool acquire_pid_lock();
    void release_pid_lock();

    // Opens inotify watch on work_dir & app data directories so uninstalling or wiping the APK
    // triggers immediate automatic zero-residue cleanup even on Android f2fs / bind-mounted /data/user/0.
    int open_uninstall_watchdog();
    bool check_uninstall_triggered() const;
    bool is_runtime_unlinked() const;
    void close_uninstall_watchdog();

    // Non-destructive tagged ip6tables rule allowing incoming DHCPv6 link-local UDP 546 replies.
    bool set_firewall_guard(bool enabled);
    bool is_firewall_guard_active() const { return firewall_active_; }

    static void cleanup_tagged_firewall_rules();

private:
    std::string work_dir_;
    std::vector<std::string> watch_dirs_;
    std::vector<std::string> active_watch_dirs_;
    int lock_fd_ = -1;
    int inotify_fd_ = -1;
    bool firewall_active_ = false;
};

} // namespace kanodhcpv6
