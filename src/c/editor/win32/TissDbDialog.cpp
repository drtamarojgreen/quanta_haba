// TissDbDialog.cpp - asks where to install TissDB from, and shows the installation.
#include "TissDbConnector.h"
#include "I18n.h"
#include "Views.h"
#include <algorithm>

namespace haba {
namespace ui {

bool showInstallTissDbDialog(HWND owner, const TissDbOptions& options) {
    const int w = 640, h = 360, kFolder = 100, kBrowse = 101, kFromRepository = 102, kFromFolder = 103;
    HWND folder = nullptr, browse = nullptr, output = nullptr, status = nullptr, fromRepository = nullptr, fromFolder = nullptr, close = nullptr;
    std::unique_ptr<TissDbInstallation> job;
    bool installed = false;

    auto setRunning = [&](bool running) {
        for (HWND x : {folder, browse, fromRepository, fromFolder}) EnableWindow(x, !running);
        setText(close, running ? T("Cancel") : T("Not Now"));
    };
    auto choose = [&](HWND dlg) {
        if (auto p = browseFolder(dlg, U(text(folder)))) setText(folder, W(*p));
        return !text(folder).empty();
    };
    auto start = [&](HWND dlg, const std::string& from) {
        if (job) return;
        setText(output, L"");
        setText(status, T("Installing TissDB. This takes a minute or two..."));
        setRunning(true);
        job = std::make_unique<TissDbInstallation>(options, from);
        SetTimer(dlg, 1, 50, nullptr);
    };
    auto poll = [&](HWND dlg) {
        if (!job) return;
        bool finished = job->finished();  // before its last lines are taken
        for (const auto& line : job->newLines()) {
            int end = GetWindowTextLengthW(output);
            SendMessageW(output, EM_SETSEL, end, end);
            SendMessageW(output, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>((W(line.substr(0, 2000)) + L"\r\n").c_str()));
            SendMessageW(output, WM_VSCROLL, SB_BOTTOM, 0);
        }
        if (!finished) return;
        std::string error = job->error();
        job.reset();
        KillTimer(dlg, 1);
        if (error.empty()) {
            installed = true;
            DestroyWindow(dlg);
            return;
        }
        setText(status, W(error));
        setRunning(false);
        SetFocus(close);
    };

    HWND dlg = createDialogWindow(owner, T("Install TissDB"), w, h, [&](HWND d, UINT msg, WPARAM wp, LPARAM, LRESULT&) -> bool {
        if (msg == WM_TIMER) { poll(d); return true; }
        if ((msg == WM_COMMAND && LOWORD(wp) == IDCANCEL) || msg == WM_CLOSE) {
            if (job) job->cancel();  // poll() reports it
            else DestroyWindow(d);
            return true;
        }
        if (msg != WM_COMMAND || HIWORD(wp) != BN_CLICKED) return false;
        switch (LOWORD(wp)) {
            case kBrowse: choose(d); return true;
            case kFromRepository: start(d, ""); return true;
            case kFromFolder: if (!text(folder).empty() || choose(d)) start(d, U(text(folder))); return true;
        }
        return false;
    });
    move(label(dlg, T("The context editor keeps large documents in TissDB, a small database that is not installed on this computer. Where should it be installed from?")), 16, 14, w - 32, 42);
    move(label(dlg, W(format(tr("Repository: {url}"), {{"url", options.repository}})), RoleSecondary), 16, 64, w - 32, 20);
    HWND folderLabel = label(dlg, T("Local folder:"));
    int lw = textWidth(folderLabel) + 10;
    move(folderLabel, 16, 95, lw, 20);
    folder = edit(dlg, kFolder);
    browse = button(dlg, kBrowse, T("Browse..."));
    int bw = textWidth(browse) + 28;
    move(folder, 16 + lw, 92, w - 40 - lw - bw, 26);
    move(browse, w - 16 - bw, 92, bw, 26);
    setText(folder, W(suggestTissDbFolder(options)));
    output = richedit(dlg, 104, true);
    move(output, 16, 128, w - 32, h - 228);
    status = label(dlg, L"");
    move(status, 16, h - 92, w - 32, 40);
    fromRepository = button(dlg, kFromRepository, T("Install from Repository"));
    fromFolder = button(dlg, kFromFolder, T("Install from Local Folder"));
    close = button(dlg, IDCANCEL, T("Not Now"));
    int x = w - 16;
    for (HWND b : {close, fromFolder, fromRepository}) {
        int width = std::max(90, textWidth(b) + 28);
        x -= width;
        move(b, x, h - 44, width, 30);
        x -= 8;
    }
    SetFocus(text(folder).empty() ? fromRepository : fromFolder);
    runModal(dlg, owner);
    return installed;
}

}  // namespace ui
}  // namespace haba
