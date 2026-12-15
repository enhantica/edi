// SPDX-License-Identifier: BSD-3-Clause
#include "transport.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <limits>
#include <string>

#if defined(_WIN32)
#include "windows_sdk.hpp"
#include <winhttp.h>
#else
#include <dlfcn.h>
#endif

namespace edi_cli {
namespace {

bool is_web(const std::string& url) { return url.rfind("http://", 0) == 0 || url.rfind("https://", 0) == 0; }

// Where a body goes as it arrives, in place of memory; false stops the transfer.
using Sink = std::function<bool(const char* data, std::size_t size)>;

// An error page is kept only this far: its status decides the answer.
constexpr std::size_t kErrorBytes = std::size_t{64} * 1024;

// How much of a body is kept in memory, by status: an error page's start, a range answer's asked bytes and one more
// (a host that ignores the range costs one block), or a whole body's caller limit.
std::size_t kept_bytes(long status, std::size_t limit) {
    return status >= 200 && status < 300 ? limit : kErrorBytes;
}

edi::online::Reply too_long(const std::string& url, std::uint64_t limit) {
    return {false, {}, url + " is longer than the " + std::to_string(limit) + " bytes expected", false};
}

edi::online::Reply answered(long status, std::string bytes, const std::string& url) {
    if (status >= 200 && status < 300) return {true, std::move(bytes), {}, false};
    // A server error is an outage, after which the next location is tried; any other status is an answer.
    return {false, {}, url + " answered " + std::to_string(status), status >= 500};
}

#if defined(_WIN32)

struct Handle {
    HINTERNET value = nullptr;
    ~Handle() {
        if (value != nullptr) WinHttpCloseHandle(value);
    }
};

std::wstring wide(const std::string& text) {
    if (text.empty()) return {};
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), size);
    return out;
}

edi::online::Reply failed(const std::string& url) {
    return {false, {}, url + ": the connection failed (Windows error " + std::to_string(GetLastError()) + ")", true};
}

