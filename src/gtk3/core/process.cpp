#include "core/process.h"
#include "core/util.h"

#include <glib.h>
#include <glib-unix.h>

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <mutex>
#include <poll.h>
#include <sys/wait.h>
#include <unistd.h>

extern char **environ;

namespace {

std::mutex g_activeMutex;
std::vector<std::weak_ptr<ChildProcess>> g_active;

void setNonBlocking(int fd) {
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) fcntl(fd, F_SETFL, flags | O_NONBLOCK);
}

std::vector<std::string> buildEnvStrings(const std::map<std::string, std::string> &env) {
    std::vector<std::string> out;
    out.reserve(env.size());
    for (const auto &[k, v] : env) {
        out.push_back(k + "=" + v);
    }
    return out;
}

} // namespace

ChildProcess::~ChildProcess() {
    cleanupWatchers();
    unregisterActive();
}

std::map<std::string, std::string> ChildProcess::currentEnvironment() {
    std::map<std::string, std::string> env;
    if (!environ) return env;
    for (char **p = environ; *p; ++p) {
        std::string_view entry(*p);
        size_t eq = entry.find('=');
        if (eq != std::string_view::npos) {
            env[std::string(entry.substr(0, eq))] = std::string(entry.substr(eq + 1));
        }
    }
    return env;
}

std::vector<std::shared_ptr<ChildProcess>> ChildProcess::activeProcesses() {
    std::lock_guard<std::mutex> lock(g_activeMutex);
    std::vector<std::shared_ptr<ChildProcess>> result;
    for (auto it = g_active.begin(); it != g_active.end();) {
        if (auto sp = it->lock()) {
            if (sp->isRunning()) result.push_back(sp);
            ++it;
        } else {
            it = g_active.erase(it);
        }
    }
    return result;
}

void ChildProcess::registerActive() {
    std::lock_guard<std::mutex> lock(g_activeMutex);
    g_active.push_back(weak_from_this());
}

void ChildProcess::unregisterActive() {
    std::lock_guard<std::mutex> lock(g_activeMutex);
    for (auto it = g_active.begin(); it != g_active.end();) {
        auto sp = it->lock();
        if (!sp || sp.get() == this) {
            it = g_active.erase(it);
        } else {
            ++it;
        }
    }
}

void ChildProcess::cleanupWatchers() {
    if (m_stdoutWatch) {
        g_source_remove(m_stdoutWatch);
        m_stdoutWatch = 0;
    }
    if (m_stderrWatch) {
        g_source_remove(m_stderrWatch);
        m_stderrWatch = 0;
    }
    if (m_childWatch) {
        g_source_remove(m_childWatch);
        m_childWatch = 0;
    }
    if (m_stdoutFd >= 0) {
        close(m_stdoutFd);
        m_stdoutFd = -1;
    }
    if (m_stderrFd >= 0) {
        close(m_stderrFd);
        m_stderrFd = -1;
    }
}

void ChildProcess::drainFd(int fd, bool isErr) {
    char buf[4096];
    for (;;) {
        ssize_t n = read(fd, buf, sizeof(buf));
        if (n > 0) {
            std::string chunk(buf, static_cast<size_t>(n));
            if (isErr) {
                if (onStderr) onStderr(chunk);
            } else {
                if (onStdout) onStdout(chunk);
            }
        } else {
            break;
        }
    }
}

void ChildProcess::handleExit(int status) {
    if (m_stdoutFd >= 0) drainFd(m_stdoutFd, false);
    if (m_stderrFd >= 0) drainFd(m_stderrFd, true);
    cleanupWatchers();

    if (WIFEXITED(status)) {
        m_exitCode = WEXITSTATUS(status);
        m_crashed = false;
    } else if (WIFSIGNALED(status)) {
        m_exitCode = 128 + WTERMSIG(status);
        m_crashed = true;
    } else {
        m_exitCode = -1;
        m_crashed = true;
    }
    m_running.store(false, std::memory_order_release);
    unregisterActive();

    if (!m_finishEmitted) {
        m_finishEmitted = true;
        auto cb = onFinished;
        if (cb) cb(m_exitCode, m_crashed);
    }
}

