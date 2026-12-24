// SPDX-License-Identifier: GPL-3.0-only
#include "composerbackgrounddialog.h"
#include <QBuffer>
#include <QButtonGroup>
#include <QCryptographicHash>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QImage>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStackedWidget>
#include <QStandardPaths>
#include <QToolButton>
#include <QVBoxLayout>
#include <stdexcept>

static void initializeBackgroundResources()
{
    static const bool initialized = [] {
        Q_INIT_RESOURCE(composer_backgrounds);
        return true;
    }();
    Q_UNUSED(initialized);
}

namespace mu::project::composer {
namespace {
struct StockBackground { const char* id; const char* title; const char* artist; };
constexpr StockBackground stockBackgrounds[] = {
    {"courtyard", "Moscow Courtyard", "Vasily Polenov"},
    {"windmill", "The Mill of Montmartre", "Georges Michel"},
    {"library", "Old Library", "Stanislaw Zhukovsky"},
    {"river", "River", "Ladislav Mednyanszky"},
};
constexpr auto stockPrefix = "stock:";
constexpr auto customPrefix = "custom:";
// Home shows a background across a full-width row, so a stored copy keeps enough width for a Retina window.
constexpr int storedBackgroundWidth = 2560;
constexpr auto backgroundDirectoryKey = "composer/backgroundDirectory";
constexpr auto pianoFileExtension = ".piano";
constexpr auto pianoFileSuffix = "piano";
constexpr auto pianoFileFilter = "Pianomania file (*.piano)";

QString stockPath(const QString& id)
{
    return QString(":/composer/backgrounds/%1.jpg").arg(id);
}

QUrl stockUrl(const QString& id)
{
    initializeBackgroundResources();
    return QUrl(QStringLiteral("qrc") + stockPath(id));
}
}

std::vector<StockPainting> stockPaintings()
{
    std::vector<StockPainting> paintings;
    for (const auto& stock : stockBackgrounds) {
        paintings.push_back({ QString::fromUtf8(stock.title), stockUrl(stock.id) });
    }
    return paintings;
}

BackgroundSelection readBackground(const QString& path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() <= 0 || file.size() > 20 * 1024 * 1024)
        throw std::runtime_error("Choose a PNG or JPEG image under 20 MB.");
    QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
        throw std::runtime_error("The background image could not be read. Choose the image again.");
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    const auto format = reader.format().toLower();
    const auto size = reader.size();
    if ((format != "png" && format != "jpeg" && format != "jpg") || !size.isValid()
        || size.width() > 8192 || size.height() > 8192 || reader.read().isNull())
        throw std::runtime_error("Choose a PNG or JPEG image no larger than 8192 pixels per side.");
    return {bytes, format == "png" ? "cover.png" : "cover.jpg", {}};
}

