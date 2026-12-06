#include "blitter/git/GitRepository.hpp"
#include "blitter/core/Paths.hpp"

#include <Windows.h>

#include <algorithm>
#include <ctime>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace blitter::git {

namespace {

std::wstring utf8ToWide(std::string_view utf8) {
    if (utf8.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (n <= 0) return {};
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), out.data(), n);
    return out;
}

std::wstring lowerCopy(std::wstring_view s) {
    std::wstring out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](wchar_t c) { return static_cast<wchar_t>(std::towlower(c)); });
    return out;
}

std::wstring trimEnd(std::wstring s) {
    while (!s.empty() && (s.back() == L'\r' || s.back() == L'\n' || s.back() == L' ')) {
        s.pop_back();
    }
    return s;
}

std::vector<std::string> splitLines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream ss(text);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        lines.push_back(std::move(line));
    }
    return lines;
}

GitSummary summarizeChildRepo(const std::wstring& childRepoPath, const core::CancellationFlag* cancel) {
    GitSummary summary;
    const auto res = core::GitProcess::run(childRepoPath, {L"status", L"--porcelain=v2", L"--branch", L"-uno"}, cancel);
    if (!res.ok()) {
        return summary;
    }
    bool hasTrackedChanges = false;
    int ahead = 0;
    int behind = 0;
    for (const auto& line : splitLines(res.stdoutUtf8)) {
        if (line.empty()) continue;
        if (line.starts_with("# branch.ab ")) {
            std::istringstream ab(line.substr(12));
            std::string aStr, bStr;
            if (ab >> aStr >> bStr) {
                if (aStr.size() > 1) ahead = std::abs(std::stoi(aStr));
                if (bStr.size() > 1) behind = std::abs(std::stoi(bStr));
            }
        } else if (line[0] == '1' || line[0] == '2' || line[0] == 'u') {
            hasTrackedChanges = true;
        }
    }
    summary.ahead = ahead;
    summary.behind = behind;
    if (hasTrackedChanges) {
        summary.state = WorkingCopyState::Modified;
    } else if (ahead > 0 || behind > 0) {
        summary.state = WorkingCopyState::AheadBehind;
    } else {
        summary.state = WorkingCopyState::Clean;
    }
    return summary;
}

} // namespace

std::optional<std::wstring> GitRepository::findRepoRoot(const std::wstring& path) {
    const auto res = core::GitProcess::run(path, {L"rev-parse", L"--show-toplevel"});
    if (!res.ok()) {
        return std::nullopt;
    }
    const auto root = trimEnd(utf8ToWide(res.stdoutUtf8));
    if (root.empty()) {
        return std::nullopt;
    }
    return core::Paths::normalize(root);
}

