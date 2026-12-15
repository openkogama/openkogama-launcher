#pragma once

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

class ChildProcess : public std::enable_shared_from_this<ChildProcess> {
public:
    ChildProcess() = default;
    ~ChildProcess();

    void setProgram(const std::string &program) { m_program = program; }
    void setArguments(const std::vector<std::string> &args) { m_args = args; }
    void setWorkingDirectory(const std::string &dir) { m_workingDir = dir; }
    void setMergeChannels(bool merge) { m_mergeChannels = merge; }

    // If non-empty, replaces child environment completely; otherwise inherits parent env.
    void setEnvironment(const std::map<std::string, std::string> &env) { m_env = env; }
    const std::map<std::string, std::string> &environment() const { return m_env; }

    const std::string &program() const { return m_program; }
    const std::vector<std::string> &arguments() const { return m_args; }
    const std::string &workingDirectory() const { return m_workingDir; }

    // Async execution (integrates with GLib main loop)
    std::function<void(const std::string &chunk)> onStdout;
    std::function<void(const std::string &chunk)> onStderr;
    std::function<void(int exitCode, bool crashed)> onFinished;

    bool start();
    void terminate();
    void kill();
    bool waitForFinished(int timeoutMs = 30000);

    bool isRunning() const { return m_running.load(std::memory_order_acquire); }
    int pid() const { return m_pid; }
    int exitCode() const { return m_exitCode; }
    bool crashed() const { return m_crashed; }
    bool failedToStart() const { return m_failedToStart; }

    // Synchronous execution (blocks calling thread with timeout)
    struct SyncResult {
        bool started = false;
        bool timedOut = false;
        int exitCode = -1;
        bool crashed = false;
        std::string output;
    };
    SyncResult runSync(int timeoutMs = 30000, const std::string &stdinData = {});

    // Global registry of currently running async ChildProcess instances
    static std::vector<std::shared_ptr<ChildProcess>> activeProcesses();
    static std::map<std::string, std::string> currentEnvironment();

private:
    void cleanupWatchers();
    void handleExit(int status);
    void drainFd(int fd, bool isErr);
    void registerActive();
    void unregisterActive();

    std::string m_program;
    std::vector<std::string> m_args;
    std::string m_workingDir;
    std::map<std::string, std::string> m_env;
    bool m_mergeChannels = false;

    int m_pid = -1;
    int m_stdoutFd = -1;
    int m_stderrFd = -1;
    unsigned int m_stdoutWatch = 0;
    unsigned int m_stderrWatch = 0;
    unsigned int m_childWatch = 0;

    std::atomic<bool> m_running{false};
    int m_exitCode = 0;
    bool m_crashed = false;
    bool m_failedToStart = false;
    bool m_finishEmitted = false;
};
