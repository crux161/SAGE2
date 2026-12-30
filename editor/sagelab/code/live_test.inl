// SPDX-License-Identifier: MPL-2.0
// Included by Lab. Drives the actual code panel and Roslyn against a disposable project.
bool codeTestStep() {
    const auto need = [](bool ok, const char* message) {
        if (!ok) throw std::runtime_error(std::string{"code self-test: "} + message);
    };
    const auto root = argument("--project-self-test");
    const auto script = QDir(root).filePath("Scripts/GameMode.cs");
    const auto* status = codePanel_->findChild<QLabel*>("languageServerStatus");
    auto* problems = codePanel_->findChild<QTreeWidget*>("codeProblems");
    const auto diagnostic = [&](const QString& source) {
        for (int n = 0; n < problems->topLevelItemCount(); ++n) {
            auto* row = problems->topLevelItem(n);
            if (row->text(0) == source && row->text(2).contains("SAGE2003")) return row;
        }
        return static_cast<QTreeWidgetItem*>(nullptr);
    };
    const auto evidence = [&](const char* file) {
        need(grab().save(QString::fromStdString((captures_ / file).string())), "live window capture");
    };
    const auto limits = [&](float min, float max) {
        Sage2PropertyDesc range{};
        forEachScriptProperty([&](const Sage2ScriptTypeDesc&, const Sage2PropertyDesc& property) {
            if (std::string_view(property.name) == "Radius") range = property;
        });
        return range.min_value == min && range.max_value == max;
    };
    auto* editor = codePanel_->current();
    need(++projectWait_ < 4500, "a step timed out");
    switch (projectStep_) {
    case 0: {
        need(openProject(root), "open project");
        showCode();
        rendererDock_->setCurrent(2); // Gameplay's script inspector.
        codePanel_->openFile(script);
        need(codePanel_->current() && !project_.trusted() && !project_.building() && status->text().contains("trusted"),
             "untrusted source can open while the build and language server stay off");
        ProjectSession other(projectTools());
        QString owner;
        other.message = [&owner](bool error, const QString& message) { if (error) owner = message; };
        need(!other.open(root) && owner.contains("PID"), "the project lock identifies its owner");
        project_.trust();
        buildProjectScripts();
        break;
    }
    case 1: {
        if (!scriptsReady_ || !status->text().contains("Ready")) return false;
        need(editor && limits(0, 5), "original inspector range");
        togglePlayMode();
        need(playing_, "start play before editing");
        const auto text = editor->text();
        const QString original = "Min = 0f, Max = 5f";
        const auto at = text.indexOf(original);
        need(at >= 0, "locate the fixture range");
        editor->replace({LspClient::positionAt(text, at), LspClient::positionAt(text, at + original.size())}, "Min = 4f, Max = 1f");
        break;
    }
    case 2: {
        auto* problem = diagnostic("C#");
        if (!problem) return false;
        need(editor->send(SCI_INDICATORVALUEAT, 8, editor->bytes().indexOf("Radius =")) != 0, "inspector diagnostic is underlined");
        evidence("code_range_error.png");
        codePanel_->saveCurrent();
        break;
    }
    case 3: {
        if (projectBuilds_ < 2 || !diagnostic("C#")) return false;
        need(diagnostic("Build") && playing_ && scriptReloadCount_ == 0 && limits(0, 5), "failed build keeps Play and merges both diagnostics");
        const auto text = editor->text();
        const auto at = LspClient::positionAt(text, text.indexOf("Radius ="));
        editor->select({at, at});
        for (auto* button : codePanel_->findChildren<QToolButton*>())
            if (button->text() == "Quick Fix") { button->click(); break; }
        break;
    }
    case 4: {
        auto* menu = codePanel_->findChild<QMenu*>("codeActions");
        if (!menu || !menu->isVisible()) return false;
        auto* fix = [&]() -> QAction* {
            for (auto* action : menu->actions()) if (action->text() == "Swap Min and Max") return action;
            return nullptr;
        }();
        need(fix, "Roslyn offered Swap Min and Max");
        evidence("code_quick_fix.png");
        fix->trigger();
        menu->close();
        break;
    }
    case 5:
        if (!editor->text().contains("Min = 1f, Max = 4f") || diagnostic("C#")) return false;
        codePanel_->saveCurrent();
        break;
    case 6: {
        if (projectBuilds_ < 3) return false;
        need(playing_ && scriptReloadCount_ == 1 && limits(1, 4) && !diagnostic("Build"), "save reloads, collects the old ALC and updates the inspector range");
        evidence("code_reloaded.png");
        const auto info = session_->info();
        std::ofstream{captures_ / "code_result.json"} << "{\"builds\":" << projectBuilds_ << ",\"reloads\":" << scriptReloadCount_
            << ",\"validation_errors\":" << info.validation_errors << ",\"validation_warnings\":" << info.validation_warnings << "}\n";
        need(!info.validation_errors && !info.validation_warnings, "zero Vulkan validation messages");
        std::puts("PASS Qt code: untrusted open, project lock, Roslyn quick fix, save, failed and successful reload, Inspector range");
        timer_.stop();
        close();
        return true;
    }
    }
    ++projectStep_;
    projectWait_ = 0;
    return false;
}
