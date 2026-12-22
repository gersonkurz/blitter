import Foundation

/// One entry in `git stash list` (#157).
public struct GitStashEntry: Equatable, Sendable {
    public let ref: String
    public let hash: String
    public let date: Date
    public let message: String

    public init(ref: String, hash: String, date: Date, message: String) {
        self.ref = ref
        self.hash = hash
        self.date = date
        self.message = message
    }
}

/// Stash listing, diff preview, push, apply, pop, and drop (#157). Call off the main thread.
public extension Git {
    /// Lists stashes newest first (`stash@{0}`, `stash@{1}`, …).
    static func stashList(in root: String, git: String? = executable, timeout: TimeInterval = 15,
                          cancelled: CancellationFlag = CancellationFlag()) -> [GitStashEntry]?
    {
        guard let git else { return nil }
        let args = ["stash", "list", "-z", "--format=%gd%x1f%H%x1f%at%x1f%gs"]
        return run(git, args, in: root, until: Date().addingTimeInterval(timeout), cancelled: cancelled)
            .map(parseStashList)
    }

    /// Unified diff of a stash entry (including untracked files if present).
    static func stashDiff(of ref: String, in root: String, git: String? = executable, timeout: TimeInterval = 15,
                          cancelled: CancellationFlag = CancellationFlag()) -> String?
    {
        guard let git, !ref.isEmpty else { return nil }
        let deadline = Date().addingTimeInterval(timeout)
        if let data = run(git, ["stash", "show", "-p", "--include-untracked", "--no-color", ref],
                          in: root, until: deadline, cancelled: cancelled)
        {
            // swiftlint:disable:next optional_data_string_conversion
            return String(decoding: data, as: UTF8.self)
        }
        guard !cancelled.isSet,
              let data = run(git, ["stash", "show", "-p", "--no-color", ref],
                             in: root, until: deadline, cancelled: cancelled)
        else {
            return nil
        }
        // swiftlint:disable:next optional_data_string_conversion
        return String(decoding: data, as: UTF8.self)
    }

    /// Saves working-tree changes onto the stash stack (`git stash push`).
    static func stashSave(message: String, includeUntracked: Bool, in root: String,
                          git: String? = executable) -> (ok: Bool, output: String)
    {
        guard let git else { return (false, "No git executable found.") }
        var args = ["stash", "push"]
        if includeUntracked {
            args.append("--include-untracked")
        }
        let trimmed = message.trimmingCharacters(in: .whitespacesAndNewlines)
        if !trimmed.isEmpty {
            args.append(contentsOf: ["-m", trimmed])
        }
        return runCapture(git, args, in: root)
    }

    /// Applies a stash without removing it from the stash list.
    static func stashApply(_ ref: String, in root: String, git: String? = executable) -> (ok: Bool, output: String) {
        guard let git, !ref.isEmpty else { return (false, "No stash selected.") }
        return runCapture(git, ["stash", "apply", ref], in: root)
    }

    /// Applies and removes a stash from the stash list.
    static func stashPop(_ ref: String, in root: String, git: String? = executable) -> (ok: Bool, output: String) {
        guard let git, !ref.isEmpty else { return (false, "No stash selected.") }
        return runCapture(git, ["stash", "pop", ref], in: root)
    }

    /// Removes a stash entry from the stash list.
    static func stashDrop(_ ref: String, in root: String, git: String? = executable) -> (ok: Bool, output: String) {
        guard let git, !ref.isEmpty else { return (false, "No stash selected.") }
        return runCapture(git, ["stash", "drop", ref], in: root)
    }

    internal static func parseStashList(_ data: Data) -> [GitStashEntry] {
        data.split(separator: 0).compactMap { record in
            let fields = record.split(separator: 0x1F, omittingEmptySubsequences: false).map {
                // swiftlint:disable:next optional_data_string_conversion
                String(decoding: $0, as: UTF8.self)
            }
            guard fields.count == 4, !fields[0].isEmpty, let seconds = TimeInterval(fields[2]) else {
                return nil
            }
            return GitStashEntry(ref: fields[0], hash: fields[1],
                                 date: Date(timeIntervalSince1970: seconds), message: fields[3])
        }
    }
}