bool ChildProcess::start() {
    if (m_program.empty()) {
        m_failedToStart = true;
        return false;
    }

    int outPipe[2] = {-1, -1};
    int errPipe[2] = {-1, -1};
    int execPipe[2] = {-1, -1};

    if (pipe(outPipe) != 0) {
        m_failedToStart = true;
        return false;
    }
    if (!m_mergeChannels && pipe(errPipe) != 0) {
        close(outPipe[0]); close(outPipe[1]);
        m_failedToStart = true;
        return false;
    }
    if (pipe(execPipe) != 0) {
        close(outPipe[0]); close(outPipe[1]);
        if (errPipe[0] >= 0) { close(errPipe[0]); close(errPipe[1]); }
        m_failedToStart = true;
        return false;
    }
    fcntl(execPipe[1], F_SETFD, FD_CLOEXEC);

    // Prepare argv and envp before fork (async-signal-safe)
    std::vector<char *> argv;
    argv.push_back(const_cast<char *>(m_program.c_str()));
    for (const auto &a : m_args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);

    std::vector<std::string> envBuf;
    std::vector<char *> envp;
    bool customEnv = !m_env.empty();
    if (customEnv) {
        envBuf = buildEnvStrings(m_env);
        for (auto &s : envBuf) envp.push_back(s.data());
        envp.push_back(nullptr);
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(outPipe[0]); close(outPipe[1]);
        if (errPipe[0] >= 0) { close(errPipe[0]); close(errPipe[1]); }
        close(execPipe[0]); close(execPipe[1]);
        m_failedToStart = true;
        return false;
    }

    if (pid == 0) {
        // Child process
        close(outPipe[0]);
        close(execPipe[0]);
        if (errPipe[0] >= 0) close(errPipe[0]);

        int devNull = open("/dev/null", O_RDONLY);
        if (devNull >= 0) {
            dup2(devNull, STDIN_FILENO);
            close(devNull);
        }
        dup2(outPipe[1], STDOUT_FILENO);
        if (m_mergeChannels) {
            dup2(outPipe[1], STDERR_FILENO);
        } else {
            dup2(errPipe[1], STDERR_FILENO);
            close(errPipe[1]);
        }
        close(outPipe[1]);

        if (!m_workingDir.empty()) {
            if (chdir(m_workingDir.c_str()) != 0) {
                int err = errno;
                if (write(execPipe[1], &err, sizeof(err)) < 0) {}
                _exit(127);
            }
        }

        if (customEnv) {
            // Search PATH if program has no '/'
            if (m_program.find('/') != std::string::npos) {
                execve(m_program.c_str(), argv.data(), envp.data());
            } else {
                environ = envp.data();
                execvp(m_program.c_str(), argv.data());
            }
        } else {
            execvp(m_program.c_str(), argv.data());
        }
        int err = errno;
        if (write(execPipe[1], &err, sizeof(err)) < 0) {}
        _exit(127);
    }

    // Parent process
    close(outPipe[1]);
    close(execPipe[1]);
    if (errPipe[1] >= 0) close(errPipe[1]);

    int execErr = 0;
    ssize_t n = read(execPipe[0], &execErr, sizeof(execErr));
    close(execPipe[0]);

    if (n > 0) {
        // exec failed in child
        int st = 0;
        waitpid(pid, &st, 0);
        close(outPipe[0]);
        if (errPipe[0] >= 0) close(errPipe[0]);
        m_failedToStart = true;
        return false;
    }

    m_pid = pid;
    m_stdoutFd = outPipe[0];
    m_stderrFd = errPipe[0];
    setNonBlocking(m_stdoutFd);
    if (m_stderrFd >= 0) setNonBlocking(m_stderrFd);

    m_running.store(true, std::memory_order_release);
    m_failedToStart = false;
    m_finishEmitted = false;
    registerActive();

    auto selfWeak = weak_from_this();
    auto *outData = new std::weak_ptr<ChildProcess>(selfWeak);
    m_stdoutWatch = g_unix_fd_add_full(
        G_PRIORITY_DEFAULT, m_stdoutFd, static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR),
        [](gint fd, GIOCondition cond, gpointer data) -> gboolean {
            auto sp = static_cast<std::weak_ptr<ChildProcess> *>(data)->lock();
            if (!sp) return G_SOURCE_REMOVE;
            sp->drainFd(fd, false);
            if (cond & (G_IO_HUP | G_IO_ERR)) {
                sp->m_stdoutWatch = 0;
                return G_SOURCE_REMOVE;
            }
            return G_SOURCE_CONTINUE;
        },
        outData,
        [](gpointer data) { delete static_cast<std::weak_ptr<ChildProcess> *>(data); });

    if (m_stderrFd >= 0) {
        auto *errData = new std::weak_ptr<ChildProcess>(selfWeak);
        m_stderrWatch = g_unix_fd_add_full(
            G_PRIORITY_DEFAULT, m_stderrFd, static_cast<GIOCondition>(G_IO_IN | G_IO_HUP | G_IO_ERR),
            [](gint fd, GIOCondition cond, gpointer data) -> gboolean {
                auto sp = static_cast<std::weak_ptr<ChildProcess> *>(data)->lock();
                if (!sp) return G_SOURCE_REMOVE;
                sp->drainFd(fd, true);
                if (cond & (G_IO_HUP | G_IO_ERR)) {
                    sp->m_stderrWatch = 0;
                    return G_SOURCE_REMOVE;
                }
                return G_SOURCE_CONTINUE;
            },
            errData,
            [](gpointer data) { delete static_cast<std::weak_ptr<ChildProcess> *>(data); });
    }

    auto *watchData = new std::shared_ptr<ChildProcess>(shared_from_this());
    m_childWatch = g_child_watch_add_full(
        G_PRIORITY_DEFAULT, pid,
        [](GPid, gint status, gpointer data) {
            auto sp = *static_cast<std::shared_ptr<ChildProcess> *>(data);
            sp->m_childWatch = 0;
            sp->handleExit(status);
        },
        watchData,
        [](gpointer data) { delete static_cast<std::shared_ptr<ChildProcess> *>(data); });

    return true;
}