// One GET; with `range` set, only those bytes are asked and the answer's `Content-Range` is kept.
edi::online::Reply web(const std::string& url, std::uint64_t limit, const std::string& range = {},
                       std::string* content_range = nullptr, long* answered_status = nullptr, const Sink* sink = nullptr) {
    const std::wstring address = wide(url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    parts.dwHostNameLength = static_cast<DWORD>(-1);
    parts.dwUrlPathLength = static_cast<DWORD>(-1);
    parts.dwExtraInfoLength = static_cast<DWORD>(-1);
    if (!WinHttpCrackUrl(address.c_str(), 0, 0, &parts)) return {false, {}, url + " is not a URL", false};
    const std::wstring host(parts.lpszHostName, parts.dwHostNameLength);
    std::wstring path(parts.lpszUrlPath, parts.dwUrlPathLength);
    path.append(parts.lpszExtraInfo, parts.dwExtraInfoLength);
    Handle session{WinHttpOpen(L"edi", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME,
                               WINHTTP_NO_PROXY_BYPASS, 0)};
    if (session.value == nullptr) return failed(url);
    WinHttpSetTimeouts(session.value, 30000, 30000, 30000, 30000);
    Handle connection{WinHttpConnect(session.value, host.c_str(), parts.nPort, 0)};
    if (connection.value == nullptr) return failed(url);
    const DWORD secure = parts.nScheme == INTERNET_SCHEME_HTTPS ? WINHTTP_FLAG_SECURE : 0;
    Handle request{WinHttpOpenRequest(connection.value, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                      WINHTTP_DEFAULT_ACCEPT_TYPES, secure)};
    if (request.value == nullptr) return failed(url);
    const std::wstring headers = range.empty() ? std::wstring() : L"Range: bytes=" + wide(range);
    if (!WinHttpSendRequest(request.value, headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : headers.c_str(),
                            headers.empty() ? 0 : static_cast<DWORD>(-1L), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(request.value, nullptr))
        return failed(url);
    DWORD status = 0;
    DWORD size = sizeof(status);
    if (!WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &size, WINHTTP_NO_HEADER_INDEX))
        return failed(url);
    if (answered_status != nullptr) *answered_status = static_cast<long>(status);
    if (content_range != nullptr) {
        wchar_t text[256] = {};
        DWORD length = sizeof(text);
        if (WinHttpQueryHeaders(request.value, WINHTTP_QUERY_CUSTOM, L"Content-Range", text, &length,
                                WINHTTP_NO_HEADER_INDEX))
            for (DWORD i = 0; i < length / sizeof(wchar_t); ++i) content_range->push_back(static_cast<char>(text[i]));
    }
    std::string bytes;
    const bool streamed = sink != nullptr && status >= 200 && status < 300;
    const std::size_t keep = kept_bytes(static_cast<long>(status), range.empty() ? static_cast<std::size_t>(limit)
                                                                                 : static_cast<std::size_t>(limit) + 1);
    for (;;) {
        DWORD available = 0;
        if (!WinHttpQueryDataAvailable(request.value, &available)) return failed(url);
        if (available == 0) break;
        if (!streamed && bytes.size() + available > keep) {
            // Past what this answer may hold: a whole body refuses, an error page or a range answer is cut there.
            if (status >= 200 && status < 300 && range.empty()) return too_long(url, limit);
            available = static_cast<DWORD>(keep - std::min(keep, bytes.size()));
            if (available == 0) break;
        }
        const std::size_t start = bytes.size();
        bytes.resize(start + available);
        DWORD read = 0;
        if (!WinHttpReadData(request.value, bytes.data() + start, available, &read)) return failed(url);
        bytes.resize(start + read);
        if (streamed) {
            if (!(*sink)(bytes.data(), bytes.size())) return {false, {}, url + ": the transfer was stopped", false};
            bytes.clear();
        } else if (bytes.size() >= keep) {
            break;
        }
    }
    return answered(static_cast<long>(status), std::move(bytes), url);
}

bool web_ready(std::string&) { return true; }

#else

// libcurl is loaded when a download first needs it, so the CLI itself does not depend on it and a system without it
// can still fit projects. Only libcurl's stable C interface is used; its option numbers are part of that interface.
struct Curl {
    void* library = nullptr;
    void* (*easy_init)() = nullptr;
    int (*easy_setopt)(void*, int, ...) = nullptr;
    int (*easy_perform)(void*) = nullptr;
    int (*easy_getinfo)(void*, int, ...) = nullptr;
    void (*easy_cleanup)(void*) = nullptr;
    const char* (*easy_strerror)(int) = nullptr;
    int (*global_init)(long) = nullptr;
};

constexpr int kUrl = 10002, kWriteFunction = 20011, kWriteData = 10001, kFollowLocation = 52, kConnectTimeout = 78,
              kTimeout = 13, kNoSignal = 99, kUserAgent = 10018, kResponseCode = 0x200002, kRange = 10007,
              kHeaderFunction = 20079, kHeaderData = 10029, kWriteError = 23, kLowSpeedLimit = 19,
              kLowSpeedTime = 20;

template <typename Function>
bool symbol(void* library, const char* name, Function& target) {
    target = reinterpret_cast<Function>(dlsym(library, name));
    return target != nullptr;
}

const Curl* curl() {
    static const Curl loaded = [] {
        Curl c;
#if defined(__APPLE__)
        const char* names[] = {"/usr/lib/libcurl.4.dylib", "libcurl.4.dylib", "libcurl.dylib"};
#else
        const char* names[] = {"libcurl.so.4", "libcurl-gnutls.so.4", "libcurl.so"};
#endif
        for (const char* name : names) {
            c.library = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (c.library != nullptr) break;
        }
        if (c.library == nullptr || !symbol(c.library, "curl_easy_init", c.easy_init) ||
            !symbol(c.library, "curl_easy_setopt", c.easy_setopt) ||
            !symbol(c.library, "curl_easy_perform", c.easy_perform) ||
            !symbol(c.library, "curl_easy_getinfo", c.easy_getinfo) ||
            !symbol(c.library, "curl_easy_cleanup", c.easy_cleanup) ||
            !symbol(c.library, "curl_easy_strerror", c.easy_strerror) ||
            !symbol(c.library, "curl_global_init", c.global_init)) {
            c.library = nullptr;
            return c;
        }
        c.global_init(3);  // CURL_GLOBAL_DEFAULT
        return c;
    }();
    return loaded.library != nullptr ? &loaded : nullptr;
}

bool web_ready(std::string& why);

// The body as kept_bytes bounds it: `limit` for a success, cut short for a range answer or an error page, refused
// (`over`) for a whole body past it.
struct Body {
    std::string bytes;
    std::size_t limit = 0;
    bool range = false;
    bool cut = false;
    bool over = false;
    const Sink* sink = nullptr;
    bool stopped = false;
    const Curl* curl = nullptr;
    void* handle = nullptr;
};

std::size_t collect(char* data, std::size_t size, std::size_t count, void* target) {
    auto* body = static_cast<Body*>(target);
    const std::size_t arrived = size * count;
    long status = 0;
    body->curl->easy_getinfo(body->handle, kResponseCode, &status);
    const bool success = status >= 200 && status < 300;
    if (body->sink != nullptr && success) {
        if ((*body->sink)(data, arrived)) return arrived;
        body->stopped = true;
        return 0;  // stops the transfer
    }
    const std::size_t keep = kept_bytes(status, body->limit);
    if (body->bytes.size() + arrived > keep) {
        body->bytes.append(data, keep - std::min(keep, body->bytes.size()));
        (success && !body->range ? body->over : body->cut) = true;
        return 0;  // stops the transfer
    }
    body->bytes.append(data, arrived);
    return arrived;
}

// The last answer's `Content-Range` (a redirect's own headers come first and are dropped).
std::size_t header(char* data, std::size_t size, std::size_t count, void* target) {
    auto* range = static_cast<std::string*>(target);
    std::string line(data, size * count);
    if (line.rfind("HTTP/", 0) == 0) range->clear();
    std::string name = line.substr(0, line.find(':'));
    for (char& ch : name) ch = static_cast<char>(ch >= 'A' && ch <= 'Z' ? ch - 'A' + 'a' : ch);
    if (name == "content-range" && line.size() > name.size() + 1) {
        std::string value = line.substr(name.size() + 1);
        while (!value.empty() && (value.front() == ' ' || value.front() == '\t')) value.erase(0, 1);
        while (!value.empty() && (value.back() == '\r' || value.back() == '\n' || value.back() == ' ')) value.pop_back();
        *range = value;
    }
    return size * count;
}

// One GET; with `range` set, only those bytes are asked and the answer's `Content-Range` is kept.
edi::online::Reply web(const std::string& url, std::uint64_t limit, const std::string& range = {},
                       std::string* content_range = nullptr, long* answered_status = nullptr, const Sink* sink = nullptr) {
    const Curl* c = curl();
    if (c == nullptr) {
        std::string why;
        web_ready(why);
        return {false, {}, why, true};
    }
    void* handle = c->easy_init();
    if (handle == nullptr) return {false, {}, url + ": libcurl could not start a transfer", true};
    Body body;
    body.sink = sink;
    body.curl = c;
    body.handle = handle;
    body.limit = static_cast<std::size_t>(std::min<std::uint64_t>(limit, std::numeric_limits<std::size_t>::max()));
    std::string seen_range;
    c->easy_setopt(handle, kUrl, url.c_str());
    c->easy_setopt(handle, kWriteFunction, &collect);
    c->easy_setopt(handle, kWriteData, &body);
    if (!range.empty()) {
        const std::size_t dash = range.find('-');
        body.limit = static_cast<std::size_t>(std::stoull(range.substr(dash + 1)) - std::stoull(range.substr(0, dash))) + 2;
        body.range = true;
        c->easy_setopt(handle, kRange, range.c_str());
        c->easy_setopt(handle, kHeaderFunction, &header);
        c->easy_setopt(handle, kHeaderData, &seen_range);
    }
    c->easy_setopt(handle, kFollowLocation, 1L);
    c->easy_setopt(handle, kConnectTimeout, 30L);
    if (sink != nullptr) {
        // A whole large file may take long: only a transfer that stalls for a minute fails.
        c->easy_setopt(handle, kTimeout, 0L);
        c->easy_setopt(handle, kLowSpeedLimit, 1L);
        c->easy_setopt(handle, kLowSpeedTime, 60L);
    } else {
        c->easy_setopt(handle, kTimeout, 300L);
    }
    c->easy_setopt(handle, kNoSignal, 1L);
    c->easy_setopt(handle, kUserAgent, "edi");
    int code = c->easy_perform(handle);
    if (code == kWriteError && body.cut) code = 0;  // a range answer or error page longer than kept: cut short
    if (code == kWriteError && body.over) {
        c->easy_cleanup(handle);
        return too_long(url, limit);
    }
    if (code == kWriteError && body.stopped) {
        c->easy_cleanup(handle);
        return {false, {}, url + ": the transfer was stopped", false};
    }
    long status = 0;
    if (code == 0) c->easy_getinfo(handle, kResponseCode, &status);
    c->easy_cleanup(handle);
    if (answered_status != nullptr) *answered_status = status;
    if (content_range != nullptr) *content_range = seen_range;
    std::string bytes = std::move(body.bytes);
    // Any transfer failure (no network, no host, a timeout, a broken TLS handshake) is an outage.
    if (code != 0) return {false, {}, url + ": " + c->easy_strerror(code), true};
    return answered(status, std::move(bytes), url);
}

bool web_ready(std::string& why) {
    if (curl() != nullptr) return true;
#if defined(__APPLE__)
    why = "Downloads from the web need libcurl, which macOS normally provides; it could not be loaded.";
#else
    why = "Downloads from the web need libcurl, which this system does not have. Install it (for example the "
          "libcurl4 package), or use a folder with --source.";
#endif
    return false;
}

#endif

}  // namespace

