#include "Update.h"

#include "../res/version.h"

#include <bcrypt.h>
#include <winhttp.h>
#include <winver.h>

#include <cstdlib>
#include <cwchar>
#include <functional>

namespace tg {

namespace {

// The only places an update may come from.
constexpr wchar_t kFeedUrl[] =
    L"https://api.github.com/repos/kosherplay-betatester/OLED_GAURD/releases/latest";
constexpr char kDownloadPrefix[] =
    "https://github.com/kosherplay-betatester/OLED_GAURD/releases/download/";
constexpr char kAssetName[] = "OLEDGuard.exe";
constexpr wchar_t kProductName[] = L"OLED Guard";

constexpr size_t kMaxFeedBytes = 2 * 1024 * 1024;
constexpr unsigned long long kMaxExeBytes = 64ull * 1024 * 1024;

std::wstring Printf(_Printf_format_string_ const wchar_t* fmt, ...) {
    wchar_t text[300];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(text, _TRUNCATE, fmt, ap);
    va_end(ap);
    return text;
}

std::wstring Widen(const std::string& utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring wide(static_cast<size_t>(n > 0 ? n : 0), L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), n);
    return wide;
}

// ---------------------------------------------------------------------------
// A small JSON reader: enough for the GitHub release document.

struct Json {
    enum class Type { Null, Bool, Number, String, Array, Object };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string text;
    std::vector<Json> items;
    std::vector<std::pair<std::string, Json>> members;

    const Json* Find(const char* key) const {
        for (const auto& member : members) {
            if (member.first == key) return &member.second;
        }
        return nullptr;
    }
    std::string Text(const char* key) const {
        const Json* value = Find(key);
        return value && value->type == Type::String ? value->text : std::string();
    }
};

class JsonReader {
public:
    JsonReader(const char* begin, const char* end) : p_(begin), end_(end) {}

