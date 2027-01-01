// TissDbDialog.cpp - asks where to install TissDB from, and shows the installation.
#include "TissDbConnector.h"
#include "Views.h"
#include <algorithm>

namespace haba {
namespace ui {

bool showInstallTissDbDialog(Window* owner, const TissDbOptions& options) {
    const int w = 640, h = 360;
    Dialog d(owner, T("Install TissDB"), w, h);
    d.setMinimumSize(520, 300);
    auto* text = new Label(d.body(), T("The context editor keeps large documents in TissDB, a small database that is not installed on this computer. Where should it be installed from?"));
    text->wrap = true;
    auto* repository = new Label(d.body(), format(tr("Repository: {url}"), {{"url", options.repository}}), "secondary");
    auto* folderLabel = new Label(d.body(), T("Local folder:"));
    auto* folder = new LineEdit(d.body(), suggestTissDbFolder(options));
    auto* browse = new Button(d.body(), T("Browse..."));
    auto* output = new TextEdit(d.body(), true);
    output->readOnly = true;
    auto* status = new Label(d.body(), "");
    status->wrap = true;
    auto* fromRepository = new Button(d.body(), T("Install from Repository"));
    auto* fromFolder = new Button(d.body(), T("Install from Local Folder"));
    auto* close = new Button(d.body(), T("Not Now"));

    std::unique_ptr<TissDbInstallation> job;
    bool installed = false;
    int timer = 0;
    auto setRunning = [&](bool running) {
        for (Widget* x : std::initializer_list<Widget*>{folder, browse, fromRepository, fromFolder}) x->setEnabled(!running);
        close->setText(running ? T("Cancel") : T("Not Now"));
        d.onLayout();
    };
    auto poll = [&] {
        if (!job) return;
        bool finished = job->finished();  // before its last lines are taken
        for (const auto& line : job->newLines()) output->append(line.substr(0, 2000));
        if (!finished) return;
        std::string error = job->error();
        job.reset();
        Application::instance().removeTimer(timer);
        timer = 0;
        if (error.empty()) {
            installed = true;
            d.close();
            return;
        }
        status->setText(error);
        setRunning(false);
    };
    auto start = [&](const std::string& from) {
        if (job) return;
        output->setText("");
        status->setText(T("Installing TissDB. This takes a minute or two..."));
        setRunning(true);
        job = std::make_unique<TissDbInstallation>(options, from);
        timer = Application::instance().addTimer(50, true, poll);
    };
    auto choose = [&] {
        if (auto p = browseFolder(&d, folder->text())) folder->setText(*p);
        return !folder->text().empty();
    };
    browse->onClick = [&] { choose(); };
    fromRepository->onClick = [&] { start(""); };
    fromFolder->onClick = [&] { if (!folder->text().empty() || choose()) start(folder->text()); };
    auto leave = [&] {
        if (job) job->cancel();  // poll() reports it
        else d.close();
    };
    close->onClick = leave;
    d.onEscape = leave;
    d.canClose = [&] {
        if (job) job->cancel();
        return !job;
    };
    d.onLayout = [&] {
        int cw = d.width(), ch = d.height(), y = 14;
        move(text, 16, y, cw - 32, 42);
        y += 50;
        move(repository, 16, y, cw - 32, 20);
        y += 28;
        int lw = folderLabel->preferredWidth() + 8, bw = browse->preferredWidth();
        move(folderLabel, 16, y + 3, lw, 20);
        move(folder, 16 + lw, y, cw - 32 - lw - bw - 8, 26);
        move(browse, cw - 16 - bw, y, bw, 26);
        y += 36;
        move(output, 16, y, cw - 32, ch - y - 100);
        move(status, 16, ch - 92, cw - 32, 40);
        int x = cw - 16;
        for (Button* b : {close, fromFolder, fromRepository}) {
            int width = std::max(90, b->preferredWidth());
            move(b, x -= width, ch - 44, width, 30);
            x -= 8;
        }
    };
    d.onLayout();
    (folder->text().empty() ? fromRepository : fromFolder)->setFocus();
    d.exec();
    if (timer) Application::instance().removeTimer(timer);
    return installed;
}

}  // namespace ui
}  // namespace haba