FolderGitStatus GitRepository::queryFolderStatus(
    const std::wstring& folderPath,
    const std::vector<core::DirectoryEntry>& childEntries,
    const core::CancellationFlag* cancel) {
    FolderGitStatus status;
    const auto rootOpt = findRepoRoot(folderPath);
    if (!rootOpt.has_value()) {
        // Not inside a repo: check if any immediate child directory is itself a Git working copy (e.g. C:\NGBT\NG1)!
        int checkedRepos = 0;
        for (const auto& entry : childEntries) {
            if (cancel && cancel->isCancelled()) break;
            if (entry.kind != core::EntryKind::Directory) continue;
            const auto childPath = core::Paths::join(folderPath, entry.name);
            const auto dotGit = core::Paths::join(childPath, L".git");
            if (GetFileAttributesW(dotGit.c_str()) != INVALID_FILE_ATTRIBUTES) {
                auto summary = summarizeChildRepo(childPath, cancel);
                if (summary.state != WorkingCopyState::None) {
                    status.entryStates[lowerCopy(entry.name)] = summary;
                }
                if (++checkedRepos >= 64) break;
            }
        }
        return status;
    }

    status.isWorkingCopy = true;
    status.repoRoot = *rootOpt;

    const auto gitDir = core::Paths::join(status.repoRoot, L".git");
    status.rebaseInProgress =
        (GetFileAttributesW(core::Paths::join(gitDir, L"rebase-merge").c_str()) != INVALID_FILE_ATTRIBUTES) ||
        (GetFileAttributesW(core::Paths::join(gitDir, L"rebase-apply").c_str()) != INVALID_FILE_ATTRIBUTES);

    const auto res = core::GitProcess::run(
        status.repoRoot,
        {L"status", L"--porcelain=v2", L"--branch", L"-uall"},
        cancel);
    if (!res.ok()) {
        return status;
    }

    const auto normFolder = core::Paths::normalize(folderPath);
    const auto lowerFolder = lowerCopy(normFolder);
    const auto lowerRoot = lowerCopy(status.repoRoot);

    std::wstring relPrefix;
    if (lowerFolder.size() > lowerRoot.size() && lowerFolder.starts_with(lowerRoot)) {
        relPrefix = normFolder.substr(status.repoRoot.size());
        if (!relPrefix.empty() && relPrefix.front() == L'\\') relPrefix.erase(relPrefix.begin());
        std::replace(relPrefix.begin(), relPrefix.end(), L'\\', L'/');
        if (!relPrefix.empty() && relPrefix.back() != L'/') relPrefix.push_back(L'/');
    }
    const auto lowerRelPrefix = lowerCopy(relPrefix);

    for (const auto& line : splitLines(res.stdoutUtf8)) {
        if (line.empty()) continue;
        if (line.starts_with("# branch.head ")) {
            status.branch = utf8ToWide(line.substr(14));
        } else if (line.starts_with("# branch.upstream ")) {
            status.upstream = utf8ToWide(line.substr(18));
        } else if (line.starts_with("# branch.ab ")) {
            std::istringstream ab(line.substr(12));
            std::string aStr, bStr;
            if (ab >> aStr >> bStr) {
                if (aStr.size() > 1) status.ahead = std::abs(std::stoi(aStr));
                if (bStr.size() > 1) status.behind = std::abs(std::stoi(bStr));
            }
        } else if (line[0] == '1' || line[0] == '2' || line[0] == 'u' || line[0] == '?') {
            std::string relUtf8;
            WorkingCopyState itemState = WorkingCopyState::Modified;
            if (line[0] == '?') {
                itemState = WorkingCopyState::Untracked;
                if (line.size() > 2) relUtf8 = line.substr(2);
            } else {
                const int spacesNeeded = (line[0] == '2') ? 9 : 8;
                std::size_t pos = 0;
                int seen = 0;
                while (pos < line.size() && seen < spacesNeeded) {
                    if (line[pos] == ' ') ++seen;
                    ++pos;
                }
                if (pos < line.size()) {
                    relUtf8 = line.substr(pos);
                    const auto tab = relUtf8.find('\t');
                    if (tab != std::string::npos) relUtf8 = relUtf8.substr(0, tab);
                }
            }
            if (relUtf8.empty()) continue;

            const auto relWide = utf8ToWide(relUtf8);
            const auto lowerRel = lowerCopy(relWide);
            if (!lowerRelPrefix.empty() && !lowerRel.starts_with(lowerRelPrefix)) continue;

            const auto sub = relWide.substr(relPrefix.size());
            const auto slash = sub.find(L'/');
            const auto childName = (slash == std::wstring::npos) ? sub : sub.substr(0, slash);
            const auto key = lowerCopy(childName);

            auto& slot = status.entryStates[key];
            if (itemState == WorkingCopyState::Modified || slot.state == WorkingCopyState::None) {
                slot.state = itemState;
            }
        }
    }

    return status;
}