    bool Read(Json& out) { return Value(out, 0) && (Space(), p_ == end_); }

private:
    void Space() {
        while (p_ < end_ && (*p_ == ' ' || *p_ == '\t' || *p_ == '\r' || *p_ == '\n')) ++p_;
    }
    bool Literal(const char* word) {
        const size_t n = strlen(word);
        if (static_cast<size_t>(end_ - p_) < n || memcmp(p_, word, n) != 0) return false;
        p_ += n;
        return true;
    }
    static void AppendUtf8(std::string& out, unsigned cp) {
        if (cp < 0x80) {
            out += static_cast<char>(cp);
        } else if (cp < 0x800) {
            out += static_cast<char>(0xC0 | (cp >> 6));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18));
            out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    bool Hex4(unsigned& out) {
        if (end_ - p_ < 4) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = *p_++;
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<unsigned>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<unsigned>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<unsigned>(c - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool String(std::string& out) {
        if (p_ >= end_ || *p_ != '"') return false;
        ++p_;
        while (p_ < end_) {
            const char c = *p_++;
            if (c == '"') return true;
            if (c != '\\') {
                out += c;
                continue;
            }
            if (p_ >= end_) return false;
            switch (*p_++) {
            case '"': out += '"'; break;
            case '\\': out += '\\'; break;
            case '/': out += '/'; break;
            case 'b': out += '\b'; break;
            case 'f': out += '\f'; break;
            case 'n': out += '\n'; break;
            case 'r': out += '\r'; break;
            case 't': out += '\t'; break;
            case 'u': {
                unsigned cp = 0;
                if (!Hex4(cp)) return false;
                if (cp >= 0xD800 && cp < 0xDC00 && end_ - p_ >= 6 && p_[0] == '\\' && p_[1] == 'u') {
                    p_ += 2;
                    unsigned low = 0;
                    if (!Hex4(low)) return false;
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                }
                AppendUtf8(out, cp);
                break;
            }
            default: return false;
            }
        }
        return false;
    }
    bool Value(Json& out, int depth) {
        if (depth > 32) return false;
        Space();
        if (p_ >= end_) return false;
        switch (*p_) {
        case '{':
            ++p_;
            out.type = Json::Type::Object;
            Space();
            if (p_ < end_ && *p_ == '}') return ++p_, true;
            for (;;) {
                Space();
                std::string key;
                if (!String(key)) return false;
                Space();
                if (p_ >= end_ || *p_++ != ':') return false;
                out.members.emplace_back(std::move(key), Json{});
                if (!Value(out.members.back().second, depth + 1)) return false;
                Space();
                if (p_ >= end_) return false;
                if (*p_ == ',') { ++p_; continue; }
                return *p_++ == '}';
            }
        case '[':
            ++p_;
            out.type = Json::Type::Array;
            Space();
            if (p_ < end_ && *p_ == ']') return ++p_, true;
            for (;;) {
                out.items.emplace_back();
                if (!Value(out.items.back(), depth + 1)) return false;
                Space();
                if (p_ >= end_) return false;
                if (*p_ == ',') { ++p_; continue; }
                return *p_++ == ']';
            }
        case '"':
            out.type = Json::Type::String;
            return String(out.text);
        case 't':
            out.type = Json::Type::Bool;
            out.boolean = true;
            return Literal("true");
        case 'f':
            out.type = Json::Type::Bool;
            return Literal("false");
        case 'n':
            return Literal("null");
        default: {
            const char* start = p_;
            while (p_ < end_ && (*p_ == '-' || *p_ == '+' || *p_ == '.' || *p_ == 'e' || *p_ == 'E' ||
                                 (*p_ >= '0' && *p_ <= '9'))) {
                ++p_;
            }
            if (p_ == start) return false;
            out.type = Json::Type::Number;
            out.number = strtod(std::string(start, p_).c_str(), nullptr);
            return true;
        }
        }
    }

    const char* p_;
    const char* end_;
};

// "v1.2.3" or "1.2" -> {1, 2, 3}
bool ParseVersion(const std::string& text, int out[3]) {
    const char* p = text.c_str();
    if (*p == 'v' || *p == 'V') ++p;
    out[0] = out[1] = out[2] = 0;
    for (int i = 0; i < 3; ++i) {
        if (*p < '0' || *p > '9') return false;
        char* end = nullptr;
        const long value = strtol(p, &end, 10);
        if (value < 0 || value > 65535) return false;
        out[i] = static_cast<int>(value);
        p = end;
        if (*p != '.') break;
        ++p;
    }
    return true;
}

bool Newer(const int a[3], const int b[3]) {
    for (int i = 0; i < 3; ++i) {
        if (a[i] != b[i]) return a[i] > b[i];
    }
    return false;
}

#ifdef TG_TEST_HOOKS
// Test builds only: update.url next to the exe replaces the feed address and
// lifts the "GitHub over HTTPS only" rule, so a local server can stand in.
std::wstring TestFeedUrl() {
    std::wstring path = Updater::ExePath();
    const size_t slash = path.find_last_of(L'\\');
    if (slash == std::wstring::npos) return {};
    path.resize(slash + 1);
    path += L"update.url";
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
    if (file == INVALID_HANDLE_VALUE) return {};
    char text[512] = "";
    DWORD read = 0;
    ReadFile(file, text, sizeof(text) - 1, &read, nullptr);
    CloseHandle(file);
    std::string url(text, read);
    while (!url.empty() && (url.back() == '\r' || url.back() == '\n' || url.back() == ' ')) url.pop_back();
    return Widen(url);
}
#endif

// SHA-256 of a stream, through CNG.
class Sha256 {
public:
    Sha256() {
        if (BCryptOpenAlgorithmProvider(&algorithm_, BCRYPT_SHA256_ALGORITHM, nullptr, 0) < 0) return;
        if (BCryptCreateHash(algorithm_, &hash_, nullptr, 0, nullptr, 0, 0) < 0) hash_ = nullptr;
    }
    ~Sha256() {
        if (hash_) BCryptDestroyHash(hash_);
        if (algorithm_) BCryptCloseAlgorithmProvider(algorithm_, 0);
    }
    bool Add(const BYTE* data, DWORD size) {
        return hash_ && BCryptHashData(hash_, const_cast<PUCHAR>(data), size, 0) >= 0;
    }
    std::string Finish() {  // lower-case hex, empty on failure
        BYTE digest[32];
        if (!hash_ || BCryptFinishHash(hash_, digest, sizeof(digest), 0) < 0) return {};
        static const char kHex[] = "0123456789abcdef";
        std::string out;
        for (BYTE b : digest) {
            out += kHex[b >> 4];
            out += kHex[b & 15];
        }
        return out;
    }

private:
    BCRYPT_ALG_HANDLE algorithm_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
};

// Is the file an OLED Guard exe of exactly this version?
bool CheckExe(const std::wstring& path, const int want[3], std::wstring& error) {
    DWORD ignored = 0;
    const DWORD size = GetFileVersionInfoSizeW(path.c_str(), &ignored);
    std::vector<BYTE> info(size);
    VS_FIXEDFILEINFO* fixed = nullptr;
    UINT length = 0;
    if (!size || !GetFileVersionInfoW(path.c_str(), 0, size, info.data()) ||
        !VerQueryValueW(info.data(), L"\\", reinterpret_cast<void**>(&fixed), &length) || !fixed) {
        error = L"The downloaded file is not a program.";
        return false;
    }
    wchar_t* product = nullptr;
    if (!VerQueryValueW(info.data(), L"\\StringFileInfo\\040904B0\\ProductName",
                        reinterpret_cast<void**>(&product), &length) ||
        !product || wcscmp(product, kProductName) != 0) {
        error = L"The downloaded file is not OLED Guard.";
        return false;
    }
    const int got[3] = {HIWORD(fixed->dwFileVersionMS), LOWORD(fixed->dwFileVersionMS),
                        HIWORD(fixed->dwFileVersionLS)};
    if (got[0] != want[0] || got[1] != want[1] || got[2] != want[2]) {
        error = Printf(L"The downloaded file is version %d.%d.%d, not %d.%d.%d.", got[0], got[1],
                       got[2], want[0], want[1], want[2]);
        return false;
    }
    return true;
}

}  // namespace

std::wstring CurrentVersionText() {
    return Printf(L"%d.%d.%d", OG_VERSION_MAJOR, OG_VERSION_MINOR, OG_VERSION_PATCH);
}

std::wstring Updater::ExePath() {
    wchar_t path[MAX_PATH] = L"";
    GetModuleFileNameW(nullptr, path, MAX_PATH);
    return path;
}

void Updater::CleanUp() {
    const std::wstring exe = ExePath();
    DeleteFileW((exe + L".old").c_str());
    DeleteFileW((exe + L".new").c_str());
}

Updater::~Updater() {
    cancel_ = true;
    {
        // Closing the request aborts a transfer that is waiting on the network.
        std::lock_guard lock(mutex_);
        if (request_) {
            WinHttpCloseHandle(request_);
            request_ = nullptr;
        }
        notify_ = nullptr;
    }
    if (worker_.joinable()) worker_.join();
}

UpdateStatus Updater::Status() const {
    std::lock_guard lock(mutex_);
    return status_;
}

void Updater::Set(UpdateState state, const std::wstring& version, const std::wstring& message,
                  int percent) {
    HWND notify;
    {
        std::lock_guard lock(mutex_);
        status_.state = state;
        if (!version.empty()) status_.version = version;
        status_.message = message;
        status_.percent = percent;
        notify = notify_;
    }
    if (state == UpdateState::Failed) Log(L"Update: failed: %s", message.c_str());
    if (notify) PostMessageW(notify, message_, 0, 0);
}

void Updater::Start(HWND notify, UINT message, bool install) {
    if (busy_.exchange(true)) return;
    if (worker_.joinable()) worker_.join();  // the previous run has finished
    {
        std::lock_guard lock(mutex_);
        notify_ = notify;
        message_ = message;
    }
    cancel_ = false;
    worker_ = std::thread([this, install] {
        Run(install);
        busy_ = false;
        HWND target;
        {
            std::lock_guard lock(mutex_);
            target = notify_;
        }
        if (target) PostMessageW(target, message_, 0, 0);  // "no longer busy"
    });
}

// One GET. `sink` receives the body in pieces together with the announced
// total (0 when the server did not say).
bool Updater::Get(const std::wstring& url, bool allowHttp, unsigned long long maxBytes,
                  const std::function<bool(const BYTE*, DWORD, unsigned long long)>& sink,
                  std::wstring& error) {
    wchar_t host[256] = L"", path[2048] = L"", extra[2048] = L"";
    URL_COMPONENTS parts{sizeof(parts)};
    parts.lpszHostName = host;
    parts.dwHostNameLength = ARRAYSIZE(host);
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = ARRAYSIZE(path);
    parts.lpszExtraInfo = extra;
    parts.dwExtraInfoLength = ARRAYSIZE(extra);
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
        error = L"The update address is not valid.";
        return false;
    }
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;
    if (!secure && !allowHttp) {
        error = L"The update address is not secure (HTTPS).";
        return false;
    }
    const std::wstring object = std::wstring(path) + extra;
    const std::wstring agent = L"OLEDGuard/" + CurrentVersionText();

