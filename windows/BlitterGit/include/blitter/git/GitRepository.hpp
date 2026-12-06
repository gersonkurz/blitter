#pragma once

#include "blitter/core/DirectoryListing.hpp"
#include "blitter/core/FileOperations.hpp"
#include "blitter/core/GitProcess.hpp"
#include "blitter/git/GitStatus.hpp"

#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace blitter::git {

struct FolderGitStatus {
    bool isWorkingCopy = false;
    std::wstring repoRoot;
    std::wstring branch;
    std::wstring upstream;
    int ahead = 0;
    int behind = 0;
    bool rebaseInProgress = false;
    /// Map of lowercase entry name -> GitSummary.
    /// Populated BOTH when `folderPath` is inside a repo AND for child directories that are themselves Git working copies (e.g. C:\NGBT\NG1).
    std::unordered_map<std::wstring, GitSummary> entryStates;
};

struct GitCommitEntry {
    std::wstring hash;
    std::wstring shortHash;
    std::wstring author;
    std::wstring date;       // e.g. "06.12.2026 13:10"
    std::int64_t timestamp = 0; // Unix epoch seconds (%ct) for exact sorting & date> filtering
    std::wstring subject;
    std::wstring body;
};

struct GitChangedFile {
    std::wstring statusCode;
    std::wstring relativePath;
    bool checked = true;
};

struct GitSyncDetails {
    std::wstring repoRoot;
    std::wstring branch;
    std::wstring upstream;
    std::wstring remoteUrl;
    int ahead = 0;
    int behind = 0;
    bool rebaseInProgress = false;
    std::vector<std::wstring> localBranches;
    std::vector<GitCommitEntry> outgoingCommits;
    std::vector<GitCommitEntry> incomingCommits;
};

enum class GitSyncAction {
    Fetch,
    PullMerge,
    PullRebase,
    FetchAndRebase,
    Push,
    AbortRebase,
};

struct GitRepository {
    static std::optional<std::wstring> findRepoRoot(const std::wstring& path);
    static FolderGitStatus queryFolderStatus(
        const std::wstring& folderPath,
        const std::vector<core::DirectoryEntry>& childEntries = {},
        const core::CancellationFlag* cancel = nullptr);

    // Git Log
    static std::vector<GitCommitEntry> loadLog(const std::wstring& repoRoot, const std::wstring& targetPath = {}, int limit = 300);
    static std::vector<GitChangedFile> loadCommitFiles(const std::wstring& repoRoot, const std::wstring& commitHash);
    static std::optional<std::wstring> exportRevisionToTemp(const std::wstring& repoRoot, const std::wstring& rev, const std::wstring& relativePath, bool allowEmptyIfMissing = false);
    static core::GitCommandResult cherryPick(const std::wstring& repoRoot, const std::vector<std::wstring>& commitHashes);
    /// Smart Git Log filter supporting plain text, "quoted phrases", -negation,
    /// author:<text>, hash:<text>, msg:<text>, and date[> | >= | < | <= | =](dd.mm.yyyy | yyyy-mm-dd).
    static bool matchesLogFilter(const GitCommitEntry& commit, const std::wstring& query);

    // Git Commit
    static std::vector<GitChangedFile> loadWorkingChanges(const std::wstring& repoRoot);
    static core::GitCommandResult commitSelected(
        const std::wstring& repoRoot,
        const std::vector<std::wstring>& relativePaths,
        const std::wstring& message,
        bool pushAfter,
        bool amend = false);

    // Git Sync (never --force) & Branch Switching
    static GitSyncDetails loadSyncDetails(const std::wstring& repoRoot);
    static std::vector<std::wstring> listBranches(const std::wstring& repoRoot);
    static core::GitCommandResult switchBranch(const std::wstring& repoRoot, const std::wstring& branchName);
    static core::GitCommandResult runSync(const std::wstring& repoRoot, GitSyncAction action, const core::CancellationFlag* cancel = nullptr);

    // Git Clone
    static std::wstring deriveFolderName(const std::wstring& url);
    static core::GitCommandResult cloneRepository(
        const std::wstring& url,
        const std::wstring& parentFolder,
        const std::wstring& folderName,
        const core::CancellationFlag* cancel = nullptr);

    // Git Clean
    static std::vector<std::wstring> previewClean(
        const std::wstring& repoRoot,
        const std::wstring& targetFolder,
        bool includeUntrackedDirs,
        bool includeIgnored);
    static core::FileOpResult executeClean(
        const std::vector<std::wstring>& fullPaths,
        bool moveToRecycleBin);
};

} // namespace blitter::git