std::vector<GitCommitEntry> GitRepository::loadLog(const std::wstring& repoRoot, const std::wstring& targetPath, int limit) {
    std::vector<std::wstring> args = {
        L"log", L"-n", std::to_wstring(limit), L"--date=format:%d.%m.%Y %H:%M",
        L"--format=%H%x1f%h%x1f%an%x1f%ad%x1f%ct%x1f%s%x1f%b%x1e",
    };
    if (!targetPath.empty()) {
        args.push_back(L"--");
        args.push_back(targetPath);
    }

    const auto res = core::GitProcess::run(repoRoot, args);
    std::vector<GitCommitEntry> commits;
    if (!res.ok()) return commits;

    std::size_t start = 0;
    while (start < res.stdoutUtf8.size()) {
        auto end = res.stdoutUtf8.find('\x1e', start);
        if (end == std::string::npos) end = res.stdoutUtf8.size();
        const auto record = res.stdoutUtf8.substr(start, end - start);
        start = end + 1;

        std::vector<std::string> fields;
        std::size_t fStart = 0;
        while (fStart <= record.size()) {
            auto fEnd = record.find('\x1f', fStart);
            if (fEnd == std::string::npos) fEnd = record.size();
            fields.push_back(record.substr(fStart, fEnd - fStart));
            if (fEnd == record.size()) break;
            fStart = fEnd + 1;
        }

        if (fields.size() >= 6) {
            GitCommitEntry c;
            c.hash = trimEnd(utf8ToWide(fields[0]));
            if (!c.hash.empty() && c.hash.front() == L'\n') c.hash.erase(c.hash.begin());
            c.shortHash = utf8ToWide(fields[1]);
            c.author = utf8ToWide(fields[2]);
            c.date = utf8ToWide(fields[3]);
            try { c.timestamp = std::stoll(fields[4]); } catch (...) { c.timestamp = 0; }
            c.subject = utf8ToWide(fields[5]);
            if (fields.size() >= 7) c.body = trimEnd(utf8ToWide(fields[6]));
            if (!c.hash.empty()) commits.push_back(std::move(c));
        }
    }
    return commits;
}

std::vector<GitChangedFile> GitRepository::loadCommitFiles(const std::wstring& repoRoot, const std::wstring& commitHash) {
    const auto res = core::GitProcess::run(repoRoot, {L"diff-tree", L"--no-commit-id", L"--name-status", L"-r", L"--root", commitHash});
    std::vector<GitChangedFile> files;
    if (!res.ok()) return files;

    for (const auto& line : splitLines(res.stdoutUtf8)) {
        const auto tab = line.find('\t');
        if (tab == std::string::npos) continue;
        GitChangedFile f;
        f.statusCode = utf8ToWide(line.substr(0, tab));
        std::string pathPart = line.substr(tab + 1);
        const auto tab2 = pathPart.find('\t');
        if (tab2 != std::string::npos) pathPart = pathPart.substr(tab2 + 1); // rename target
        f.relativePath = utf8ToWide(pathPart);
        files.push_back(std::move(f));
    }
    return files;
}

std::optional<std::wstring> GitRepository::exportRevisionToTemp(
    const std::wstring& repoRoot, const std::wstring& rev, const std::wstring& relativePath, bool allowEmptyIfMissing) {
    std::wstring gitPath = relativePath;
    std::replace(gitPath.begin(), gitPath.end(), L'\\', L'/');
    const auto res = core::GitProcess::run(repoRoot, {L"show", rev + L":" + gitPath});
    if (!res.ok() && !allowEmptyIfMissing) return std::nullopt;
    wchar_t tempDir[MAX_PATH]{};
    GetTempPathW(MAX_PATH, tempDir);

    // Split base revision and suffix (e.g. "<40-char-hash>~1") so truncating a long hash
    // never drops "~1" and causes parent and child exports to collide on the same temp file!
    std::wstring baseRev = rev;
    std::wstring suffix;
    if (const auto tilde = rev.find_first_of(L"~^"); tilde != std::wstring::npos) {
        baseRev = rev.substr(0, tilde);
        suffix = L"_" + rev.substr(tilde);
    }
    if (baseRev.size() > 10) baseRev.resize(10);
    std::wstring safeRev = baseRev + suffix;
    for (auto& ch : safeRev) {
        if (!std::iswalnum(ch) && ch != L'_' && ch != L'-') ch = L'_';
    }

    const auto fileName = core::Paths::fileName(relativePath);
    const auto outPath = core::Paths::join(tempDir, L"blitter_" + safeRev + L"_" + fileName);
    std::ofstream out(outPath, std::ios::binary);
    if (!out.is_open()) return std::nullopt;
    if (res.ok()) {
        out.write(res.stdoutUtf8.data(), static_cast<std::streamsize>(res.stdoutUtf8.size()));
    }
    return outPath;
}

