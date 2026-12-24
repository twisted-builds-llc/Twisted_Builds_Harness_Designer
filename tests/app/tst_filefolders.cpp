// SPDX-License-Identifier: GPL-3.0-or-later
#include "Autosave.h"
#include "ui/ExportOptionsDialog.h"
#include "ui/FileFolders.h"
#include "ui/MainWindow.h"
#include "ui/theme/Theme.h"

#include <QAction>
#include <QApplication>
#include <QDir>
#include <QFileDialog>
#include <QLineEdit>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>

using namespace tbh::app;
using namespace Qt::StringLiterals;

// #23: file dialogs start where the user last saved. #24: Ctrl+E exports the build package.
class TestFileFolders : public QObject
{
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QCoreApplication::setOrganizationName(u"tbh-tests"_s);
        QCoreApplication::setApplicationName(u"tst_filefolders"_s);
        // The dialogs are driven below, which only Qt's own can be.
        QCoreApplication::setAttribute(Qt::AA_DontUseNativeDialogs);
    }
    void init() { QSettings().clear(); }
    void cleanupTestCase() { QSettings().clear(); }

    void exportsRememberTheirFolder()
    {
        QTemporaryDir dir;
        QDir root(dir.path());
        for (const QString &name : {u"a"_s, u"b"_s, u"out"_s, u"gone"_s})
            QVERIFY(root.mkdir(name));
        const QString a = root.filePath(u"a/one.tbh"_s), b = root.filePath(u"b/two.tbh"_s);
        // Nothing remembered: beside the harness, or home for one without a file.
        QCOMPARE(fileFolders::exportFolder(a), root.filePath(u"a"_s));
        QCOMPARE(fileFolders::exportFolder({}), QDir::homePath());
        fileFolders::rememberExport(a, root.filePath(u"out"_s));
        QCOMPARE(fileFolders::exportFolder(a), root.filePath(u"out"_s));
        // Another harness is not sent to the first one's folder; an unsaved one is.
        QCOMPARE(fileFolders::exportFolder(b), root.filePath(u"b"_s));
        QCOMPARE(fileFolders::exportFolder({}), root.filePath(u"out"_s));
        // Both remembered, the latest choice for each.
        fileFolders::rememberExport(b, root.filePath(u"b"_s));
        fileFolders::rememberExport(a, root.filePath(u"gone"_s));
        QCOMPARE(fileFolders::exportFolder(a), root.filePath(u"gone"_s));
        QCOMPARE(fileFolders::exportFolder(b), root.filePath(u"b"_s));
        // A folder that is no longer there is passed over.
        QVERIFY(root.rmdir(u"gone"_s));
        QCOMPARE(fileFolders::exportFolder(a), root.filePath(u"a"_s));
        QCOMPARE(fileFolders::exportFolder({}), QDir::homePath());
        // The list does not grow without end: the oldest are forgotten.
        fileFolders::rememberExport(a, root.filePath(u"out"_s));
        for (int i = 0; i < 40; ++i)
            fileFolders::rememberExport(root.filePath(u"b/%1.tbh"_s.arg(i)), root.filePath(u"out"_s));
        QCOMPARE(fileFolders::exportFolder(root.filePath(u"b/39.tbh"_s)), root.filePath(u"out"_s));
        QCOMPARE(fileFolders::exportFolder(a), root.filePath(u"a"_s));
    }

    void harnessesRememberTheirFolder()
    {
        QTemporaryDir dir;
        QCOMPARE(fileFolders::harnessFolder(), QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
        fileFolders::rememberHarness(dir.filePath(u"x.tbh"_s));
        QCOMPARE(fileFolders::harnessFolder(), QDir(dir.path()).absolutePath());
    }

    // The whole way: Ctrl+E, the options, a folder picked in the save dialog; the second
    // time the dialog opens there.
    void exportShortcutAndFolder()
    {
        QDir(Autosave::recoveryDirectory()).removeRecursively();
        QTemporaryDir dir;
        Theme theme;
        MainWindow window(&theme);
        auto *action = window.findChild<QAction *>(u"exportBuildPackageAction"_s);
        QVERIFY(action);
        QCOMPARE(action->shortcut(), QKeySequence(Qt::CTRL | Qt::Key_E));
        for (const QAction *other : window.findChildren<QAction *>())
            QVERIFY2(other == action || !other->shortcuts().contains(action->shortcut()), qPrintable(other->text()));
        QStringList startedIn;
        QTimer driver;
        connect(&driver, &QTimer::timeout, this, [&] {
            QWidget *modal = QApplication::activeModalWidget();
            if (auto *options = qobject_cast<ExportOptionsDialog *>(modal)) {
                options->accept();
            } else if (auto *save = qobject_cast<QFileDialog *>(modal)) {
                startedIn << save->directory().absolutePath();
                if (startedIn.size() == 1) {
                    save->findChild<QLineEdit *>(u"fileNameEdit"_s)->setText(dir.filePath(u"first.pdf"_s));
                    QMetaObject::invokeMethod(save, "accept");
                } else {
                    save->reject();
                }
            }
        });
        driver.start(20);
        action->trigger();
        QVERIFY(QFile::exists(dir.filePath(u"first.pdf"_s)));
        action->trigger();
        QCOMPARE(startedIn.size(), 2);
        QCOMPARE(startedIn[1], QDir(dir.path()).absolutePath());
    }
};

QTEST_MAIN(TestFileFolders)
#include "tst_filefolders.moc"
