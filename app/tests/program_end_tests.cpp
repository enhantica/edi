// SPDX-License-Identifier: BSD-3-Clause
// The end of a program while a search or a linked scan's download still runs: this program starts itself, and each
// child ends in its own way. The child's table stands for the static tables the work reads; its end is held open, so
// work that is still running then always meets it.
// And the order of closing: a worker neither waits for a window that is closing nor posts to a fetcher that is gone.
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QtTest/QtTest>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <future>
#include <memory>
#include <new>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "edi/fit_job.hpp"
#include "edi/hdf5_blocks.hpp"
#include "edi/io.hpp"
#include "edi/linked_data.hpp"
#include "edi/model.hpp"
#include "edi/nexus.hpp"
#include "edi/online_link.hpp"
#include "edi/scan_demand.hpp"
#include "edi/worker.hpp"
#include "neutral_formats.hpp"
#include "online_fetch.hpp"
#include "program_end.hpp"
#include "range_fetch.hpp"
#include "scan_downloader.hpp"

namespace {

using namespace std::chrono_literals;
constexpr int kCode = 7;        // the program's own result
constexpr int kTableGone = 99;  // the work read the table after its end
constexpr int kStillWaits = 98;  // a worker still waited 3 s after the close

// Holds one chosen allocation of a thread until the fetcher is gone, or for 200 ms when it cannot go meanwhile.
// `holding` only while it does.
thread_local int held_allocation = 0;
std::atomic<bool> holding = false;
std::atomic<bool> held = false;
std::atomic<bool> fetcher_gone = false;
void hold_allocation() {
    if (held_allocation == 0 || --held_allocation > 0) return;
    holding = held = true;
    for (int i = 0; i < 200 && !fetcher_gone; ++i) std::this_thread::sleep_for(1ms);
    holding = false;
}

std::atomic<bool> table_gone = false;
struct Table {
    ~Table() {
        table_gone = true;
        std::puts("table destroyed");
        std::fflush(stdout);
        std::this_thread::sleep_for(500ms);
    }
};

std::optional<QTemporaryDir>& folder() {
    static std::optional<QTemporaryDir> dir;
    return dir;
}
void remove_folder() {
    folder().reset();
    std::puts("cleaned up");  // left in the buffer: the end writes it
}

void search_for(std::chrono::milliseconds time) {
    const auto end = std::chrono::steady_clock::now() + time;
    while (std::chrono::steady_clock::now() < end) {
        if (table_gone) std::_Exit(kTableGone);
        std::this_thread::sleep_for(1ms);
    }
    std::puts("search finished");
}

struct Scan {
    edi::online::DataLink link;
    std::vector<edi::online::ListedFile> members;
    std::string bytes;
    std::string folder;
};
Scan scan_of_three() {
    Scan scan;
    scan.bytes = "1 2 3\n";
    const std::string digest = QCryptographicHash::hash(QByteArray::fromStdString(scan.bytes), QCryptographicHash::Sha256).toHex().toStdString();
    scan.members = {{"a.xye", digest, 6}, {"b.xye", digest, 6}, {"c.xye", digest, 6}};
    edi::online::set_cache_root(folder()->path().toStdString());
    scan.link.collection_id = "scan";
    scan.link.file_count = 3;
    scan.link.digest = edi::online::file_list_digest(scan.members);
    scan.folder = edi::online::demand_view(scan.link).path;
    return scan;
}

// Opens a linked scan of three files with the app's own downloader, closes it as a closing project does while the first
// file is fetched for `time`, and returns.
void download_for(std::chrono::milliseconds time) {
    const Scan scan = scan_of_three();
    static std::atomic<bool> started = false;
    const auto demand = std::make_shared<edi::ScanDemand>(scan.link, scan.members, [bytes = scan.bytes, time](const edi::online::ListedFile&) {
        started = true;
        search_for(time);
        return edi::online::MemberReply{true, bytes, {}, false};
    }, scan.folder);
    edi_app::ScanDownloader downloader;
    downloader.setScan(demand, {{"a.xye"}, {"b.xye"}, {"c.xye"}});
    while (!started) std::this_thread::sleep_for(1ms);
    demand->close();
}

// Whether `work`, on a thread of its own, ends within 3 s.
bool ends(const std::function<void()>& work) {
    std::promise<void> done;
    std::future<void> ended = done.get_future();
    std::thread([work, done = std::move(done)]() mutable {
        try { work(); } catch (const edi::ScanClosed& stopped) { std::puts(stopped.what()); }
        done.set_value();
    }).detach();
    return ended.wait_for(3s) == std::future_status::ready;
}

// A download the window never answers has the file out in `slot`, and a chart waits for the same file. The event loop
// has ended; the program stops its workers' reads and joins them.
int quit_while_a_chart_waits(edi::ScanDemand::Slot slot, bool settle) {
    static edi_app::RangeFetcher fetcher;
    const Scan scan = scan_of_three();
    static std::atomic<bool> asked = false;
    const auto demand = std::make_shared<edi::ScanDemand>(scan.link, scan.members, [await = fetcher.awaiter()](const edi::online::ListedFile& file) {
        asked = true;
        (void)await(file.name, [](const edi_app::RangeFetcher::Answered&) {}, 5min);
        return edi::online::MemberReply{false, {}, "no answer", true};
    }, scan.folder);
    const auto read = [demand](edi::ScanDemand::Slot in) {
        try { demand->ensure("a.xye", in); } catch (const std::exception& stopped) { std::puts(stopped.what()); }
    };
    std::thread(read, slot).detach();
    while (!asked) std::this_thread::sleep_for(1ms);
    std::future<bool> chart = std::async(std::launch::async, [read] { return ends([read] { read(edi::ScanDemand::Slot::asked); }); });
    std::this_thread::sleep_for(200ms);
    edi_app::stop_worker_reads();
    if (settle) return ends([demand] { demand->close_and_settle(); }) ? 0 : kStillWaits;
    return chart.get() ? 0 : kStillWaits;
}

// A fit waits for a block, or for a whole file, when Close Project closes the fetcher and joins the fit.
int close_while_a_fit_waits(bool block) {
    static edi_app::RangeFetcher fetcher;
    std::future<bool> fit = std::async(std::launch::async, [block, read = fetcher.transport(), await = fetcher.awaiter()] {
        return ends([=] {
            if (block) (void)read("http://127.0.0.1:9/series.h5", 0, 9);
            else (void)await("a.xye", [](const edi_app::RangeFetcher::Answered&) {}, 5min);
        });
    });
    std::this_thread::sleep_for(200ms);
    fetcher.close();
    return fit.get() ? 0 : kStillWaits;
}

// Runs this thread's events until `done`, for at most `limit`.
bool until(const std::function<bool()>& done, std::chrono::milliseconds limit = 3s) {
    QElapsedTimer time;
    time.start();
    while (!done() && time.elapsed() < limit.count()) QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    return done();
}

// The fetcher goes while a worker asks it: once at every allocation the asking makes. Its memory is overwritten then,
// so a post that still uses it cannot pass by luck. Past the last allocation the worker gets its answer, which ends the
// sweep; a worker that neither holds nor is answered is an error of its own.
int fetcher_goes_while_asked(bool block) {
    for (int at = 1;; ++at) {
        alignas(edi_app::RangeFetcher) static unsigned char memory[sizeof(edi_app::RangeFetcher)];
        auto* const fetcher = new (memory) edi_app::RangeFetcher;
        holding = held = fetcher_gone = false;
        std::atomic<bool> answered = false;
        std::thread worker([&answered, at, block, read = fetcher->transport(), await = fetcher->awaiter()] {
            const std::string name = "http://127.0.0.1:9/a-name-longer-than-a-short-string";  // refused at once
            const std::function<void(edi_app::RangeFetcher::Answered)> begin = [](const edi_app::RangeFetcher::Answered& answer) {
                answer(std::make_shared<const int>(1));
            };
            held_allocation = at;
            try {
                if (block) (void)read(name, 0, 9);
                else (void)await(name, begin, 5min);
                answered = true;
            } catch (const edi::ScanClosed&) {}  // NOLINT(bugprone-empty-catch): the fetcher went first
        });
        const bool settled = until([&answered] { return holding || answered; }, 10s);
        const bool overlaps = holding;
        fetcher->~RangeFetcher();
        std::memset(memory, 0xa5, sizeof memory);
        fetcher_gone = true;
        worker.join();
        if (!settled) {
            std::printf("allocation %d: neither held nor answered\n", at);
            return kCode;
        }
        if (overlaps) continue;
        if (held) {  // the hold ended before it was seen
            --at;
            continue;
        }
        std::printf("held %d allocations\n", at - 1);
        return at > 1 ? 0 : kCode;
    }
}

// Two open projects read one folder, and a reader of the first waits in the other's scan. When its own project closes
// it stops, and the other's download goes on; when the other closes, it reads on through its own scan.
int two_projects_share_a_scan(bool reader_closes) {
    const Scan scan = scan_of_three();
    static std::atomic<int> own_fetches = 0;
    static std::atomic<bool> asked = false;
    static std::atomic<bool> release = false;
    static std::atomic<bool> closed = false;
    const auto own = std::make_shared<edi::ScanDemand>(scan.link, scan.members, [bytes = scan.bytes](const edi::online::ListedFile&) {
        ++own_fetches;
        return edi::online::MemberReply{true, bytes, {}, false};
    }, scan.folder);
    const auto other = std::make_shared<edi::ScanDemand>(scan.link, scan.members, [bytes = scan.bytes](const edi::online::ListedFile&) {
        asked = true;
        while (!release) std::this_thread::sleep_for(1ms);
        return edi::online::MemberReply{true, bytes, {}, false};
    }, scan.folder);
    const auto own_listed = edi::register_scan_demand(own);
    const auto other_listed = edi::register_scan_demand(other);  // the newest answers for the folder
    std::thread download([other] {
        try { other->ensure("a.xye"); } catch (const std::exception& stopped) { std::puts(stopped.what()); }
    });
    while (!asked) std::this_thread::sleep_for(1ms);
    static std::atomic<bool> read = false;
    std::future<bool> reader = std::async(std::launch::async, [folder = scan.folder] {
        return ends([folder] {
            const edi::ScanWaitCancel stop([] { return closed.load(); });
            try {
                edi::ensure_scan_file(folder, "b.xye");
                read = true;
            } catch (const std::exception& stopped) { std::puts(stopped.what()); }
        });
    });
    std::this_thread::sleep_for(200ms);
    if (reader_closes) closed = true;
    else other->close();
    const bool ended = reader.get();
    release = true;
    download.join();
    if (!ended) return kStillWaits;
    if (reader_closes) return !read && own_fetches == 0 && other->local("a.xye") ? 0 : kCode;
    return read && own_fetches == 1 && own->local("b.xye") ? 0 : kCode;
}

// The fetcher closes, or goes, before the window's thread takes what a worker posted: nothing is asked then, and the
// file's slot is free again. Or it closes with the answer already there: the worker takes none.
int close_after_the_post(const QByteArray& way) {
    auto fetcher = std::make_unique<edi_app::RangeFetcher>();
    const Scan scan = scan_of_three();
    static std::atomic<int> fetches = 0;
    static std::atomic<int> begun = 0;
    static std::atomic<bool> took = false;
    static edi_app::RangeFetcher::Answered answer;
    const auto demand = std::make_shared<edi::ScanDemand>(scan.link, scan.members, [await = fetcher->awaiter(), bytes = scan.bytes](const edi::online::ListedFile&) {
        if (++fetches > 1) return edi::online::MemberReply{true, bytes, {}, false};
        if (await("a.xye", [](const edi_app::RangeFetcher::Answered& answered) { ++begun; answer = answered; }, 5min)) took = true;
        return edi::online::MemberReply{false, {}, "no answer", true};
    }, scan.folder);
    const auto read = [demand] {
        try { demand->ensure("a.xye"); } catch (const std::exception& stopped) { std::puts(stopped.what()); }
    };
    std::future<bool> worker = std::async(std::launch::async, [read] { return ends(read); });
    while (fetches == 0) std::this_thread::sleep_for(1ms);
    std::this_thread::sleep_for(200ms);  // it has posted, and waits
    if (way == "late-answer" && !until([] { return begun > 0; })) return kCode;
    if (way == "late-gone") fetcher.reset();
    else fetcher->close();
    if (way == "late-answer") answer(std::make_shared<const int>(1));
    if (!worker.get()) return kStillWaits;
    QCoreApplication::processEvents();
    if (took || begun != (way == "late-answer" ? 1 : 0)) return kCode;
    // The same slot serves the next reader.
    if (!ends(read)) return kStillWaits;
    return demand->local("a.xye") && fetches == 2 ? 0 : kCode;
}

// A block is asked of a server that never answers, and the project closes: the worker ends without an answer,
// neither one that would have the file read whole nor one that counts the source as unreachable.
int close_while_a_server_is_silent() {
    edi_app::RangeFetcher fetcher;
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) return kCode;
    const std::string url = "http://127.0.0.1:" + std::to_string(server.serverPort()) + "/series.h5";
    std::future<edi::online::RangeReply> worker = std::async(std::launch::async, [url, read = fetcher.transport()] { return read(url, 0, 9); });
    if (!until([&server] { return server.hasPendingConnections(); })) return kCode;
    fetcher.close();
    if (worker.wait_for(3s) != std::future_status::ready) std::_Exit(kStillWaits);
    try {
        (void)worker.get();
    } catch (const edi::ScanClosed&) {
        return 0;
    }
    return kCode;
}