    HINTERNET session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {  // Windows 10 before 1903 does not know AUTOMATIC_PROXY in every build
        session = WinHttpOpen(agent.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                              WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    HINTERNET connect = nullptr;
    HINTERNET request = nullptr;
    bool ok = false;
    DWORD code = 0;
    do {
        if (!session) break;
        WinHttpSetTimeouts(session, 10000, 10000, 20000, 20000);
        connect = WinHttpConnect(session, host, parts.nPort, 0);
        if (!connect) break;
        request = WinHttpOpenRequest(connect, L"GET", object.c_str(), nullptr, WINHTTP_NO_REFERER,
                                     WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
        if (!request) break;
        {
            std::lock_guard lock(mutex_);
            request_ = request;
        }
        static constexpr wchar_t kHeaders[] =
            L"Accept: application/vnd.github+json, application/octet-stream\r\n"
            L"X-GitHub-Api-Version: 2022-11-28\r\n";
        if (!WinHttpSendRequest(request, kHeaders, static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0,
                                0, 0) ||
            !WinHttpReceiveResponse(request, nullptr)) {
            break;
        }
        DWORD size = sizeof(code);
        WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &code, &size, WINHTTP_NO_HEADER_INDEX);
        if (code != 200) break;

        unsigned long long total = 0;
        wchar_t lengthText[32] = L"";
        size = sizeof(lengthText);
        if (WinHttpQueryHeaders(request, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX,
                                lengthText, &size, WINHTTP_NO_HEADER_INDEX)) {
            total = _wcstoui64(lengthText, nullptr, 10);
        }
        unsigned long long received = 0;
        std::vector<BYTE> buffer(64 * 1024);
        ok = true;
        for (;;) {
            DWORD read = 0;
            if (cancel_ || !WinHttpReadData(request, buffer.data(), static_cast<DWORD>(buffer.size()), &read)) {
                ok = false;
                break;
            }
            if (read == 0) break;
            received += read;
            if (received > maxBytes || !sink(buffer.data(), read, total)) {
                ok = false;
                error = received > maxBytes ? L"The download is larger than expected."
                                            : L"The update could not be saved to disk.";
                break;
            }
        }
    } while (false);

    if (!ok && error.empty()) {
        if (cancel_) error = L"Cancelled.";
        else if (code && code != 200) error = Printf(L"GitHub answered with error %lu.", code);
        else error = Printf(L"No connection to GitHub (error %lu).", GetLastError());
    }
    {
        // Whoever clears `request_` closes it: this thread, or ~Updater aborting.
        std::lock_guard lock(mutex_);
        if (request_) WinHttpCloseHandle(request_);
        request_ = nullptr;
    }
    if (connect) WinHttpCloseHandle(connect);
    if (session) WinHttpCloseHandle(session);
    return ok;
}

void Updater::Run(bool install) {
    Set(UpdateState::Checking);

    std::wstring feed = kFeedUrl;
    bool relaxed = false;
#ifdef TG_TEST_HOOKS
    if (const std::wstring test = TestFeedUrl(); !test.empty()) {
        feed = test;
        relaxed = true;
    }
#endif

    // 1. What is the latest release?
    std::string document;
    std::wstring error;
    if (!Get(feed, relaxed, kMaxFeedBytes,
             [&](const BYTE* data, DWORD size, unsigned long long) {
                 document.append(reinterpret_cast<const char*>(data), size);
                 return true;
             },
             error)) {
        Set(UpdateState::Failed, {}, error);
        return;
    }
    Json release;
    int latest[3] = {};
    if (!JsonReader(document.data(), document.data() + document.size()).Read(release) ||
        !ParseVersion(release.Text("tag_name"), latest)) {
        Set(UpdateState::Failed, {}, L"The answer from GitHub could not be read.");
        return;
    }
    const std::wstring version = Printf(L"%d.%d.%d", latest[0], latest[1], latest[2]);
    const int current[3] = {OG_VERSION_MAJOR, OG_VERSION_MINOR, OG_VERSION_PATCH};
    Log(L"Update: latest release is %s, this is %s", version.c_str(), CurrentVersionText().c_str());
    if (!Newer(latest, current)) {
        Set(UpdateState::UpToDate, version);
        return;
    }
    if (!install) {
        Set(UpdateState::Available, version);
        return;
    }

    // 2. Find the exe in the release.
    std::string url, digest;
    unsigned long long size = 0;
    if (const Json* assets = release.Find("assets")) {
        for (const Json& asset : assets->items) {
            if (asset.Text("name") != kAssetName) continue;
            url = asset.Text("browser_download_url");
            digest = asset.Text("digest");  // "sha256:<hex>"
            if (const Json* bytes = asset.Find("size")) size = static_cast<unsigned long long>(bytes->number);
        }
    }
    const bool trustedUrl = url.rfind(kDownloadPrefix, 0) == 0;
    if (url.empty() || (!trustedUrl && !relaxed)) {
        Set(UpdateState::Failed, version, L"The release has no OLEDGuard.exe to download.");
        return;
    }
    if (digest.rfind("sha256:", 0) != 0 || digest.size() != 7 + 64 || size == 0 || size > kMaxExeBytes) {
        Set(UpdateState::Failed, version, L"The release does not state a checksum for OLEDGuard.exe.");
        return;
    }
    digest.erase(0, 7);
    for (char& c : digest) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));

