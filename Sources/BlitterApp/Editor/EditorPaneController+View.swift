import AppKit
import BlitterModel

/// SciTE Milestone 4 editor view toggles and manual Lexilla Language override (#154).
extension EditorPaneController {
    func toggleShowEOL() {
        host.showEOL.toggle()
        updateStatusBar()
    }

    func toggleLineNumbers() {
        host.showLineNumbers.toggle()
    }

    func toggleIndentationGuides() {
        host.showIndentationGuides.toggle()
    }

    func toggleFoldMargin() {
        host.showFoldMargin.toggle()
    }

    func toggleLongLineGuide() {
        host.showLongLineGuide.toggle()
    }

    func toggleMonospacedFont() {
        useMonospacedFont.toggle()
        appliedThemeKey = ""
        applyThemeAndLexer()
    }

    @objc func toggleMonospacedFontClicked(_: Any?) {
        toggleMonospacedFont()
    }

    func setLanguage(_ lexerName: String) {
        guard tabs.indices.contains(activeTabIndex) else { return }
        tabs[activeTabIndex].lexerName = lexerName
        appliedThemeKey = ""
        applyThemeAndLexer()
        updateStatusBar()
    }

    @objc func gitBlameClicked(_: Any?) {
        guard let path = activeTab?.path else { return }
        workspace.perform(.present(DialogRequest(kind: DialogRequest.gitBlame, path: path)))
    }
}