// A chart reads a block of a linked series, and is cancelled while the server holds the reply: the project stays open,
// and the next read gets the block from the same address, the only one there is.
int cancel_while_a_server_is_silent() {
    edi_app::RangeFetcher fetcher;
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) return kCode;
    const std::string bytes(1000, 'a');
    int asked = 0;
    std::atomic<bool> cancelled = false;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        QTcpSocket* const socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            if (!socket->readAll().contains("\r\n\r\n") || ++asked == 1) return;  // the first is never answered
            socket->write("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes 0-999/1000\r\nContent-Length: 1000\r\n\r\n");
            socket->write(bytes.data(), static_cast<qint64>(bytes.size()));
        });
    });
    edi::BraggPdExperiment experiment;
    experiment.data_url = "http://127.0.0.1:" + std::to_string(server.serverPort()) + "/series.h5";
    experiment.data_digest = edi::online::sha256_hex(bytes);
    experiment.data_bytes = bytes.size();
    const std::string table = edi::online::block_table_text(edi::online::block_table_of(bytes));
    experiment.data_blocks_digest = edi::online::sha256_hex(table);
    edi::online::set_cache_root(folder()->path().toStdString());
    const auto series = edi::online::serve_series_blocks(experiment, "series.h5", experiment.data_url, table, fetcher.transport(), {});
    if (!series) return kCode;
    const auto read = [&series, &cancelled] {
        const edi::ScanWaitCancel stop([&cancelled] { return cancelled.load(); });
        try {
            edi::nexus::fetch_block(series->path, series->id, 0);
            return std::string("read");
        } catch (const edi::ScanClosed&) {
            return std::string("stopped");
        } catch (const std::exception& refusal) {
            return std::string(refusal.what());
        }
    };
    for (const std::string wanted : {"stopped", "read"}) {
        std::future<std::string> chart = std::async(std::launch::async, read);
        if (wanted == "stopped") {
            if (!until([&asked] { return asked == 1; })) return kCode;
            cancelled = true;
        }
        if (!until([&chart] { return chart.wait_for(0s) == std::future_status::ready; })) std::_Exit(kStillWaits);
        const std::string got = chart.get();
        std::puts(got.c_str());
        if (got != wanted) return kCode;
        cancelled = false;
    }
    return 0;
}

