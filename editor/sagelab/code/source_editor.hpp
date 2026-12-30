// SPDX-License-Identifier: MPL-2.0
#pragma once

#include "lsp_client.hpp"
#include <ScintillaEditBase.h>

namespace lab {
class SourceEditor final : public ScintillaEditBase {
public:
    SourceEditor(const QString& fileName, bool readOnly, QWidget* parent = nullptr);
    QByteArray bytes() const;
    QString text() const;
    void load(const QByteArray& bytes);
    void replace(LspRange range, const QString& text);
    void select(LspRange range);
    void diagnostics(const QList<LspDiagnostic>& entries);
    LspPosition cursor() const;
    LspRange currentWord() const;
    bool readOnly() const { return send(SCI_GETREADONLY) != 0; }

protected:
    bool event(QEvent* event) override;

private:
    LspPosition atByte(sptr_t position) const;
    std::optional<std::pair<sptr_t, sptr_t>> byteRange(LspRange range) const;
    void configure(const QString& fileName);
};
} // namespace lab
