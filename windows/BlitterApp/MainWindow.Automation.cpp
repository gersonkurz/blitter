#include "pch.h"
#include "App.xaml.h"
#include "MainWindow.xaml.h"
#include "MainWindowHelpers.h"

#include "blitter/core/ContentSearch.hpp"
#include "blitter/core/DiffTools.hpp"
#include "blitter/core/FileOperations.hpp"
#include "blitter/core/Paths.hpp"
#include "blitter/core/Volumes.hpp"
#include "blitter/model/BatchRename.hpp"
#include "blitter/model/CompareAndSelect.hpp"
#include "blitter/model/Settings.hpp"
#include "blitter/model/Sorting.hpp"

#include <algorithm>
#include <cmath>
#include <ctime>
#include <cwctype>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <sstream>

using namespace winrt;
using namespace Microsoft::UI::Xaml;
using namespace Microsoft::UI::Xaml::Controls;
using namespace Microsoft::UI::Xaml::Controls::Primitives;
using namespace Microsoft::UI::Xaml::Input;
using namespace Microsoft::UI::Xaml::Media;

namespace winrt::BlitterApp::implementation {

namespace {

struct SharedEvent {
    HANDLE handle = nullptr;
    SharedEvent() : handle(CreateEventW(nullptr, TRUE, FALSE, nullptr)) {}
    ~SharedEvent() {
        if (handle != nullptr) {
            CloseHandle(handle);
        }
    }
    void signal() const noexcept {
        if (handle != nullptr) {
            SetEvent(handle);
        }
    }
};

bool waitForSharedEvent(const std::shared_ptr<SharedEvent>& evt, HANDLE stopEvent, DWORD timeoutMs) {
    if (!evt || evt->handle == nullptr) {
        return false;
    }
    if (stopEvent != nullptr) {
        HANDLE handles[2] = {stopEvent, evt->handle};
        return WaitForMultipleObjects(2, handles, FALSE, timeoutMs) == WAIT_OBJECT_0 + 1;
    }
    return WaitForSingleObject(evt->handle, timeoutMs) == WAIT_OBJECT_0;
}

/// Checks whether `actionId` is supported by Windows automation `run` / `preview`.
bool isKnownAutomationAction(const std::string& actionId) {
    return actionId == "toggle-hidden-files" ||
           actionId == "refresh" ||
           actionId == "switch-side" ||
           actionId == "select-differences" ||
           actionId == "copy-to-other-side" ||
           actionId == "move-to-other-side" ||
           actionId == "move-to-trash" ||
           actionId == "undo" ||
           actionId == "new-tab" ||
           actionId == "close-tab" ||
           actionId == "next-tab" ||
           actionId == "prev-tab" ||
           actionId == "toggle-single-pane" ||
           actionId == "reset-split-ratio" ||
           actionId == "toggle-pane-mode" ||
           actionId == "edit-in-other-pane" ||
           actionId == "edit-in-this-pane";
}

} // namespace

bool MainWindow::askAutomationAllow(const std::wstring& title, const std::wstring& details, HANDLE stopEvent) {
    struct State {
        std::atomic<bool> allowed{false};
        std::shared_ptr<SharedEvent> done = std::make_shared<SharedEvent>();
    };
    auto state = std::make_shared<State>();
    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    const bool enqueued = dispatcher.TryEnqueue([weakSelf, title, details, state]() {
        if (auto strong = weakSelf.get()) {
            ContentDialog dlg;
            dlg.XamlRoot(strong->RootGrid().XamlRoot());
            dlg.Title(box_value(hstring(L"Automation Request: " + title)));
            dlg.Content(box_value(hstring(details + L"\n\nAllow this external automation command to modify files?")));
            dlg.PrimaryButtonText(L"Allow");
            dlg.CloseButtonText(L"Deny");
            dlg.DefaultButton(ContentDialogButton::Close);
            dlg.ShowAsync().Completed([state](auto const& op, auto const& status) {
                state->allowed.store(
                    status == Windows::Foundation::AsyncStatus::Completed && op.GetResults() == ContentDialogResult::Primary,
                    std::memory_order_release);
                state->done->signal();
            });
        } else {
            state->done->signal();
        }
    });
    if (!enqueued) {
        return false;
    }
    if (!waitForSharedEvent(state->done, stopEvent, 60000)) {
        return false;
    }
    return state->allowed.load(std::memory_order_acquire);
}

std::string MainWindow::handleAutomationRequest(const std::string& requestLine, HANDLE stopEvent) {
    const std::string idLit = extractJsonIdLiteral(requestLine);
    const std::string rpcPrefix = R"({"jsonrpc":"2.0","id":)" + idLit + ",";
    const auto method = extractJsonStringField(requestLine, "method");
    if (method == "hello") {
        return rpcPrefix + R"("result":{"app":"Blitter","protocol":1,"platform":"windows","version":")" BLITTER_VERSION_STR R"("}})";
    }

    auto dispatcher = DispatcherQueue();
    auto weakSelf = get_weak();
    if (method == "state") {
        struct State {
            std::string resultJson;
            std::shared_ptr<SharedEvent> done = std::make_shared<SharedEvent>();
        };
        auto st = std::make_shared<State>();
        const bool enqueued = dispatcher.TryEnqueue([weakSelf, rpcPrefix, st]() {
            if (auto strong = weakSelf.get()) {
                const std::string active = (strong->workspace_.activeSide() == blitter::model::Side::Left) ? "left" : "right";
                const auto& l = strong->workspace_.state(blitter::model::Side::Left);
                const auto& r = strong->workspace_.state(blitter::model::Side::Right);
                const char* layoutStr = "dual";
                if (strong->workspace_.splitLayout() == blitter::model::SplitLayoutMode::SingleLeft) layoutStr = "single_left";
                else if (strong->workspace_.splitLayout() == blitter::model::SplitLayoutMode::SingleRight) layoutStr = "single_right";
                const char* lMode = (strong->workspace_.paneMode(blitter::model::Side::Left) == blitter::model::PaneMode::Editor) ? "editor" : "files";
                const char* rMode = (strong->workspace_.paneMode(blitter::model::Side::Right) == blitter::model::PaneMode::Editor) ? "editor" : "files";
                std::ostringstream ss;
                ss << rpcPrefix << R"("result":{"activeSide":")" << active
                   << R"(","showsHiddenFiles":)" << (strong->workspace_.showsHiddenFiles() ? "true" : "false")
                   << R"(,"splitLayout":")" << layoutStr
                   << R"(","splitRatio":)" << strong->workspace_.splitRatio()
                   << R"(,"sides":{"left":{"location":")" << jsonEscape(wideToUtf8(l.location))
                   << R"(","paneMode":")" << lMode
                   << R"(","tabs":)" << strong->workspace_.tabCount(blitter::model::Side::Left)
                   << R"(,"activeTab":)" << strong->workspace_.activeTabIndex(blitter::model::Side::Left)
                   << R"(,"items":)" << l.visibleEntries.size()
                   << R"(,"selected":)" << l.selection.size()
                   << R"(},"right":{"location":")" << jsonEscape(wideToUtf8(r.location))
                   << R"(","paneMode":")" << rMode
                   << R"(","tabs":)" << strong->workspace_.tabCount(blitter::model::Side::Right)
                   << R"(,"activeTab":)" << strong->workspace_.activeTabIndex(blitter::model::Side::Right)
                   << R"(,"items":)" << r.visibleEntries.size()
                   << R"(,"selected":)" << r.selection.size() << R"(}}}})";
                st->resultJson = ss.str();
            }
            st->done->signal();
        });
        if (!enqueued || !waitForSharedEvent(st->done, stopEvent, 3000) || st->resultJson.empty()) {
            return rpcPrefix + R"("error":{"code":-32000,"message":"Window unavailable or timed out"}})";
        }
        return st->resultJson;
    }

    if (method == "listing") {
        const auto sideStr = extractJsonStringField(requestLine, "side");
        struct State {
            std::string resultJson;
            std::shared_ptr<SharedEvent> done = std::make_shared<SharedEvent>();
        };
        auto st = std::make_shared<State>();
        const bool enqueued = dispatcher.TryEnqueue([weakSelf, rpcPrefix, sideStr, st]() {
            if (auto strong = weakSelf.get()) {
                auto side = strong->workspace_.activeSide();
                if (sideStr == "left") side = blitter::model::Side::Left;
                else if (sideStr == "right") side = blitter::model::Side::Right;
                const auto& sideSt = strong->workspace_.state(side);
                std::ostringstream ss;
                ss << rpcPrefix << R"("result":{"location":")" << jsonEscape(wideToUtf8(sideSt.entriesLocation)) << R"(","entries":[)";
                for (std::size_t i = 0; i < sideSt.visibleEntries.size(); ++i) {
                    const auto& e = sideSt.visibleEntries[i].entry;
                    if (i > 0) ss << ",";
                    ss << R"({"name":")" << jsonEscape(wideToUtf8(e.name))
                       << R"(","isFolder":)" << (e.kind == blitter::core::EntryKind::Directory ? "true" : "false")
                       << R"(,"size":)" << e.size
                       << R"(,"selected":)" << (sideSt.selection.contains(e.name) ? "true" : "false") << "}";
                }
                ss << "]}}";
                st->resultJson = ss.str();
            }
            st->done->signal();
        });
        if (!enqueued || !waitForSharedEvent(st->done, stopEvent, 3000) || st->resultJson.empty()) {
            return rpcPrefix + R"("error":{"code":-32000,"message":"Window unavailable or timed out"}})";
        }
        return st->resultJson;
    }

    if (method == "actions") {
        return rpcPrefix + R"("result":{"actions":["toggle-hidden-files","refresh","switch-side","select-differences","copy-to-other-side","move-to-other-side","move-to-trash","undo","new-tab","close-tab","next-tab","prev-tab","toggle-single-pane","reset-split-ratio","toggle-pane-mode","edit-in-other-pane","edit-in-this-pane"]}})";
    }

    if (method == "navigate") {
        const auto sideStr = extractJsonStringField(requestLine, "side");
        const auto pathStr = extractJsonStringField(requestLine, "path");
        dispatcher.TryEnqueue([weakSelf, sideStr, pathStr]() {
            if (auto strong = weakSelf.get()) {
                auto side = strong->workspace_.activeSide();
                if (sideStr == "left") side = blitter::model::Side::Left;
                else if (sideStr == "right") side = blitter::model::Side::Right;
                const auto dest = strong->workspace_.navigate(side, utf8ToWide(pathStr));
                strong->loadSideAsync(side, dest);
            }
        });
        return rpcPrefix + R"("result":{"ok":true}})";
    }

    if (method == "activate") {
        const auto sideStr = extractJsonStringField(requestLine, "side");
        dispatcher.TryEnqueue([weakSelf, sideStr]() {
            if (auto strong = weakSelf.get()) {
                if (sideStr == "left") strong->workspace_.activate(blitter::model::Side::Left);
                else if (sideStr == "right") strong->workspace_.activate(blitter::model::Side::Right);
            }
        });
        return rpcPrefix + R"("result":{"activeSide":")" + jsonEscape(sideStr) + R"("}})";
    }

    if (method == "focus-window") {
        const auto keyStr = extractJsonStringField(requestLine, "key");
        dispatcher.TryEnqueue([weakSelf, keyStr]() {
            if (auto strong = weakSelf.get()) {
                const auto keyW = utf8ToWide(keyStr);
                if (keyW.empty() || keyW == L"main") {
                    strong->Activate();
                    if (strong->hwnd_) {
                        if (IsIconic(strong->hwnd_)) ShowWindow(strong->hwnd_, SW_RESTORE);
                        SetForegroundWindow(strong->hwnd_);
                    }
                } else {
                    strong->focusChildWindowIfOpen(keyW);
                }
            }
        });
        return rpcPrefix + R"("result":{"ok":true}})";
    }

    if (method == "select") {
        const auto sideStr = extractJsonStringField(requestLine, "side");
        const auto nameStr = extractJsonStringField(requestLine, "name");
        dispatcher.TryEnqueue([weakSelf, sideStr, nameStr]() {
            if (auto strong = weakSelf.get()) {
                auto side = strong->workspace_.activeSide();
                if (sideStr == "left") side = blitter::model::Side::Left;
                else if (sideStr == "right") side = blitter::model::Side::Right;
                if (nameStr.empty()) strong->workspace_.setSelection(side, {});
                else strong->workspace_.setSelection(side, {utf8ToWide(nameStr)});
            }
        });
        return rpcPrefix + R"("result":{"ok":true}})";
    }

    if (method == "preview" || method == "run") {
        const auto actionId = extractJsonStringField(requestLine, "action");
        if (!isKnownAutomationAction(actionId)) {
            return rpcPrefix + R"("error":{"code":-32602,"message":"Unknown action: )" + jsonEscape(actionId) + R"("}})";
        }
        const bool isMutating = (actionId == "copy-to-other-side" || actionId == "move-to-other-side" ||
                                 actionId == "move-to-trash" || actionId == "undo");
        if (method == "preview") {
            return rpcPrefix + R"("result":{"action":")" + jsonEscape(actionId) +
                   R"(","mutating":)" + (isMutating ? "true" : "false") + R"(,"requiresConfirmation":)" + (isMutating ? "true" : "false") + "}}";
        }
        if (isMutating) {
            if (!askAutomationAllow(utf8ToWide(actionId), L"Action: " + utf8ToWide(actionId), stopEvent)) {
                return rpcPrefix + R"("error":{"code":3,"message":"User denied automation request"}})";
            }
        }
        dispatcher.TryEnqueue([weakSelf, actionId]() {
            if (auto strong = weakSelf.get()) {
                if (actionId == "toggle-hidden-files") strong->workspace_.toggleHiddenFiles();
                else if (actionId == "refresh") strong->reloadBothSides();
                else if (actionId == "switch-side") strong->workspace_.toggleActiveSide();
                else if (actionId == "select-differences") strong->OnSelectDifferencesClick(nullptr, nullptr);
                else if (actionId == "copy-to-other-side") strong->OnCopyToOtherSideClick(nullptr, nullptr);
                else if (actionId == "move-to-other-side") strong->OnMoveToOtherSideClick(nullptr, nullptr);
                else if (actionId == "move-to-trash") strong->OnTrashClick(nullptr, nullptr);
                else if (actionId == "undo") strong->OnUndoClick(nullptr, nullptr);
                else if (actionId == "new-tab") strong->OnNewTabClick(nullptr, nullptr);
                else if (actionId == "close-tab") strong->OnCloseTabClick(nullptr, nullptr);
                else if (actionId == "next-tab") strong->OnNextTabClick(nullptr, nullptr);
                else if (actionId == "prev-tab") strong->OnPrevTabClick(nullptr, nullptr);
                else if (actionId == "toggle-single-pane") strong->OnToggleSinglePaneClick(nullptr, nullptr);
                else if (actionId == "reset-split-ratio") { strong->workspace_.resetSplitRatio(); strong->saveWindowState(); }
                else if (actionId == "toggle-pane-mode") strong->OnTogglePaneModeClick(nullptr, nullptr);
                else if (actionId == "edit-in-other-pane" || actionId == "edit-in-this-pane") {
                    const auto side = strong->workspace_.activeSide();
                    const auto& sideSt = strong->workspace_.state(side);
                    if (sideSt.selection.size() == 1) {
                        const auto full = blitter::core::Paths::join(sideSt.entriesLocation, *sideSt.selection.begin());
                        const auto targetSide = (actionId == "edit-in-other-pane") ? blitter::model::opposite(side) : side;
                        strong->openFileInEditor(targetSide, full);
                    }
                }
            }
        });
        return rpcPrefix + R"("result":{"ok":true,"action":")" + jsonEscape(actionId) + R"("}})";
    }

    return rpcPrefix + R"("error":{"code":-32601,"message":"Method not found"}})";
}


} // namespace winrt::BlitterApp::implementation