// The committed series of three patterns, with the patterns moved behind the file's first block: the reader lists the
// series from one block and asks for the patterns in another.
std::string series_of_two_blocks() {
    QFile file(QStringLiteral(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5"));
    if (!file.open(QIODevice::ReadOnly)) return {};
    std::string bytes = file.readAll().toStdString();
    const auto number = [](std::uint64_t value) {
        std::string text;
        for (int i = 0; i < 8; ++i) text += static_cast<char>(value >> (8 * i) & 0xff);
        return text;
    };
    constexpr std::size_t kPatterns = 8224;  // where they are now
    constexpr std::size_t kLength = 3 * 4 * 8;
    constexpr std::size_t kFileEnd = 40;  // the superblock's field
    const std::string patterns = bytes.substr(kPatterns, kLength);
    const std::size_t address = bytes.find(number(kPatterns));
    if (address == std::string::npos) return {};
    const auto block = static_cast<std::size_t>(edi::online::block_size);
    bytes.replace(address, 8, number(block));
    bytes.replace(kFileEnd, 8, number(block + kLength));
    bytes.resize(block);
    return bytes + patterns;
}

// A fit of a linked series meets a server that holds a reply, for the block that lists the series or the one with its
// patterns. A Stop ends the fit as stopped, and the next fit takes every point. A server that drops the connection
// fails the fit, as before.
int fit_while_a_server_is_silent(std::uint64_t block, bool drops) {
    namespace fs = std::filesystem;
    const std::string bytes = series_of_two_blocks();
    if (bytes.empty()) return kCode;
    edi_app::RangeFetcher fetcher;
    QTcpServer server;
    if (!server.listen(QHostAddress::LocalHost)) return kCode;
    bool silent = true;
    int held_replies = 0;
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        QTcpSocket* const socket = server.nextPendingConnection();
        QObject::connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
            const QString asked = QString::fromLatin1(socket->readAll());
            const auto range = QRegularExpression(QStringLiteral("bytes=(\\d+)-(\\d+)")).match(asked);
            if (!range.hasMatch()) return;
            const auto first = range.captured(1).toULongLong();
            const auto count = range.captured(2).toULongLong() - first + 1;
            if (silent && first == block * edi::online::block_size) {
                ++held_replies;
                if (drops) socket->abort();
                return;
            }
            socket->write(QStringLiteral("HTTP/1.1 206 Partial Content\r\nContent-Range: bytes %1-%2/%3\r\nContent-Length: %4\r\n\r\n")
                              .arg(first).arg(first + count - 1).arg(bytes.size()).arg(count).toLatin1());
            socket->write(bytes.data() + first, static_cast<qint64>(count));
        });
    });

    const fs::path root = fs::path(folder()->path().toStdString()) / "project";
    fs::copy(EDI_SOURCE_DIR "/tests/fixtures/correlations/scan-sequential", root, fs::copy_options::recursive);
    edi::online::set_cache_root((fs::path(folder()->path().toStdString()) / "cache").string());
    edi::Project project = edi::load_project(root.string());
    edi::BraggPdExperiment& experiment = project.experiment();
    experiment.data_url = "http://127.0.0.1:" + std::to_string(server.serverPort()) + "/series.h5";
    experiment.data_digest = edi::online::sha256_hex(bytes);
    experiment.data_bytes = bytes.size();
    const std::string table = edi::online::block_table_text(edi::online::block_table_of(bytes));
    experiment.data_blocks_digest = edi::online::sha256_hex(table);
    experiment.data_member = edi::nexus::layout(EDI_SOURCE_DIR "/tests/fixtures/online_links/series_two_theta.h5").signal;
    project.sequential_fit.file_pattern = "*";
    const auto series = edi::online::serve_series_blocks(experiment, "series.h5", experiment.data_url, table, fetcher.transport(), {});
    if (!series) return kCode;
    project.linked_series_file = series->path;
    project.linked_series_file_hold = series->serving;
    project.linked_series_serving = series->id;

    QObject owner;
    edi::work::Worker worker([&owner](edi::work::Delivery delivery) {
        QMetaObject::invokeMethod(&owner, std::move(delivery), Qt::QueuedConnection);
    });
    std::optional<edi::FitReport> ended;
    int fitted = 0;
    edi::FitJob::Hooks hooks;
    hooks.file_completed = [&fitted](const edi::ScanFileRecord&) { ++fitted; };
    hooks.finished = [&ended](const edi::FitReport& report) { ended = report; };
    edi::FitJob job(project, worker, hooks);
    const auto told = [&] {
        std::printf("status %d, %d fitted: %s\n", static_cast<int>(ended->status), fitted, ended->refusal.c_str());
        return ended->status;
    };
    if (!job.start() || !until([&] { return held_replies > 0 || ended; })) return kCode;
    if (!drops) job.cancel();
    if (!until([&] { return ended.has_value(); })) std::_Exit(kStillWaits);
    if (told() != (drops ? edi::FitStatus::ERROR : edi::FitStatus::CANCELLED) || fitted != 0) return kCode;
    if (ended->refusal.empty() == drops) return kCode;
    if (drops) return 0;
    silent = false;
    ended.reset();
    if (!job.start() || !until([&] { return ended.has_value(); }, 10s)) return kCode;
    return told() == edi::FitStatus::DONE && fitted == 3 ? 0 : kCode;
}

