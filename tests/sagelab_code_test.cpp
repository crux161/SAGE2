// SPDX-License-Identifier: MPL-2.0
#include "code/code_panel.hpp"
#include "code/source_editor.hpp"
#include "icons.hpp"
#include "project_session.hpp"
#include "theme.hpp"
#include <QApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QGlyphRun>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTextLayout>
#include <QThread>
#include <SciLexer.h>
#include <algorithm>
#include <cmath>
#include <cstdio>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "Failed at %d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {
bool write(const QString& path, const QByteArray& bytes) {
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.commit();
}

bool waitFor(auto condition) {
    QElapsedTimer clock;
    clock.start();
    while (!condition() && clock.elapsed() < 5000) { QApplication::processEvents(); QThread::msleep(10); }
    return condition();
}

double luminance(QColor color) {
    const auto linear = [](double value) { return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4); };
    return 0.2126 * linear(color.redF()) + 0.7152 * linear(color.greenF()) + 0.0722 * linear(color.blueF());
}
double contrast(QColor text, QColor background) {
    const auto [low, high] = std::minmax({luminance(text), luminance(background)});
    return (high + 0.05) / (low + 0.05);
}
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    if (const auto arguments = app.arguments(); arguments.size() == 3 && arguments[1] == "--hold-lock") {
        lab::ProjectSession project({});
        CHECK(project.open(arguments[2]));
        std::puts("locked");
        std::fflush(stdout);
        return app.exec();
    }
    QTemporaryDir work;
    CHECK(argc == 3 && work.isValid());
    app.setOrganizationName("SageCodeTest");
    app.setApplicationName("Lab");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, work.path());
    auto& theme = app;
    QSettings{}.setValue("appearance/scale", 75);
    lab::theme::apply(theme);
    CHECK(theme.font().pixelSize() == 9);
    QSettings{}.setValue("appearance/scale", 200);
    lab::theme::apply(theme);
    CHECK(theme.font().pixelSize() == 24 && lab::theme::scaled(16) == 32);
    CHECK(lab::theme::codeFont().contains("Maple") && !lab::theme::splashFont().isEmpty() && !lab::theme::readingFont().isEmpty());
    const QFont fixed(lab::theme::codeFont());
    QTextLayout shape("-> != =>", fixed);
    shape.beginLayout();
    auto line = shape.createLine();
    line.setLineWidth(1000);
    shape.endLayout();
    const auto raw = QRawFont::fromFont(fixed);
    CHECK(raw.isValid() && raw.glyphIndexesForString("0O1lI").size() == 5);
    CHECK(raw.glyphIndexesForString("0").first() != raw.glyphIndexesForString("O").first());
    QList<quint32> shaped;
    for (const auto& run : shape.glyphRuns()) shaped += run.glyphIndexes();
    CHECK(shaped != raw.glyphIndexesForString("-> != =>"));
    using namespace lab::theme;
    CHECK(contrast(text, base) >= 4.5 && contrast(textDim, panel) >= 4.5);
    CHECK(contrast(Qt::white, primary) >= 4.5 && contrast(Qt::white, primaryHover) >= 4.5);
    CHECK(contrast(textFaint, hover) >= 3 && contrast(error, base) >= 3);
    for (int n = 0; n <= static_cast<int>(lab::Glyph::Focus); ++n)
        CHECK(lab::iconFontHasGlyph(static_cast<lab::Glyph>(n)));

    for (const auto& sample : {std::tuple{"script.cs", "public class A {\n}\n", SCE_C_WORD},
                              std::tuple{"source.cpp", "struct A {\n};\n", SCE_C_WORD},
                              std::tuple{"shader.slang", "float3 sample() {\n}\n", SCE_C_WORD},
                              std::tuple{"project.json", "{\"name\":\"A\"}\n", SCE_JSON_PROPERTYNAME},
                              std::tuple{"change.diff", "+a new line\n", SCE_DIFF_ADDED}}) {
        const auto& [name, bytes, style] = sample;
        lab::SourceEditor source(name, false);
        source.load(bytes);
        source.send(SCI_COLOURISE, 0, -1);
        CHECK(source.send(SCI_GETSTYLEAT, name == QString("project.json") ? 1 : 0) == style);
        if (style == SCE_C_WORD) {
            CHECK(source.send(SCI_GETFOLDLEVEL, 0) & SC_FOLDLEVELHEADERFLAG);
            source.send(SCI_TOGGLEFOLD, 0);
            CHECK(!source.send(SCI_GETLINEVISIBLE, 1));
        }
    }

    const auto projectRoot = QDir(work.path()).filePath("Project é");
    CHECK(QProcess::execute(QString::fromLocal8Bit(argv[1]), {"new", projectRoot, "--name", "Orbit", "--sdk", QString::fromLocal8Bit(argv[2])}) == 0);
    QProcess previous;
    previous.start(app.applicationFilePath(), {"--hold-lock", projectRoot});
    CHECK(previous.waitForStarted() && previous.waitForReadyRead() && previous.readAllStandardOutput().contains("locked"));
    lab::ProjectSession session({});
    CHECK(!session.open(projectRoot));
    previous.kill();
    CHECK(previous.waitForFinished() && session.open(projectRoot));
    session.close();
    CHECK(!QFileInfo::exists(QDir(projectRoot).filePath(".sage2/editor.lock")));

    const auto document = QDir(projectRoot).filePath("Scripts/Unicode.cs");
    CHECK(write(document, "\xef\xbb\xbf// 初🙂\r\nclass Sample {}\r\n"));
    lab::CodePanel panel;
    panel.setProject(QFileInfo(projectRoot).canonicalFilePath());
    int saves = 0;
    panel.scriptSaved = [&] { ++saves; };
    panel.openFile(document);
    auto* source = panel.current();
    CHECK(source && source->send(SCI_GETEOLMODE) == SC_EOL_CRLF);
    source->replace({{0, 4}, {0, 6}}, "é");
    panel.saveCurrent();
    CHECK(saves == 1 && source->text().startsWith("// 初é\r\n"));
    QFile saved(document);
    CHECK(saved.open(QIODevice::ReadOnly) && saved.readAll().startsWith("\xef\xbb\xbf// 初é\r\n"));
    saved.close();
    CHECK(write(document, "// 外部\r\nclass Sample {}\r\n"));
    CHECK(waitFor([&] { return source->text().startsWith("// 外部"); }) && saves == 2);
    std::puts("PASS LAB.4 contrast, font ligatures, icon coverage, syntax, folding, stale project lock, UTF-8 save and external reload");
}
