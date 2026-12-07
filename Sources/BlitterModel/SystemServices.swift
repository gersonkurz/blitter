/// What the Model asks of the rest of macOS: everything that needs AppKit, which the Model must
/// not import. The app fills these in, tests record the calls. Each one is reached through a
/// command, so the future MCP server gets them too.
@MainActor
public struct SystemServices {
    /// Open a file or package with its default app.
    public var open: (String) -> Void = { _ in }
    /// Show items selected in a Finder window.
    public var reveal: ([SelectedItem]) -> Void = { _ in }
    /// Show or hide Quick Look for the side's selection.
    public var togglePreview: (Side) -> Void = { _ in }
    /// Open one or more files in Blitter's integrated editor pane (`targetSide` nil = auto).
    public var editInBlitter: ([String], Side?) -> Void = { _, _ in }
    /// Open a text file for editing with its default app (the settings file, when the text
    /// editor tool names no app).
    public var editText: (String) -> Void = { _ in }
    /// Put items on the clipboard as files, as Finder does.
    public var copyToPasteboard: ([SelectedItem]) -> Void = { _ in }
    /// Open items with an app (name, bundle identifier or path) without waiting for it; calls
    /// back on the main actor with a message if the app cannot be found or refuses the items.
    public var openWithApp: (_ app: String, _ paths: [String], _ failed: @escaping @MainActor (String) -> Void)
        -> Void = { _, _, _ in }
    /// Ask for an app (#109) and call back with its path, or nil if none was chosen.
    public var chooseApp: (_ chosen: @escaping @MainActor (String?) -> Void) -> Void = { _ in }
    /// Make the app at the path the default for a content type (#109); calls back with nil when
    /// done, or with the reason it was not.
    public var setDefaultApp: (_ app: String, _ contentType: String, _ done: @escaping @MainActor (String?) -> Void)
        -> Void = { _, _, _ in }
    /// Show a dialog or window (#42); the app knows which kinds it has.
    public var present: (DialogRequest) -> Void = { _ in }
    /// Open another main window (#96), both its sides at the folder.
    public var openWindow: (String) -> Void = { _ in }
    /// Put plain text on the clipboard (paths or names, #16).
    public var copyText: (String) -> Void = { _ in }
    /// Eject the volume mounted at the path (#84) without waiting for it; calls back on the main
    /// actor with the reason if it could not be ejected.
    public var eject: (_ path: String, _ failed: @escaping @MainActor (String) -> Void) -> Void = { _, _ in }
    /// Open a menu for a while, then close it again (the manual's menu screenshots, #69).
    public var showMenu: (_ menu: ShownMenu, _ side: Side, _ seconds: Double) -> Void = { _, _, _ in }

    public init() {}
}