// A folder's web address whose listing gives no checksums: two choices of files are as many as the link has, and only the
// second is the linked one. Stopped during the first choice's read ("stop-choice"), or with the last answer of the second
// ("stop-listed"), the preparation ends as stopped, reads nothing more and registers no scan; so it does when the first
// choice was refused and the second has changed ("stop-refused"). Not stopped, the same folder is prepared.
int folder_choice_is_stopped(const QByteArray& way) {
    edi::Project project = edi::load_project(EDI_SOURCE_DIR "/docs/user/cli/pd-xray-cwl_latp-bm01_scan/project");
    const std::string folder_url = "http://127.0.0.1/scan/";
    const std::vector<std::string> names{"one.dat", "two.dat", "one.xye", "two.xye"};
    const auto body = [](const std::string& name) { return "1 2 3\n2 3 4\n# " + name + "\n"; };
    edi::BraggPdExperiment& experiment = project.experiment();
    std::vector<edi::online::ListedFile> linked;
    std::uint64_t bytes = 0;
    for (std::size_t i = 2; i < names.size(); ++i) {
        linked.push_back({names[i], edi::online::sha256_hex(body(names[i])), static_cast<long long>(body(names[i]).size())});
        bytes += body(names[i]).size();
    }
    project.sequential_fit.file_pattern = "*.xye";
    project.sequential_fit.template_file = names.back();
    experiment.collection_id.clear();
    experiment.data_url = folder_url;
    experiment.data_file_count = linked.size();
    experiment.data_digest = edi::online::file_list_digest(linked);
    experiment.data_bytes = bytes;
    edi::online::set_cache_root(folder()->path().toStdString());
    edi::set_linked_scans_on_demand(true);

    const bool choice = way == "stop-choice";
    const bool refused = way == "stop-refused";
    bool stops = true;
    bool stopped = false;
    std::vector<std::string> asked;
    const edi::online::Transport transport = [&](const std::string& url, std::uint64_t) {
        edi::online::Reply reply;
        reply.ok = true;
        if (url == folder_url) {
            reply.bytes = "<html><title>Index of /scan/</title><body>";
            for (const std::string& name : names) reply.bytes += "<a href=\"" + name + "\">" + name + "</a>\n";
            reply.bytes += "</body></html>";
            return reply;
        }
        const std::string name = url.substr(url.rfind('/') + 1);
        if (std::find(names.begin(), names.end(), name) == names.end()) {  // the folder has no index of its own
            reply.ok = false;
            reply.error = name + ": 404";
            return reply;
        }
        asked.push_back(name);
        if (stops && (choice || name == names.back())) stopped = true;
        if (stopped && choice) throw edi::ScanClosed(name);  // as the app's reader ends a stopped wait
        if (stops && refused && name == names.front()) {
            reply.ok = false;
            reply.error = name + ": 403";
            return reply;
        }
        reply.bytes = body(name) + (stops && refused ? "3 4 5\n" : "");
        return reply;
    };
    const edi::ScanWaitCancel stop([&stopped] { return stopped; });
    const auto prepare = [&] {
        edi::Project prepared(project);
        std::string end = "prepared";
        try {
            (void)edi::online::prepare_linked_data(prepared, {}, transport);
        } catch (const edi::ScanClosed&) {
            end = "stopped";
        } catch (const std::exception& refusal) {
            end = refusal.what();
        }
        std::printf("%s, %zu files read, demand %d\n", end.c_str(), asked.size(), prepared.linked_scan_demand != nullptr);
        return end + (prepared.linked_scan_demand ? " with a scan" : "");
    };
    // The refused choice ends at its first file.
    if (prepare() != "stopped" || asked.size() != (choice ? 1 : refused ? 3 : names.size())) return kCode;
    stops = stopped = false;
    return prepare() == "prepared with a scan" ? 0 : kCode;
}

