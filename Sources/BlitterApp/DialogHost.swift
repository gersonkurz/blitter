import AppKit
import BlitterModel

/// Shows the dialogs and windows the Model asks for (#42), by kind: each kind's window is
/// registered at launch, and made for the main window's workspace that asked (#96). Open windows are kept until they
/// close; then nothing holds them, so a closed window and its model (a whole history, say) are freed.
/// Re-requesting an already-open `(kind, path)` brings the existing window to front instead of duplicating it.
@MainActor
enum DialogHost {
    private static var factories: [String: (DialogRequest, Workspace) -> NSWindowController] = [:]
    private(set) static var open: [NSWindowController] = []
    /// Open windows indexed by request key so duplicate Git windows for the same repo/kind focus the existing one.
    private static var byRequest: [DialogRequestKey: NSWindowController] = [:]
    /// The close observer of each open window, removed when it closes.
    private static var observers: [ObjectIdentifier: NSObjectProtocol] = [:]

    private struct DialogRequestKey: Hashable {
        let kind: String
        let path: String

        init(_ request: DialogRequest) {
            kind = request.kind
            path = (request.path as NSString).standardizingPath
        }
    }

    static func register(_ kind: String, _ factory: @escaping (DialogRequest, Workspace) -> NSWindowController) {
        factories[kind] = factory
    }

    /// A kind nobody registered shows nothing. If a window for the same `(kind, path)` is already
    /// open, it is brought to the front instead of opening a duplicate.
    static func present(_ request: DialogRequest, for workspace: Workspace) {
        let key = DialogRequestKey(request)
        if let existing = byRequest[key], let window = existing.window, window.isVisible {
            existing.showWindow(nil)
            window.makeKeyAndOrderFront(nil)
            return
        }
        guard let factory = factories[request.kind] else {
            return
        }
        let controller = factory(request, workspace)
        open.append(controller)
        byRequest[key] = controller
        if let window = controller.window {
            let id = ObjectIdentifier(controller)
            // Weak: the observer must not keep the controller alive after it closed.
            observers[id] = NotificationCenter.default.addObserver(
                forName: NSWindow.willCloseNotification, object: window, queue: .main
            ) { [weak controller] _ in
                MainActor.assumeIsolated { closed(id, key: key, controller) }
            }
        }
        controller.showWindow(nil)
    }

    private static func closed(_ id: ObjectIdentifier, key: DialogRequestKey, _ controller: NSWindowController?) {
        if let observer = observers.removeValue(forKey: id) {
            NotificationCenter.default.removeObserver(observer)
        }
        if let existing = byRequest[key], ObjectIdentifier(existing) == id || existing === controller {
            byRequest.removeValue(forKey: key)
        }
        open.removeAll { ObjectIdentifier($0) == id || $0 === controller }
    }
}
