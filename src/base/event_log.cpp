#include "base/event_log.hpp"

#include "build_id.hpp"

#ifdef _WIN32
#include <share.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <utility>

namespace poe2 {
namespace {

// How often the writer wakes to write what is queued, and flushes.
constexpr auto kWriteEvery = std::chrono::milliseconds(250);
constexpr auto kFlushEvery = std::chrono::seconds(1);
// stop() gives up on its last line rather than wait longer for the queue
// (a thread killed at process exit may hold it).
constexpr auto kStopWait = std::chrono::milliseconds(200);

// Drops every event: events() while no EventScope sets a sink.
class NoSink final : public EventSink {
   public:
    [[nodiscard]] Event event(std::string_view) const override { return Event(); }
    void write(Event&&) override {}
};

NoSink g_no_sink;
std::atomic<EventSink*> g_sink{nullptr};

void put_number(std::string& out, double v) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.3f", std::isfinite(v) ? v : 0.0);
    std::string_view s(buf);
    // Trailing zeros say nothing.
    while (s.back() == '0') {
        s.remove_suffix(1);
    }
    if (s.back() == '.') {
        s.remove_suffix(1);
    }
    out += s;
}

std::tm local_tm(std::time_t when) {
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &when);
#else
    localtime_r(&when, &tm);
#endif
    return tm;
}

std::string format_time(std::time_t when, const char* fmt) {
    const std::tm tm = local_tm(when);
    char buf[32];
    std::strftime(buf, sizeof(buf), fmt, &tm);
    return buf;
}

// Others may read it meanwhile (tail, a copy back to the host).
std::FILE* open_for_write(const std::filesystem::path& path) {
#ifdef _WIN32
    return _wfsopen(path.c_str(), L"wb", _SH_DENYWR);
#else
    return std::fopen(path.c_str(), "wb");
#endif
}

std::int64_t unix_ms_now() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string segment_name(const std::string& stem, int segment) {
    char name[96];
    std::snprintf(name, sizeof(name), "%s-%03d.jsonl", stem.c_str(), segment);
    return name;
}

// The first segment number not on disk for `stem` (a reload into the same
// game process goes on after the last overlay's files).
int next_segment(const std::filesystem::path& dir, const std::string& stem) {
    int next = 0;
    std::error_code ec;
    while (std::filesystem::exists(dir / segment_name(stem, next), ec)) {
        ++next;
    }
    return next;
}

}  // namespace

void json_string(std::string& out, std::string_view s) {
    out += '"';
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '"' || c == '\\') {
            out += '\\';
            out += c;
        } else if (u < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof(buf), "\\u%04x", u);
            out += buf;
        } else {
            out += c;
        }
    }
    out += '"';
}

void Event::key(std::string_view k) {
    line_ += line_.empty() ? "{" : ",";
    json_string(line_, k);
    line_ += ':';
}

Event& Event::add(std::string_view k, std::string_view v) {
    key(k);
    json_string(line_, v);
    return *this;
}

Event& Event::add(std::string_view k, std::int64_t v) {
    key(k);
    line_ += std::to_string(v);
    return *this;
}

Event& Event::add(std::string_view k, std::uint64_t v) {
    key(k);
    line_ += std::to_string(v);
    return *this;
}

Event& Event::hex(std::string_view k, std::uint64_t v) {
    char buf[24];
    std::snprintf(buf, sizeof(buf), "0x%llx", static_cast<unsigned long long>(v));
    return add(k, std::string_view(buf));
}

Event& Event::add(std::string_view k, double v) {
    key(k);
    put_number(line_, v);
    return *this;
}

Event& Event::add(std::string_view k, bool v) {
    key(k);
    line_ += v ? "true" : "false";
    return *this;
}

Event& Event::add(std::string_view k, const std::vector<std::string>& v) {
    key(k);
    line_ += '[';
    for (std::size_t i = 0; i < v.size(); ++i) {
        if (i > 0) {
            line_ += ',';
        }
        json_string(line_, v[i]);
    }
    line_ += ']';
    return *this;
}

