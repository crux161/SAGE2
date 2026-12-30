// SPDX-License-Identifier: MPL-2.0
#include "source_editor.hpp"
#include "../theme.hpp"
#include <ILexer.h>
#include <LexerModule.h>
#include <SciLexer.h>
#include <QFileInfo>
#include <QFontDatabase>
#include <QKeyEvent>

#if __has_include(<Qsci/qsciscintilla.h>) || __has_include(<Qsci/qsciglobal.h>)
#error SAGE Lab refuses QScintilla
#endif

extern const Lexilla::LexerModule lmCPP, lmJSON, lmDiff;

namespace lab {
namespace {
constexpr int errorIndicator = 8, warningIndicator = 9;
int color(const QColor& value) { return value.red() | (value.green() << 8) | (value.blue() << 16); }

constexpr const char* csharp =
    "abstract as base bool break byte case catch char checked class const continue decimal default delegate do double else enum "
    "event explicit extern false finally fixed float for foreach goto if implicit in int interface internal is lock long namespace "
    "new null object operator out override params private protected public readonly ref return sbyte sealed short sizeof stackalloc "
    "static string struct switch this throw true try typeof uint ulong unchecked unsafe ushort using virtual void volatile while "
    "async await file get init record required scoped set var when with yield";
constexpr const char* cpp =
    "alignas alignof auto bool break case catch char class const consteval constexpr constinit continue decltype default delete do "
    "double else enum explicit export extern false float for friend if inline int long mutable namespace new noexcept nullptr "
    "operator private protected public requires return short signed sizeof static struct switch template this thread_local throw "
    "true try typedef typename union unsigned using virtual void volatile while";
constexpr const char* slang =
    "break case const continue discard do else false for if in inout interface let namespace out return static struct switch this "
    "true typealias uniform var void while bool float float2 float3 float4 float4x4 half int uint uint2 uint3 uint4 vector matrix "
    "Texture2D Texture3D SamplerState StructuredBuffer RWStructuredBuffer RWTexture2D RWTexture3D ConstantBuffer";
}

SourceEditor::SourceEditor(const QString& fileName, bool readOnly, QWidget* parent) : ScintillaEditBase(parent) {
    send(SCI_SETCODEPAGE, SC_CP_UTF8);
    send(SCI_SETUNDOCOLLECTION, 1);
    send(SCI_SETTABWIDTH, 4);
    send(SCI_SETUSETABS, 0);
    send(SCI_SETINDENTATIONGUIDES, SC_IV_LOOKBOTH);
    send(SCI_SETVIEWEOL, 0);
    send(SCI_SETREADONLY, readOnly);
    send(SCI_SETCARETLINEVISIBLE, 1);
    send(SCI_SETCARETLINEBACK, color(theme::panel));
    send(SCI_SETCARETFORE, color(theme::text));
    send(SCI_SETSELFORE, 1, color(theme::text));
    send(SCI_SETSELBACK, 1, color(theme::selection));
    configure(fileName);
    connect(this, &ScintillaEditBase::marginClicked, this, [this](Scintilla::Position at, Scintilla::KeyMod, int margin) {
        if (margin == 2) send(SCI_TOGGLEFOLD, send(SCI_LINEFROMPOSITION, at));
    });
    // The scene's application-wide shortcuts must leave editing commands to Scintilla.
    setObjectName("sourceEditor");
}

void SourceEditor::configure(const QString& fileName) {
    const auto suffix = QFileInfo(fileName).suffix().toLower();
    const auto family = theme::codeFont().toUtf8();
    sends(SCI_STYLESETFONT, STYLE_DEFAULT, family.constData());
    send(SCI_STYLESETSIZE, STYLE_DEFAULT, theme::scaled(11));
    send(SCI_STYLESETFORE, STYLE_DEFAULT, color(theme::text));
    send(SCI_STYLESETBACK, STYLE_DEFAULT, color(theme::base));
    send(SCI_STYLECLEARALL);
    send(SCI_STYLESETFORE, STYLE_LINENUMBER, color(theme::textDim));
    send(SCI_STYLESETBACK, STYLE_LINENUMBER, color(theme::panel));
    send(SCI_SETMARGINTYPEN, 0, SC_MARGIN_NUMBER);
    send(SCI_SETMARGINWIDTHN, 0, sends(SCI_TEXTWIDTH, STYLE_LINENUMBER, " 99999 "));
    send(SCI_SETMARGINWIDTHN, 1, 0);
    send(SCI_SETMARGINTYPEN, 2, SC_MARGIN_SYMBOL);
    send(SCI_SETMARGINMASKN, 2, SC_MASK_FOLDERS);
    send(SCI_SETMARGINWIDTHN, 2, theme::scaled(16));
    send(SCI_SETMARGINSENSITIVEN, 2, 1);
    for (int n = SC_MARKNUM_FOLDEREND; n <= SC_MARKNUM_FOLDEROPEN; ++n) {
        send(SCI_MARKERDEFINE, n, SC_MARK_EMPTY);
        send(SCI_MARKERSETFORE, n, color(theme::panel));
        send(SCI_MARKERSETBACK, n, color(theme::textDim));
    }
    for (int n : {SC_MARKNUM_FOLDER, SC_MARKNUM_FOLDEREND}) send(SCI_MARKERDEFINE, n, SC_MARK_PLUS);
    for (int n : {SC_MARKNUM_FOLDEROPEN, SC_MARKNUM_FOLDEROPENMID}) send(SCI_MARKERDEFINE, n, SC_MARK_MINUS);
    send(SCI_SETFOLDMARGINCOLOUR, 1, color(theme::panel));
    send(SCI_SETFOLDMARGINHICOLOUR, 1, color(theme::panel));
    for (int n : {errorIndicator, warningIndicator}) {
        send(SCI_INDICSETSTYLE, n, INDIC_SQUIGGLE);
        send(SCI_INDICSETFORE, n, color(n == errorIndicator ? theme::error : theme::warning));
    }
    const auto style = [this](std::initializer_list<int> numbers, const QColor& value) {
        for (int n : numbers) send(SCI_STYLESETFORE, n, color(value));
    };
    if (suffix == "json" || suffix == "jsonc") {
        send(SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(lmJSON.Create()));
        style({SCE_JSON_PROPERTYNAME}, theme::accentHi);
        style({SCE_JSON_STRING}, theme::ok);
        style({SCE_JSON_NUMBER, SCE_JSON_KEYWORD}, theme::texture);
    } else if (suffix == "diff" || suffix == "patch") {
        send(SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(lmDiff.Create()));
        style({SCE_DIFF_ADDED}, theme::ok);
        style({SCE_DIFF_DELETED}, theme::error);
        style({SCE_DIFF_POSITION, SCE_DIFF_HEADER, SCE_DIFF_COMMAND}, theme::accentHi);
    } else {
        send(SCI_SETILEXER, 0, reinterpret_cast<sptr_t>(lmCPP.Create()));
        sends(SCI_SETKEYWORDS, 0, suffix == "cs" ? csharp : suffix.startsWith("slang") ? slang : cpp);
        style({SCE_C_WORD, SCE_C_PREPROCESSOR}, theme::accentHi);
        style({SCE_C_NUMBER}, theme::texture);
        style({SCE_C_STRING, SCE_C_CHARACTER, SCE_C_VERBATIM, SCE_C_STRINGRAW}, theme::ok);
        style({SCE_C_COMMENT, SCE_C_COMMENTLINE, SCE_C_COMMENTDOC, SCE_C_COMMENTLINEDOC}, theme::textDim);
    }
    send(SCI_SETPROPERTY, reinterpret_cast<uptr_t>("fold"), reinterpret_cast<sptr_t>("1"));
}

QByteArray SourceEditor::bytes() const {
    QByteArray data(send(SCI_GETLENGTH) + 1, Qt::Uninitialized);
    send(SCI_GETTEXT, data.size(), reinterpret_cast<sptr_t>(data.data()));
    data.chop(1);
    return data;
}
QString SourceEditor::text() const { return QString::fromUtf8(bytes()); }
void SourceEditor::load(const QByteArray& bytes) {
    const bool locked = readOnly();
    send(SCI_SETREADONLY, 0);
    sends(SCI_SETTEXT, 0, bytes.constData());
    int eol = SC_EOL_LF;
    const auto end = bytes.indexOf('\n');
    if (end > 0 && bytes[end - 1] == '\r') eol = SC_EOL_CRLF;
    else if (end < 0 && bytes.contains('\r')) eol = SC_EOL_CR;
    send(SCI_SETEOLMODE, eol);
    send(SCI_EMPTYUNDOBUFFER);
    send(SCI_SETSAVEPOINT);
    send(SCI_SETREADONLY, locked);
}
LspPosition SourceEditor::atByte(sptr_t position) const {
    const auto line = send(SCI_LINEFROMPOSITION, position);
    const auto start = send(SCI_POSITIONFROMLINE, line);
    const auto data = bytes();
    return {static_cast<int>(line), static_cast<int>(QString::fromUtf8(QByteArrayView(data).sliced(start, position - start)).size())};
}
LspPosition SourceEditor::cursor() const { return atByte(send(SCI_GETCURRENTPOS)); }
LspRange SourceEditor::currentWord() const {
    const auto at = send(SCI_GETCURRENTPOS);
    return {atByte(send(SCI_WORDSTARTPOSITION, at, 1)), atByte(send(SCI_WORDENDPOSITION, at, 1))};
}
std::optional<std::pair<sptr_t, sptr_t>> SourceEditor::byteRange(LspRange range) const {
    const auto source = text();
    const auto first = LspClient::offsetAt(source, range.start);
    const auto last = LspClient::offsetAt(source, range.end);
    if (first < 0 || last < first) return {};
    return std::pair<sptr_t, sptr_t>{source.left(first).toUtf8().size(), source.left(last).toUtf8().size()};
}
void SourceEditor::replace(LspRange range, const QString& text) {
    if (const auto offsets = byteRange(range)) {
        send(SCI_SETTARGETRANGE, offsets->first, offsets->second);
        const auto bytes = text.toUtf8();
        sends(SCI_REPLACETARGET, bytes.size(), bytes.constData());
    }
}
void SourceEditor::select(LspRange range) {
    if (const auto offsets = byteRange(range)) {
        send(SCI_SETSEL, offsets->first, offsets->second);
        send(SCI_SCROLLCARET);
    }
}
void SourceEditor::diagnostics(const QList<LspDiagnostic>& entries) {
    for (int n : {errorIndicator, warningIndicator}) {
        send(SCI_SETINDICATORCURRENT, n);
        send(SCI_INDICATORCLEARRANGE, 0, send(SCI_GETLENGTH));
    }
    for (const auto& entry : entries) {
        if (entry.severity > 2) continue;
        if (const auto offsets = byteRange(entry.range)) {
            send(SCI_SETINDICATORCURRENT, entry.severity == 1 ? errorIndicator : warningIndicator);
            send(SCI_INDICATORFILLRANGE, offsets->first, std::max<sptr_t>(1, offsets->second - offsets->first));
        }
    }
}

bool SourceEditor::event(QEvent* event) {
    if (event->type() == QEvent::ShortcutOverride) {
        const auto* key = static_cast<QKeyEvent*>(event);
        if (key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo) || key->key() == Qt::Key_Delete) {
            event->accept();
            return true;
        }
    }
    return ScintillaEditBase::event(event);
}
} // namespace lab