void ChildProcess::terminate() {
    if (isRunning() && m_pid > 0) {
        ::kill(m_pid, SIGTERM);
    }
}

void ChildProcess::kill() {
    if (isRunning() && m_pid > 0) {
        ::kill(m_pid, SIGKILL);
    }
}

bool ChildProcess::waitForFinished(int timeoutMs) {
    if (!isRunning() || m_pid <= 0) return true;
    int64_t deadline = Util::nowMs() + timeoutMs;
    while (isRunning()) {
        int status = 0;
        pid_t r = waitpid(m_pid, &status, WNOHANG);
        if (r == m_pid) {
            handleExit(status);
            return true;
        }
        if (r < 0 && errno == ECHILD) {
            m_running.store(false, std::memory_order_release);
            return true;
        }
        if (Util::nowMs() >= deadline) return false;
        usleep(10000);
    }
    return true;
}

ChildProcess::SyncResult ChildProcess::runSync(int timeoutMs, const std::string &stdinData) {
    SyncResult res;
    if (m_program.empty()) return res;

    int inPipe[2] = {-1, -1};
    int outPipe[2] = {-1, -1};
    int execPipe[2] = {-1, -1};

    if (pipe(inPipe) != 0 || pipe(outPipe) != 0 || pipe(execPipe) != 0) {
        if (inPipe[0] >= 0) { close(inPipe[0]); close(inPipe[1]); }
        if (outPipe[0] >= 0) { close(outPipe[0]); close(outPipe[1]); }
        if (execPipe[0] >= 0) { close(execPipe[0]); close(execPipe[1]); }
        return res;
    }
    fcntl(execPipe[1], F_SETFD, FD_CLOEXEC);

    std::vector<char *> argv;
    argv.push_back(const_cast<char *>(m_program.c_str()));
    for (const auto &a : m_args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);

    std::vector<std::string> envBuf;
    std::vector<char *> envp;
    bool customEnv = !m_env.empty();
    if (customEnv) {
        envBuf = buildEnvStrings(m_env);
        for (auto &s : envBuf) envp.push_back(s.data());
        envp.push_back(nullptr);
    }

    pid_t pid = fork();
    if (pid < 0) {
        close(inPipe[0]); close(inPipe[1]);
        close(outPipe[0]); close(outPipe[1]);
        close(execPipe[0]); close(execPipe[1]);
        return res;
    }

    if (pid == 0) {
        close(inPipe[1]);
        close(outPipe[0]);
        close(execPipe[0]);
        dup2(inPipe[0], STDIN_FILENO);
        close(inPipe[0]);
        dup2(outPipe[1], STDOUT_FILENO);
        if (m_mergeChannels) {
            dup2(outPipe[1], STDERR_FILENO);
        }
        close(outPipe[1]);
        if (!m_workingDir.empty()) {
            if (chdir(m_workingDir.c_str()) != 0) {
                int err = errno;
                if (write(execPipe[1], &err, sizeof(err)) < 0) {}
                _exit(127);
            }
        }
        if (customEnv) {
            if (m_program.find('/') != std::string::npos) {
                execve(m_program.c_str(), argv.data(), envp.data());
            } else {
                environ = envp.data();
                execvp(m_program.c_str(), argv.data());
            }
        } else {
            execvp(m_program.c_str(), argv.data());
        }
        int err = errno;
        if (write(execPipe[1], &err, sizeof(err)) < 0) {}
        _exit(127);
    }

    close(inPipe[0]);
    close(outPipe[1]);
    close(execPipe[1]);

    int execErr = 0;
    ssize_t en = read(execPipe[0], &execErr, sizeof(execErr));
    close(execPipe[0]);
    if (en > 0) {
        close(inPipe[1]);
        close(outPipe[0]);
        int st = 0;
        waitpid(pid, &st, 0);
        return res;
    }

    res.started = true;
    setNonBlocking(inPipe[1]);
    setNonBlocking(outPipe[0]);

    size_t stdinOff = 0;
    if (stdinData.empty()) {
        close(inPipe[1]);
        inPipe[1] = -1;
    }

    int64_t deadline = Util::nowMs() + timeoutMs;
    bool eof = false;
    bool reaped = false;
    int status = 0;

    while (!eof || !reaped) {
        int64_t remaining = deadline - Util::nowMs();
        if (remaining <= 0) {
            res.timedOut = true;
            ::kill(pid, SIGKILL);
            waitpid(pid, &status, 0);
            reaped = true;
            break;
        }

        pollfd fds[2];
        nfds_t nfds = 0;
        int outIdx = -1, inIdx = -1;
        if (!eof && outPipe[0] >= 0) {
            outIdx = static_cast<int>(nfds);
            fds[nfds++] = {outPipe[0], POLLIN, 0};
        }
        if (inPipe[1] >= 0) {
            inIdx = static_cast<int>(nfds);
            fds[nfds++] = {inPipe[1], POLLOUT, 0};
        }

        int waitSlice = static_cast<int>(std::min<int64_t>(remaining, 50));
        if (nfds > 0) {
            int pr = poll(fds, nfds, waitSlice);
            if (pr > 0) {
                if (inIdx >= 0 && (fds[inIdx].revents & (POLLOUT | POLLERR | POLLHUP))) {
                    ssize_t wn = write(inPipe[1], stdinData.data() + stdinOff, stdinData.size() - stdinOff);
                    if (wn > 0) {
                        stdinOff += static_cast<size_t>(wn);
                        if (stdinOff >= stdinData.size()) {
                            close(inPipe[1]);
                            inPipe[1] = -1;
                        }
                    } else if (wn < 0 && errno != EAGAIN && errno != EWOULDBLOCK) {
                        close(inPipe[1]);
                        inPipe[1] = -1;
                    }
                }
                if (outIdx >= 0 && (fds[outIdx].revents & (POLLIN | POLLHUP | POLLERR))) {
                    char buf[4096];
                    ssize_t rn = read(outPipe[0], buf, sizeof(buf));
                    if (rn > 0) {
                        res.output.append(buf, static_cast<size_t>(rn));
                    } else if (rn == 0 || (rn < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
                        eof = true;
                    }
                }
            }
        } else {
            usleep(10000);
        }

        if (!reaped) {
            pid_t w = waitpid(pid, &status, WNOHANG);
            if (w == pid) {
                reaped = true;
            }
        }
    }

    if (inPipe[1] >= 0) close(inPipe[1]);
    if (outPipe[0] >= 0) close(outPipe[0]);

    if (WIFEXITED(status)) {
        res.exitCode = WEXITSTATUS(status);
        res.crashed = false;
    } else if (WIFSIGNALED(status)) {
        res.exitCode = 128 + WTERMSIG(status);
        res.crashed = true;
    }
    return res;
}