Event& Event::raw(std::string_view k, std::string_view json) {
    key(k);
    line_ += json;
    return *this;
}

Event& Event::splice(std::string_view fields) {
    if (!fields.empty()) {
        line_ += line_.empty() ? "{" : ",";
        line_ += fields;
    }
    return *this;
}

std::string Event::finish() && {
    if (line_.empty()) {
        return {};
    }
    line_ += '}';
    return std::move(line_);
}

EventSink& events() {
    EventSink* sink = g_sink.load(std::memory_order_acquire);
    return sink != nullptr ? *sink : g_no_sink;
}

EventScope::EventScope(EventSink& sink) {
    EventSink* none = nullptr;
    if (!g_sink.compare_exchange_strong(none, &sink, std::memory_order_acq_rel)) {
        std::fputs("EventScope: another sink is set already\n", stderr);
        std::abort();
    }
}

EventScope::~EventScope() {
    g_sink.store(nullptr, std::memory_order_release);
}

Event HeldEvents::event(std::string_view ev) const {
    std::string head = "{\"ev\":";
    json_string(head, ev);
    return Event(std::move(head));
}

void HeldEvents::write(Event&& e) {
    std::lock_guard<std::mutex> lock(mu_);
    if (lines_.size() >= kMax) {
        ++dropped_;
        return;
    }
    lines_.push_back(std::move(e).finish());
}

void HeldEvents::release(EventSink& to) {
    std::vector<std::string> lines;
    std::uint64_t dropped = 0;
    {
        std::lock_guard<std::mutex> lock(mu_);
        lines.swap(lines_);
        dropped = std::exchange(dropped_, 0);
    }
    // Each line is {"ev":"<kind>"[,<fields>]}, kinds plain names. They are
    // written with the time of now: what was held is from before the start.
    constexpr std::string_view kHead = "{\"ev\":\"";
    for (const auto& line : lines) {
        const auto kind_end = line.find('"', kHead.size());
        const std::string_view kind(line.data() + kHead.size(), kind_end - kHead.size());
        auto e = to.event(kind);
        e.add("held", true);
        // Past the kind's closing quote and the comma, without the closing brace.
        const auto from = kind_end + 2;
        if (from < line.size()) {
            e.splice(std::string_view(line).substr(from, line.size() - 1 - from));
        }
        to.write(std::move(e));
    }
    if (dropped > 0) {
        auto e = to.event("dropped");
        e.add("held", dropped);
        to.write(std::move(e));
    }
}

EventLog::~EventLog() {
    stop();
}

bool EventLog::start(std::filesystem::path dir, LogProcess process) {
    if (thread_.joinable() || dir.empty()) {
        return false;
    }
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    dir_ = std::move(dir);
    const auto now_ms = unix_ms_now();
    epoch_ms_ = process.created_ms > 0 ? process.created_ms : now_ms;
    stem_ = format_time(static_cast<std::time_t>(epoch_ms_ / 1000), "%Y%m%d-%H%M%S") + "-" +
            std::to_string(process.pid);
    segment_ = next_segment(dir_, stem_);
    if (!open_segment()) {
        return false;
    }
    stopping_.store(false);
    on_.store(true);
    auto e = event("log");
    e.add("what", "start");
    e.add("when", format_time(static_cast<std::time_t>(now_ms / 1000), "%Y-%m-%d %H:%M:%S"));
    e.add("build", kBuildId).add("format", kFormat);
    e.add("pid", process.pid).add("process_ms", process.created_ms).add("epoch_ms", now_ms);
    write(std::move(e));
    thread_ = std::thread([this] { run(); });
    return true;
}

