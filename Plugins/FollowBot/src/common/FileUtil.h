// FileUtil.h - file helpers that report failure in their result. Every path is a
// std::filesystem::path, so a Unicode user folder works.
#pragma once

#include <Windows.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <system_error>

namespace fb::io {

enum class ReadStatus { Ok, Missing, Unreadable };   // Unreadable: it exists, but cannot be read (or is over 16 MB)

inline ReadStatus ReadTextFileChecked(const std::filesystem::path& path, std::string& out) {
    out.clear();
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"rb") != 0 || !f) {
        const DWORD attrs = ::GetFileAttributesW(path.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES) {
            const DWORD err = ::GetLastError();
            if (err == ERROR_FILE_NOT_FOUND || err == ERROR_PATH_NOT_FOUND) return ReadStatus::Missing;
        }
        return ReadStatus::Unreadable;
    }
    char buf[16384];
    size_t n = 0;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) {
        out.append(buf, n);
        if (out.size() > (16u << 20)) {  // a config is never this large: refuse garbage
            std::fclose(f);
            out.clear();
            return ReadStatus::Unreadable;
        }
    }
    const bool failed = std::ferror(f) != 0;
    std::fclose(f);
    if (failed) {
        out.clear();
        return ReadStatus::Unreadable;
    }
    return ReadStatus::Ok;
}

// Copies a file that could not be parsed to "<name>.corrupt" (an older copy is
// replaced) so the user can recover it by hand.
inline bool KeepCorruptCopy(const std::filesystem::path& path) {
    std::filesystem::path copy = path;
    copy += L".corrupt";
    return ::CopyFileW(path.c_str(), copy.c_str(), FALSE) != FALSE;
}

// Renames a file that cannot be read to "<name>.unreadable" (an older one is replaced),
// so its place is free for a new one. False while another program holds it.
inline bool MoveAside(const std::filesystem::path& path) {
    std::filesystem::path aside = path;
    aside += L".unreadable";
    return ::MoveFileExW(path.c_str(), aside.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

enum class LoadStatus {
    Missing,     // no file yet: the defaults are used and may be written
    Loaded,      // read and parsed (a single bad field falls back on its own)
    Unreadable,  // the file exists but could not be read: kept untouched
    Corrupt,     // read but not valid JSON: copied to .corrupt, kept untouched
};

// Write gate for a settings file: after an Unreadable or Corrupt load the plugin
// runs on the defaults and must not write them over the user's file, though the host
// saves every plugin every minute, on disable and on exit.
//  - Corrupt (a copy was kept): until the user changes a setting in this session.
//  - Unreadable (the file may be fine and only held by another program): it is read
//    again until that works; a change does not release it. Only when there is one to save
//    and several tries failed is the file moved aside (MoveAside) and a new one written.
// Also when to try again after a read or a write that failed, so nobody does it every frame.
class SaveGuard {
public:
    static constexpr uint64_t kReadAgainMs = 1000;
    static constexpr uint64_t kWriteAgainMs = 2000;
    static constexpr int      kReadsBeforeAside = 5;

    void OnLoad(LoadStatus s, uint64_t now) {
        m_reason = s;
        m_hold = s == LoadStatus::Unreadable || s == LoadStatus::Corrupt;
        m_failedReads = s == LoadStatus::Unreadable ? m_failedReads + 1 : 0;
        m_nextTryMs = s == LoadStatus::Unreadable ? now + kReadAgainMs : 0;
    }
    void OnUserChange() {
        if (m_reason == LoadStatus::Corrupt) m_hold = false;
        if (!m_hold) m_nextTryMs = 0;   // a new change is saved at once
    }
    // The unreadable file was moved aside: its place is free.
    void OnMovedAside() { OnLoad(LoadStatus::Missing, 0); }
    // The result of a write; true when it differs from the last one (worth a log line).
    bool OnWrite(bool ok, uint64_t now) {
        const bool news = m_writeFailed == ok;
        m_writeFailed = !ok;
        m_nextTryMs = ok ? 0 : now + kWriteAgainMs;
        return news;
    }

    bool MayWrite() const { return !m_hold; }
    bool Holding() const { return m_hold; }
    LoadStatus Reason() const { return m_reason; }
    bool ShouldRetryLoad() const { return m_hold && m_reason == LoadStatus::Unreadable; }
    // It could not be read for a while: a change to save may take its place (MoveAside).
    bool MayMoveAside() const { return ShouldRetryLoad() && m_failedReads >= kReadsBeforeAside; }
    bool WriteFailed() const { return m_writeFailed; }
    // The next read or write of the file is due (a caller that runs every frame asks first).
    bool TryDue(uint64_t now) const { return now >= m_nextTryMs; }

private:
    LoadStatus m_reason = LoadStatus::Missing;
    bool       m_hold = false;
    int        m_failedReads = 0;       // in a row
    bool       m_writeFailed = false;   // the last write failed
    uint64_t   m_nextTryMs = 0;
};

// Writes "<name>.tmp" and swaps it in: a crash in the middle keeps the previous file.
inline bool WriteTextFileAtomic(const std::filesystem::path& path, const std::string& text) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    std::filesystem::path tmp = path;
    tmp += L".tmp";
    FILE* f = nullptr;
    if (_wfopen_s(&f, tmp.c_str(), L"wb") != 0 || !f) return false;
    const bool written = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    const bool flushed = std::fflush(f) == 0;
    std::fclose(f);
    if (!written || !flushed) {
        ::DeleteFileW(tmp.c_str());
        return false;
    }
    if (!::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        ::DeleteFileW(tmp.c_str());
        return false;
    }
    return true;
}

// Appends text to a file (decision-log sink). Creates the folder.
inline bool AppendTextFile(const std::filesystem::path& path, const std::string& text) {
    std::error_code ec;
    if (path.has_parent_path()) std::filesystem::create_directories(path.parent_path(), ec);
    FILE* f = nullptr;
    if (_wfopen_s(&f, path.c_str(), L"ab") != 0 || !f) return false;
    const bool ok = std::fwrite(text.data(), 1, text.size(), f) == text.size();
    std::fclose(f);
    return ok;
}

}  // namespace fb::io
