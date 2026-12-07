import AppKit

/// Main window subclass that lets `MainWindowController` intercept window-level shortcuts such as
/// `⌘1`–`⌘9` tab selection and `F4` open-in-editor without hijacking menu items.
@MainActor
final class BlitterWindow: NSWindow {
    var onKeyEquivalent: ((NSEvent) -> Bool)?

    override func performKeyEquivalent(with event: NSEvent) -> Bool {
        if onKeyEquivalent?(event) == true {
            return true
        }
        return super.performKeyEquivalent(with: event)
    }
}

/// Center split view controller supporting double-click-to-reset on the divider and live ratio sync.
@MainActor
final class MainSplitViewController: NSSplitViewController {
    var onDividerDoubleClick: (() -> Void)?
    var onUserResize: ((Double) -> Void)?

    private final class DividerDoubleClickSplitView: NSSplitView {
        var onDividerDoubleClick: (() -> Void)?

        override func mouseDown(with event: NSEvent) {
            if event.clickCount == 2, subviews.count >= 2 {
                let point = convert(event.locationInWindow, from: nil)
                let dividerX = arrangedSubviews[0].frame.maxX
                if abs(point.x - dividerX) <= max(dividerThickness, 6) {
                    onDividerDoubleClick?()
                    return
                }
            }
            super.mouseDown(with: event)
        }
    }

    init() {
        super.init(nibName: nil, bundle: nil)
        let customSplit = DividerDoubleClickSplitView()
        customSplit.onDividerDoubleClick = { [weak self] in
            self?.onDividerDoubleClick?()
        }
        splitView = customSplit
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    override func splitViewDidResizeSubviews(_ notification: Notification) {
        super.splitViewDidResizeSubviews(notification)
        guard splitViewItems.count == 2, !splitViewItems[0].isCollapsed, !splitViewItems[1].isCollapsed else {
            return
        }
        let available = splitView.bounds.width - splitView.dividerThickness
        guard available > 100 else {
            return
        }
        let leftWidth = splitView.arrangedSubviews[0].frame.width
        guard leftWidth > 0 else {
            return
        }
        onUserResize?(Double(leftWidth / available))
    }
}