int closing_child(const QByteArray& way) {
    folder().emplace();
    const int code = way == "quit-asked"    ? quit_while_a_chart_waits(edi::ScanDemand::Slot::asked, false)
                     : way == "quit-ahead"  ? quit_while_a_chart_waits(edi::ScanDemand::Slot::ahead, false)
                     : way == "quit-settle" ? quit_while_a_chart_waits(edi::ScanDemand::Slot::ahead, true)
                     : way == "close-file"  ? close_while_a_fit_waits(false)
                     : way == "close-block" ? close_while_a_fit_waits(true)
                     : way == "close-reply" ? close_while_a_server_is_silent()
                     : way == "cancel-reply" ? cancel_while_a_server_is_silent()
                     : way == "stop-list"   ? fit_while_a_server_is_silent(0, false)
                     : way == "stop-point"  ? fit_while_a_server_is_silent(1, false)
                     : way == "drop-point"  ? fit_while_a_server_is_silent(1, true)
                     : way == "stop-choice" || way == "stop-listed" || way == "stop-refused" ? folder_choice_is_stopped(way)
                     : way == "two-reader"  ? two_projects_share_a_scan(true)
                     : way == "two-other"   ? two_projects_share_a_scan(false)
                     : way.startsWith("late") ? close_after_the_post(way)
                     : way == "gone-file"   ? fetcher_goes_while_asked(false)
                                            : fetcher_goes_while_asked(true);
    folder().reset();
    std::fflush(stdout);
    std::_Exit(code);
}

