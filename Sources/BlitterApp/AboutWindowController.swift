import AppKit
import SwiftUI

/// About Blitter window, matching the Windows About dialog with version, credits, and manual link.
@MainActor
final class AboutWindowController: NSWindowController, NSWindowDelegate {
    private(set) static var current: AboutWindowController?

    static func show() {
        let controller = current ?? AboutWindowController()
        current = controller
        controller.showWindow(nil)
        controller.window?.makeKeyAndOrderFront(nil)
    }

    init(version: String? = Bundle.main.infoDictionary?["CFBundleShortVersionString"] as? String) {
        let window = NSWindow(
            contentRect: NSRect(x: 0, y: 0, width: 440, height: 240),
            styleMask: [.titled, .closable],
            backing: .buffered,
            defer: false
        )
        window.title = "About Blitter"
        window.isReleasedWhenClosed = false
        super.init(window: window)
        let heading = if let version, !version.isEmpty {
            "Blitter \(version) for macOS"
        } else {
            "Blitter for macOS"
        }
        window.contentViewController = NSHostingController(rootView: AboutBlitterView(
            heading: heading,
            onClose: { [weak self] in self?.close() }
        ))
        window.setContentSize(NSSize(width: 440, height: 240))
        window.center()
        window.delegate = self
    }

    @available(*, unavailable)
    required init?(coder _: NSCoder) {
        fatalError("init(coder:) is not supported")
    }

    func windowWillClose(_: Notification) {
        if Self.current === self {
            Self.current = nil
        }
    }
}

private struct AboutBlitterView: View {
    let heading: String
    let onClose: () -> Void

    var body: some View {
        VStack(alignment: .leading, spacing: 12) {
            HStack(alignment: .center, spacing: 14) {
                Image(nsImage: NSApp.applicationIconImage)
                    .resizable()
                    .frame(width: 56, height: 56)
                VStack(alignment: .leading, spacing: 4) {
                    Text(heading)
                        .font(.title2.weight(.semibold))
                    Text("A fast, keyboard-driven, two-sided native file manager built with Swift and AppKit.")
                        .font(.callout)
                        .foregroundStyle(.secondary)
                        .fixedSize(horizontal: false, vertical: true)
                }
            }
            Text("Copyright © 2026 Gerson Kurz (MIT License).\nCo-authored with Gemini 4 Neon.")
                .font(.callout)
                .fixedSize(horizontal: false, vertical: true)
            if let manualURL = URL(string: "https://gersonkurz.github.io/blitter/") {
                Link("Blitter Manual (gersonkurz.github.io/blitter)", destination: manualURL)
                    .font(.callout)
            }
            Spacer()
            HStack {
                Spacer()
                Button("OK", action: onClose)
                    .keyboardShortcut(.defaultAction)
            }
        }
        .padding(20)
        .frame(width: 440, height: 240)
    }
}
