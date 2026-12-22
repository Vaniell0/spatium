// SPDX-License-Identifier: BUSL-1.1
// One process with a deadline: a step of a loop is a command of the project (a build, a suite, a law check), its output
// read whole as it comes, and a step that outlives its deadline is killed with everything it started rather than left to
// hold the judge. POSIX only; the core includes nothing of a library.
//
//   process::Output o = process::run("ninja -C build tests", tree, 3600);
//   o.code, o.timed_out, o.seconds, o.text   // stdout and stderr together, as they came
//
// The child runs in its own process group, so the deadline reaches a compiler it started; its stdin is /dev/null, so a
// step that asks a question gets no answer instead of the judge's terminal.
#pragma once

#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>

namespace rsc::process {

struct Output {
    int code = -1;         // the exit status; 128 + the signal when one ended it; 127 when it could not start
    bool timed_out = false;
    double seconds = 0;
    std::string text;
};

// Runs `cmd` through /bin/sh in `cwd`, killed after `timeout_s` seconds (0: no deadline).
inline Output run(const std::string& cmd, const std::string& cwd, double timeout_s = 0) {
    const auto t0 = std::chrono::steady_clock::now();
    int fds[2];
    if (pipe(fds) != 0) return {127, false, 0, "cannot make a pipe: " + std::string(std::strerror(errno))};
    const pid_t pid = fork();
    if (pid < 0) {
        close(fds[0]);
        close(fds[1]);
        return {127, false, 0, "cannot fork: " + std::string(std::strerror(errno))};
    }
    if (pid == 0) {
        setpgid(0, 0);
        if (dup2(fds[1], STDOUT_FILENO) < 0 || dup2(fds[1], STDERR_FILENO) < 0) _exit(127);
        if (const int null = open("/dev/null", O_RDONLY); null >= 0) dup2(null, STDIN_FILENO);
        close(fds[0]);
        close(fds[1]);
        if (chdir(cwd.c_str()) != 0) _exit(127);
        execl("/bin/sh", "sh", "-c", cmd.c_str(), static_cast<char*>(nullptr));
        _exit(127);
    }
    close(fds[1]);
    Output out;
    bool eof = false, exited = false;
    int status = 0;
    char buf[8192];
    while (!(eof && exited)) {
        pollfd p{fds[0], POLLIN, 0};
        if (poll(&p, 1, 100) > 0) {
            const ssize_t n = read(fds[0], buf, sizeof buf);
            if (n > 0) out.text.append(buf, std::size_t(n));
            else if (n == 0 || errno != EINTR) eof = true;
        }
        if (!exited && waitpid(pid, &status, WNOHANG) == pid) exited = true;
        // The deadline holds until the pipe closes, not until the child exits: a descendant it left behind (a server, a
        // daemon) can hold the pipe open, and its output so far is no complete answer -- timed out, the group killed.
        if (!(eof && exited) && timeout_s > 0 &&
            std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() > timeout_s) {
            kill(-pid, SIGKILL);
            if (!exited) {
                kill(pid, SIGKILL);
                waitpid(pid, &status, 0);
            }
            exited = out.timed_out = true;
            break;
        }
    }
    close(fds[0]);
    if (!exited) {   // a writer that outlived the child (a daemon): the group goes with it
        kill(-pid, SIGKILL);
        waitpid(pid, &status, 0);
    }
    out.code = WIFEXITED(status) ? WEXITSTATUS(status) : WIFSIGNALED(status) ? 128 + WTERMSIG(status) : -1;
    out.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    return out;
}

}  // namespace rsc::process