core::GitCommandResult GitRepository::cherryPick(const std::wstring& repoRoot, const std::vector<std::wstring>& commitHashes) {
    if (commitHashes.empty()) {
        core::GitCommandResult err;
        err.stderrUtf8 = "No commits selected for cherry-pick.";
        return err;
    }
    std::vector<std::wstring> args = {L"cherry-pick"};
    for (const auto& h : commitHashes) args.push_back(h);
    return core::GitProcess::run(repoRoot, args);
}

namespace {

// Parses "dd.mm.yyyy" or "yyyy-mm-dd" into YYYYMMDD integer for reliable calendar-day comparison.
std::optional<int> parseCalendarDate(std::wstring_view s) {
    int a = 0, b = 0, c = 0;
    wchar_t sep1 = 0, sep2 = 0;
    std::wistringstream ss{std::wstring(s)};
    if (!(ss >> a >> sep1 >> b >> sep2 >> c)) return std::nullopt;
    if (sep1 != sep2) return std::nullopt;
    int year = 0, month = 0, day = 0;
    if (sep1 == L'.') {
        day = a; month = b; year = c;
    } else if (sep1 == L'-') {
        year = a; month = b; day = c;
    } else {
        return std::nullopt;
    }
    if (year < 1970 || year > 2999 || month < 1 || month > 12 || day < 1 || day > 31) return std::nullopt;
    return year * 10000 + month * 100 + day;
}

int commitCalendarDate(const GitCommitEntry& c) {
    if (c.timestamp > 0) {
        const std::time_t tt = static_cast<std::time_t>(c.timestamp);
        std::tm localTm{};
        if (localtime_s(&localTm, &tt) == 0) {
            return (localTm.tm_year + 1900) * 10000 + (localTm.tm_mon + 1) * 100 + localTm.tm_mday;
        }
    }
    // Fallback: parse date string prefix
    const auto sp = c.date.find(L' ');
    const auto d = parseCalendarDate(sp == std::wstring::npos ? std::wstring_view(c.date) : std::wstring_view(c.date).substr(0, sp));
    return d.value_or(0);
}

std::vector<std::wstring> tokenizeQuery(const std::wstring& query) {
    std::vector<std::wstring> tokens;
    std::wstring cur;
    bool inQuotes = false;
    for (std::size_t i = 0; i < query.size(); ++i) {
        const wchar_t ch = query[i];
        if (ch == L'"') {
            inQuotes = !inQuotes;
        } else if (!inQuotes && std::iswspace(ch)) {
            if (!cur.empty()) { tokens.push_back(std::move(cur)); cur.clear(); }
        } else {
            cur.push_back(ch);
        }
    }
    if (!cur.empty()) tokens.push_back(std::move(cur));
    return tokens;
}

} // namespace

