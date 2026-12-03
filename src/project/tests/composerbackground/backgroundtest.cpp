// SPDX-License-Identifier: GPL-3.0-only
#include <QtTest>
#include <QAccessible>
#include <QBuffer>
#include <QDir>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QStackedWidget>
#include <QFileDialog>
#include <QFontDatabase>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTimer>
#include "../../internal/composerbackgrounddialog.h"
using namespace mu::project::composer;

class BackgroundTest : public QObject {
    Q_OBJECT
private slots:
    // Test value: Detects missing bundled art and incorrect selection at the exported cover bytes boundary.
    void builtInSelection()
    {
        QTemporaryDir temp;
        QTimer::singleShot(0, [] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto* preview = dialog->findChild<QLabel*>("backgroundPreview");
            QVERIFY(preview && !preview->pixmap().isNull());
            auto* next = dialog->findChild<QPushButton*>("continueExport");
            QVERIFY(next && next->isEnabled());
            QVERIFY(dialog->grab().save("composer-background-courtyard.png"));
            dialog->findChild<QToolButton*>("windmillBackground")->click();
            QVERIFY(dialog->findChild<QLabel*>("backgroundCredit")->text().contains("Georges Michel"));
            QVERIFY(dialog->grab().save("composer-background-windmill.png"));
            next->click();
            QCOMPARE(dialog->findChild<QStackedWidget*>("exportPages")->currentIndex(), 1);
            QVERIFY(dialog->grab().save("composer-export-location.png"));
            dialog->findChild<QPushButton*>("backExport")->click();
            QVERIFY(dialog->findChild<QToolButton*>("windmillBackground")->isChecked());
            next->click();
            next->click();
        });
        auto result = chooseExport(nullptr, temp.filePath("song.piano"));
        QVERIFY(result);
        QCOMPARE(result->background.fileName, QString("cover.jpg"));
        QCOMPARE(result->background.bytes, readBackground(":/composer/backgrounds/windmill.jpg").bytes);
        QCOMPARE(result->background.stockId, QString("windmill"));
        QCOMPARE(result->destination, temp.filePath("song.piano"));
        for (const auto& id : {"courtyard", "windmill", "library", "river"}) {
            QVERIFY(!readBackground(QString(":/composer/backgrounds/%1.jpg").arg(id)).bytes.isEmpty());
        }
    }

    // Test value: Protects the exported cover when macOS accessibility invokes the toggle action.
    void accessibleStockSelection()
    {
        QTemporaryDir temp;
        QTimer::singleShot(0, [] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            QVERIFY(dialog);
            auto* river = dialog->findChild<QToolButton*>("riverBackground");
            auto* courtyard = dialog->findChild<QToolButton*>("courtyardBackground");
            QVERIFY(river && courtyard && courtyard->isChecked());
            auto* accessible = QAccessible::queryAccessibleInterface(river);
            QVERIFY(accessible && accessible->actionInterface());
            auto* action = accessible->actionInterface();
            QVERIFY(action->actionNames().contains(QAccessibleActionInterface::toggleAction()));
            action->doAction(QAccessibleActionInterface::toggleAction());
            QVERIFY(river->isChecked());
            QVERIFY(!courtyard->isChecked());
            QVERIFY(dialog->findChild<QLabel*>("backgroundCredit")->text().contains("River"));
            auto* next = dialog->findChild<QPushButton*>("continueExport");
            next->click();
            next->click();
        });
        auto result = chooseExport(nullptr, temp.filePath("river.piano"));
        QVERIFY(result);
        QCOMPARE(result->background.bytes, readBackground(":/composer/backgrounds/river.jpg").bytes);
    }

    // Test value: Detects cancelled image selection leaking an export at the dialog result boundary.
    void cancelledSelection()
    {
        QTimer::singleShot(0, [] {
            qobject_cast<QDialog*>(QApplication::activeModalWidget())->reject();
        });
        QVERIFY(!chooseExport(nullptr, "cancelled.piano"));
    }

    // Test value: Catches cancelled save steps accidentally proceeding to package generation.
    void cancelledSaveStep()
    {
        QTimer::singleShot(0, [] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            dialog->findChild<QPushButton*>("continueExport")->click();
            dialog->reject();
        });
        QVERIFY(!chooseExport(nullptr, "cancelled.piano"));
    }

    // Test value: Protects custom artwork bytes and selection across native-picker cancellation and invalid input.
    void customArtwork()
    {
        QTemporaryDir temp;
        const auto path = temp.filePath("custom.png");
        QImage image(128, 72, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(path));
        const auto corruptPath = temp.filePath("corrupt.png");
        QFile corrupt(corruptPath);
        QVERIFY(corrupt.open(QIODevice::WriteOnly));
        corrupt.write("invalid");
        corrupt.close();
        QTimer::singleShot(0, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            auto* custom = dialog->findChild<QPushButton*>("customBackground");
            auto pick = [&](const QString& file) {
                QTimer::singleShot(0, [file] {
                    auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
                    QVERIFY(picker);
                    picker->selectFile(file);
                    QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection);
                });
                custom->click();
            };
            pick(path);
            QCOMPARE(dialog->findChild<QLabel*>("backgroundCredit")->text(), QString("custom.png"));
            QVERIFY(!dialog->findChild<QToolButton*>("courtyardBackground")->isChecked());
            pick(corruptPath);
            QVERIFY(!dialog->findChild<QLabel*>("backgroundError")->text().isEmpty());
            QCOMPARE(dialog->findChild<QLabel*>("backgroundCredit")->text(), QString("custom.png"));
            QTimer::singleShot(0, [] { qobject_cast<QDialog*>(QApplication::activeModalWidget())->reject(); });
            custom->click();
            auto* next = dialog->findChild<QPushButton*>("continueExport");
            next->click();
            next->click();
        });
        auto result = chooseExport(nullptr, temp.filePath("custom.piano"));
        QVERIFY(result);
        QCOMPARE(result->background.bytes, readBackground(path).bytes);
        QCOMPARE(result->background.fileName, QString("cover.png"));
        QVERIFY(result->background.stockId.isEmpty());
    }

    // Test value: Protects the actual export path, save filter, and .piano normalization across chooser outcomes.
    void saveDestination()
    {
        QTemporaryDir temp;
        QStringList observedFilters;
        QString observedSuffix;
        QTimer::singleShot(0, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            auto* next = dialog->findChild<QPushButton*>("continueExport");
            next->click();
            auto* browse = dialog->findChild<QPushButton*>("chooseExportDestination");
            QTimer::singleShot(0, [&] {
                auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
                QVERIFY(picker);
                observedFilters = picker->nameFilters();
                observedSuffix = picker->defaultSuffix();
                picker->selectFile(temp.filePath("renamed"));
                QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection);
            });
            browse->click();
            QTimer::singleShot(0, [] { qobject_cast<QDialog*>(QApplication::activeModalWidget())->reject(); });
            browse->click();
            next->click();
        });
        auto result = chooseExport(nullptr, temp.filePath("song.piano"));
        QVERIFY(result);
        QCOMPARE(observedFilters, QStringList{"Pianomania file (*.piano)"});
        QCOMPARE(observedSuffix, QString("piano"));
        QCOMPARE(result->destination, temp.filePath("renamed.piano"));
        QVERIFY(!QFileInfo::exists(result->destination));

        // Case-insensitive .PIANO must not append a duplicate .piano extension.
        QTimer::singleShot(0, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            auto* next = dialog->findChild<QPushButton*>("continueExport");
            next->click();
            auto* browse = dialog->findChild<QPushButton*>("chooseExportDestination");
            QTimer::singleShot(0, [&] {
                auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
                QVERIFY(picker);
                picker->selectFile(temp.filePath("UPPER.PIANO"));
                QMetaObject::invokeMethod(picker, "accept", Qt::DirectConnection);
            });
            browse->click();
            next->click();
        });
        auto upperResult = chooseExport(nullptr, temp.filePath("song.piano"));
        QVERIFY(upperResult);
        QCOMPARE(upperResult->destination, temp.filePath("UPPER.PIANO"));
    }

    // Test value: Protects existing packages when the final overwrite flow is cancelled.
    void cancelledOverwrite()
    {
        QTemporaryDir temp;
        const auto path = temp.filePath("existing.piano");
        QFile previous(path);
        QVERIFY(previous.open(QIODevice::WriteOnly));
        previous.write("previous package");
        previous.close();
        QStringList confirmFilters;
        QString confirmSuffix;
        QTimer::singleShot(0, [&] {
            auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget());
            auto* next = dialog->findChild<QPushButton*>("continueExport");
            next->click();
            QTimer::singleShot(0, [&] {
                auto* picker = qobject_cast<QFileDialog*>(QApplication::activeModalWidget());
                QVERIFY(picker);
                confirmFilters = picker->nameFilters();
                confirmSuffix = picker->defaultSuffix();
                picker->reject();
            });
            next->click();
            QVERIFY(dialog->isVisible());
            dialog->reject();
        });
        QVERIFY(!chooseExport(nullptr, path));
        QCOMPARE(confirmFilters, QStringList{"Pianomania file (*.piano)"});
        QCOMPARE(confirmSuffix, QString("piano"));
        QVERIFY(previous.open(QIODevice::ReadOnly));
        QCOMPARE(previous.readAll(), QByteArray("previous package"));
    }

    // Test value: Detects extension spoofing and corrupt images at the package cover input boundary.
    void validatesImageContent()
    {
        QTemporaryDir temp;
        const auto path = temp.filePath("image.jpg");
        QImage image(32, 18, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(path, "PNG"));
        QCOMPARE(readBackground(path).fileName, QString("cover.png"));
        QFile corrupt(path);
        QVERIFY(corrupt.open(QIODevice::WriteOnly | QIODevice::Truncate));
        corrupt.write("not an image");
        corrupt.close();
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, readBackground(path));
    }

    // Test value: Protects the painting Home shows behind each score: bundled paintings are named, chosen images are kept once.
    void storesExportBackground()
    {
        QTemporaryDir temp;
        const QString store = temp.filePath("composer_backgrounds");
        BackgroundSelection river = readBackground(":/composer/backgrounds/river.jpg");
        river.stockId = "river";
        QCOMPARE(storeBackground(river, store), QString("stock:river"));
        QVERIFY(!QFileInfo::exists(store));
        QCOMPARE(backgroundUrl("stock:river", store), QUrl("qrc:/composer/backgrounds/river.jpg"));

        QImage wide(3000, 1000, QImage::Format_RGB32);
        wide.fill(Qt::darkGreen);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(wide.save(&buffer, "PNG"));
        const BackgroundSelection chosen{bytes, "cover.png", {}};
        const QString tag = storeBackground(chosen, store);
        QVERIFY(tag.startsWith("custom:") && tag.endsWith(".jpg"));
        QCOMPARE(storeBackground(chosen, store), tag);
        QCOMPARE(QDir(store).entryList(QDir::Files).size(), 1);
        const QUrl url = backgroundUrl(tag, store);
        QVERIFY(url.isLocalFile());
        QCOMPARE(QImage(url.toLocalFile()).size(), QSize(2560, 853));

        QImage clear(64, 32, QImage::Format_ARGB32);
        clear.fill(Qt::transparent);
        QByteArray clearBytes;
        QBuffer clearBuffer(&clearBytes);
        QVERIFY(clearBuffer.open(QIODevice::WriteOnly));
        QVERIFY(clear.save(&clearBuffer, "PNG"));
        const QString clearTag = storeBackground({clearBytes, "cover.png", {}}, store);
        QVERIFY(clearTag.endsWith(".png"));
        QVERIFY(QImage(backgroundUrl(clearTag, store).toLocalFile()).hasAlphaChannel());

        QVERIFY_THROWS_EXCEPTION(std::runtime_error, storeBackground({"not an image", "cover.jpg", {}}, store));
    }

    // Test value: Detects a score tag naming no painting being shown as if it had none at the Home row boundary.
    void rejectsUnresolvableBackgroundTags()
    {
        QTemporaryDir temp;
        const QString store = temp.filePath("composer_backgrounds");
        QImage image(16, 9, QImage::Format_RGB32);
        image.fill(Qt::red);
        QByteArray bytes;
        QBuffer buffer(&bytes);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(image.save(&buffer, "JPG"));
        const QString tag = storeBackground({bytes, "cover.jpg", {}}, store);
        QVERIFY(backgroundUrl(tag, store).isLocalFile());
        QVERIFY(QFile::remove(QDir(store).filePath(tag.mid(int(qstrlen("custom:"))))));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, backgroundUrl(tag, store));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, backgroundUrl("stock:attic", store));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, backgroundUrl("custom:../score.jpg", store));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, backgroundUrl("river.jpg", store));
    }

    // Test value: Detects oversized artwork reaching decode at the bounded image input boundary.
    void rejectsOversizedDimensions()
    {
        QTemporaryDir temp;
        const auto path = temp.filePath("oversized.png");
        QImage image(8193, 1, QImage::Format_RGB32);
        image.fill(Qt::blue);
        QVERIFY(image.save(path));
        QVERIFY_THROWS_EXCEPTION(std::runtime_error, readBackground(path));
    }
};
int main(int argc, char** argv)
{
    QApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    QApplication application(argc, argv);
#ifdef Q_OS_WIN
    // The offscreen Qt adapter has no system font database on Windows.
    QFontDatabase::addApplicationFont(QDir(qEnvironmentVariable("WINDIR")).filePath("Fonts/segoeui.ttf"));
    application.setFont(QFont("Segoe UI", 10));
#endif
    BackgroundTest test;
    return QTest::qExec(&test, argc, argv);
}
#include "backgroundtest.moc"