static QPixmap croppedPreview(const QByteArray& bytes, const QSize& size)
{
    QPixmap pixmap;
    if (!pixmap.loadFromData(bytes)) throw std::runtime_error("The image preview could not be loaded.");
    const auto scaled = pixmap.scaled(size, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    return scaled.copy((scaled.width() - size.width()) / 2, (scaled.height() - size.height()) / 2,
                       size.width(), size.height());
}

std::optional<ExportSelection> chooseExport(QWidget* parent, const QString& suggestedPath)
{
    initializeBackgroundResources();
    QDialog dialog(parent);
    dialog.setObjectName("composerExportDialog");
    dialog.setWindowTitle("Export Pianomania file");
    dialog.setMinimumWidth(744);
    dialog.setStyleSheet(QString(
        "QLabel { font-size: 14px; }"
        "QLabel#backgroundHeading { font-size: 23px; font-weight: 600; }"
        "QLabel#exportSteps { font-size: 12px; }"
        "QPushButton { font-size: 14px; padding: 8px 16px; border: 1px solid palette(mid); border-radius: 5px; background-color: palette(button); }"
        "QPushButton:focus { border: 1px solid palette(highlight); }"
        "QPushButton#continueExport { background-color: %1; color: %2; border: 1px solid %1; }"
        "QPushButton#continueExport:disabled { background: palette(mid); }"
        "QToolButton { padding: 6px; border: 2px solid transparent; border-radius: 5px; }"
        "QToolButton:hover { background: palette(alternate-base); border-color: palette(mid); }"
        "QToolButton:checked, QToolButton:focus { border-color: palette(highlight); }"
        "QLineEdit { padding: 12px; border-radius: 5px; background: palette(base); }")
        .arg(dialog.palette().color(QPalette::Highlight).name(), dialog.palette().color(QPalette::HighlightedText).name()));
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(28, 24, 28, 24);
    layout->setSpacing(16);
    auto* steps = new QLabel("1 / 2", &dialog);
    steps->setObjectName("exportSteps");
    layout->addWidget(steps);
    auto* title = new QLabel("Choose a song background", &dialog);
    title->setObjectName("backgroundHeading");
    layout->addWidget(title);

    auto* pages = new QStackedWidget(&dialog);
    pages->setObjectName("exportPages");
    layout->addWidget(pages);
    auto* artworkPage = new QWidget(pages);
    auto* artwork = new QVBoxLayout(artworkPage);
    artwork->setContentsMargins(0, 0, 0, 0);
    artwork->setSpacing(12);
    auto* explanation = new QLabel("This image appears on your song card and behind the music in Pianomania.", artworkPage);
    explanation->setWordWrap(true);
    artwork->addWidget(explanation);
    auto* preview = new QLabel(artworkPage);
    preview->setObjectName("backgroundPreview");
    preview->setFixedSize(672, 252);
    preview->setAlignment(Qt::AlignCenter);
    artwork->addWidget(preview, 0, Qt::AlignHCenter);
    auto* credit = new QLabel(artworkPage);
    credit->setObjectName("backgroundCredit");
    credit->setTextFormat(Qt::PlainText);
    credit->setWordWrap(true);
    artwork->addWidget(credit);
    auto* choices = new QHBoxLayout;
    choices->setSpacing(8);
    artwork->addLayout(choices);
    auto* custom = new QPushButton("Choose your own…", artworkPage);
    custom->setObjectName("customBackground");
    artwork->addWidget(custom, 0, Qt::AlignLeft);
    pages->addWidget(artworkPage);

    auto* savePage = new QWidget(pages);
    auto* save = new QVBoxLayout(savePage);
    save->setContentsMargins(0, 0, 0, 0);
    save->setSpacing(16);
    auto* savePreview = new QLabel(savePage);
    savePreview->setFixedSize(672, 252);
    save->addWidget(savePreview, 0, Qt::AlignHCenter);
    auto* destinationLabel = new QLabel("Saved to:", savePage);
    save->addWidget(destinationLabel);
    auto* destination = new QLineEdit(QDir::toNativeSeparators(suggestedPath), savePage);
    destination->setObjectName("exportDestination");
    destination->setReadOnly(true);
    destination->setAccessibleName(destinationLabel->text());
    destinationLabel->setBuddy(destination);
    save->addWidget(destination);
    auto* browse = new QPushButton("Choose save location…", savePage);
    browse->setObjectName("chooseExportDestination");
    save->addWidget(browse, 0, Qt::AlignLeft);
    save->addStretch();
    pages->addWidget(savePage);

    auto* error = new QLabel(&dialog);
    error->setObjectName("backgroundError");
    error->setWordWrap(true);
    error->setTextFormat(Qt::PlainText);
    error->setMinimumHeight(22);
    layout->addWidget(error);
    auto* buttons = new QHBoxLayout;
    auto* cancel = new QPushButton(QDialog::tr("Cancel"), &dialog);
    buttons->addWidget(cancel);
    buttons->addStretch();
    auto* back = new QPushButton(QDialog::tr("Back"), &dialog);
    buttons->addWidget(back);
    back->setObjectName("backExport");
    back->hide();
    auto* next = new QPushButton(QDialog::tr("Next"), &dialog);
    buttons->addWidget(next);
    next->setObjectName("continueExport");
    next->setDefault(true);
    next->setEnabled(false);
    layout->addLayout(buttons);

    std::optional<BackgroundSelection> selected;
    auto* stockGroup = new QButtonGroup(artworkPage);
    QToolButton* firstStock = nullptr;
    auto select = [&](BackgroundSelection candidate, const QPixmap& pixmap, const QString& caption) {
        preview->setPixmap(pixmap);
        savePreview->setPixmap(pixmap);
        selected = std::move(candidate);
        credit->setText(caption);
        error->clear();
        next->setEnabled(true);
    };
    for (const auto& stock : stockBackgrounds) {
        const QString path = stockPath(stock.id);
        auto* button = new QToolButton(artworkPage);
        button->setObjectName(QString(stock.id) + "Background");
        button->setText(QString::fromUtf8(stock.title));
        button->setAccessibleName(button->text());
        button->setToolTip(QString::fromUtf8(stock.artist));
        button->setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        button->setIconSize(QSize(146, 82));
        button->setCheckable(true);
        stockGroup->addButton(button);
        choices->addWidget(button);
        try {
            auto candidate = readBackground(path);
            candidate.stockId = QString::fromUtf8(stock.id);
            const auto pixmap = croppedPreview(candidate.bytes, preview->size());
            button->setIcon(croppedPreview(candidate.bytes, button->iconSize()));
            const QString caption = button->text() + " · " + QString::fromUtf8(stock.artist);
            QObject::connect(button, &QToolButton::toggled, &dialog, [&, candidate, pixmap, caption](bool checked) {
                if (checked) select(candidate, pixmap, caption);
            });
            if (!firstStock) firstStock = button;
        } catch (const std::exception& exception) {
            button->setEnabled(false);
            error->setText(QString::fromUtf8(exception.what()));
        }
    }
    QObject::connect(custom, &QPushButton::clicked, &dialog, [&] {
        // With no start folder the picker opens the working directory, which is the disk root when
        // Finder launches Composer. Start in Pictures, then where the last chosen image came from.
        QSettings settings;
        const QString pictures = QStandardPaths::writableLocation(QStandardPaths::PicturesLocation);
        QString directory = settings.value(backgroundDirectoryKey, pictures).toString();
        if (!QDir(directory).exists()) directory = pictures;
        const auto path = QFileDialog::getOpenFileName(&dialog, "Choose a song background", directory, "Images (*.png *.jpg *.jpeg)");
        if (path.isEmpty()) return;
        settings.setValue(backgroundDirectoryKey, QFileInfo(path).absolutePath());
        try {
            auto candidate = readBackground(path);
            const auto pixmap = croppedPreview(candidate.bytes, preview->size());
            if (auto* checked = stockGroup->checkedButton()) {
                stockGroup->setExclusive(false);
                checked->setChecked(false);
                stockGroup->setExclusive(true);
            }
            select(std::move(candidate), pixmap, QFileInfo(path).fileName());
        } catch (const std::exception& exception) {
            error->setText(QString::fromUtf8(exception.what()));
        }
    });
    QObject::connect(browse, &QPushButton::clicked, &dialog, [&] {
        QFileDialog picker(&dialog, "Choose save location…", destination->text(), pianoFileFilter);
        picker.setAcceptMode(QFileDialog::AcceptSave);
        picker.setDefaultSuffix(pianoFileSuffix);
        // Confirm at Export, including when the prefilled destination already exists.
        picker.setOption(QFileDialog::DontConfirmOverwrite);
        if (picker.exec() != QDialog::Accepted) return;
        QString path = picker.selectedFiles().first();
        if (!path.endsWith(pianoFileExtension, Qt::CaseInsensitive)) path += pianoFileExtension;
        destination->setText(QDir::toNativeSeparators(path));
    });
    QObject::connect(back, &QPushButton::clicked, &dialog, [&] {
        pages->setCurrentIndex(0);
        title->setText("Choose a song background");
        steps->setText("1 / 2");
        next->setText(QDialog::tr("Next"));
        back->hide();
        next->setFocus();
    });
    QObject::connect(next, &QPushButton::clicked, &dialog, [&] {
        if (!selected) return;
        if (pages->currentIndex() == 0) {
            pages->setCurrentIndex(1);
            title->setText("Choose save location…");
            steps->setText("2 / 2");
            next->setText("Export");
            back->show();
            error->clear();
            browse->setFocus();
            return;
        }
        const auto path = QDir::fromNativeSeparators(destination->text());
        if (path.isEmpty()) return;
        // Let the native save dialog own overwrite wording and confirmation.
        if (QFileInfo::exists(path)) {
            QFileDialog confirm(&dialog, "Choose save location…", path, pianoFileFilter);
            confirm.setAcceptMode(QFileDialog::AcceptSave);
            confirm.setDefaultSuffix(pianoFileSuffix);
            if (confirm.exec() != QDialog::Accepted) return;
            QString confirmed = confirm.selectedFiles().first();
            // Reopen with the normalized extension so overwrite checks target the actual file.
            if (!confirmed.endsWith(pianoFileExtension, Qt::CaseInsensitive)) {
                destination->setText(QDir::toNativeSeparators(confirmed + pianoFileExtension));
                return;
            }
            destination->setText(QDir::toNativeSeparators(confirmed));
        }
        dialog.accept();
    });
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    if (firstStock) firstStock->setChecked(true);
    if (dialog.exec() != QDialog::Accepted || !selected) return std::nullopt;
    return ExportSelection{*selected, QDir::fromNativeSeparators(destination->text())};
}

QString storeBackground(const BackgroundSelection& background, const QString& storeDirectory)
{
    if (!background.stockId.isEmpty()) {
        return QString::fromLatin1(stockPrefix) + background.stockId;
    }
    QImage image;
    if (!image.loadFromData(background.bytes)) {
        throw std::runtime_error("The background image could not be read. Choose the image again.");
    }
    const bool keepsTransparency = image.hasAlphaChannel();
    const QString name = QString::fromLatin1(QCryptographicHash::hash(background.bytes, QCryptographicHash::Sha256).toHex())
                         + (keepsTransparency ? ".png" : ".jpg");
    const QDir directory(storeDirectory);
    const QString path = directory.filePath(name);
    if (QFileInfo::exists(path)) {
        return QString::fromLatin1(customPrefix) + name;
    }
    if (!directory.mkpath(".")) {
        throw std::runtime_error("Could not save the background image. The Pianomania file was not exported.");
    }
    if (image.width() > storedBackgroundWidth) {
        image = image.scaledToWidth(storedBackgroundWidth, Qt::SmoothTransformation);
    }
    QSaveFile output(path);
    if (!output.open(QIODevice::WriteOnly)
        || !image.save(&output, keepsTransparency ? "PNG" : "JPG", keepsTransparency ? -1 : 88)
        || !output.commit()) {
        throw std::runtime_error("Could not save the background image. The Pianomania file was not exported.");
    }
    return QString::fromLatin1(customPrefix) + name;
}

QUrl backgroundUrl(const QString& tag, const QString& storeDirectory)
{
    if (tag.startsWith(QLatin1String(stockPrefix))) {
        const QString id = tag.mid(int(qstrlen(stockPrefix)));
        for (const auto& stock : stockBackgrounds) {
            if (id == QString::fromUtf8(stock.id)) {
                return stockUrl(id);
            }
        }
        throw std::runtime_error("Unknown bundled background \"" + tag.toStdString() + "\"");
    }
    if (tag.startsWith(QLatin1String(customPrefix))) {
        static const QRegularExpression storedName("^[0-9a-f]{64}\\.(jpg|png)$");
        const QString name = tag.mid(int(qstrlen(customPrefix)));
        if (!storedName.match(name).hasMatch()) {
            throw std::runtime_error("Malformed background tag \"" + tag.toStdString() + "\"");
        }
        const QString path = QDir(storeDirectory).filePath(name);
        if (!QFileInfo::exists(path)) {
            throw std::runtime_error("The stored background " + path.toStdString() + " is missing");
        }
        return QUrl::fromLocalFile(path);
    }
    throw std::runtime_error("Malformed background tag \"" + tag.toStdString() + "\"");
}
}
