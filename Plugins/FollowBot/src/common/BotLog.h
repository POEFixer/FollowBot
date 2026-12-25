// BotLog.h - the decision log: a thread-safe ring buffer (400 lines) of
// timestamped, categorised lines the Debug tab shows with a filter, plus an
// optional daily file under <plugin>/logs/. The host log (ctx->Log) gets only
// enable / disable, start / stop with the reason, the areas entered while the bot
// runs and settings-file problems; the decisions themselves are only here.
//
// A line is a LocText (a key and its arguments): the Debug tab translates it when
// it draws, the file gets it in English (SetEnglish; without it the key and its
// arguments). Category names are keys too (LogCatName).
#pragma once

#include "../core/LocText.h"

#include <cstdint>
#include <filesystem>
#include <mutex>
#include <string>
#include <vector>

namespace fb {

enum class LogCat : uint8_t {
    General = 0,
    Gate,
    Move,
    Stuck,
    Leader,
    Task,
    Travel,
    Loot,
    Combat,
    Stash,
    Death,
    Input,
    Error,
    Count
};

// The category's key (lang/en.json), e.g. "log_cat_general".
const char* LogCatName(LogCat c);

struct LogLine {
    uint64_t    timeMs = 0;   // steady clock (fb::NowMs)
    uint64_t    seq = 0;      // increasing, never reused
    LogCat      cat = LogCat::General;
    LocText     text;
};

class BotLog {
public:
    static constexpr size_t kCapacity = 400;

    BotLog();

    void Add(LogCat cat, LocText text);

    // Copy of the buffer, oldest first.
    std::vector<LogLine> Snapshot() const;
    // Changes with every line and with Clear: a view that keeps what it drew compares it.
    uint64_t LastSeq() const;
    void Clear();

    // File sink: `dir` = <plugin>/logs; empty dir disables it.
    void SetFileSink(const std::filesystem::path& dir, bool enabled);
    // How the file sink turns a line into English (the embedded English texts).
    void SetEnglish(LocLookup english);

    // Repeated identical text in the same category within `windowMs` is dropped
    // (a per-tick decision must not flood the log). 0 disables the filter.
    void SetRepeatWindow(uint64_t windowMs);

private:
    bool Append(LogCat cat, LocText text);
    std::string FileLine(const LogLine& line) const;   // under m_mu
    void WritePending();

    mutable std::mutex     m_mu;         // never held while a file is written: the Debug tab takes it every frame
    std::vector<LogLine>   m_ring;
    size_t                 m_head = 0;   // next write position once full
    uint64_t               m_seq = 0;
    uint64_t               m_repeatWindowMs = 1500;
    std::filesystem::path  m_fileDir;
    bool                   m_fileEnabled = false;
    LocLookup              m_english = nullptr;
    std::string            m_pending;    // lines for the file, in order
    std::mutex             m_fileMu;     // one writer at a time; taken before m_mu, never while holding it
};

}  // namespace fb
