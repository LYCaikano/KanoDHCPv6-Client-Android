#include "daemon_loop.hpp"
#include "netlink_manager.hpp"
#include "system_guard.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace {

bool daemonize_and_wait_ready(const kanodhcpv6::DaemonConfig& cfg) {
    int ready_pipe[2]{-1, -1};
    if (pipe(ready_pipe) != 0) {
        return false;
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(ready_pipe[0]);
        close(ready_pipe[1]);
        return false;
    }
    if (pid > 0) {
        close(ready_pipe[1]);
        char buf[512]{};
        ssize_t n = read(ready_pipe[0], buf, sizeof(buf) - 1);
        close(ready_pipe[0]);
        if (n <= 0) {
            std::fprintf(stderr, "Daemon exited unexpectedly before reporting readiness\n");
            return false;
        }
        buf[n] = '\0';
        std::string status(buf);
        if (status.rfind("OK:", 0) == 0) {
            return true;
        }
        std::fprintf(stderr, "%s", status.c_str());
        return false;
    }

    close(ready_pipe[0]);
    if (setsid() < 0) {
        const char* msg = "ERR:setsid failed\n";
        (void)write(ready_pipe[1], msg, std::strlen(msg));
        close(ready_pipe[1]);
        _exit(1);
    }

    pid = fork();
    if (pid < 0) {
        const char* msg = "ERR:second fork failed\n";
        (void)write(ready_pipe[1], msg, std::strlen(msg));
        close(ready_pipe[1]);
        _exit(1);
    }
    if (pid > 0) {
        close(ready_pipe[1]);
        _exit(0);
    }

    umask(0077);
    (void)chdir("/");

    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
        dup2(devnull, STDIN_FILENO);
        dup2(devnull, STDOUT_FILENO);
        dup2(devnull, STDERR_FILENO);
        if (devnull > 2) close(devnull);
    }

    int rc = 1;
    {
        kanodhcpv6::Dhcpv6Daemon daemon(cfg);
        rc = daemon.run(ready_pipe[1]);
    }
    _exit(rc);
}

} // namespace

int main(int argc, char* argv[]) {
    bool run_daemon = false;
    bool foreground = false;
    bool run_cleanup = false;
    std::string client_sock;
    std::string work_dir = "/data/local/tmp/kanodhcpv6";
    uid_t app_uid = 0;
    std::vector<std::string> watch_dirs;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--version" || arg == "-v") {
            std::printf("KanoDHCPv6d %s\n", kanodhcpv6::Dhcpv6Daemon::kDaemonVersion);
            return 0;
        } else if (arg == "--daemon") {
            run_daemon = true;
        } else if (arg == "--foreground") {
            run_daemon = true;
            foreground = true;
        } else if (arg == "--cleanup") {
            run_cleanup = true;
        } else if (arg == "--client" && i + 1 < argc) {
            client_sock = argv[++i];
        } else if (arg == "--work-dir" && i + 1 < argc) {
            work_dir = argv[++i];
        } else if (arg == "--app-uid" && i + 1 < argc) {
            app_uid = static_cast<uid_t>(std::strtoul(argv[++i], nullptr, 10));
        } else if (arg == "--watch-dir" && i + 1 < argc) {
            watch_dirs.emplace_back(argv[++i]);
        }
    }

    if (!client_sock.empty()) {
        return kanodhcpv6::run_ipc_stdio_client(client_sock);
    }

    if (run_cleanup) {
        kanodhcpv6::NetlinkManager nl(work_dir + "/lease_ledger.txt");
        if (nl.open_sockets()) {
            nl.recover_stale_ledger();
        }
        kanodhcpv6::SystemGuard::cleanup_tagged_firewall_rules();
        unlink((work_dir + "/dhcpv6d.sock").c_str());
        unlink((work_dir + "/dhcpv6d.pid").c_str());
        return 0;
    }

    if (run_daemon) {
        mkdir(work_dir.c_str(), 0700);
        if (app_uid > 0) {
            (void)chown(work_dir.c_str(), app_uid, app_uid);
        }
        kanodhcpv6::DaemonConfig cfg;
        cfg.work_dir = work_dir;
        cfg.allowed_app_uid = app_uid;
        cfg.watch_dirs = std::move(watch_dirs);
        if (!foreground) {
            return daemonize_and_wait_ready(cfg) ? 0 : 1;
        }
        kanodhcpv6::Dhcpv6Daemon daemon(std::move(cfg));
        return daemon.run();
    }

    std::fprintf(
        stderr,
        "Usage: %s [--daemon|--foreground|--client <sock>|--cleanup|--version] "
        "[--work-dir <dir>] [--app-uid <uid>] [--watch-dir <dir>]\n",
        argv[0]
    );
    return 1;
}