int child(const QByteArray& way) {
    static const Table table;
    folder().emplace();
    std::printf("folder %s\n", qPrintable(folder()->path()));
    std::atomic<bool> started = false;
    const auto start = [&started](std::chrono::milliseconds time) {
        (void)edi_app::run_search([&started, time] {
            started = true;
            search_for(time);
        });
        while (!started) std::this_thread::sleep_for(1ms);
    };
    if (way == "short") start(200ms);
    if (way == "long" || way == "left" || way == "unguarded") start(60s);
    if (way == "left") edi_app::search_pool()->releaseThread();  // as a search nobody waits for lends its place
    if (way == "queued") {
        start(200ms);
        (void)edi_app::run_search([] { search_for(60s); });
    }
    if (way == "scan") download_for(200ms);
    if (way == "scan-long") download_for(60s);
    if (way == "scan-unguarded") download_for(60s);
    if (way.endsWith("unguarded")) return kCode;
    return edi_app::end_program(kCode, remove_folder, 1s);
}

}  // namespace

// Every allocation of this program, so that one inside a post can be held.
void* operator new(std::size_t size) {
    hold_allocation();
    if (void* const memory = std::malloc(size == 0 ? 1 : size)) return memory;
    throw std::bad_alloc();
}
void operator delete(void* memory) noexcept { std::free(memory); }
void operator delete(void* memory, std::size_t) noexcept { std::free(memory); }

