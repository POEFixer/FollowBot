// LogView.h - the lines of the decision log the Debug tab shows, kept between frames:
// translating 400 lines and filtering them costs too much for every frame. Pure: no
// ImGui (tests/test_ui.cpp). Render thread only; the log itself is shared.
#pragma once

#include "../common/BotLog.h"
#include "../common/Strings.h"
#include "../core/LocText.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace fb::ui {

struct LogRow {
    uint64_t    timeMs = 0;
    LogCat      cat = LogCat::General;
    std::string text;   // in the program language, on one line
};

class LogView {
public:
    // `category`: a LogCat, -1 = all. `revision` changes with the program language.
    // Makes the rows again only when the log or one of these changed; true when it did.
    bool Refresh(const BotLog& log, int category, const std::string& filter, uint64_t revision, LocLookup shown,
                 LocLookup english) {
        // Taken before the lines: one added in between only means another pass.
        const uint64_t seq = log.LastSeq();
        if (m_made && seq == m_seq && category == m_category && revision == m_revision && filter == m_filter) return false;
        m_made = true;
        m_seq = seq;
        m_category = category;
        m_revision = revision;
        m_filter = filter;
        m_rows.clear();
        const std::vector<LogLine> lines = log.Snapshot();
        for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
            std::string text;
            if (!Passes(*it, category, filter, shown, english, text)) continue;
            std::replace(text.begin(), text.end(), '\n', ' ');   // the list counts on rows of one height
            m_rows.push_back({it->timeMs, it->cat, std::move(text)});
        }
        return true;
    }

    const std::vector<LogRow>& Rows() const { return m_rows; }   // newest first

    // The same lines in English, for a bug report (like the log file).
    static std::string EnglishLines(const BotLog& log, int category, const std::string& filter, LocLookup shown,
                                    LocLookup english, uint64_t now) {
        std::string out;
        const std::vector<LogLine> lines = log.Snapshot();
        for (auto it = lines.rbegin(); it != lines.rend(); ++it) {
            std::string text;
            if (!Passes(*it, category, filter, shown, english, text)) continue;
            const char* key = LogCatName(it->cat);
            const char* cat = english ? english(key) : nullptr;
            out += Num("%7.1fs  %-7s ", AgeSeconds(now, it->timeMs), cat ? cat : key);
            out += Render(it->text, english);
            out += '\n';
        }
        return out;
    }

    static double AgeSeconds(uint64_t now, uint64_t at) { return static_cast<double>(now >= at ? now - at : 0) / 1000.0; }

private:
    // `text`: the line in the program language. English is rendered only for a filter.
    static bool Passes(const LogLine& l, int category, const std::string& filter, LocLookup shown, LocLookup english,
                       std::string& text) {
        if (category >= 0 && static_cast<int>(l.cat) != category) return false;
        text = Render(l.text, shown);
        return filter.empty() || MatchesLogFilter(text, Render(l.text, english), filter);
    }

    std::vector<LogRow> m_rows;
    bool                m_made = false;
    uint64_t            m_seq = 0;
    uint64_t            m_revision = 0;
    int                 m_category = -1;
    std::string         m_filter;
};

}  // namespace fb::ui
