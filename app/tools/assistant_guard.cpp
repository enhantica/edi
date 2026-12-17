// SPDX-License-Identifier: BSD-3-Clause
#include <QCoreApplication>
#include <QProcess>
#include <QByteArray>
#include <QFile>
#include <QLocalSocket>
#include <QMetaObject>
#include <atomic>
#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

#include "../src/neutral_formats.hpp"
#ifdef Q_OS_WIN
#include "../../core/src/windows_sdk.hpp"
#include <tlhelp32.h>
#include <io.h>
#include <fcntl.h>
#else
#include <unistd.h>
#include <signal.h>
#endif

namespace {
#ifdef Q_OS_UNIX
// The runtime runs in its own process group, so the guard can stop it and its tools and still exit with a code
// that tells the app how the runtime ended.
std::atomic<pid_t> runtimeGroup{0};
void stopRuntime() {
    if (const pid_t group = runtimeGroup.load(); group > 0) ::kill(-group, SIGKILL);
}
void stopFamily(int) {
    stopRuntime();
    ::kill(-::getpid(), SIGKILL);
    std::_Exit(125);
}
#endif
// `mcp` mode: a runtime starts this as its MCP server and it copies newline-delimited messages between its
// stdin/stdout and edi's local tool server. It stays in the runtime's process group or job, so it ends with
// the runtime.
int runToolBridge(int argc, char** argv) {
#ifdef Q_OS_WIN
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#else
    ::signal(SIGPIPE, SIG_IGN);
#endif
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    const auto fail = [](const char* message) {
        std::fprintf(stderr, "edi_assistant_guard mcp: %s\n", message);
        return 1;
    };
    if (argc != 2) return fail("takes no further arguments");
    const QByteArray name = qgetenv("EDI_ASSISTANT_TOOLS");
    const QString keyPath = qEnvironmentVariable("EDI_ASSISTANT_TOOLS_FILE");
    if (name.isEmpty() || keyPath.isEmpty()) return fail("EDI_ASSISTANT_TOOLS and EDI_ASSISTANT_TOOLS_FILE must be set");
    // The key comes from a file because runtimes scrub credential-looking variables from MCP server environments.
    QFile keyFile(keyPath);
    if (!keyFile.open(QIODevice::ReadOnly)) return fail("cannot read the key file");
    const QByteArray key = keyFile.read(256).trimmed();
    keyFile.close();
    if (key.isEmpty() || key.contains('\n')) return fail("the key file holds no key");
    QCoreApplication app(argc, argv);
    edi_app::use_neutral_formats();
    QLocalSocket socket;
    socket.connectToServer(QString::fromLocal8Bit(name));
    if (!socket.waitForConnected(10000)) return fail("cannot connect to edi");
    const QByteArray first = key + '\n';
    if (socket.write(first) != first.size()) return fail("cannot write to edi");
    std::mutex mutex;
    std::condition_variable writable;
    std::size_t pending = 0;
    QObject::connect(&socket, &QLocalSocket::bytesWritten, &app, [&](qint64 count) {
        std::lock_guard lock(mutex);
        pending -= std::min(pending, static_cast<std::size_t>(count));
        writable.notify_one();
    });
    const auto forward = [&] {
        const QByteArray bytes = socket.readAll();
        if (!bytes.isEmpty() && std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stdout) != static_cast<std::size_t>(bytes.size()))
            std::_Exit(1);
    };
    QObject::connect(&socket, &QLocalSocket::readyRead, &app, forward);
    QObject::connect(&socket, &QLocalSocket::disconnected, &app, [&] {
        forward();
        std::_Exit(0);
    });
    QObject::connect(&socket, &QLocalSocket::errorOccurred, &app, [&](QLocalSocket::LocalSocketError error) {
        if (error == QLocalSocket::PeerClosedError) return; // disconnected() follows
        std::fprintf(stderr, "edi_assistant_guard mcp: connection to edi failed\n");
        std::_Exit(1);
    });
    const auto finish = [&] {
        if (socket.state() == QLocalSocket::UnconnectedState) std::_Exit(0);
        socket.disconnectFromServer(); // writes what is queued, then disconnected() ends the bridge
    };
    std::thread([&] {
        char buffer[16384];
        for (;;) {
#ifdef Q_OS_WIN
            const auto size = _read(_fileno(stdin), buffer, sizeof(buffer));
#else
            // NOLINTNEXTLINE(clang-analyzer-unix.BlockInCriticalSection): the lock below is scoped and released.
            const auto size = ::read(STDIN_FILENO, buffer, sizeof(buffer));
#endif
            if (size <= 0) {
                QMetaObject::invokeMethod(&socket, finish, Qt::QueuedConnection);
                return;
            }
            {
                std::unique_lock lock(mutex);
                writable.wait(lock, [&] { return pending < std::size_t{1024} * 1024; });
                pending += static_cast<std::size_t>(size);
            }
            const QByteArray bytes(buffer, size);
            QMetaObject::invokeMethod(&socket, [&, bytes] { if (socket.write(bytes) != bytes.size()) std::_Exit(1); }, Qt::QueuedConnection);
        }
    }).detach();
    return app.exec();
}
}

