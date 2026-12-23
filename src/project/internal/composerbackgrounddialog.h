// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QByteArray>
#include <QString>
#include <QUrl>
#include <optional>
#include <vector>

class QWidget;
namespace mu::project::composer {
// The score tag that names the background a score was last exported with.
inline constexpr auto BackgroundTag = "pianomaniaBackground";

// stockId names a bundled painting; it is empty for an image the user chose.
struct BackgroundSelection { QByteArray bytes; QString fileName; QString stockId; };
struct ExportSelection { BackgroundSelection background; QString destination; };
// A bundled painting offered in the export dialog.
struct StockPainting { QString title; QUrl url; };
std::vector<StockPainting> stockPaintings();
BackgroundSelection readBackground(const QString& path);
std::optional<ExportSelection> chooseExport(QWidget* parent, const QString& suggestedPath);

// Keeps the chosen background where Home can show it again and returns the BackgroundTag value naming it.
QString storeBackground(const BackgroundSelection& background, const QString& storeDirectory);
// The image a BackgroundTag value names. Throws when the value is malformed or its stored image is gone.
QUrl backgroundUrl(const QString& tag, const QString& storeDirectory);
}