class ProgramEndTests : public QObject {
    Q_OBJECT

   private slots:
    void ends_data() {
        QTest::addColumn<int>("code");
        QTest::addColumn<bool>("ordinary");
        QTest::addColumn<int>("finished");
        QTest::newRow("none") << kCode << true << 0;
        QTest::newRow("short") << kCode << true << 1;
        QTest::newRow("queued") << kCode << true << 1;
        QTest::newRow("long") << kCode << false << 0;
        QTest::newRow("left") << kCode << false << 0;
        // Without end_program() the work meets the destroyed table, so the rows above can fail.
        QTest::newRow("unguarded") << kTableGone << true << 0;
        QTest::newRow("scan") << kCode << true << 1;
        QTest::newRow("scan-long") << kCode << false << 0;
        QTest::newRow("scan-unguarded") << kTableGone << true << 0;
    }
    void ends() {
        QFETCH(int, code);
        QFETCH(bool, ordinary);
        QFETCH(int, finished);
        QProcess process;
        QElapsedTimer clock;
        clock.start();
        process.start(QCoreApplication::applicationFilePath(),
                      {QStringLiteral("--end"), QString::fromLatin1(QTest::currentDataTag())});
        QVERIFY(process.waitForFinished(20000));
        const QString out = QString::fromLocal8Bit(process.readAllStandardOutput()).remove(u'\r');
        QCOMPARE(process.exitStatus(), QProcess::NormalExit);
        QVERIFY2(process.exitCode() == code, qPrintable(QString::number(process.exitCode()) + u'\n' + out));
        QCOMPARE(out.contains(QStringLiteral("table destroyed")), ordinary);
        QCOMPARE(out.contains(QStringLiteral("cleaned up")), !ordinary);
        QCOMPARE(out.count(QStringLiteral("search finished")), finished);
        if (!ordinary) QVERIFY(clock.elapsed() >= 1000);
        const QString made = out.section(u'\n', 0, 0).section(u' ', 1);
        QVERIFY(!made.isEmpty());
        if (code == kCode) QVERIFY2(!QFileInfo::exists(made), qPrintable(made));
        else QDir(made).removeRecursively();
    }