bool GitRepository::matchesLogFilter(const GitCommitEntry& commit, const std::wstring& query) {
    const auto tokens = tokenizeQuery(query);
    if (tokens.empty()) return true;

    const auto hashL = lowerCopy(commit.hash);
    const auto authorL = lowerCopy(commit.author);
    const auto dateL = lowerCopy(commit.date);
    const auto subjectL = lowerCopy(commit.subject);
    const auto bodyL = lowerCopy(commit.body);
    const int cDate = commitCalendarDate(commit);

    for (auto tok : tokens) {
        bool negate = false;
        if (tok.size() > 1 && (tok.front() == L'-' || tok.front() == L'!')) {
            negate = true;
            tok.erase(tok.begin());
        }
        const auto tokL = lowerCopy(tok);
        bool matched = false;

        if (tokL.starts_with(L"date")) {
            std::wstring_view rest(tokL);
            rest.remove_prefix(4);
            std::wstring_view op;
            if (rest.starts_with(L">=") || rest.starts_with(L"<=")) {
                op = rest.substr(0, 2); rest.remove_prefix(2);
            } else if (rest.starts_with(L">") || rest.starts_with(L"<") || rest.starts_with(L"=") || rest.starts_with(L":")) {
                op = rest.substr(0, 1); rest.remove_prefix(1);
            }
            if (auto targetDate = parseCalendarDate(rest); targetDate.has_value() && cDate > 0) {
                if (op == L">") matched = (cDate > *targetDate);
                else if (op == L">=") matched = (cDate >= *targetDate);
                else if (op == L"<") matched = (cDate < *targetDate);
                else if (op == L"<=") matched = (cDate <= *targetDate);
                else matched = (cDate == *targetDate);
            } else {
                matched = (dateL.find(rest) != std::wstring::npos);
            }
        } else if (tokL.starts_with(L"author:") || tokL.starts_with(L"author=")) {
            const auto val = tokL.substr(7);
            matched = (authorL.find(val) != std::wstring::npos);
        } else if (tokL.starts_with(L"hash:") || tokL.starts_with(L"hash=")) {
            const auto val = tokL.substr(5);
            matched = (hashL.find(val) != std::wstring::npos);
        } else if (tokL.starts_with(L"msg:") || tokL.starts_with(L"msg=")) {
            const auto val = tokL.substr(4);
            matched = (subjectL.find(val) != std::wstring::npos || bodyL.find(val) != std::wstring::npos);
        } else if (tokL.starts_with(L"message:") || tokL.starts_with(L"message=")) {
            const auto val = tokL.substr(8);
            matched = (subjectL.find(val) != std::wstring::npos || bodyL.find(val) != std::wstring::npos);
        } else {
            matched = (hashL.find(tokL) != std::wstring::npos ||
                       authorL.find(tokL) != std::wstring::npos ||
                       dateL.find(tokL) != std::wstring::npos ||
                       subjectL.find(tokL) != std::wstring::npos ||
                       bodyL.find(tokL) != std::wstring::npos);
        }

        if (negate ? matched : !matched) return false;
    }
    return true;
}

std::vector<GitChangedFile> GitRepository::loadWorkingChanges(const std::wstring& repoRoot) {
    const auto res = core::GitProcess::run(repoRoot, {L"status", L"--porcelain", L"-uall"});
    std::vector<GitChangedFile> files;
    if (!res.ok()) return files;

    for (const auto& line : splitLines(res.stdoutUtf8)) {
        if (line.size() < 4) continue;
        GitChangedFile f;
        f.statusCode = utf8ToWide(line.substr(0, 2));
        f.relativePath = utf8ToWide(line.substr(3));
        f.checked = (f.statusCode != L"??");
        files.push_back(std::move(f));
    }
    return files;
}

core::GitCommandResult GitRepository::commitSelected(
    const std::wstring& repoRoot,
    const std::vector<std::wstring>& relativePaths,
    const std::wstring& message,
    bool pushAfter,
    bool amend) {
    if (relativePaths.empty() && !amend) {
        core::GitCommandResult err;
        err.stderrUtf8 = "No files selected to commit.";
        return err;
    }

    if (!relativePaths.empty()) {
        std::vector<std::wstring> addArgs = {L"add", L"--"};
        for (const auto& p : relativePaths) addArgs.push_back(p);
        auto addRes = core::GitProcess::run(repoRoot, addArgs);
        if (!addRes.ok()) return addRes;
    }

    std::vector<std::wstring> commitArgs = {L"commit"};
    if (amend) commitArgs.push_back(L"--amend");
    commitArgs.push_back(L"-m");
    commitArgs.push_back(message);
    if (!relativePaths.empty()) {
        commitArgs.push_back(L"--");
        for (const auto& p : relativePaths) commitArgs.push_back(p);
    }

    auto commitRes = core::GitProcess::run(repoRoot, commitArgs);
    if (!commitRes.ok() || !pushAfter) return commitRes;

    auto pushRes = core::GitProcess::run(repoRoot, {L"push"});
    pushRes.stdoutUtf8 = commitRes.stdoutUtf8 + "\n" + pushRes.stdoutUtf8;
    return pushRes;
}

