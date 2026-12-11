#pragma once

// The event log: everything the overlay observes and does, as JSON lines.
// This part is plain C++ (nothing of Windows or the game), so it can later be
// built and tested on the host; event_log_win.cpp has what needs Windows.

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace poe2 {

// One event: a JSON object on one line. Starts with the header
// EventSink::event writes ({"t":..,"ev":".."), then add() appends fields in
// order.
class Event {
   public:
    Event() = default;
    explicit Event(std::string head) : line_(std::move(head)) {}

    Event& add(std::string_view key, std::string_view v);
    Event& add(std::string_view key, const char* v) { return add(key, std::string_view(v)); }
    Event& add(std::string_view key, const std::string& v) { return add(key, std::string_view(v)); }
    Event& add(std::string_view key, std::int64_t v);
    Event& add(std::string_view key, std::int32_t v) { return add(key, std::int64_t{v}); }
    Event& add(std::string_view key, std::uint32_t v) { return add(key, std::int64_t{v}); }
    Event& add(std::string_view key, std::uint64_t v);
    // An address would be a bool: hex() it.
    Event& add(std::string_view key, const void* v) = delete;
    Event& add(std::string_view key, double v);
    Event& add(std::string_view key, float v) { return add(key, static_cast<double>(v)); }
    Event& add(std::string_view key, bool v);
    Event& add(std::string_view key, const std::vector<std::string>& v);
    // `v` as a string, "0x" and hex digits: an address, a status code.
    Event& hex(std::string_view key, std::uint64_t v);
    // `json` (an object, a list) is written as it is.
    Event& raw(std::string_view key, std::string_view json);
    // Fields already written out ("key":value,...), appended as they are.
    Event& splice(std::string_view fields);

    // The line, closed, without the newline. Empty for an event nobody takes.
    [[nodiscard]] std::string finish() &&;

   private:
    void key(std::string_view k);
    std::string line_;
};

// A JSON string literal of `s`, quotes included.
void json_string(std::string& out, std::string_view s);

// Where events go: the event log, or (before it runs) HeldEvents.
class EventSink {
   public:
    // Any thread. An event of kind `ev` with the header filled in.
    [[nodiscard]] virtual Event event(std::string_view ev) const = 0;
    virtual void write(Event&& e) = 0;

   protected:
    ~EventSink() = default;
};

// Where every event goes: the sink an EventScope set, else one that drops
// them. Any thread.
[[nodiscard]] EventSink& events();

// Sets the sink events() returns while it lives. One at a time: a second
// while one is set is a bug, and aborts.
class EventScope {
   public:
    explicit EventScope(EventSink& sink);
    ~EventScope();
    EventScope(const EventScope&) = delete;
    EventScope& operator=(const EventScope&) = delete;
};

// Events written before the event log runs (the overlay preparing, while an
// older overlay still writes), kept to be written to it later. At most kMax;
// those beyond are counted (a "dropped" event).
class HeldEvents final : public EventSink {
   public:
    static constexpr std::size_t kMax = 1000;

    [[nodiscard]] Event event(std::string_view ev) const override;
    void write(Event&& e) override;
    // Writes them to `to`, in order, and forgets them.
    void release(EventSink& to);

   private:
    std::mutex mu_;
    std::vector<std::string> lines_;
    std::uint64_t dropped_ = 0;
};

// The game process the log is written in.
struct LogProcess {
    std::uint32_t pid = 0;
    std::int64_t created_ms = 0;  // Unix time
    // This process (event_log_win.cpp).
    [[nodiscard]] static LogProcess current();
};

// JSON lines in <dir>/<yyyymmdd-hhmmss of the game's start>-<pid>-<nnn>.jsonl.
// `t` is seconds since the game process started, so the lines of every
// overlay loaded into one game process (a reload) are on one clock; each
// overlay begins a new file (the next <nnn>), and a file reaching
// kSegmentBytes too. Once the directory is over the cap, its oldest files are
// deleted.
//
// Lines are queued from any thread and written by the log's own thread,
// flushed about once a second.
class EventLog final : public EventSink {
   public:
    static constexpr std::uint64_t kSegmentBytes = 64ull << 20;
    static constexpr std::uint64_t kCapBytes = 1ull << 30;
    // Lines queued before the writer drops them (counted in a "dropped" event).
    static constexpr std::size_t kMaxQueued = 200000;
    // The format of the lines, in each "log" start line. Raised only for a
    // change old lines cannot be read through (fields and kinds are only ever
    // added).
    static constexpr int kFormat = 1;

    EventLog() = default;
    ~EventLog();
    EventLog(const EventLog&) = delete;
    EventLog& operator=(const EventLog&) = delete;

    // Starts the writer. False when it already runs or no file can be opened.
    bool start(std::filesystem::path dir, LogProcess process);
    // Writes a "log" stop line, flushes and stops the writer. Idempotent.
    void stop();

    [[nodiscard]] Event event(std::string_view ev) const override;
    void write(Event&& e) override;

    // The file being written, empty when none.
    [[nodiscard]] std::string path() const;

   private:
    void run();
    bool open_segment();
    void close_segment();
    void enforce_cap();
    void put_line(std::string&& line);

    std::filesystem::path dir_;
    std::string stem_;
    std::int64_t epoch_ms_ = 0;  // the game process's start, `t` = 0
    std::atomic<bool> on_{false};

    std::timed_mutex mu_;
    std::condition_variable_any cv_;
    std::vector<std::string> queue_;
    std::uint64_t dropped_ = 0;
    std::atomic<bool> stopping_{false};
    std::thread thread_;

    // Writer thread only (and start, before it runs).
    std::FILE* file_ = nullptr;
    std::uint64_t written_ = 0;
    int segment_ = 0;
    std::string path_;
    mutable std::mutex path_mu_;
};

// <directory of this DLL>/events, empty when it cannot be found
// (event_log_win.cpp).
[[nodiscard]] std::filesystem::path default_event_dir();

}  // namespace poe2