void EventLog::stop() {
    if (!thread_.joinable()) {
        return;
    }
    auto e = event("log");
    e.add("what", "stop");
    std::string line = std::move(e).finish();
    if (mu_.try_lock_for(kStopWait)) {
        queue_.push_back(std::move(line));
        mu_.unlock();
    }
    on_.store(false);
    stopping_.store(true);
    cv_.notify_all();
    thread_.join();
}

Event EventLog::event(std::string_view ev) const {
    std::string head = "{\"t\":";
    put_number(head, static_cast<double>(unix_ms_now() - epoch_ms_) / 1000.0);
    head += ",\"ev\":";
    json_string(head, ev);
    return Event(std::move(head));
}

void EventLog::write(Event&& e) {
    if (!on_.load(std::memory_order_relaxed)) {
        return;
    }
    std::string line = std::move(e).finish();
    if (line.empty()) {
        return;
    }
    std::lock_guard<std::timed_mutex> lock(mu_);
    if (stopping_.load() || queue_.size() >= kMaxQueued) {
        ++dropped_;
        return;
    }
    queue_.push_back(std::move(line));
}

std::string EventLog::path() const {
    std::lock_guard<std::mutex> lock(path_mu_);
    return path_;
}

bool EventLog::open_segment() {
    const auto path = dir_ / segment_name(stem_, segment_++);
    file_ = open_for_write(path);
    written_ = 0;
    if (file_ == nullptr) {
        return false;
    }
    std::setvbuf(file_, nullptr, _IOFBF, 1 << 16);
    {
        std::lock_guard<std::mutex> lock(path_mu_);
        path_ = path.string();
    }
    enforce_cap();
    return true;
}

void EventLog::close_segment() {
    if (file_ == nullptr) {
        return;
    }
    std::fclose(file_);
    file_ = nullptr;
    {
        std::lock_guard<std::mutex> lock(path_mu_);
        path_.clear();
    }
    enforce_cap();
}

void EventLog::enforce_cap() {
    struct File {
        std::filesystem::path path;
        std::uint64_t size = 0;
        std::filesystem::file_time_type written;
    };
    std::vector<File> files;
    std::uint64_t total = 0;
    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir_, ec)) {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".jsonl") {
            continue;
        }
        files.push_back({entry.path(), entry.file_size(ec), entry.last_write_time(ec)});
        total += files.back().size;
    }
    std::sort(files.begin(), files.end(),
              [](const File& a, const File& b) { return a.written < b.written; });
    const std::filesystem::path current = path();
    for (const auto& f : files) {
        if (total <= kCapBytes) {
            break;
        }
        if (f.path == current) {
            continue;
        }
        total -= f.size;
        std::filesystem::remove(f.path, ec);
    }
}

void EventLog::put_line(std::string&& line) {
    if (file_ == nullptr && !open_segment()) {
        return;
    }
    std::fwrite(line.data(), 1, line.size(), file_);
    std::fputc('\n', file_);
    written_ += line.size() + 1;
    if (written_ >= kSegmentBytes) {
        close_segment();
    }
}

void EventLog::run() {
    using Clock = std::chrono::steady_clock;
    std::vector<std::string> batch;
    auto flushed = Clock::now();
    for (;;) {
        std::uint64_t dropped = 0;
        {
            std::unique_lock<std::timed_mutex> lock(mu_);
            cv_.wait_for(lock, kWriteEvery, [this] { return stopping_.load(); });
            batch.swap(queue_);
            dropped = std::exchange(dropped_, 0);
        }
        for (auto& line : batch) {
            put_line(std::move(line));
        }
        batch.clear();
        if (dropped > 0) {
            auto e = event("dropped");
            e.add("lines", dropped);
            put_line(std::move(e).finish());
        }
        if (file_ != nullptr && Clock::now() - flushed >= kFlushEvery) {
            std::fflush(file_);
            flushed = Clock::now();
        }
        if (stopping_.load()) {
            std::lock_guard<std::timed_mutex> lock(mu_);
            if (queue_.empty()) {
                break;
            }
        }
    }
    close_segment();
}

}  // namespace poe2
