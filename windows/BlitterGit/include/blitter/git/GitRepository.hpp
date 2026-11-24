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
    std::unordered_map<std::wstring, GitSummary> entryStates; // key: lowercase entry name in folder
};

struct GitCommitEntry {
    std::wstring hash;
    std::wstring shortHash;
    std::wstring author;
    std::wstring date;
    std::wstring subject;
    std::wstring body;
};

struct GitChangedFile {
    std::wstring statusCode; // "M", "A", "D", "R", "?"
    std::wstring relativePath;
    bool checked = true;
};

enum class GitSyncAction {
    Fetch,
    PullRebase,
    FetchAndRebase,
    Push,
    AbortRebase,
};

struct GitRepository {
    static std::optional<std::wstring> findRepoRoot(const std::wstring& path);
    static FolderGitStatus queryFolderStatus(const std::wstring& folderPath, const core::CancellationFlag* cancel = nullptr);

    // Git Log
    static std::vector<GitCommitEntry> loadLog(const std::wstring& repoRoot, const std::wstring& targetPath = {}, int limit = 200);
    static std::vector<GitChangedFile> loadCommitFiles(const std::wstring& repoRoot, const std::wstring& commitHash);
    static std::optional<std::wstring> exportRevisionToTemp(const std::wstring& repoRoot, const std::wstring& rev, const std::wstring& relativePath);

    // Git Commit
    static std::vector<GitChangedFile> loadWorkingChanges(const std::wstring& repoRoot);
    static core::GitCommandResult commitSelected(
        const std::wstring& repoRoot,
        const std::vector<std::wstring>& relativePaths,
        const std::wstring& message,
        bool pushAfter);

    // Git Sync (never --force)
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