namespace {

std::vector<GitCommitEntry> parseFormattedLogOutput(const std::string& stdoutUtf8) {
    std::vector<GitCommitEntry> commits;
    std::size_t start = 0;
    while (start < stdoutUtf8.size()) {
        auto end = stdoutUtf8.find('\x1e', start);
        if (end == std::string::npos) end = stdoutUtf8.size();
        const auto record = stdoutUtf8.substr(start, end - start);
        start = end + 1;

        std::vector<std::string> fields;
        std::size_t fStart = 0;
        while (fStart <= record.size()) {
            auto fEnd = record.find('\x1f', fStart);
            if (fEnd == std::string::npos) fEnd = record.size();
            fields.push_back(record.substr(fStart, fEnd - fStart));
            if (fEnd == record.size()) break;
            fStart = fEnd + 1;
        }
        if (fields.size() >= 6) {
            GitCommitEntry c;
            c.hash = trimEnd(utf8ToWide(fields[0]));
            if (!c.hash.empty() && c.hash.front() == L'\n') c.hash.erase(c.hash.begin());
            c.shortHash = utf8ToWide(fields[1]);
            c.author = utf8ToWide(fields[2]);
            c.date = utf8ToWide(fields[3]);
            try { c.timestamp = std::stoll(fields[4]); } catch (...) { c.timestamp = 0; }
            c.subject = utf8ToWide(fields[5]);
            if (fields.size() >= 7) c.body = trimEnd(utf8ToWide(fields[6]));
            if (!c.hash.empty()) commits.push_back(std::move(c));
        }
    }
    return commits;
}

} // namespace

std::vector<std::wstring> GitRepository::listBranches(const std::wstring& repoRoot) {
    const auto res = core::GitProcess::run(repoRoot, {L"for-each-ref", L"--sort=-committerdate", L"--format=%(refname:short)", L"refs/heads/"});
    std::vector<std::wstring> branches;
    if (!res.ok()) return branches;
    for (const auto& line : splitLines(res.stdoutUtf8)) {
        if (!line.empty()) branches.push_back(utf8ToWide(line));
    }
    return branches;
}

core::GitCommandResult GitRepository::switchBranch(const std::wstring& repoRoot, const std::wstring& branchName) {
    if (branchName.empty()) {
        core::GitCommandResult err;
        err.stderrUtf8 = "No branch selected.";
        return err;
    }
    return core::GitProcess::run(repoRoot, {L"switch", branchName});
}

GitSyncDetails GitRepository::loadSyncDetails(const std::wstring& repoRoot) {
    GitSyncDetails details;
    const auto status = queryFolderStatus(repoRoot);
    details.repoRoot = status.repoRoot.empty() ? repoRoot : status.repoRoot;
    details.branch = status.branch;
    details.upstream = status.upstream;
    details.ahead = status.ahead;
    details.behind = status.behind;
    details.rebaseInProgress = status.rebaseInProgress;
    details.localBranches = listBranches(details.repoRoot);

    const auto remoteRes = core::GitProcess::run(details.repoRoot, {L"remote", L"get-url", L"origin"});
    if (remoteRes.ok()) {
        details.remoteUrl = trimEnd(utf8ToWide(remoteRes.stdoutUtf8));
    }

    const std::wstring fmt = L"--format=%H%x1f%h%x1f%an%x1f%ad%x1f%ct%x1f%s%x1f%b%x1e";
    if (!details.upstream.empty()) {
        const auto outRes = core::GitProcess::run(details.repoRoot, {L"log", L"-n", L"100", L"--date=format:%d.%m.%Y %H:%M", fmt, details.upstream + L"..HEAD"});
        if (outRes.ok()) details.outgoingCommits = parseFormattedLogOutput(outRes.stdoutUtf8);

        const auto inRes = core::GitProcess::run(details.repoRoot, {L"log", L"-n", L"100", L"--date=format:%d.%m.%Y %H:%M", fmt, L"HEAD.." + details.upstream});
        if (inRes.ok()) details.incomingCommits = parseFormattedLogOutput(inRes.stdoutUtf8);
    } else {
        // Branch has no upstream yet: still show all local commits not pushed to any remote!
        const auto outRes = core::GitProcess::run(details.repoRoot, {L"log", L"-n", L"100", L"--date=format:%d.%m.%Y %H:%M", fmt, L"HEAD", L"--not", L"--remotes"});
        if (outRes.ok()) {
            details.outgoingCommits = parseFormattedLogOutput(outRes.stdoutUtf8);
            details.ahead = static_cast<int>(details.outgoingCommits.size());
        }
    }
    return details;
}