    void closes_data() {
        QTest::addColumn<int>("unused");
        for (const char* way : {"quit-asked", "quit-ahead", "quit-settle", "close-file", "close-block", "close-reply", "cancel-reply", "stop-list", "stop-point", "drop-point",
                                "stop-choice", "stop-listed", "stop-refused",
                                "two-reader", "two-other", "late-post", "late-gone", "late-answer", "gone-file", "gone-block"})
            QTest::newRow(way) << 0;
    }
    // No worker waits for the window, or uses its fetcher, once closing has begun.
    void closes() {
        QProcess process;
        process.start(QCoreApplication::applicationFilePath(),
                      {QStringLiteral("--close"), QString::fromLatin1(QTest::currentDataTag())});
        const bool finished = process.waitForFinished(20000);
        const QString out = QString::fromLocal8Bit(process.readAllStandardOutput());
        if (!finished) process.kill();
        QVERIFY2(finished, qPrintable(QStringLiteral("no end within 20 s\n") + out));
        QVERIFY2(process.exitStatus() == QProcess::NormalExit, qPrintable(QStringLiteral("crashed\n") + out));
        QVERIFY2(process.exitCode() != kStillWaits, qPrintable(QStringLiteral("a worker still waits\n") + out));
        QCOMPARE(process.exitCode(), 0);
    }
};

int main(int argc, char** argv) {
    if (argc == 3 && qstrcmp(argv[1], "--end") == 0) return child(argv[2]);
    QCoreApplication app(argc, argv);
    if (argc == 3 && qstrcmp(argv[1], "--close") == 0) return closing_child(argv[2]);
    edi_app::use_neutral_formats();
    ProgramEndTests tests;
    return QTest::qExec(&tests, argc, argv);
}
#include "program_end_tests.moc"
