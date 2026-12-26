#include "system_guard.hpp"

#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace kanodhcpv6 {

namespace {

int run_binary_argv(const char* path, const std::vector<const char*>& args) {
    if (access(path, X_OK) != 0) return -1;
    pid_t pid = fork();
    if (pid < 0) return -1;
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > 2) close(devnull);
        }
        execv(path, const_cast<char* const*>(args.data()));
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) return -1;
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

const char* find_ip6tables_binary() {
    const char* candidates[] = {
        "/system/bin/ip6tables",
        "/sbin/ip6tables",
        "/usr/sbin/ip6tables",
        "/usr/bin/ip6tables"
    };
    for (const char* c : candidates) {
        if (access(c, X_OK) == 0) return c;
    }
    return nullptr;
}

} // namespace

SystemGuard::SystemGuard(std::string work_dir, std::vector<std::string> watch_dirs)
    : work_dir_(std::move(work_dir)),
      watch_dirs_(std::move(watch_dirs)) {}

SystemGuard::~SystemGuard() {
    if (firewall_active_) {
        set_firewall_guard(false);
    }
    close_uninstall_watchdog();
    release_pid_lock();
}

bool SystemGuard::acquire_pid_lock() {
    mkdir(work_dir_.c_str(), 0700);
    std::string pid_path = work_dir_ + "/dhcpv6d.pid";
    lock_fd_ = open(pid_path.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644);
    if (lock_fd_ < 0) return false;
    if (flock(lock_fd_, LOCK_EX | LOCK_NB) < 0) {
        close(lock_fd_);
        lock_fd_ = -1;
        return false;
    }
    if (ftruncate(lock_fd_, 0) == 0) {
        char buf[32];
        int len = std::snprintf(buf, sizeof(buf), "%d\n", static_cast<int>(getpid()));
        if (len > 0) {
            (void)write(lock_fd_, buf, static_cast<size_t>(len));
        }
    }
    return true;
}

void SystemGuard::release_pid_lock() {
    if (lock_fd_ >= 0) {
        std::string pid_path = work_dir_ + "/dhcpv6d.pid";
        unlink(pid_path.c_str());
        flock(lock_fd_, LOCK_UN);
        close(lock_fd_);
        lock_fd_ = -1;
    }
}

int SystemGuard::open_uninstall_watchdog() {
    close_uninstall_watchdog();
    active_watch_dirs_.clear();

    inotify_fd_ = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (inotify_fd_ < 0) return -1;

    int watches = 0;
    // 1. Watch work_dir_ directly for child file deletions (IN_DELETE fires immediately when installd
    // unlinks dhcpv6d.sock / dhcpv6d.pid during pm uninstall or pm clear, even on bind-mounts / f2fs!)
    if (!work_dir_.empty() && access(work_dir_.c_str(), F_OK) == 0) {
        int wd = inotify_add_watch(
            inotify_fd_,
            work_dir_.c_str(),
            IN_DELETE | IN_DELETE_SELF | IN_MOVE_SELF | IN_ATTRIB
        );
        if (wd >= 0) {
            ++watches;
            active_watch_dirs_.push_back(work_dir_);
        }
    }

    // 2. Watch DE & CE package data directories (and their immediate parent for directory removal)
    for (const auto& dir : watch_dirs_) {
        if (dir.empty() || access(dir.c_str(), F_OK) != 0) continue;
        int wd = inotify_add_watch(
            inotify_fd_,
            dir.c_str(),
            IN_DELETE | IN_DELETE_SELF | IN_MOVE_SELF | IN_ATTRIB
        );
        if (wd >= 0) {
            ++watches;
            active_watch_dirs_.push_back(dir);
        }
    }

    if (watches == 0) {
        close_uninstall_watchdog();
        return -1;
    }
    return inotify_fd_;
}

bool SystemGuard::is_runtime_unlinked() const {
    if (!work_dir_.empty()) {
        if (access(work_dir_.c_str(), F_OK) != 0) return true;
        std::string sock_path = work_dir_ + "/dhcpv6d.sock";
        if (access(sock_path.c_str(), F_OK) != 0) return true;
    }
    for (const auto& dir : active_watch_dirs_) {
        if (access(dir.c_str(), F_OK) != 0) return true;
    }
    return false;
}

bool SystemGuard::check_uninstall_triggered() const {
    if (inotify_fd_ < 0) return is_runtime_unlinked();
    alignas(struct inotify_event) char buf[2048];
    bool relevant_event = false;
    while (true) {
        ssize_t n = read(inotify_fd_, buf, sizeof(buf));
        if (n <= 0) break;
        size_t pos = 0;
        while (pos < static_cast<size_t>(n)) {
            auto* ev = reinterpret_cast<struct inotify_event*>(buf + pos);
            if ((ev->mask & (IN_DELETE | IN_DELETE_SELF | IN_MOVE_SELF | IN_IGNORED | IN_ATTRIB)) != 0) {
                relevant_event = true;
            }
            pos += sizeof(struct inotify_event) + ev->len;
        }
    }
    if (!relevant_event) return false;
    return is_runtime_unlinked();
}

void SystemGuard::close_uninstall_watchdog() {
    if (inotify_fd_ >= 0) {
        close(inotify_fd_);
        inotify_fd_ = -1;
    }
}

void SystemGuard::cleanup_tagged_firewall_rules() {
    const char* bin = find_ip6tables_binary();
    if (bin == nullptr) return;

    // Remove up to 4 matching tagged rules cleanly without affecting any untagged Android netd rules
    for (int i = 0; i < 4; ++i) {
        std::vector<const char*> del_cmd = {
            bin, "-w", "2", "-D", "INPUT",
            "-p", "udp", "--dport", "546",
            "-s", "fe80::/10",
            "-m", "comment", "--comment", "KanoDHCPv6_Guard",
            "-j", "ACCEPT", nullptr
        };
        if (run_binary_argv(bin, del_cmd) != 0) {
            std::vector<const char*> del_nocomment = {
                bin, "-w", "2", "-D", "INPUT",
                "-p", "udp", "--dport", "546",
                "-s", "fe80::/10",
                "-j", "KanoDHCPv6_ACCEPT", nullptr
            };
            (void)run_binary_argv(bin, del_nocomment);
            break;
        }
    }
}

bool SystemGuard::set_firewall_guard(bool enabled) {
    const char* bin = find_ip6tables_binary();
    if (bin == nullptr) {
        firewall_active_ = false;
        return false;
    }

    if (!enabled) {
        cleanup_tagged_firewall_rules();
        firewall_active_ = false;
        return true;
    }

    std::vector<const char*> check_cmd = {
        bin, "-w", "2", "-C", "INPUT",
        "-p", "udp", "--dport", "546",
        "-s", "fe80::/10",
        "-m", "comment", "--comment", "KanoDHCPv6_Guard",
        "-j", "ACCEPT", nullptr
    };
    if (run_binary_argv(bin, check_cmd) == 0) {
        firewall_active_ = true;
        return true;
    }

    std::vector<const char*> insert_cmd = {
        bin, "-w", "2", "-I", "INPUT", "1",
        "-p", "udp", "--dport", "546",
        "-s", "fe80::/10",
        "-m", "comment", "--comment", "KanoDHCPv6_Guard",
        "-j", "ACCEPT", nullptr
    };
    firewall_active_ = (run_binary_argv(bin, insert_cmd) == 0);
    return firewall_active_;
}

} // namespace kanodhcpv6