core::GitCommandResult GitRepository::runSync(const std::wstring& repoRoot, GitSyncAction action, const core::CancellationFlag* cancel) {
    switch (action) {
    case GitSyncAction::Fetch:
        return core::GitProcess::run(repoRoot, {L"fetch", L"--prune"}, cancel);
    case GitSyncAction::PullMerge:
        return core::GitProcess::run(repoRoot, {L"pull"}, cancel);
    case GitSyncAction::PullRebase:
        return core::GitProcess::run(repoRoot, {L"pull", L"--rebase"}, cancel);
    case GitSyncAction::FetchAndRebase: {
        auto fetchRes = core::GitProcess::run(repoRoot, {L"fetch", L"--prune"}, cancel);
        if (!fetchRes.ok()) return fetchRes;
        auto rebaseRes = core::GitProcess::run(repoRoot, {L"rebase", L"@{u}"}, cancel);
        rebaseRes.stdoutUtf8 = fetchRes.stdoutUtf8 + "\n" + rebaseRes.stdoutUtf8;
        return rebaseRes;
    }
    case GitSyncAction::Push:
        return core::GitProcess::run(repoRoot, {L"push"}, cancel); // Never --force.
    case GitSyncAction::AbortRebase:
        return core::GitProcess::run(repoRoot, {L"rebase", L"--abort"}, cancel);
    }
    return {};
}

std::wstring GitRepository::deriveFolderName(const std::wstring& url) {
    std::wstring s = trimEnd(url);
    while (!s.empty() && (s.back() == L'/' || s.back() == L'\\')) s.pop_back();
    const auto sep = s.find_last_of(L"/\\:");
    std::wstring name = (sep == std::wstring::npos) ? s : s.substr(sep + 1);
    if (name.size() > 4 && lowerCopy(name.substr(name.size() - 4)) == L".git") {
        name.resize(name.size() - 4);
    }
    return name;
}

core::GitCommandResult GitRepository::cloneRepository(
    const std::wstring& url,
    const std::wstring& parentFolder,
    const std::wstring& folderName,
    const core::CancellationFlag* cancel) {
    std::vector<std::wstring> args = {L"clone", url};
    if (!folderName.empty()) args.push_back(folderName);
    return core::GitProcess::run(parentFolder, args, cancel);
}

std::vector<std::wstring> GitRepository::previewClean(
    const std::wstring& repoRoot,
    const std::wstring& targetFolder,
    bool includeUntrackedDirs,
    bool includeIgnored) {
    std::wstring flags = L"-n";
    if (includeUntrackedDirs) flags += L"d";
    if (includeIgnored) flags += L"x";

    const auto res = core::GitProcess::run(targetFolder.empty() ? repoRoot : targetFolder, {L"clean", flags});
    std::vector<std::wstring> items;
    if (!res.ok()) return items;

    const std::string prefix = "Would remove ";
    const auto base = targetFolder.empty() ? repoRoot : targetFolder;
    for (const auto& line : splitLines(res.stdoutUtf8)) {
        if (line.starts_with(prefix)) {
            items.push_back(core::Paths::join(base, utf8ToWide(line.substr(prefix.size()))));
        }
    }
    return items;
}

core::FileOpResult GitRepository::executeClean(const std::vector<std::wstring>& fullPaths, bool moveToRecycleBin) {
    if (moveToRecycleBin) return core::FileOperations::moveToRecycleBin(fullPaths);
    return core::FileOperations::deleteImmediately(fullPaths);
}

} // namespace blitter::git
