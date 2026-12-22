import AppKit
import BlitterCore
import BlitterGit

/// Zoom, multi-select commit ordering, and commit context actions for `GitLogWindowController`.
extension GitLogWindowController {
    func installZoomMonitor() {
        scrollMonitor = NSEvent.addLocalMonitorForEvents(matching: .scrollWheel) { [weak self] event in
            guard let self, event.window === window, event.modifierFlags.contains(.control),
                  abs(event.scrollingDeltaY) > 0.1
            else {
                return event
            }
            adjustZoom(delta: event.scrollingDeltaY > 0 ? 1 : -1)
            return nil
        }
    }

    func adjustZoom(delta: CGFloat) {
        let next = min(max(fontSize + delta, 9), 22)
        guard next != fontSize else { return }
        fontSize = next
        let rowHeight = ceil(fontSize * 1.65)
        commitsTable.rowHeight = rowHeight
        changesTable.rowHeight = rowHeight
        messageView.font = .monospacedSystemFont(ofSize: fontSize, weight: .regular)
        commitsTable.reloadData()
        changesTable.reloadData()
    }

    /// Selected commit hashes ordered oldest-first according to git log history so multi-commit
    /// cherry-picks apply parent commits before their descendants.
    func selectedCommitHashes() -> [String] {
        let rows = commitsTable.selectedRowIndexes.filter { $0 >= 0 && $0 < renderedCommits.count }
        let selectedHashes: [String] = if !rows.isEmpty {
            rows.map { renderedCommits[$0].hash }
        } else if let selected = log.selected {
            [selected.hash]
        } else {
            []
        }
        guard selectedHashes.count > 1 else {
            return selectedHashes
        }
        let order = Dictionary(uniqueKeysWithValues: log.commits.enumerated().map { ($1.hash, $0) })
        return selectedHashes.sorted { (order[$0] ?? -1) > (order[$1] ?? -1) }
    }
}