edi::online::Reply fetch(const std::string& url, std::uint64_t limit) {
    return is_web(url) ? web(url, limit) : edi::online::read_local(url, limit);
}

edi::online::FileReply fetch_to_file(const std::string& url, const std::string& path, std::uint64_t limit) {
    if (!is_web(url)) return edi::online::file_transport_of(&edi::online::read_local)(url, path, limit);  // size first
    edi::online::FileReply answer;
    std::ofstream out(std::filesystem::path(path), std::ios::binary | std::ios::trunc);
    if (!out) {
        answer.error = path + " could not be written";
        return answer;
    }
    bool too_long = false;
    const Sink sink = [&](const char* data, std::size_t size) {
        if (size > limit - answer.bytes) {
            too_long = true;
            return false;
        }
        out.write(data, static_cast<std::streamsize>(size));
        answer.bytes += size;
        return static_cast<bool>(out);
    };
    const edi::online::Reply reply = web(url, limit, {}, nullptr, nullptr, &sink);
    out.close();
    if (too_long) {
        answer.error = url + " is longer than the " + std::to_string(limit) + " bytes its link records";
    } else if (!out) {
        answer.error = path + " could not be written";
    } else if (!reply.ok) {
        answer.error = reply.error;
        answer.outage = reply.outage;
    } else {
        answer.ok = true;
    }
    return answer;
}

bool web_available(std::string& why) { return web_ready(why); }

edi::online::RangeReply fetch_range(const std::string& url, std::uint64_t first, std::uint64_t last) {
    edi::online::RangeReply answer;
    if (!is_web(url)) {
        answer.reply = {false, {}, url + " is not a web address", false};
        return answer;
    }
    long status = 0;
    answer.reply = web(url, last - first + 1, std::to_string(first) + "-" + std::to_string(last), &answer.content_range,
                       &status);
    answer.status = static_cast<int>(status);
    return answer;
}

}  // namespace edi_cli