int main(int argc, char** argv) {
    // Before setsid(), so the bridge stays in the runtime's process group.
    if (argc >= 2 && std::strcmp(argv[1], "mcp") == 0) return runToolBridge(argc, argv);
#ifndef Q_OS_WIN
    if (::setsid() < 0) return 125;
    ::signal(SIGTERM, stopFamily);
    ::signal(SIGINT, stopFamily);
    ::signal(SIGPIPE, SIG_IGN);
#else
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    QCoreApplication app(argc, argv);
    edi_app::use_neutral_formats();
    const auto arguments = app.arguments();
    bool valid = false;
    const auto parent = arguments.value(1).toLongLong(&valid);
    if (!valid || parent <= 0 || arguments.size() < 3) return 125;
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
#ifdef Q_OS_WIN
    const HANDLE parentHandle = OpenProcess(SYNCHRONIZE, FALSE, DWORD(parent));
    const HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!parentHandle || !job || !SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits))) return 125;
    std::atomic<bool> launchReady{false};
    const auto stop = [&] { TerminateJobObject(job, 125); std::_Exit(125); };
    std::thread([&] {
        if (WaitForSingleObject(parentHandle, INFINITE) != WAIT_OBJECT_0) stop();
        while (!launchReady.load()) std::this_thread::sleep_for(std::chrono::milliseconds(10));
        stop();
    }).detach();
#else
    if (::getppid() != parent) return 125;
    const auto stop = [] { stopFamily(0); };
    std::thread([parent] {
        while (::getppid() == parent) std::this_thread::sleep_for(std::chrono::milliseconds(50));
        stopFamily(0);
    }).detach();
#endif
    QProcess process;
    process.setProgram(arguments.at(2));
    process.setArguments(arguments.mid(3));
#ifndef Q_OS_WIN
    process.setChildProcessModifier([] { ::setpgid(0, 0); });
#endif
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments* args) { args->flags |= CREATE_SUSPENDED; });
#endif
    std::mutex mutex;
    std::condition_variable writable;
    std::size_t pending = 0;
    QObject::connect(&process, &QProcess::bytesWritten, &app, [&](qint64 count) {
        std::lock_guard lock(mutex);
        pending -= std::min(pending, static_cast<std::size_t>(count));
        writable.notify_one();
    });
    QObject::connect(&process, &QProcess::started, &app, [&] {
#ifdef Q_OS_WIN
        const auto pid = DWORD(process.processId());
        const HANDLE child = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE | PROCESS_QUERY_INFORMATION, FALSE, pid);
        if (!child || !AssignProcessToJobObject(job, child)) {
            if (child) TerminateProcess(child, 125);
            else process.kill();
            launchReady = true;
            stop();
        }
        const HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
        THREADENTRY32 entry{}; entry.dwSize = sizeof(entry);
        bool resumed = false;
        if (snapshot != INVALID_HANDLE_VALUE && Thread32First(snapshot, &entry)) do {
            if (entry.th32OwnerProcessID != pid) continue;
            const HANDLE thread = OpenThread(THREAD_SUSPEND_RESUME, FALSE, entry.th32ThreadID);
            if (thread) { resumed = ResumeThread(thread) != DWORD(-1); CloseHandle(thread); }
        } while (!resumed && Thread32Next(snapshot, &entry));
        if (snapshot != INVALID_HANDLE_VALUE) CloseHandle(snapshot);
        CloseHandle(child);
        launchReady = true;
        if (!resumed) stop();
#endif
#ifndef Q_OS_WIN
        runtimeGroup = static_cast<pid_t>(process.processId());
#endif
        std::thread([&] {
            char buffer[16384];
            for (;;) {
#ifdef Q_OS_WIN
                const auto size = _read(_fileno(stdin), buffer, sizeof(buffer));
#else
                // NOLINTNEXTLINE(clang-analyzer-unix.BlockInCriticalSection): the lock below is scoped and released.
                const auto size = ::read(STDIN_FILENO, buffer, sizeof(buffer));
#endif
                if (size <= 0) {
                    QMetaObject::invokeMethod(&process, [&] { process.closeWriteChannel(); }, Qt::QueuedConnection);
                    return;
                }
                {
                    std::unique_lock lock(mutex);
                    writable.wait(lock, [&] { return pending < std::size_t{1024} * 1024; });
                    pending += static_cast<std::size_t>(size);
                }
                const QByteArray bytes(buffer, size);
                QMetaObject::invokeMethod(&process, [&, bytes] { if (process.write(bytes) != bytes.size()) stop(); }, Qt::QueuedConnection);
            }
        }).detach();
    });
    const auto forward = [&](const QByteArray& bytes, FILE* stream) {
        if (!bytes.isEmpty() && std::fwrite(bytes.constData(), 1, static_cast<std::size_t>(bytes.size()), stream) != static_cast<std::size_t>(bytes.size())) stop();
    };
    QObject::connect(&process, &QProcess::readyReadStandardOutput, &app, [&] { forward(process.readAllStandardOutput(), stdout); });
    QObject::connect(&process, &QProcess::readyReadStandardError, &app, [&] { forward(process.readAllStandardError(), stderr); });
    QObject::connect(&process, &QProcess::errorOccurred, &app, [&](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
#ifdef Q_OS_WIN
            launchReady = true;
            stop();
#else
            std::_Exit(127); // The app reports that the system could not start the runtime.
#endif
        }
    });
    QObject::connect(&process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), &app, [&]([[maybe_unused]] int code, [[maybe_unused]] QProcess::ExitStatus status) {
        forward(process.readAllStandardOutput(), stdout);
        forward(process.readAllStandardError(), stderr);
#ifdef Q_OS_WIN
        stop();
#else
        // The runtime's own code, or 128 + the signal that stopped it; codes from 125 up read as 124.
        stopRuntime();
        std::_Exit(status == QProcess::NormalExit ? std::min(code, 124) : 128 + std::min(code, 31));
#endif
    });
    process.start();
    return app.exec();
}