    // 3. Download next to the running exe (same volume, so the swap is a rename).
    const std::wstring exe = ExePath();
    const std::wstring fresh = exe + L".new";
    const std::wstring old = exe + L".old";
    const HANDLE file = CreateFileW(fresh.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        Set(UpdateState::Failed, version,
            L"OLED Guard cannot write to its own folder. Install the new version by hand.");
        return;
    }
    Set(UpdateState::Downloading, version, {}, 0);
    Sha256 sha;
    unsigned long long written = 0;
    int shown = 0;
    const bool downloaded = Get(
        Widen(url), relaxed, size,
        [&](const BYTE* data, DWORD count, unsigned long long) {
            DWORD done = 0;
            if (!WriteFile(file, data, count, &done, nullptr) || done != count) return false;
            if (!sha.Add(data, count)) return false;
            written += count;
            const int percent = static_cast<int>(written * 100 / size);
            if (percent >= shown + 5) {
                shown = percent;
                Set(UpdateState::Downloading, version, {}, percent);
            }
            return true;
        },
        error);
    CloseHandle(file);

    // 4. Only an intact OLED Guard of the announced version may replace this one.
    if (downloaded && written != size) error = L"The download is incomplete.";
    else if (downloaded && sha.Finish() != digest) error = L"The download does not match its checksum.";
    else if (downloaded) CheckExe(fresh, latest, error);
    if (!downloaded || !error.empty()) {
        DeleteFileW(fresh.c_str());
        Set(UpdateState::Failed, version, error);
        return;
    }

    // 5. Swap. A running exe can be renamed, just not overwritten.
    DeleteFileW(old.c_str());
    if (!MoveFileExW(exe.c_str(), old.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        DeleteFileW(fresh.c_str());
        Set(UpdateState::Failed, version, L"The running program could not be replaced.");
        return;
    }
    if (!MoveFileExW(fresh.c_str(), exe.c_str(), 0)) {
        MoveFileExW(old.c_str(), exe.c_str(), 0);  // put it back
        DeleteFileW(fresh.c_str());
        Set(UpdateState::Failed, version, L"The new version could not be put in place.");
        return;
    }
    Log(L"Update: %s installed", version.c_str());
    Set(UpdateState::Installed, version);
}

}  // namespace tg
