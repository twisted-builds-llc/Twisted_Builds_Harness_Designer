// SPDX-License-Identifier: GPL-3.0-or-later
#include "model/Contacts.h"
#include "model/FileParts.h"
#include "commands/HarnessCommands.h"
#include "ui/ShareCopyDialog.h"
#include "ui/FilePartsDialog.h"
#include "ui/MainWindow.h"

#include "Portable.h"

#include "Document.h"
#include "io/FileFormat.h"
#include "Autosave.h"
#include "Highlighter.h"
#include "Preferences.h"
#include "ui/RecoveryDialog.h"
#include "bom/BomView.h"
#include "bom/PinoutView.h"
#include "LibraryStore.h"
#include "SelectionModel.h"
#include "commands/EditOps.h"
#include "layout/LayoutScene.h"
#include "schematic/SchematicScene.h"
#include "ui/ExportOptionsDialog.h"
#include "ui/FileFolders.h"
#include "ui/HelpDialog.h"
#include "io/TbhFile.h"
#include "model/Assembly.h"
#include "ui/AssemblyDialogs.h"
#include "ui/DeviceDialog.h"
#include "ui/LibraryPanel.h"
#include "model/Queries.h"
#include "layout/LayoutView.h"
#include "schematic/SchematicView.h"
#include "schematic/SheetTabBar.h"
#include "ui/Format.h"
#include "ui/ProblemsPanel.h"
#include "ui/PageWindow.h"
#include "ui/PreferencesDialog.h"
#include "print/PdfExport.h"
#include "ui/properties/ConnectorPanel.h"
#include "ui/properties/CablePanel.h"
#include "ui/properties/PropertiesPanel.h"

#include <QAbstractItemView>
#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDate>
#include <QDir>
#include <QDockWidget>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileOpenEvent>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QRegularExpression>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QLocale>
#include <QMenuBar>
#include <QMessageBox>
#include <QPrintDialog>
#include <QPushButton>
#include <QPrinter>
#include <QPlainTextEdit>
#include <QPointer>
#include <QResizeEvent>
#include <QScreen>
#include <QSignalBlocker>
#include <QScrollArea>
#include <QSettings>
#include <QSplitter>
#include <QVBoxLayout>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>

#include <functional>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>

namespace tbh::app {

using namespace Qt::StringLiterals;

namespace {
QPageSize::PageSizeId storedPageSize(const Harness &harness); // last chosen for an export

constexpr auto kRecentFilesKey = "recentFiles";
constexpr int kMaxRecentFiles = 10;
constexpr auto kSplitViewKey = "view/split";
constexpr auto kSplitStackedKey = "view/splitStacked";
constexpr auto kWindowStateKey = "view/windowState";
constexpr auto kLibraryDockKey = "view/windowStateHasLibrary";
constexpr auto kPageWindowsGroup = "pageWindows";
constexpr MainWindow::Page kPages[] = {MainWindow::Page::Schematic, MainWindow::Page::Layout,
                                        MainWindow::Page::Pinouts, MainWindow::Page::Bom};

QString pageKey(MainWindow::Page page)
{
    switch (page) {
    case MainWindow::Page::Schematic:
        return QStringLiteral("schematic");
    case MainWindow::Page::Layout:
        return QStringLiteral("layout");
    case MainWindow::Page::Pinouts:
        return QStringLiteral("pinouts");
    case MainWindow::Page::Bom:
        return QStringLiteral("bom");
    }
    return {};
}

QScreen *screenNamed(const QString &name)
{
    for (QScreen *screen : QGuiApplication::screens()) {
        if (screen->name() == name)
            return screen;
    }
    return nullptr;
}
constexpr int kWindowStateVersion = 1;

QString fileFilter()
{
    return QCoreApplication::translate("tbh::app::MainWindow", "Harness files (*.%1)")
        .arg(io::kFileExtension);
}


} // namespace

MainWindow::MainWindow(Theme *theme, QWidget *parent)
    : QMainWindow(parent)
    , m_theme(theme)
    , m_document(new Document(this))
    , m_selection(new SelectionModel(m_document->model(), this))
{
    reloadLibraries(true);

    m_schematic = new SchematicView(m_document, m_selection, this);
    // The schematic editor page: sheet tabs over the canvas.
    m_schematicPage = new QWidget(this);
    auto *schematicLayout = new QVBoxLayout(m_schematicPage);
    schematicLayout->setContentsMargins(0, 0, 0, 0);
    schematicLayout->setSpacing(0);
    m_sheetTabs = new SheetTabBar(m_document, m_schematic->schematicScene(), m_schematicPage);
    schematicLayout->addWidget(m_sheetTabs);
    schematicLayout->addWidget(m_schematic, 1);
    m_layout = new LayoutEditor(m_document, m_selection, this);
    m_highlighter = new Highlighter(m_document->model(), m_selection, this);
    connect(m_highlighter, &Highlighter::changed, this, [this] {
        m_schematic->schematicScene()->setHighlight(m_highlighter->current());
        m_layout->view()->layoutScene()->setHighlight(m_highlighter->current());
    });
    m_tabs = new QTabWidget(this);
    m_tabs->setDocumentMode(true);
    m_tabs->addTab(m_schematicPage, tr("Schematic"));
    m_tabs->addTab(m_layout, tr("Layout"));
    m_pinouts = new PinoutView(m_document, m_selection, this);
    m_tabs->addTab(m_pinouts, tr("Pinouts"));
    connect(m_pinouts, &PinoutView::rowActivated, this,
            [this](const QString &itemId, const QString &pinId, const QString &wireId) {
                showEditor(m_schematic);
                m_schematic->showPin(itemId, pinId, wireId);
            });
    m_bom = new BomView(m_document, this);
    m_tabs->addTab(m_bom, tr("BOM"));
    connect(m_bom, &BomView::printCutListRequested, this, [this] { printSheets(PrintContent::CutList); });
    connect(m_bom, &BomView::exportCutListRequested, this, [this] { exportPdf(PrintContent::CutList); });
    connect(m_bom, &BomView::priceEdited, this, &MainWindow::savePrice);
    connect(m_bom, &BomView::wireActivated, this, [this](const QString &wireId) {
        Selection selection;
        selection.wires.insert(wireId);
        m_selection->setSelection(selection);
        showEditor(m_schematic);
    });
    auto *central = new QWidget(this);
    auto *centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    centralLayout->addWidget(createUnitsBar());
    centralLayout->addWidget(createPartsBar());
    centralLayout->addWidget(m_tabs, 1);
    setCentralWidget(central);
    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_splitter->setChildrenCollapsible(false);
    m_splitter->hide();
    m_lastCanvas = m_schematic;
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget *, QWidget *now) {
        if (now == m_schematic || m_schematicPage->isAncestorOf(now))
            m_lastCanvas = m_schematic;
        else if (m_layout->isAncestorOf(now))
            m_lastCanvas = m_layout->view();
    });

    createDocks();
    createMenus();

    connect(m_document, &Document::filePathChanged, this, &MainWindow::updateTitle);
    connect(m_document, &Document::modifiedChanged, this, &MainWindow::updateTitle);
    HarnessModel *model = m_document->model();
    connect(model, &HarnessModel::harnessReset, this, &MainWindow::refreshProjectTree);
    connect(model, &HarnessModel::infoChanged, this, &MainWindow::refreshProjectTree);
    connect(model, &HarnessModel::entityAdded, this, &MainWindow::refreshProjectTree);
    connect(model, &HarnessModel::entityRemoved, this, &MainWindow::refreshProjectTree);
    connect(model, &HarnessModel::entityChanged, this, [this](EntityKind kind) {
        if (kind != EntityKind::Wire)
            refreshProjectTree();
    });
    auto showMessage = [this](const QString &message) { statusBar()->showMessage(message, 5000); };
    connect(m_schematic, &SchematicView::statusMessage, this, showMessage);
    connect(m_layout->view(), &LayoutView::statusMessage, this, showMessage);
    connect(m_selection, &SelectionModel::selectionChanged, this, &MainWindow::showSelectionStatus);
    connect(m_selection, &SelectionModel::selectionChanged, this, &MainWindow::showSelectionInProject);
    // The selected wire's length follows edits, unless another message took its place.
    connect(m_document->undoStack(), &QUndoStack::indexChanged, this, [this] {
        if (!m_wireStatus.isEmpty() && statusBar()->currentMessage() == m_wireStatus)
            showSelectionStatus();
    });

    m_autosave = new Autosave(m_document, this);
    m_autosave->setIntervalMinutes(preferences::autosaveMinutes());
    m_autosaveStatus = new QLabel(this);
    m_autosaveStatus->setObjectName(QStringLiteral("autosaveStatus"));
    statusBar()->addPermanentWidget(m_autosaveStatus);
    connect(m_autosave, &Autosave::saved, this, [this](const QDateTime &when) {
        m_autosaveStatus->setText(tr("Autosaved %1").arg(QLocale().toString(when.time(), QLocale::ShortFormat)));
        m_autosaveStatus->setToolTip(tr("Unsaved changes are kept in a recovery file. If the application "
                                        "closes unexpectedly, File > Recover Unsaved Work opens them."));
    });
    connect(m_autosave, &Autosave::saveFailed, this, [this](const QString &error) {
        m_autosaveStatus->setText(tr("Autosave failed"));
        m_autosaveStatus->setToolTip(error);
        statusBar()->showMessage(tr("Autosave failed: %1. Save your work.").arg(error), 15000);
    });
    // Saved, new or opened: nothing unsaved is protected by the recovery file any more.
    connect(m_document, &Document::modifiedChanged, this, [this](bool modified) {
        if (!modified)
            m_autosaveStatus->clear();
    });
    QTimer::singleShot(0, this, [this] { offerRecovery(true); });
    qApp->installEventFilter(this);

    refreshProjectTree();
    updateTitle();
    statusBar()->showMessage(tr("Ready"));
    resize(1400, 860);
    restorePanels();
    // After the main window is up, so the page windows open over it.
    QTimer::singleShot(0, this, &MainWindow::restorePageWindows);
}

MainWindow::~MainWindow()
{
    m_panelsRestored = false; // the docks hide as they are deleted: nothing to do about it
    // Pages back home first: the main window owns them and deletes them with itself.
    for (Page page : kPages) {
        if (m_pageWindows[size_t(page)])
            returnPage(page, false);
    }
}

void MainWindow::restorePanels()
{
    const QByteArray state = QSettings().value(QLatin1String(kWindowStateKey)).toByteArray();
    if (!state.isEmpty())
        restoreState(state, kWindowStateVersion);
    // Saved by a version without the library's dock: that left it beside nothing.
    if (!state.isEmpty() && !QSettings().contains(QLatin1String(kLibraryDockKey))) {
        tabifyDockWidget(m_projectDock, m_libraryDock);
        m_libraryDock->hide();
    }
    if (preferences::alwaysShowPanels()) {
        for (QDockWidget *dock : findChildren<QDockWidget *>())
            if (dock != m_libraryDock) // opened to work in, not a panel to keep in sight
                dock->show();
    }
    m_panelsRestored = true;
    syncToolbars(); // the current tab decides which toolbar shows, not the saved state
}

void MainWindow::savePanels()
{
    QSettings().setValue(QLatin1String(kWindowStateKey), saveState(kWindowStateVersion));
    QSettings().setValue(QLatin1String(kLibraryDockKey), true);
}

bool MainWindow::layoutActive() const
{
    QWidget *page = activePage();
    if (page == m_splitter)
        return m_lastCanvas == m_layout->view();
    return page == m_layout;
}

QWidget *MainWindow::activePage() const
{
    for (const auto &window : m_pageWindows) {
        if (window && window->isActiveWindow())
            return window->page();
    }
    return m_tabs->currentWidget();
}

CanvasView *MainWindow::currentCanvas() const
{
    if (layoutActive())
        return m_layout->view();
    return m_schematic;
}

void MainWindow::showEditor(QWidget *editor)
{
    // In its own window: bring that window up.
    if (PageWindow *window = pageWindow(editor == m_layout ? Page::Layout : Page::Schematic)) {
        CanvasView *canvas = editor == m_layout ? static_cast<CanvasView *>(m_layout->view()) : m_schematic;
        window->raise();
        window->activateWindow();
        m_lastCanvas = canvas;
        canvas->setFocus();
        return;
    }
    if (m_splitAction->isChecked()) {
        m_tabs->setCurrentWidget(m_splitter);
        CanvasView *canvas = editor == m_layout ? static_cast<CanvasView *>(m_layout->view()) : m_schematic;
        m_lastCanvas = canvas;
        canvas->setFocus();
    } else {
        m_tabs->setCurrentWidget(editor == m_schematic ? m_schematicPage : editor);
    }
}

void MainWindow::setSplitView(bool on)
{
    if (on == (m_tabs->indexOf(m_splitter) >= 0))
        return;
    const bool editorShown = m_tabs->currentWidget() != m_bom && m_tabs->currentWidget() != m_pinouts;
    // Taken before the tabs change: removing a tab moves the current index.
    QWidget *activeEditor = layoutActive() ? static_cast<QWidget *>(m_layout) : m_schematic;
    if (on) {
        m_tabs->removeTab(m_tabs->indexOf(m_schematicPage));
        m_tabs->removeTab(m_tabs->indexOf(m_layout));
        m_splitter->addWidget(m_schematicPage);
        m_splitter->addWidget(m_layout);
        // Resizing the window keeps the split proportional.
        m_splitter->setStretchFactor(0, 1);
        m_splitter->setStretchFactor(1, 1);
        // The tab stack hid them; the splitter does not show hidden children itself.
        m_schematicPage->show();
        m_layout->show();
        m_tabs->insertTab(0, m_splitter, tr("Schematic + Layout"));
        equalizeSplit();
    } else {
        m_tabs->removeTab(m_tabs->indexOf(m_splitter));
        m_tabs->insertTab(0, m_schematicPage, tr("Schematic"));
        m_tabs->insertTab(1, m_layout, tr("Layout"));
    }
    m_lastCanvas = activeEditor == m_layout ? static_cast<CanvasView *>(m_layout->view()) : m_schematic;
    if (editorShown)
        showEditor(activeEditor);
    syncToolbars();
}

void MainWindow::setSplitStacked(bool stacked)
{
    m_splitter->setOrientation(stacked ? Qt::Vertical : Qt::Horizontal);
    equalizeSplit();
}

void MainWindow::equalizeSplit()
{
    // Deferred: the splitter only has its real size once the tab is laid out; proportional
    // sizes set before that drift as the layout editor's size hint takes the extra space.
    QTimer::singleShot(0, m_splitter, [splitter = m_splitter] {
        const int total = splitter->orientation() == Qt::Horizontal ? splitter->width() : splitter->height();
        splitter->setSizes({total / 2, total - total / 2});
    });
}

void MainWindow::styleButtons()
{
    const QPalette palette = QApplication::palette();
    // Toolbar buttons: a neutral outline (between text and background, visible in both themes);
    // the active tool gets the accent color.
    QColor outline = palette.color(QPalette::ButtonText);
    outline.setAlphaF(0.35);
    const QString toolbar =
        QStringLiteral("QToolButton { border: 1px solid %1; border-radius: 4px; padding: 2px 8px; margin: 2px 1px; }"
                       "QToolButton:hover { background: %2; }"
                       "QToolButton:checked { background: %2; border-color: %3; }")
            .arg(outline.name(QColor::HexArgb), palette.color(QPalette::Button).name(),
                 palette.color(QPalette::Highlight).name());
    for (QToolBar *bar : {m_schematicBar, m_layoutBar})
        bar->setStyleSheet(toolbar);
    // Split view: outlined in the accent color, filled with it while split view is on.
    m_splitButton->setStyleSheet(
        QStringLiteral("QToolButton { color: %1; border: 1px solid %2; border-radius: 4px; padding: 2px 10px;"
                       " margin: 2px; }"
                       "QToolButton:hover { background: %3; }"
                       "QToolButton:checked { background: %2; color: %4; }"
                       "QToolButton:disabled { color: %5; border-color: %5; background: transparent; }")
            .arg(palette.color(QPalette::ButtonText).name(), palette.color(QPalette::Highlight).name(),
                 palette.color(QPalette::Button).name(), palette.color(QPalette::HighlightedText).name(),
                 palette.color(QPalette::Disabled, QPalette::ButtonText).name()));
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::PaletteChange && m_layoutBar) // built last
        styleButtons();
}

void MainWindow::syncToolbars()
{
    // Split view shows both editors, so it shows both toolbars. A toolbar that went with its
    // editor into a page window always shows there.
    QWidget *tab = m_tabs->currentWidget();
    const bool split = tab == m_splitter;
    m_schematicBar->setVisible(m_schematicBar->parentWidget() != this || split || tab != m_layout);
    m_layoutBar->setVisible(m_layoutBar->parentWidget() != this || split || tab == m_layout);
}

QWidget *MainWindow::pageWidget(Page page) const
{
    switch (page) {
    case Page::Schematic:
        return m_schematicPage;
    case Page::Layout:
        return m_layout;
    case Page::Pinouts:
        return m_pinouts;
    case Page::Bom:
        return m_bom;
    }
    return nullptr;
}

QString MainWindow::pageTitle(Page page) const
{
    switch (page) {
    case Page::Schematic:
        return tr("Schematic");
    case Page::Layout:
        return tr("Layout");
    case Page::Pinouts:
        return tr("Pinouts");
    case Page::Bom:
        return tr("BOM");
    }
    return {};
}

void MainWindow::insertPageTab(Page page)
{
    // Tabs keep their order: (split view,) Schematic, Layout, Pinouts, BOM.
    int index = m_tabs->indexOf(m_splitter) >= 0 ? 1 : 0;
    for (Page before : kPages) {
        if (before == page)
            break;
        if (m_tabs->indexOf(pageWidget(before)) >= 0)
            ++index;
    }
    m_tabs->insertTab(index, pageWidget(page), pageTitle(page));
}

void MainWindow::setPageInOwnWindow(Page page, bool own)
{
    const size_t i = size_t(page);
    if (own == bool(m_pageWindows[i]))
        return;
    if (!own) {
        returnPage(page, true);
        return;
    }
    QWidget *widget = pageWidget(page);
    // Split view needs both editors in this window.
    if ((page == Page::Schematic || page == Page::Layout) && m_splitAction->isChecked())
        m_splitAction->setChecked(false);
    m_tabs->removeTab(m_tabs->indexOf(widget));

    auto window = std::make_unique<PageWindow>(widget);
    window->setObjectName(pageKey(page) + QStringLiteral("Window"));
#ifdef Q_OS_MACOS
    // One global menu bar: the window gets the actions so their shortcuts work in it.
    std::function<void(QMenu *)> addMenuActions = [&](QMenu *menu) {
        for (QAction *action : menu->actions()) {
            if (action->menu())
                addMenuActions(action->menu());
            else
                window->addAction(action);
        }
    };
    for (QAction *menu : menuBar()->actions()) {
        if (menu->menu())
            addMenuActions(menu->menu());
    }
#else
    // The same menus as the main window, so menus and their shortcuts work there too.
    window->menuBar()->addActions(menuBar()->actions());
#endif
    // The editor's toolbar goes with it.
    if (QToolBar *bar = page == Page::Schematic ? m_schematicBar : page == Page::Layout ? m_layoutBar : nullptr) {
        removeToolBar(bar);
        window->addToolBar(bar);
        bar->show();
    }
    if (page == Page::Bom)
        m_bom->setTextSizeSetting(BomView::TextSizeSetting::OwnWindow);
    else if (page == Page::Pinouts)
        m_pinouts->setOwnWindow(true);
    connect(window.get(), &PageWindow::closeRequested, this, [this, page] {
        QSettings().setValue(u"%1/%2/open"_s.arg(QLatin1String(kPageWindowsGroup), pageKey(page)), false);
        returnPage(page, true);
    });

    // Where it was last time; else on another screen than this window if there is one.
    const QByteArray geometry =
        QSettings().value(u"%1/%2/geometry"_s.arg(QLatin1String(kPageWindowsGroup), pageKey(page))).toByteArray();
    if (geometry.isEmpty() || !window->restoreGeometry(geometry)) {
        QScreen *target = screen();
        for (QScreen *other : QGuiApplication::screens()) {
            if (other != screen()) {
                target = other;
                break;
            }
        }
        const QRect area = target->availableGeometry();
        QRect frame(QPoint(), QSize(1100, 750).boundedTo(area.size()));
        frame.moveCenter(area.center());
        window->setGeometry(frame);
    }
    window->show();
    m_pageWindows[i] = std::move(window);

    m_splitAction->setEnabled(!m_pageWindows[size_t(Page::Schematic)] && !m_pageWindows[size_t(Page::Layout)]);
    {
        const QSignalBlocker blocker(m_pageActions[i]);
        m_pageActions[i]->setChecked(true);
    }
    syncToolbars();
    updateTitle();
}

void MainWindow::returnPage(Page page, bool deferDelete)
{
    const size_t i = size_t(page);
    std::unique_ptr<PageWindow> window = std::move(m_pageWindows[i]);
    if (!window)
        return;
    QSettings settings;
    const QString key = u"%1/%2/"_s.arg(QLatin1String(kPageWindowsGroup), pageKey(page));
    settings.setValue(key + u"geometry"_s, window->saveGeometry());
    settings.setValue(key + u"screen"_s, window->screen()->name());

    if (page == Page::Schematic) {
        window->removeToolBar(m_schematicBar);
        if (m_layoutBar->parentWidget() == this)
            insertToolBar(m_layoutBar, m_schematicBar);
        else
            addToolBar(m_schematicBar);
    } else if (page == Page::Layout) {
        window->removeToolBar(m_layoutBar);
        addToolBar(m_layoutBar);
    }
    QWidget *widget = window->takePage();
    widget->setParent(this);
    insertPageTab(page);
    m_tabs->setCurrentWidget(widget);
    if (page == Page::Bom)
        m_bom->setTextSizeSetting(BomView::TextSizeSetting::MainWindow);
    else if (page == Page::Pinouts)
        m_pinouts->setOwnWindow(false);
    window->hide();
    if (deferDelete)
        window.release()->deleteLater();
    else
        window.reset();

    m_splitAction->setEnabled(!m_pageWindows[size_t(Page::Schematic)] && !m_pageWindows[size_t(Page::Layout)]);
    {
        const QSignalBlocker blocker(m_pageActions[i]);
        m_pageActions[i]->setChecked(false);
    }
    syncToolbars();
}

void MainWindow::rebuildWindowMenu()
{
    // Per-window submenus are rebuilt each time: screens come and go.
    for (QAction *action : m_windowMenu->actions()) {
        if (action->property("pageWindowEntry").toBool()) {
            m_windowMenu->removeAction(action);
            // A submenu owns its menu action.
            if (QMenu *menu = action->menu())
                menu->deleteLater();
            else
                action->deleteLater();
        }
    }
    const QList<QScreen *> screens = QGuiApplication::screens();
    for (Page page : kPages) {
        PageWindow *window = pageWindow(page);
        if (!window)
            continue;
        QMenu *menu = new QMenu(tr("%1 Window").arg(pageTitle(page)), m_windowMenu);
        menu->menuAction()->setProperty("pageWindowEntry", true);
        m_windowMenu->addMenu(menu);
        for (int s = 0; s < screens.size(); ++s) {
            QScreen *screen = screens[s];
            const QString name = screen->model().trimmed().isEmpty() ? screen->name() : screen->model().trimmed();
            QAction *move = menu->addAction(tr("Screen %1: %2 (%3 \u00d7 %4)")
                                                .arg(s + 1)
                                                .arg(name)
                                                .arg(screen->size().width())
                                                .arg(screen->size().height()));
            move->setCheckable(true);
            move->setChecked(window->screen() == screen);
            connect(move, &QAction::triggered, window, [window, screen = QPointer<QScreen>(screen)] {
                if (screen)
                    window->moveToScreen(screen);
            });
        }
        menu->addSeparator();
        // Not the window's own F11 action: that one must stay out of menus every window shares.
        QAction *full = menu->addAction(tr("&Full Screen (F11)"));
        full->setCheckable(true);
        full->setChecked(window->isFullScreenMode());
        connect(full, &QAction::triggered, window, &PageWindow::setFullScreenMode);
        QAction *back = menu->addAction(tr("&Back to Main Window"));
        connect(back, &QAction::triggered, this, [this, page] { setPageInOwnWindow(page, false); });
    }
}

void MainWindow::savePageWindows()
{
    QSettings settings;
    for (Page page : kPages) {
        const QString key = u"%1/%2/"_s.arg(QLatin1String(kPageWindowsGroup), pageKey(page));
        PageWindow *window = pageWindow(page);
        settings.setValue(key + u"open"_s, window != nullptr);
        if (window) {
            settings.setValue(key + u"geometry"_s, window->saveGeometry());
            settings.setValue(key + u"screen"_s, window->screen()->name());
            settings.setValue(key + u"fullScreen"_s, window->isFullScreenMode());
        }
    }
}

void MainWindow::restorePageWindows()
{
    QSettings settings;
    for (Page page : kPages) {
        const QString key = u"%1/%2/"_s.arg(QLatin1String(kPageWindowsGroup), pageKey(page));
        // A window whose screen is gone stays a tab rather than turning up somewhere odd.
        if (!settings.value(key + u"open"_s, false).toBool() || !screenNamed(settings.value(key + u"screen"_s).toString()))
            continue;
        setPageInOwnWindow(page, true);
        if (settings.value(key + u"fullScreen"_s, false).toBool())
            pageWindow(page)->setFullScreenMode(true);
    }
}

void MainWindow::createDocks()
{
    setCorner(Qt::BottomLeftCorner, Qt::LeftDockWidgetArea);
    setCorner(Qt::BottomRightCorner, Qt::RightDockWidgetArea);

    m_projectTree = new QTreeWidget(this);
    m_projectTree->setHeaderHidden(true);
    m_projectTree->setAccessibleName(tr("Project contents"));
    // Double-click, or Enter, on a connector.
    connect(m_projectTree, &QTreeWidget::itemActivated, this, [this](QTreeWidgetItem *item) {
        const QString connectorId = item->data(0, Qt::UserRole).toString();
        if (connectorId.isEmpty())
            return;
        showEditor(m_schematic);
        m_schematic->showConnector(connectorId);
        m_schematic->setFocus();
    });
    auto *projectDock = new QDockWidget(tr("Project"), this);
    projectDock->setObjectName(QStringLiteral("projectDock"));
    projectDock->setWidget(m_projectTree);
    addDockWidget(Qt::LeftDockWidgetArea, projectDock);

    m_libraryDock = new QDockWidget(tr("Parts Library"), this);
    m_libraryDock->setObjectName(QStringLiteral("libraryDock"));
    m_projectDock = projectDock;
    addDockWidget(Qt::LeftDockWidgetArea, m_libraryDock);
    tabifyDockWidget(m_projectDock, m_libraryDock);
    m_libraryDock->hide();
    connect(m_libraryDock, &QDockWidget::visibilityChanged, this, [this](bool visible) {
        if (visible)
            createLibraryPanel(); // shown from the View menu, or as at the last close
    });
    connect(m_libraryDock->toggleViewAction(), &QAction::toggled, this, [this](bool shown) {
        if (!m_panelsRestored || m_libraryDock->isFloating())
            return;
        if (!shown) {
            libraryDockLeft();
        } else if (m_projectDock->width() < width() * 2 / 5) {
            QTimer::singleShot(0, this, [this] { // once it is laid out
                if (!m_libraryDock->isHidden() && !m_libraryDock->isFloating())
                    resizeDocks({m_libraryDock}, {width() * 2 / 5}, Qt::Horizontal);
            });
        }
    });
    connect(m_libraryDock, &QDockWidget::topLevelChanged, this, [this](bool floating) {
        if (!m_panelsRestored || !floating)
            return;
        libraryDockLeft();
        // By its button; one being dragged out keeps its size.
        if (QApplication::mouseButtons() == Qt::NoButton)
            m_libraryDock->resize(m_libraryDock->size().expandedTo(QSize(1000, 600)));
    });

    auto *properties = new PropertiesPanel(m_document, m_selection, this);
    m_properties = properties;
    connect(properties->connectorPanel(), &ConnectorPanel::displayChangeRequested, m_schematic,
            &SchematicView::setConnectorDisplay);
    connect(properties->connectorPanel(), &ConnectorPanel::shownPinsRequested, m_schematic,
            [this](const QString &connectorId, const QStringList &pinIds, bool allPins) {
                m_schematic->setShownPins(connectorId, allPins ? std::nullopt : std::optional(pinIds));
            });
    properties->connectorPanel()->setSchematicSheet(m_schematic->schematicScene()->currentSheet());
    connect(m_schematic->schematicScene(), &SchematicScene::currentSheetChanged, properties->connectorPanel(),
            &ConnectorPanel::setSchematicSheet);
    connect(properties->cablePanel(), &CablePanel::addShieldRequested, m_schematic, &SchematicView::addShieldWire);
    auto *scroll = new QScrollArea(this);
    scroll->setWidget(properties);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto *propertiesDock = new QDockWidget(tr("Properties"), this);
    propertiesDock->setObjectName(QStringLiteral("propertiesDock"));
    propertiesDock->setWidget(scroll);
    propertiesDock->setMinimumWidth(360);
    addDockWidget(Qt::RightDockWidgetArea, propertiesDock);

    auto *problems = new ProblemsPanel(m_document, this);
    m_problems = problems;
    problems->setAccessibleName(tr("Problems"));
    auto *problemsDock = new QDockWidget(tr("Problems"), this);
    problemsDock->setObjectName(QStringLiteral("problemsDock"));
    problemsDock->setWidget(problems);
    addDockWidget(Qt::BottomDockWidgetArea, problemsDock);
    resizeDocks({problemsDock}, {120}, Qt::Vertical);
    connect(problems, &ProblemsPanel::countChanged, problemsDock, [problemsDock](int count) {
        problemsDock->setWindowTitle(count ? tr("Problems (%1)").arg(count) : tr("Problems"));
    });
    connect(problems, &ProblemsPanel::problemActivated, this,
            [this](calc::Problem::Kind kind, const QString &id) {
                Selection selection;
                if (kind == calc::Problem::Kind::PartMismatch) {
                    if (m_document->model()->find<Connector>(id))
                        selection.connectors.insert(id);
                    else
                        selection.freeEnds.insert(id);
                    showEditor(m_schematic);
                } else if (kind == calc::Problem::Kind::UnroutedWire
                    || kind == calc::Problem::Kind::DuplicateCircuitId || kind == calc::Problem::Kind::TooManyIdents
                    || kind == calc::Problem::Kind::SuppliedTooShort || kind == calc::Problem::Kind::SuppliedSlack) {
                    selection.wires.insert(id);
                    showEditor(m_schematic);
                } else if (kind == calc::Problem::Kind::IncompletePremade) {
                    if (m_document->model()->find<Connector>(id))
                        selection.connectors.insert(id);
                    else
                        selection.wires.insert(id);
                    showEditor(m_schematic);
                } else if (kind == calc::Problem::Kind::DuplicateLabel) {
                    if (m_document->model()->find<Connector>(id))
                        selection.connectors.insert(id);
                    else
                        selection.splices.insert(id);
                    showEditor(m_schematic);
                } else if (kind == calc::Problem::Kind::SpliceCoveringFit) {
                    selection.splices.insert(id);
                    showEditor(m_schematic);
                } else if (kind == calc::Problem::Kind::ConnectorNotInLayout) {
                    selection.connectors.insert(id);
                    showEditor(m_layout);
                } else if (kind == calc::Problem::Kind::CableSplit
                           || kind == calc::Problem::Kind::CableWithoutDiameter
                           || kind == calc::Problem::Kind::ShieldNotConnected
                           || kind == calc::Problem::Kind::CoaxMismatch) {
                    selection.cables.insert(id);
                    showEditor(m_schematic);
                } else {
                    selection.layoutSegments.insert(id);
                    showEditor(m_layout);
                }
                m_selection->setSelection(selection);
            });
}

void MainWindow::createMenus()
{
    QMenu *file = menuBar()->addMenu(tr("&File"));
    file->addAction(tr("&New"), QKeySequence::New, this, &MainWindow::newFile);
    file->addAction(tr("&Open..."), QKeySequence::Open, this, &MainWindow::openWithDialog);
    m_recentMenu = file->addMenu(tr("Open &Recent"));
    rebuildRecentMenu();
    file->addSeparator();
    file->addAction(tr("&Save"), QKeySequence::Save, this, &MainWindow::save);
    file->addAction(tr("Save &As..."), QKeySequence::SaveAs, this, &MainWindow::saveAs);
    QAction *shareCopy = file->addAction(tr("Save Copy for S&haring..."), this, &MainWindow::saveSharedCopy);
    shareCopy->setObjectName(QStringLiteral("saveSharedCopyAction"));
    shareCopy->setStatusTip(tr("Save a separate file to send to someone, choosing whether it has prices, notes and more"));
    file->addSeparator();
    file->addAction(tr("&Export BOM (CSV)..."), this, [this] { m_bom->exportCsv(); });
    QAction *exportPackage = file->addAction(tr("Export Build Package (&PDF)..."), QKeySequence(Qt::CTRL | Qt::Key_E), this,
                                             [this] { exportPdf(PrintContent::BuildPackage); });
    exportPackage->setObjectName(QStringLiteral("exportBuildPackageAction"));
    file->addAction(tr("Export &Cut List (PDF)..."), this, [this] { exportPdf(PrintContent::CutList); });
    QAction *exportSheet = file->addAction(tr("E&xport Current Sheet (PDF)..."), this,
                                           [this] { exportCurrentSheet(currentSheetKind()); });
    exportSheet->setObjectName(QStringLiteral("exportCurrentSheetAction"));
    exportSheet->setStatusTip(tr("Export the layout or the schematic sheet on screen alone"));
    file->addSeparator();
    file->addAction(tr("P&rint Build Package..."), QKeySequence::Print, this,
                    [this] { printSheets(PrintContent::BuildPackage); });
    file->addAction(tr("Print Cut &List..."), this, [this] { printSheets(PrintContent::CutList); });
    QAction *printSheet = file->addAction(tr("Print Curren&t Sheet..."), this,
                                          [this] { printCurrentSheet(currentSheetKind()); });
    printSheet->setObjectName(QStringLiteral("printCurrentSheetAction"));
    // The same on each view's right-click menu, for that view.
    for (CanvasView *view : {static_cast<CanvasView *>(m_schematic), static_cast<CanvasView *>(m_layout->view())}) {
        const auto only = view == m_schematic ? PdfExportOptions::Only::Schematic : PdfExportOptions::Only::Layout;
        auto *exportHere = new QAction(tr("Export This Sheet (PDF)..."), view);
        connect(exportHere, &QAction::triggered, this, [this, only] { exportCurrentSheet(only); });
        auto *printHere = new QAction(tr("Print This Sheet..."), view);
        connect(printHere, &QAction::triggered, this, [this, only] { printCurrentSheet(only); });
        view->setSheetActions({exportHere, printHere});
    }
    file->addSeparator();
    file->addAction(tr("Recover &Unsaved Work..."), this, [this] { offerRecovery(false); });
    QAction *reload = file->addAction(tr("Reload Parts Li&braries"), this, [this] {
        reloadLibraries();
        const int count = int(m_libraries.sources.size());
        statusBar()->showMessage(count == 1 ? tr("Parts library read again")
                                            : tr("%1 parts libraries read again").arg(count),
                                 4000);
    });
    reload->setObjectName(u"reloadLibrariesAction"_s);
    reload->setStatusTip(tr("Read the parts library folders again, e.g. after a teammate's change or a git pull"));
    file->addSeparator();
    file->addAction(tr("&Quit"), QKeySequence(Qt::CTRL | Qt::Key_Q), this, &QWidget::close);

    SchematicView *view = m_schematic;
    LayoutView *layout = m_layout->view();
    QMenu *edit = menuBar()->addMenu(tr("&Edit"));
    QAction *undo = m_document->undoStack()->createUndoAction(this, tr("&Undo"));
    undo->setShortcut(QKeySequence::Undo);
    QAction *redo = m_document->undoStack()->createRedoAction(this, tr("&Redo"));
    QList<QKeySequence> redoKeys = QKeySequence::keyBindings(QKeySequence::Redo);
    if (const QKeySequence ctrlY(Qt::CTRL | Qt::Key_Y); !redoKeys.contains(ctrlY))
        redoKeys << ctrlY; // not standard on Linux, but what many expect
    redo->setShortcuts(redoKeys);
    edit->addAction(undo);
    edit->addAction(redo);
    edit->addSeparator();
    // Canvas actions: shortcuts only fire while an editor canvas has focus, so they never
    // steal keys (Delete, Ctrl+C...) from text fields and tables in the panels. From the
    // menu they act on the editor of the current tab (in split view, the one last focused);
    // `onLayout` may be empty.
    auto canvasAction = [&](QMenu *menu, const QString &text, const QKeySequence &key,
                            std::function<void()> onSchematic, std::function<void()> onLayout) {
        QAction *action = menu->addAction(text);
        action->setShortcut(key);
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        view->addAction(action);
        if (onLayout)
            layout->addAction(action);
        connect(action, &QAction::triggered, this, [this, onSchematic, onLayout] {
            if (!layoutActive())
                onSchematic();
            else if (onLayout)
                onLayout();
        });
        return action;
    };
    canvasAction(edit, tr("&Copy"), QKeySequence::Copy, [view] { view->copySelection(); }, {});
    canvasAction(edit, tr("&Paste"), QKeySequence::Paste, [view] { view->paste(); }, {});
    canvasAction(edit, tr("D&uplicate"), QKeySequence(Qt::CTRL | Qt::Key_D), [view] { view->duplicateSelection(); },
                 {});
    QAction *saveAssembly = edit->addAction(tr("Save Selection as Asse&mbly..."), this,
                                            &MainWindow::saveSelectionAsAssembly);
    saveAssembly->setStatusTip(tr("Save the selected connectors and the wires between them to insert in other drawings"));
    QAction *savePremade = edit->addAction(tr("Save Selection as Pre-made &Part..."), this, &MainWindow::saveSelectionAsPremade);
    savePremade->setStatusTip(tr("Save the selection as a pigtail or patch cord bought ready-made under one part number"));
    QAction *saveDevice = edit->addAction(tr("Add Selection to Connector Librar&y..."), this, &MainWindow::saveSelectionAsDevice);
    saveDevice->setStatusTip(tr("Save the selected connectors, with their pinouts, to add with Place > Connector Library"));
    connect(view, &SchematicView::saveAsAssemblyRequested, this, &MainWindow::saveSelectionAsAssembly);
    connect(view, &SchematicView::saveAsDeviceRequested, this, &MainWindow::saveSelectionAsDevice);
    QAction *del = canvasAction(edit, tr("&Delete"), QKeySequence::Delete, [view] { view->deleteSelection(); },
                                [layout] { layout->deleteSelection(); });
    del->setShortcuts({QKeySequence::Delete, QKeySequence(Qt::Key_Backspace)});
    canvasAction(edit, tr("Re&name"), QKeySequence(Qt::Key_F2), [view] { view->renameSelection(); }, {});
    canvasAction(edit, tr("Select &All"), QKeySequence::SelectAll, [view] { view->selectAll(); },
                 [layout] { layout->selectAll(); });
    edit->addSeparator();
    edit->addAction(tr("&Find Connector or Pin..."), QKeySequence::Find, this, [this] {
        showEditor(m_schematic);
        m_find->setFocus();
        m_find->selectAll();
    });
    edit->addSeparator();
    QMenu *units = edit->addMenu(tr("Convert &Units"));
    units->menuAction()->setStatusTip(tr("Show and enter every length of this harness in other units"));
    auto *unitGroup = new QActionGroup(units);
    const std::pair<Units, QString> unitChoices[] = {{Units::Inches, tr("&Inches")},
                                                     {Units::Millimeters, tr("&Millimeters")},
                                                     {Units::Centimeters, tr("&Centimeters")}};
    for (const auto &[unit, text] : unitChoices) {
        QAction *action = units->addAction(text, this, [this, unit] { convertUnits(unit); });
        action->setCheckable(true);
        action->setData(int(unit));
        unitGroup->addAction(action);
    }
    connect(units, &QMenu::aboutToShow, this, [this, unitGroup] {
        for (QAction *action : unitGroup->actions())
            action->setChecked(action->data().toInt() == int(m_document->model()->harness().info.units));
    });
    edit->addAction(tr("Parts &Library..."), this, &MainWindow::editLibrary);
    QAction *harnessParts = edit->addAction(tr("Parts in This &Harness..."), this, &MainWindow::showFileParts);
    harnessParts->setObjectName(QStringLiteral("filePartsAction"));
    harnessParts->setStatusTip(tr("Compare the parts in this file with your library, and take them into it"));
    QAction *preferences = edit->addAction(tr("&Preferences..."), QKeySequence(Qt::CTRL | Qt::Key_Comma), this,
                                           [this] {
                                               PreferencesDialog dialog(this, &m_document->model()->library());
                                               const int maxIdents = preferences::maxIdents();
                                               if (dialog.exec() == QDialog::Accepted) {
                                                   m_document->maxIdentsChanged(maxIdents);
                                                   m_autosave->setIntervalMinutes(preferences::autosaveMinutes());
                                                   if (dialog.librariesChanged()) {
                                                       settleLibraryEdits(false); // to the library they are from
                                                       reloadLibraries();
                                                   } else {
                                                       refreshLibraryPanel(); // currency, units
                                                   }
                                                   m_document->partWarnings()->refresh();
                                                   m_bom->applyPreferences();
                                                   m_pinouts->applyPreferences();
                                                   m_layout->view()->layoutScene()->refreshCaptions(); // slack limits
                                                   m_layout->view()->refreshPage(); // title block
                                                   if (m_problems)
                                                       m_problems->refresh();
                                               }
                                           });
    preferences->setMenuRole(QAction::PreferencesRole);

    // Tools of one editor: shortcuts bound to that editor only, so both can use V/W.
    auto toolAction = [this](QWidget *owner, QActionGroup *group, const QString &text, const QKeySequence &key,
                             const QString &tip, std::function<void()> slot) {
        QAction *action = new QAction(text, this);
        action->setShortcut(key);
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        action->setToolTip(tip);
        if (group) {
            action->setCheckable(true);
            group->addAction(action);
        }
        owner->addAction(action);
        connect(action, &QAction::triggered, this, slot);
        return action;
    };

    QMenu *place = menuBar()->addMenu(tr("&Place"));
    auto *schematicTools = new QActionGroup(this);
    QAction *selectTool = toolAction(view, schematicTools, tr("Select"), QKeySequence(Qt::Key_V),
                                     tr("Select and move items; drag from a pin to draw a wire, or "
                                        "drag a selected wire's end to re-attach it (V)"),
                                     [view] { view->setTool(SchematicView::Tool::Select); });
    QAction *wireTool = toolAction(view, schematicTools, tr("Wire"), QKeySequence(Qt::Key_W),
                                   tr("Draw wires from pins, splices, flying leads or eyelets (W)"),
                                   [view] { view->setTool(SchematicView::Tool::Wire); });
    selectTool->setChecked(true);
    QAction *addConnector = toolAction(view, nullptr, tr("Add Connector"), QKeySequence(Qt::Key_C),
                                       tr("Add a connector (C)"), [view] { view->addConnector(); });
    QAction *addDevice = toolAction(view, nullptr, tr("Connector Library..."), QKeySequence(Qt::Key_D),
                                    tr("Add the plugs of an engine ECU, power box, dash or other device, with the "
                                       "maker's pinout (D)"),
                                    [this] { addBuiltInConnector(); });
    QAction *addRfConnector = toolAction(view, nullptr, tr("Add RF Connector"), QKeySequence(),
                                         tr("Add a connector for coax, such as an SMA or BNC: a center contact and a "
                                            "shell the shield lands on"),
                                         [view] { view->addRfConnector(); });
    QAction *addSplice = toolAction(view, nullptr, tr("Add Splice"), QKeySequence(Qt::Key_S),
                                    tr("Add a splice (S)"), [view] { view->addSplice(); });
    QAction *addFlyingLead = toolAction(view, nullptr, tr("Add Flying Lead"), QKeySequence(Qt::Key_F),
                                        tr("Add a flying lead; drag from its lead to wire it (F)"),
                                        [view] { view->addFreeEnd(FreeEndKind::FlyingLead); });
    QAction *addEyelet = toolAction(view, nullptr, tr("Add Eyelet"), QKeySequence(Qt::Key_E),
                                    tr("Add an eyelet; drag from its lead to wire it (E)"),
                                    [view] { view->addFreeEnd(FreeEndKind::Eyelet); });
    QAction *addGround = toolAction(view, nullptr, tr("Add Ground"), QKeySequence(Qt::Key_G),
                                    tr("Add a ground eyelet drawn with the ground symbol; set the symbol of "
                                       "any splice or free end in its properties (G)"),
                                    [view] { view->addFreeEnd(FreeEndKind::Eyelet, SchematicSymbol::Ground,
                                                              QStringLiteral("GND")); });
    auto *layoutTools = new QActionGroup(this);
    QAction *layoutSelect = toolAction(layout, layoutTools, tr("Select"), QKeySequence(Qt::Key_V),
                                       tr("Select and move layout points; double-click a segment to "
                                          "type its length (V)"),
                                       [layout] { layout->setTool(LayoutView::Tool::Select); });
    QAction *segmentTool = toolAction(layout, layoutTools, tr("Segment"), QKeySequence(Qt::Key_W),
                                      tr("Drag from a point to another point, or to empty space, to add "
                                         "a segment (W)"),
                                      [layout] { layout->setTool(LayoutView::Tool::Segment); });
    layoutSelect->setChecked(true);
    QAction *addBranch = toolAction(layout, nullptr, tr("Add Branch Point"), QKeySequence(Qt::Key_B),
                                    tr("Add a branch point (B)"), [layout] { layout->addBranchPoint(); });
    place->addSection(tr("Schematic"));
    QAction *addSchematicNote = toolAction(view, nullptr, tr("Add Note"), QKeySequence(Qt::Key_N),
                                           tr("Add a text note to the schematic (N)"), [view] { view->addNote(); });
    QAction *addOutline = toolAction(view, nullptr, tr("Add Outline"), QKeySequence(Qt::Key_O),
                                     tr("Draw a dashed outline around the selected items, e.g. the connectors "
                                        "of one assembly; dragging its edge moves everything inside (O)"),
                                     [view] { view->addOutline(); });
    place->addActions({addConnector, addDevice, addRfConnector, addSplice, addFlyingLead, addEyelet, addGround, addSchematicNote, addOutline,
                       selectTool, wireTool});
    QAction *insertAssemblyAction = place->addAction(tr("&Insert Assembly..."), this, &MainWindow::insertAssembly);
    insertAssemblyAction->setStatusTip(tr("Insert a copy of a saved assembly, or of another harness file, on this sheet"));
    QMenu *existing = place->addMenu(tr("Add E&xisting Item to Sheet"));
    existing->setToolTip(tr("Show a connector, splice or free end from another sheet on this one: the same item, not a copy"));
    connect(existing, &QMenu::aboutToShow, view, [view, existing] {
        existing->clear();
        view->addExistingItemActions(existing);
    });
    place->addSection(tr("Layout"));
    QAction *addNote = toolAction(layout, nullptr, tr("Add Note"), QKeySequence(Qt::Key_N),
                                  tr("Add a text note to the layout (N)"), [layout] { layout->addNote(); });
    place->addActions({addBranch, addNote, layoutSelect, segmentTool});

    QMenu *arrange = menuBar()->addMenu(tr("&Arrange"));
    const std::pair<QString, Qt::Alignment> alignments[] = {
        {tr("Align &Left"), Qt::AlignLeft},       {tr("Align &Right"), Qt::AlignRight},
        {tr("Align &Top"), Qt::AlignTop},         {tr("Align &Bottom"), Qt::AlignBottom},
        {tr("Align Centers &Horizontally"), Qt::AlignHCenter},
        {tr("Align Centers &Vertically"), Qt::AlignVCenter}};
    for (const auto &[text, alignment] : alignments)
        arrange->addAction(text, view, [view, alignment] { view->align(alignment); });
    arrange->addSeparator();
    arrange->addAction(tr("Distribute Hori&zontally"), view, [view] { view->distribute(Qt::Horizontal); });
    arrange->addAction(tr("Distribute Verti&cally"), view, [view] { view->distribute(Qt::Vertical); });
    arrange->addSeparator();
    QMenu *moveToSheet = arrange->addMenu(tr("Move to &Sheet"));
    connect(moveToSheet, &QMenu::aboutToShow, view, [view, moveToSheet] {
        moveToSheet->clear();
        view->addMoveToSheetActions(moveToSheet);
    });
    QMenu *showOnSheet = arrange->addMenu(tr("Also Show on Sh&eet"));
    connect(showOnSheet, &QMenu::aboutToShow, view, [view, showOnSheet] {
        showOnSheet->clear();
        view->addShowOnSheetActions(showOnSheet);
    });

    m_viewMenu = menuBar()->addMenu(tr("&View"));
    // While the BOM or the pinouts are shown these size their text instead.
    QAction *zoomIn = m_viewMenu->addAction(tr("Zoom &In"), this, [this] {
        if (activePage() == m_bom)
            m_bom->zoomText(1);
        else if (activePage() == m_pinouts)
            m_pinouts->zoomText(1);
        else
            currentCanvas()->zoomIn();
    });
    // Ctrl+= too: Ctrl++ needs Shift on most keyboards.
    zoomIn->setShortcuts({QKeySequence(QKeySequence::ZoomIn), QKeySequence(Qt::CTRL | Qt::Key_Equal)});
    m_viewMenu->addAction(tr("Zoom &Out"), QKeySequence::ZoomOut, this, [this] {
        if (activePage() == m_bom)
            m_bom->zoomText(-1);
        else if (activePage() == m_pinouts)
            m_pinouts->zoomText(-1);
        else
            currentCanvas()->zoomOut();
    });
    QAction *fit = m_viewMenu->addAction(tr("Zoom to &Fit"), QKeySequence(Qt::CTRL | Qt::Key_0), this, [this] {
        if (activePage() == m_bom)
            m_bom->resetTextSize();
        else if (activePage() == m_pinouts)
            m_pinouts->setTextPointSize(0);
        else
            currentCanvas()->zoomToFit();
    });
    QAction *snap = m_viewMenu->addAction(tr("&Snap to Grid"));
    snap->setCheckable(true);
    snap->setChecked(true);
    connect(snap, &QAction::toggled, this, [view, layout](bool on) {
        view->setSnapToGrid(on);
        layout->setSnapToGrid(on);
    });
    QAction *highlight = m_viewMenu->addAction(tr("&Highlight Related Items"));
    highlight->setCheckable(true);
    highlight->setShortcut(QKeySequence(Qt::CTRL | Qt::SHIFT | Qt::Key_H));
    highlight->setToolTip(tr("Selecting something highlights everything connected to it and dims the rest"));
    highlight->setChecked(QSettings().value(QStringLiteral("view/highlight"), true).toBool());
    m_highlighter->setEnabled(highlight->isChecked());
    connect(highlight, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("view/highlight"), on);
        m_highlighter->setEnabled(on);
    });
    QAction *diameters = m_viewMenu->addAction(tr("Show &Bundle Diameters"));
    diameters->setCheckable(true);
    diameters->setChecked(QSettings().value(QStringLiteral("view/bundleDiameters"), true).toBool());
    m_layout->view()->layoutScene()->setShowBundleDiameters(diameters->isChecked());
    connect(diameters, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("view/bundleDiameters"), on);
        m_layout->view()->layoutScene()->setShowBundleDiameters(on);
        m_layout->view()->refreshPage();
    });
    QAction *circuits = m_viewMenu->addAction(tr("Show Splice &Circuits"));
    circuits->setCheckable(true);
    circuits->setToolTip(tr("List the circuits under each splice and eyelet on the schematic, on screen and printed"));
    circuits->setChecked(QSettings().value(QStringLiteral("view/spliceCircuits"), false).toBool());
    view->schematicScene()->setConnectionListsShown(circuits->isChecked());
    connect(circuits, &QAction::toggled, this, [view](bool on) {
        QSettings().setValue(QStringLiteral("view/spliceCircuits"), on);
        view->schematicScene()->setConnectionListsShown(on);
    });
    // Phase 11 (#12): how the layout draws a bundle; the printed layout follows.
    QMenu *layoutWires = m_viewMenu->addMenu(tr("&Layout Wires"));
    auto *wiresGroup = new QActionGroup(layoutWires);
    QAction *everyWire = layoutWires->addAction(tr("&Every Wire"));
    everyWire->setToolTip(tr("A colored stripe for each wire in a bundle"));
    QAction *singleLine = layoutWires->addAction(tr("&Single Line"));
    singleLine->setToolTip(tr("Each bundle as one solid line, with its number of wires"));
    for (QAction *a : {everyWire, singleLine}) {
        a->setCheckable(true);
        wiresGroup->addAction(a);
    }
    const bool single = QSettings().value(QStringLiteral("view/layoutWires")).toString() == u"single";
    (single ? singleLine : everyWire)->setChecked(true);
    m_layout->view()->layoutScene()->setSingleLineWires(single);
    connect(wiresGroup, &QActionGroup::triggered, this, [this, singleLine](QAction *a) {
        const bool on = a == singleLine;
        QSettings().setValue(QStringLiteral("view/layoutWires"), on ? QStringLiteral("single") : QStringLiteral("every"));
        m_layout->view()->layoutScene()->setSingleLineWires(on);
        m_layout->view()->refreshPage();
    });
    // #22: the printed page behind the layout.
    QAction *pageEdges = m_viewMenu->addAction(tr("Show Pa&ge Edges"));
    pageEdges->setCheckable(true);
    pageEdges->setObjectName(QStringLiteral("pageEdgesAction"));
    pageEdges->setToolTip(tr("Show the edges of the printed page around the layout, for the page size last chosen in "
                             "Export Build Package. The drawing is always scaled to fill the page."));
    pageEdges->setChecked(QSettings().value(QStringLiteral("view/pageEdges"), false).toBool());
    auto showPageEdges = [this](bool on) {
        if (!on) {
            m_layout->view()->setPageSource({});
            return;
        }
        m_layout->view()->setPageSource([this] {
            PdfExportOptions options;
            ExportOptionsDialog::applySaved(options);
            ExportOptionsDialog::applyTitleBlockPreferences(options);
            applyViewSettings(options);
            options.pageSize = QPageSize(storedPageSize(m_document->model()->harness()));
            return layoutPageInScene(*m_document->model(), options,
                                     QSettings().value(QStringLiteral("view/factoryHarness"), true).toBool());
        });
    };
    showPageEdges(pageEdges->isChecked());
    connect(pageEdges, &QAction::toggled, this, [showPageEdges](bool on) {
        QSettings().setValue(QStringLiteral("view/pageEdges"), on);
        showPageEdges(on);
    });
    QAction *factory = m_viewMenu->addAction(tr("Show F&actory Harness"));
    factory->setCheckable(true);
    factory->setToolTip(tr("Draw the existing (factory) harness faded in the layout; off shows only the add-on"));
    factory->setChecked(QSettings().value(QStringLiteral("view/factoryHarness"), true).toBool());
    m_layout->view()->layoutScene()->setShowFactoryHarness(factory->isChecked());
    connect(factory, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("view/factoryHarness"), on);
        m_layout->view()->layoutScene()->setShowFactoryHarness(on);
        m_layout->view()->refreshPage();
    });
    m_viewMenu->addSeparator();
    m_splitAction = m_viewMenu->addAction(tr("S&plit Schematic and Layout"));
    m_splitAction->setCheckable(true);
    m_splitAction->setObjectName(QStringLiteral("splitViewAction"));
    m_splitAction->setShortcut(QKeySequence(Qt::CTRL | Qt::Key_Backslash));
    m_splitAction->setToolTip(tr("Show the schematic and the layout at the same time (Ctrl+\\)"));
    m_splitAction->setIconText(tr("Split View"));
    QMenu *splitDirection = m_viewMenu->addMenu(tr("Split &Direction"));
    auto *directionGroup = new QActionGroup(this);
    QAction *sideBySide = splitDirection->addAction(tr("&Side by Side"));
    QAction *stacked = splitDirection->addAction(tr("S&tacked"));
    stacked->setObjectName(QStringLiteral("splitStackedAction"));
    for (QAction *action : {sideBySide, stacked}) {
        action->setCheckable(true);
        directionGroup->addAction(action);
    }
    const bool stackedSaved = QSettings().value(QLatin1String(kSplitStackedKey), false).toBool();
    (stackedSaved ? stacked : sideBySide)->setChecked(true);
    setSplitStacked(stackedSaved);
    connect(stacked, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QLatin1String(kSplitStackedKey), on);
        setSplitStacked(on);
    });
    m_splitButton = new QToolButton(m_tabs);
    m_splitButton->setDefaultAction(m_splitAction);
    m_splitButton->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_tabs->setCornerWidget(m_splitButton, Qt::TopRightCorner);
    m_viewMenu->addSeparator();
    for (QDockWidget *dock : findChildren<QDockWidget *>())
        m_viewMenu->addAction(dock->toggleViewAction());
    m_viewMenu->addSeparator();
    QMenu *themeMenu = m_viewMenu->addMenu(tr("&Theme"));
    auto *themeGroup = new QActionGroup(this);
    const std::pair<Theme::Mode, QString> modes[] = {{Theme::Mode::System, tr("&System")},
                                                     {Theme::Mode::Light, tr("&Light")},
                                                     {Theme::Mode::Dark, tr("&Dark")}};
    for (const auto &[mode, label] : modes) {
        QAction *action = themeMenu->addAction(label);
        action->setCheckable(true);
        action->setChecked(m_theme->mode() == mode);
        themeGroup->addAction(action);
        connect(action, &QAction::triggered, this, [this, mode] { m_theme->setMode(mode); });
    }

    m_windowMenu = menuBar()->addMenu(tr("&Window"));
    const std::pair<Page, QString> pageEntries[] = {{Page::Schematic, tr("&Schematic in Its Own Window")},
                                                    {Page::Layout, tr("&Layout in Its Own Window")},
                                                    {Page::Pinouts, tr("&Pinouts in Its Own Window")},
                                                    {Page::Bom, tr("&BOM in Its Own Window")}};
    for (const auto &[page, text] : pageEntries) {
        QAction *action = m_windowMenu->addAction(text);
        action->setCheckable(true);
        action->setToolTip(tr("Show this page in a window of its own, for example on another screen. Closing "
                              "that window puts it back here."));
        connect(action, &QAction::toggled, this, [this, page](bool on) { setPageInOwnWindow(page, on); });
        m_pageActions[size_t(page)] = action;
    }
    m_windowMenu->addSeparator();
    connect(m_windowMenu, &QMenu::aboutToShow, this, &MainWindow::rebuildWindowMenu);

    QMenu *help = menuBar()->addMenu(tr("&Help"));
    help->addAction(tr("&Getting Started"), QKeySequence::HelpContents, this,
                    [this] { showHelp(HelpDialog::Page::GettingStarted); });
    help->addAction(tr("&Keyboard Shortcuts"), QKeySequence(Qt::CTRL | Qt::Key_Slash), this,
                    [this] { showHelp(HelpDialog::Page::Shortcuts); });
    help->addAction(tr("&Mouse"), this, [this] { showHelp(HelpDialog::Page::Mouse); });
    help->addSeparator();
    help->addAction(tr("&About"), this, &MainWindow::showAbout);

    // One toolbar per editor; the current tab decides which is shown (both in split view).
    QToolBar *schematicBar = addToolBar(tr("Schematic"));
    schematicBar->setObjectName(QStringLiteral("schematicToolbar"));
    schematicBar->setMovable(false);
    schematicBar->addActions({selectTool, wireTool});
    schematicBar->addSeparator();
    schematicBar->addActions({addConnector, addDevice, addSplice, addFlyingLead, addEyelet, addGround});
    schematicBar->addSeparator();
    schematicBar->addAction(fit);
    schematicBar->addSeparator();
    m_find = new QLineEdit(schematicBar);
    m_find->setPlaceholderText(tr("Find connector, pin or circuit (Enter = next)"));
    m_find->setClearButtonEnabled(true);
    m_find->setAccessibleName(tr("Find connector, pin or circuit"));
    m_find->setMaximumWidth(320);
    schematicBar->addWidget(m_find);
    connect(m_find, &QLineEdit::returnPressed, view, [this] { m_schematic->find(m_find->text()); });
    connect(m_find, &QLineEdit::textChanged, view, [this](const QString &text) {
        if (text.isEmpty())
            m_schematic->find({});
    });

    QToolBar *layoutBar = addToolBar(tr("Layout"));
    layoutBar->setObjectName(QStringLiteral("layoutToolbar"));
    layoutBar->setMovable(false);
    layoutBar->addActions({layoutSelect, segmentTool});
    layoutBar->addSeparator();
    layoutBar->addAction(addBranch);
    layoutBar->addSeparator();
    layoutBar->addAction(fit);

    for (QToolBar *bar : {schematicBar, layoutBar})
        bar->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_schematicBar = schematicBar;
    m_layoutBar = layoutBar;
    styleButtons();
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::syncToolbars);
    connect(m_splitAction, &QAction::toggled, this, [this](bool on) {
        QSettings().setValue(QLatin1String(kSplitViewKey), on);
        setSplitView(on);
    });
    m_splitAction->setChecked(QSettings().value(QLatin1String(kSplitViewKey), false).toBool());
    syncToolbars();
}

void MainWindow::offerRecovery(bool quietIfNone)
{
    RecoveryDialog dialog(this);
    if (dialog.isEmpty()) {
        if (!quietIfNone)
            QMessageBox::information(this, tr("Recover Unsaved Work"), tr("There is no unsaved work to recover."));
        return;
    }
    if (dialog.exec() != QDialog::Accepted || !maybeSave())
        return;
    const RecoveryInfo info = dialog.chosen();
    QString error;
    if (!m_document->openRecovered(info.recoveryFile, info.originalPath, &error)) {
        QMessageBox::critical(this, tr("Recover Unsaved Work"), error);
        return;
    }
    // Keep the work safe under this session before dropping the old copy.
    if (m_autosave->saveNow(&error))
        Autosave::removeRecovery(info);
    statusBar()->showMessage(tr("Recovered \u201c%1\u201d. Save it to keep the changes.").arg(info.harnessName), 8000);
}

void MainWindow::showHelp(HelpDialog::Page page)
{
    const auto shortcuts = HelpDialog::collectShortcuts(
        this, {{m_schematic, tr("Schematic")}, {m_layout->view(), tr("Layout")}});
    HelpDialog(shortcuts, page, this).exec();
}

void MainWindow::editLibrary()
{
    createLibraryPanel();
    m_libraryDock->show();
    m_libraryDock->raise();
    m_libraryPanel->setFocus();
}

void MainWindow::createLibraryPanel()
{
    if (m_libraryPanel)
        return;
    m_libraryPanel = new LibraryPanel(m_libraries.writable, this);
    m_libraryDock->setWidget(m_libraryPanel);
    connect(m_libraryPanel, &LibraryPanel::saveRequested, this, &MainWindow::writeLibraryPanel);
    connect(m_libraryPanel, &LibraryPanel::revertRequested, this, &MainWindow::revertLibraryPanel);
    connect(m_libraryPanel, &LibraryPanel::modifiedChanged, m_libraryDock, [this](bool modified) {
        m_libraryDock->setWindowTitle(modified ? tr("Parts Library (not saved)") : tr("Parts Library"));
    });
    refreshLibraryPanel();
}

void MainWindow::refreshLibraryPanel()
{
    if (!m_libraryPanel)
        return;
    m_libraryPanel->refresh(m_libraries.writable, m_libraries.writable != m_libraries.writableRead);
    // Only the writable library is edited and saved; the others are only read (#7), shown on
    // the Other Libraries tab to copy from (D7-1).
    std::vector<LibraryPanel::OtherLibrary> others;
    for (const auto &[folder, library] : m_libraries.sources) {
        if (folder != m_libraries.writableFolder)
            others.push_back({folder.isEmpty() ? tr("My library") : QDir::toNativeSeparators(folder), library});
    }
    m_libraryPanel->setOtherLibraries(others, m_libraries.writableFolder.isEmpty()
                                                  ? tr("My Library")
                                                  : QFileInfo(m_libraries.writableFolder).fileName());
}

void MainWindow::useLibraries(libraryStore::LoadedLibraries libraries)
{
    m_libraries = std::move(libraries);
    m_document->model()->setUserLibrary(m_libraries.merged);
    refreshLibraryPanel();
}

void MainWindow::writeLibraryPanel()
{
    const Library edited = m_libraryPanel->library();
    const Library before = m_libraries.merged;
    Library after = before;
    for (const LibraryEntry &entry : libraryEntries(edited))
        putEntry(after, entry);
    for (const PartPrice &price : m_libraries.writable.prices)
        after.clearPrice(price.kind, price.key);
    for (const PartPrice &price : edited.prices)
        after.setPrice(price);
    if (saveLibrary(edited)) {
        m_libraryPanel->load(edited); // these edits are in the file now
        // Not reloadLibraries(): see savePrice().
        useLibraries(libraryStore::loadLibraries());
        statusBar()->showMessage(tr("Parts library saved."), 5000);
    } else {
        m_libraryPanel->load(edited, true);
    }
    useLibraryEdits(before, after);
}

void MainWindow::revertLibraryPanel()
{
    // Edits that could not be written were in use for this session.
    if (m_libraries.writable != m_libraries.writableRead) {
        m_libraries.writable = m_libraries.writableRead;
        m_libraries.merged = {};
        for (const auto &[folder, library] : m_libraries.sources)
            m_libraries.merged = mergeLibraries(m_libraries.merged, library);
        m_document->model()->setUserLibrary(m_libraries.merged);
    }
    m_libraryPanel->load(m_libraries.writable);
}

bool MainWindow::settleLibraryEdits(bool canCancel)
{
    while (m_libraryPanel && m_libraryPanel->isModified()) {
        const auto answer = QMessageBox::warning(
            this, tr("Parts Library"), tr("The parts library has changes that are not saved. Save them?"),
            canCancel ? QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel
                      : QMessageBox::Save | QMessageBox::Discard,
            QMessageBox::Save);
        if (answer == QMessageBox::Discard)
            revertLibraryPanel();
        else if (answer != QMessageBox::Save || ((!m_libraryPanel->save() || m_libraryPanel->isModified()) && canCancel))
            return false; // what is wrong was said: back to the panel
    }
    return true;
}

void MainWindow::libraryDockLeft()
{
    if (m_projectWidth <= 0)
        return;
    // Once it is out of the dock area, where it still sets the least width.
    QTimer::singleShot(0, this, [this, width = m_projectWidth] {
        resizeDocks({m_projectDock}, {width}, Qt::Horizontal);
    });
}

void MainWindow::useLibraryEdits(const Library &before, const Library &after)
{
    const Library &embedded = m_document->model()->harness().library;
    Library edited = embeddedAfterEdits(embedded, before, after);
    if (edited == embedded)
        return;
    auto *command = new SetEmbeddedLibraryCommand(m_document->model(), std::move(edited));
    command->setText(tr("Use edited library parts"));
    m_document->undoStack()->push(command);
}

void MainWindow::showFileParts()
{
    HarnessModel *model = m_document->model();
    const std::vector<FilePart> parts = fileParts(model->harness(), model->library(), model->userLibrary());
    const Library &embedded = model->harness().library;
    FilePartsDialog dialog(parts, model->userLibrary(), int(embedded.prices.size()), model->harness().info.units, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    Library library = m_libraries.writable;
    Library harnessParts = embedded;
    applyFilePartActions(parts, dialog.actions(), model->userLibrary(), &library, &harnessParts);
    if (dialog.savePrices())
        for (const PartPrice &price : embedded.prices)
            library.setPrice(price);
    if (library != m_libraries.writable && saveLibrary(library)) {
        useLibraries(libraryStore::loadLibraries());
        statusBar()->showMessage(tr("Your parts library is updated."), 5000);
    }
    if (harnessParts != model->harness().library) {
        auto *command = new SetEmbeddedLibraryCommand(model, std::move(harnessParts));
        command->setText(tr("Use my library's parts"));
        m_document->undoStack()->push(command);
    }
    m_partsBar->hide(); // seen
}

QWidget *MainWindow::createPartsBar()
{
    m_partsBar = new QFrame(this);
    m_partsBar->setObjectName(QStringLiteral("partsBar"));
    m_partsBar->setFrameShape(QFrame::StyledPanel);
    m_partsText = new QLabel(m_partsBar);
    auto *review = new QPushButton(tr("Review..."), m_partsBar);
    review->setObjectName(QStringLiteral("reviewFileParts"));
    auto *close = new QPushButton(tr("Close"), m_partsBar);
    auto *row = new QHBoxLayout(m_partsBar);
    row->setContentsMargins(8, 3, 8, 3);
    row->addWidget(m_partsText, 1);
    row->addWidget(review);
    row->addWidget(close);
    m_partsBar->hide();
    connect(review, &QPushButton::clicked, this, &MainWindow::showFileParts);
    connect(close, &QPushButton::clicked, m_partsBar, &QWidget::hide);
    connect(m_document->model(), &HarnessModel::harnessReset, m_partsBar, &QWidget::hide);
    // The library changed under it: count again.
    connect(m_document->model(), &HarnessModel::libraryChanged, this, [this] {
        if (!m_partsBar->isHidden())
            offerFileParts();
    });
    return m_partsBar;
}

void MainWindow::offerFileParts()
{
    const HarnessModel *model = m_document->model();
    const std::vector<FilePart> parts = fileParts(model->harness(), model->library(), model->userLibrary());
    const auto count = std::count_if(parts.begin(), parts.end(), [](const FilePart &p) { return p.differs() && p.savedAs.isEmpty(); });
    m_partsText->setText(tr("%n part(s) in this file differ from your library. The file's are used.", nullptr, int(count)));
    m_partsBar->setVisible(count > 0);
}

bool MainWindow::saveLibrary(const Library &library)
{
    QString error;
    if (libraryStore::saveLibraryEdits(m_libraries, library, &error))
        return true;
    QMessageBox::warning(this, tr("Parts Library"), error);
    // Not saved: keep the edits for this session on top of what was read.
    m_libraries.writable = library;
    m_libraries.merged = mergeLibraries(library, m_libraries.merged);
    m_document->model()->setUserLibrary(m_libraries.merged);
    return false;
}

void MainWindow::savePrice(PriceKind kind, const QString &key, std::optional<double> price)
{
    Library library = m_libraries.writable;
    if (price)
        library.setPrice({kind, key, *price, 1, QDate::currentDate().toString(Qt::ISODate)});
    else
        library.clearPrice(kind, key);
    // One that came in the harness file (a copy saved for sharing) no longer hides it. Like the
    // library, no undo step.
    HarnessModel *model = m_document->model();
    if (model->harness().library.price(kind, key)) {
        Library embedded = model->harness().library;
        embedded.clearPrice(kind, key);
        model->setEmbeddedLibrary(std::move(embedded));
    }
    if (library == m_libraries.writable)
        return;
    if (!saveLibrary(library)) {
        refreshLibraryPanel(); // Save there tries again
        return;
    }
    // Not reloadLibraries(): a folder that is still missing was reported at startup, and again
    // after every price would be a nuisance.
    useLibraries(libraryStore::loadLibraries());
}

void MainWindow::saveSelectionAsAssembly()
{
    if (!m_schematic->selectionAssembly(QString(), QString())) {
        statusBar()->showMessage(tr("Select connectors, splices or free ends on the schematic to save as an assembly."),
                                 5000);
        return;
    }
    const QString folder = m_libraries.writableFolder;
    const QString libraryName = folder.isEmpty() ? tr("your library") : QDir::toNativeSeparators(folder);
    SaveAssemblyDialog dialog(libraryName, this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const std::optional<Harness> assembly = m_schematic->selectionAssembly(dialog.name(), dialog.description());
    if (!assembly)
        return;
    const QString path = libraryStore::assemblyPath(folder, dialog.name());
    if (QFileInfo::exists(path)
        && QMessageBox::question(this, tr("Save as Assembly"),
                                 tr("%1 already has an assembly called \"%2\". Replace it?").arg(libraryName, dialog.name()))
               != QMessageBox::Yes)
        return;
    QString error;
    if (!libraryStore::saveAssembly(folder, *assembly, &error)) {
        QMessageBox::warning(this, tr("Save as Assembly"), error);
        return;
    }
    statusBar()->showMessage(tr("Saved assembly \"%1\" in %2").arg(dialog.name(), libraryName), 5000);
}

void MainWindow::saveSelectionAsDevice()
{
    const std::optional<Harness> selected = m_schematic->selectionAssembly(QString(), QString());
    std::vector<Connector> connectors = selected ? selected->connectors : std::vector<Connector>{};
    for (Connector &c : connectors) // as shown in Properties: also its housing's from the parts library
        c.picture = connectorPicture(m_document->model()->harness(), m_document->model()->library(), c);
    if (const QString problem = deviceProblem(connectors); !problem.isEmpty()) {
        if (connectors.empty())
            statusBar()->showMessage(problem, 5000);
        else
            QMessageBox::warning(this, tr("Add to Connector Library"), problem);
        return;
    }
    const QString folder = m_libraries.writableFolder;
    SaveDeviceDialog dialog(folder.isEmpty() ? tr("your library") : QDir::toNativeSeparators(folder), connectors,
                            updatableDevices(folder, connectors), this);
    while (dialog.exec() == QDialog::Accepted) { // back to the form, as filled in, until it is saved
        const Device device = dialog.device();
        if (!saveDeviceAsking(&dialog, folder, device))
            continue;
        statusBar()->showMessage(tr("Saved %1. Add it with Place > Connector Library...").arg(device.fullName()), 5000);
        return;
    }
}

void MainWindow::saveSelectionAsPremade()
{
    // #16 (D12-1, D12-2): saved like an assembly, marked pre-made.
    const std::optional<Harness> selected = m_schematic->selectionAssembly(QString(), QString());
    if (!selected) {
        statusBar()->showMessage(tr("Select the connector, wires and free ends of the pigtail or patch cord on the schematic."),
                                 5000);
        return;
    }
    const QString folder = m_libraries.writableFolder;
    const QString libraryName = folder.isEmpty() ? tr("your library") : QDir::toNativeSeparators(folder);
    // What the dialog cannot fix, said before it is filled in.
    if (const QString problem = premadeProblem(*selected, QStringLiteral("-")); !problem.isEmpty()) {
        QMessageBox::warning(this, tr("Save as Pre-made Part"), problem);
        return;
    }
    SaveAssemblyDialog dialog(libraryName, this, &*selected);
    std::optional<Harness> part;
    while (true) { // back to the form, as filled in, until it can be saved
        if (dialog.exec() != QDialog::Accepted)
            return;
        part = m_schematic->selectionAssembly(dialog.name(), dialog.description());
        if (!part)
            return;
        const QString problem = premadeProblem(*part, dialog.partNumber());
        if (problem.isEmpty())
            break;
        QMessageBox::warning(this, tr("Save as Pre-made Part"), problem);
    }
    makePremade(*part, dialog.kind(), dialog.partNumber(), dialog.crimpedFreeEnds(), dialog.includes());
    const QString path = libraryStore::assemblyPath(folder, dialog.name());
    if (QFileInfo::exists(path)
        && QMessageBox::question(this, tr("Save as Pre-made Part"),
                                 tr("%1 already has an assembly called \"%2\". Replace it?").arg(libraryName, dialog.name()))
               != QMessageBox::Yes)
        return;
    QString error;
    if (!libraryStore::saveAssembly(folder, *part, &error)) {
        QMessageBox::warning(this, tr("Save as Pre-made Part"), error);
        return;
    }
    statusBar()->showMessage(tr("Saved pre-made part %1 \"%2\" in %3").arg(part->info.partNumber, dialog.name(), libraryName),
                             5000);
}

void MainWindow::addBuiltInConnector()
{
    DeviceDialog dialog(m_libraries.writableFolder, this);
    if (dialog.exec() != QDialog::Accepted || !dialog.device())
        return;
    showEditor(m_schematic);
    m_schematic->addDevice(*dialog.device(), dialog.plugs(), dialog.firmware());
}

void MainWindow::insertAssembly()
{
    QStringList warnings;
    InsertAssemblyDialog dialog(libraryStore::listAssemblies(&warnings), this);
    if (!warnings.isEmpty())
        statusBar()->showMessage(warnings.join(u' '), 8000);
    if (dialog.exec() != QDialog::Accepted || dialog.path().isEmpty())
        return;
    QString error;
    std::optional<Harness> assembly = io::readTbhFile(dialog.path(), &error);
    if (!assembly) {
        QMessageBox::warning(this, tr("Insert Assembly"), error);
        return;
    }
    if (assembly->connectors.empty() && assembly->splices.empty() && assembly->freeEnds.empty()) {
        QMessageBox::information(this, tr("Insert Assembly"),
                                 tr("%1 has no connectors, splices or free ends to insert.")
                                     .arg(QDir::toNativeSeparators(dialog.path())));
        return;
    }
    if (assembly->info.name.trimmed().isEmpty())
        assembly->info.name = QFileInfo(dialog.path()).completeBaseName();
    showEditor(m_schematic);
    m_schematic->insertAssembly(std::move(*assembly));
}

void MainWindow::reloadLibraries(bool deferWarnings)
{
    useLibraries(libraryStore::loadLibraries());
    if (m_libraries.warnings.isEmpty())
        return;
    const QString text = m_libraries.warnings.join(u"\n\n"_s);
    if (deferWarnings)
        QTimer::singleShot(0, this, [this, text] { QMessageBox::warning(this, tr("Parts Library"), text); });
    else
        QMessageBox::warning(this, tr("Parts Library"), text);
}

void MainWindow::showSelectionStatus()
{
    const Selection &s = m_selection->selection();
    const Harness &h = m_document->model()->harness();
    if (s.wires.size() == 1 && s.connectors.isEmpty() && s.splices.isEmpty() && s.freeEnds.isEmpty()) {
        if (const Wire *w = m_document->model()->find<Wire>(*s.wires.begin())) {
            const WireLengthText length =
                describeWireLength(h, *w, calc::wireLength(h, calc::LayoutGraph(h), *w));
            m_wireStatus = tr("Wire %1 — cut length %2. %3").arg(describeWire(h, *w), length.headline, length.detail);
            statusBar()->showMessage(m_wireStatus);
        }
    } else if (!s.isEmpty()) {
        statusBar()->showMessage(tr("%n item(s) selected", nullptr,
                                    int(s.wires.size() + s.connectors.size() + s.splices.size() + s.freeEnds.size()
                                        + s.layoutNodes.size() + s.layoutSegments.size()
                                        + s.notes.size())));
    } else {
        statusBar()->clearMessage();
    }
}

// Whether Ctrl+Z (`undo`) or redo in a Properties field has typing of its own to go through.
// Table cells count as such: their editor is open on a value not entered yet.
static bool hasTypingToUndo(const QWidget *field, bool undo)
{
    for (const QWidget *w = field->parentWidget(); w; w = w->parentWidget())
        if (qobject_cast<const QAbstractItemView *>(w))
            return true;
    if (const auto *text = qobject_cast<const QPlainTextEdit *>(field))
        return undo ? text->document()->isUndoAvailable() : text->document()->isRedoAvailable();
    const auto *line = qobject_cast<const QLineEdit *>(field);
    if (!line) // a spin box or an editable list
        line = field->findChild<QLineEdit *>();
    return line && line->isModified() && (undo ? line->isUndoAvailable() : line->isRedoAvailable());
}

bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_projectDock && m_projectDock && event->type() == QEvent::Resize
        && (m_libraryDock->isHidden() || m_libraryDock->isFloating())
        && static_cast<QResizeEvent *>(event)->oldSize().width() != m_projectDock->width()) // not when only its tab went
        m_projectWidth = m_projectDock->width();
    if (watched == m_libraryDock && m_libraryDock && event->type() == QEvent::Close && !settleLibraryEdits()) {
        event->ignore();
        return true;
    }
    if (watched == qApp && event->type() == QEvent::FileOpen) {
        const QString path = static_cast<QFileOpenEvent *>(event)->file();
        if (!path.isEmpty() && maybeSave())
            openFile(path);
        return true;
    }
    // A text field takes Ctrl+Z for its own typing even with none to undo, so right after a
    // change made in Properties it did nothing. Then it is the drawing's undo.
    if (event->type() == QEvent::ShortcutOverride) {
        auto *key = static_cast<QKeyEvent *>(event);
        const bool undo = key->matches(QKeySequence::Undo);
        auto *field = qobject_cast<QWidget *>(watched);
        if ((undo || key->matches(QKeySequence::Redo)) && field && m_properties && m_properties->isAncestorOf(field)
            && !hasTypingToUndo(field, undo)) {
            event->ignore();
            return true;
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

bool MainWindow::openFile(const QString &path)
{
    QString error;
    if (!m_document->open(path, &error)) {
        QMessageBox::critical(this, tr("Open failed"), error);
        return false;
    }
    addRecentFile(path);
    statusBar()->showMessage(tr("Opened %1").arg(QDir::toNativeSeparators(path)), 5000);
    offerUnits();
    offerFileParts();
    return true;
}

namespace {

QString unitsName(Units units)
{
    switch (units) {
    case Units::Inches:
        return MainWindow::tr("inches");
    case Units::Centimeters:
        return MainWindow::tr("centimeters");
    case Units::Millimeters:
        break;
    }
    return MainWindow::tr("millimeters");
}

} // namespace

QWidget *MainWindow::createUnitsBar()
{
    m_unitsBar = new QFrame(this);
    m_unitsBar->setObjectName(QStringLiteral("unitsBar"));
    m_unitsBar->setFrameShape(QFrame::StyledPanel);
    m_unitsText = new QLabel(m_unitsBar);
    m_unitsConvert = new QPushButton(m_unitsBar);
    m_unitsConvert->setObjectName(QStringLiteral("unitsConvert"));
    auto *keep = new QPushButton(tr("Keep"), m_unitsBar);
    auto *row = new QHBoxLayout(m_unitsBar);
    row->setContentsMargins(8, 3, 8, 3);
    row->addWidget(m_unitsText, 1);
    row->addWidget(m_unitsConvert);
    row->addWidget(keep);
    m_unitsBar->hide();
    connect(m_unitsConvert, &QPushButton::clicked, this, [this] { convertUnits(preferences::defaultUnits()); });
    connect(keep, &QPushButton::clicked, m_unitsBar, &QWidget::hide);
    // Another harness, or the units changed some other way: nothing to ask any more.
    connect(m_document->model(), &HarnessModel::harnessReset, m_unitsBar, &QWidget::hide);
    connect(m_document->model(), &HarnessModel::infoChanged, this, [this] {
        if (m_document->model()->harness().info.units == preferences::defaultUnits())
            m_unitsBar->hide();
    });
    return m_unitsBar;
}

void MainWindow::offerUnits()
{
    const Units theirs = m_document->model()->harness().info.units;
    const Units mine = preferences::defaultUnits();
    if (theirs == mine)
        return;
    m_unitsText->setText(tr("This harness is in %1; your preference is %2.").arg(unitsName(theirs), unitsName(mine)));
    m_unitsConvert->setText(tr("Convert to %1").arg(unitsName(mine)));
    m_unitsBar->show();
}

void MainWindow::convertUnits(Units units)
{
    if (auto command = tbh::app::convertUnits(m_document->model(), units)) {
        m_document->undoStack()->push(command.release());
        statusBar()->showMessage(tr("Every length is now in %1. No size changed; Undo goes back.").arg(unitsName(units)), 8000);
    }
}

void MainWindow::newFile()
{
    if (maybeSave())
        m_document->newHarness();
}

void MainWindow::openWithDialog()
{
    if (!maybeSave())
        return;
    const QString path = QFileDialog::getOpenFileName(this, tr("Open harness"), fileFolders::harnessFolder(),
                                                      fileFilter());
    if (!path.isEmpty())
        openFile(path);
}

bool MainWindow::save()
{
    if (m_document->filePath().isEmpty())
        return saveAs();
    return saveTo(m_document->filePath());
}

bool MainWindow::saveAs()
{
    const QString start = m_document->filePath().isEmpty() ? fileFolders::harnessFolder() : m_document->filePath();
    QString path = QFileDialog::getSaveFileName(this, tr("Save harness"), start, fileFilter());
    if (path.isEmpty())
        return false;
    const QString suffix = QLatin1Char('.') + io::kFileExtension;
    if (!path.endsWith(suffix, Qt::CaseInsensitive))
        path += suffix;
    return saveTo(path);
}

namespace {
QPageSize::PageSizeId storedPageSize(const Harness &harness)
{
    const auto defaultSize = harness.info.units == Units::Inches ? QPageSize::Letter : QPageSize::A4;
    return QPageSize::PageSizeId(QSettings().value(QStringLiteral("export/pdfPageSize"), int(defaultSize)).toInt());
}
} // namespace

PdfExportOptions::Only MainWindow::currentSheetKind() const
{
    return m_lastCanvas && m_lastCanvas == m_layout->view() ? PdfExportOptions::Only::Layout
                                                           : PdfExportOptions::Only::Schematic;
}

QString MainWindow::currentSheetName(PdfExportOptions::Only only) const
{
    if (only == PdfExportOptions::Only::Layout)
        return tr("Layout");
    const Schematic &schematic = m_document->model()->harness().schematic;
    if (schematic.sheets.size() <= 1)
        return tr("Schematic");
    const QString sheet = m_schematic->schematicScene()->currentSheet();
    return tr("Schematic - %1").arg(sheetDisplayName(schematic, schematic.sheetIndex(sheet)));
}

void MainWindow::exportCurrentSheet(PdfExportOptions::Only only)
{
    exportPdf(PrintContent::BuildPackage, only);
}

void MainWindow::printCurrentSheet(PdfExportOptions::Only only)
{
    printSheets(PrintContent::BuildPackage, only);
}

void MainWindow::printSheets(PrintContent content, PdfExportOptions::Only only)
{
    const Harness &harness = m_document->model()->harness();
    QPrinter printer(QPrinter::HighResolution);
    printer.setDocName(harness.info.name);
    printer.setPageSize(QPageSize(storedPageSize(harness)));
    printer.setPageOrientation(QPageLayout::Landscape);
    PdfExportOptions options;
    ExportOptionsDialog::applyTitleBlockPreferences(options);
    if (content == PrintContent::CutList)
        options.units = m_bom->cutListUnits();
    if (content == PrintContent::BuildPackage) {
        const bool one = only != PdfExportOptions::Only::Package;
        ExportOptionsDialog sections(one ? tr("Print Current Sheet") : tr("Print Build Package"), std::nullopt, true,
                                     this);
        sections.offerUnits(harness.info.units);
        if (one)
            sections.setCurrentSheet(currentSheetName(only));
        if (sections.exec() != QDialog::Accepted)
            return;
        sections.applyTo(options);
        m_layout->view()->refreshPage(); // the choices just made
        options.only = only;
        options.onlySchematicSheet = m_schematic->schematicScene()->currentSheet();
    }
    QPrintDialog dialog(&printer, this);
    dialog.setWindowTitle(content == PrintContent::CutList ? tr("Print Cut List")
                          : only != PdfExportOptions::Only::Package ? tr("Print Current Sheet")
                                                                    : tr("Print Build Package"));
    if (dialog.exec() != QDialog::Accepted)
        return;
    applyViewSettings(options);
    options.cutListColumns = m_bom->cutListPrintColumns();
    QString error;
    const int sheets = paintSheets(*m_document->model(), printer, content, options, &error);
    if (sheets == 0) {
        QMessageBox::critical(this, tr("Printing failed"), error);
        return;
    }
    statusBar()->showMessage(tr("Sent %n sheet(s) to the printer.", nullptr, sheets), 8000);
}

void MainWindow::exportPdf(PrintContent content, PdfExportOptions::Only only)
{
    const Harness &harness = m_document->model()->harness();
    const bool cutList = content == PrintContent::CutList;
    const bool one = !cutList && only != PdfExportOptions::Only::Package;
    const QString title = cutList ? tr("Export Cut List") : one ? tr("Export Current Sheet") : tr("Export Build Package");
    ExportOptionsDialog choices(title, storedPageSize(harness), !cutList, this);
    choices.offerUnits(harness.info.units, cutList ? std::optional(m_bom->cutListUnits()) : std::nullopt);
    if (one)
        choices.setCurrentSheet(currentSheetName(only));
    if (choices.exec() != QDialog::Accepted)
        return;
    const QPageSize::PageSizeId size = choices.pageSize();
    m_layout->view()->refreshPage(); // the choices just made

    const QFileInfo file(m_document->filePath());
    QString base = m_document->filePath().isEmpty() ? harness.info.name : file.completeBaseName();
    base.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("_"));
    if (base.trimmed().isEmpty())
        base = QStringLiteral("harness");
    const QString startDir = fileFolders::exportFolder(m_document->filePath());
    QString sheetPart;
    if (one) {
        sheetPart = u'-' + currentSheetName(only).toLower();
        sheetPart.replace(QRegularExpression(QStringLiteral("[^\\w]+")), QStringLiteral("-"));
    }
    const QString suggested =
        base + (cutList ? QStringLiteral("-cut-list.pdf") : sheetPart + QStringLiteral(".pdf"));
    QString path = QFileDialog::getSaveFileName(this, title, QDir(startDir).filePath(suggested), tr("PDF files (*.pdf)"));
    if (path.isEmpty())
        return;
    if (!path.endsWith(QStringLiteral(".pdf"), Qt::CaseInsensitive))
        path += QStringLiteral(".pdf");

    PdfExportOptions options;
    choices.applyTo(options);
    if (one) {
        options.only = only;
        options.onlySchematicSheet = m_schematic->schematicScene()->currentSheet();
    }
    ExportOptionsDialog::applyTitleBlockPreferences(options);
    options.pageSize = QPageSize(size);
    applyViewSettings(options);
    options.cutListColumns = m_bom->cutListPrintColumns();
    QString error;
    const int sheets = cutList ? exportCutList(*m_document->model(), path, options, &error)
                               : exportBuildPackage(*m_document->model(), path, options, &error);
    if (sheets == 0) {
        QMessageBox::critical(this, tr("Export failed"), error);
        return;
    }
    fileFolders::rememberExport(m_document->filePath(), QFileInfo(path).absolutePath());
    statusBar()->showMessage(tr("Exported %n sheet(s) to %1", nullptr, sheets).arg(QDir::toNativeSeparators(path)), 8000);
}

bool MainWindow::saveTo(const QString &path)
{
    QString error;
    if (!m_document->saveAs(path, &error)) {
        QMessageBox::critical(this, tr("Save failed"), error);
        return false;
    }
    addRecentFile(path);
    statusBar()->showMessage(tr("Saved %1").arg(QDir::toNativeSeparators(path)), 5000);
    return true;
}

void MainWindow::saveSharedCopy()
{
    const HarnessModel *model = m_document->model();
    const Harness &harness = model->harness();
    const size_t parts = libraryEntries(usedLibraryEntries(harness, model->library())).size();
    ShareCopyDialog dialog(int(parts), int(bom::usedPrices(harness, model->library()).size()), this);
    if (dialog.exec() != QDialog::Accepted)
        return;
    const QString suffix = QLatin1Char('.') + io::kFileExtension;
    const QFileInfo own(m_document->filePath());
    const QString folder = m_document->filePath().isEmpty() ? fileFolders::harnessFolder() : own.absolutePath();
    const QString name = m_document->filePath().isEmpty() ? tr("harness") : own.completeBaseName();
    QString path = QFileDialog::getSaveFileName(this, tr("Save Copy for Sharing"),
                                                folder + u'/' + tr("%1 - shared").arg(name) + suffix, fileFilter());
    if (path.isEmpty())
        return;
    if (!path.endsWith(suffix, Qt::CaseInsensitive))
        path += suffix;
    // It may leave things out: never over the harness itself.
    if (!m_document->filePath().isEmpty() && (QFileInfo(path) == own || path == m_document->filePath())) {
        QMessageBox::warning(this, tr("Save Copy for Sharing"), tr("That is the harness you have open. Give the copy another name."));
        return;
    }
    QString error;
    if (!m_document->saveSharedCopy(path, dialog.options(), &error)) {
        QMessageBox::critical(this, tr("Save failed"), error);
        return;
    }
    statusBar()->showMessage(tr("Saved a copy for sharing: %1").arg(QDir::toNativeSeparators(path)), 8000);
}

bool MainWindow::maybeSave()
{
    if (!m_document->isModified())
        return true;
    const auto answer = QMessageBox::warning(
        this, tr("Unsaved changes"), tr("The harness has unsaved changes. Save them?"),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel, QMessageBox::Save);
    if (answer == QMessageBox::Save)
        return save();
    return answer == QMessageBox::Discard;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    // The library first: saving it can change the harness.
    if (settleLibraryEdits() && maybeSave()) {
        savePageWindows();
        for (Page page : kPages)
            returnPage(page, false);
        savePanels();
        event->accept();
    } else {
        event->ignore();
    }
}

void MainWindow::addRecentFile(const QString &path)
{
    QSettings settings;
    QStringList files = settings.value(kRecentFilesKey).toStringList();
    const QString absolute = QFileInfo(path).absoluteFilePath();
    files.removeAll(absolute);
    files.prepend(absolute);
    fileFolders::rememberHarness(absolute);
    while (files.size() > kMaxRecentFiles)
        files.removeLast();
    settings.setValue(kRecentFilesKey, files);
    rebuildRecentMenu();
}

void MainWindow::rebuildRecentMenu()
{
    m_recentMenu->clear();
    const QStringList files = QSettings().value(kRecentFilesKey).toStringList();
    for (const QString &path : files) {
        m_recentMenu->addAction(QDir::toNativeSeparators(path), this, [this, path] {
            if (maybeSave())
                openFile(path);
        });
    }
    if (!files.isEmpty()) {
        m_recentMenu->addSeparator();
        m_recentMenu->addAction(tr("&Clear list"), this, [this] {
            QSettings().remove(kRecentFilesKey);
            rebuildRecentMenu();
        });
    }
    m_recentMenu->setEnabled(!files.isEmpty());
}

void MainWindow::refreshProjectTree()
{
    const Harness &h = m_document->model()->harness();
    m_projectTree->clear();
    auto *root = new QTreeWidgetItem(m_projectTree, {h.info.name.isEmpty() ? tr("(unnamed)") : h.info.name});

    auto *connectors = new QTreeWidgetItem(root, {tr("Connectors (%1)").arg(h.connectors.size())});
    for (const Connector &c : h.connectors) {
        auto *item = new QTreeWidgetItem(connectors, {tr("%1 - %n pin(s)", nullptr, cavityCount(c.pins)).arg(c.label)});
        item->setData(0, Qt::UserRole, c.id);
        item->setToolTip(0, tr("Double-click to show it on the schematic"));
    }
    new QTreeWidgetItem(root, {tr("Wires (%1)").arg(h.wires.size())});
    new QTreeWidgetItem(root, {tr("Splices (%1)").arg(h.splices.size())});
    new QTreeWidgetItem(root, {tr("Flying leads and eyelets (%1)").arg(h.freeEnds.size())});
    new QTreeWidgetItem(root, {tr("Layout: %1 node(s), %2 segment(s)")
                                   .arg(h.layoutNodes.size())
                                   .arg(h.layoutSegments.size())});
    m_projectTree->expandAll();
    showSelectionInProject();
}

void MainWindow::showSelectionInProject()
{
    const QSet<QString> &connectors = m_selection->selection().connectors;
    QTreeWidgetItem *current = nullptr;
    if (connectors.size() == 1) {
        for (QTreeWidgetItemIterator it(m_projectTree); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == *connectors.begin())
                current = *it;
    }
    m_projectTree->setCurrentItem(current);
}

void MainWindow::updateTitle()
{
    const QString path = m_document->filePath();
    const QString name = path.isEmpty() ? tr("Untitled") : QFileInfo(path).fileName();
    setWindowFilePath(path);
    setWindowTitle(tr("%1[*] - %2").arg(name, QApplication::applicationDisplayName()));
    setWindowModified(m_document->isModified());
    for (Page page : kPages) {
        if (PageWindow *window = pageWindow(page)) {
            window->setWindowTitle(tr("%1 - %2[*] - %3").arg(pageTitle(page), name, QApplication::applicationDisplayName()));
            window->setWindowModified(m_document->isModified());
        }
    }
}

void MainWindow::showAbout()
{
    QMessageBox::about(this, tr("About %1").arg(QApplication::applicationDisplayName()), aboutText());
}

void MainWindow::applyViewSettings(PdfExportOptions &options)
{
    const QSettings settings;
    options.showBundleDiameters = settings.value(QStringLiteral("view/bundleDiameters"), true).toBool();
    options.connectionLists = settings.value(QStringLiteral("view/spliceCircuits"), false).toBool();
    options.singleLineWires = settings.value(QStringLiteral("view/layoutWires")).toString() == u"single";
}

QString MainWindow::aboutText()
{
    return tr("<h3>%1 %2</h3>"
           "<p>Free, open-source wiring harness design software.</p>"
           "<p>This application makes no network connections. Your designs never leave "
           "this computer.</p>"
           "<p>The Connector Library started from Loomwerks by th3cavalry, with many more pinouts by "
           "Kęstutis Česnavičius. Everyone who helped is in CONTRIBUTORS.md in the source code.</p>"
           "<p>Licensed under the GNU General Public License v3 or later.</p>")
                .arg(QApplication::applicationDisplayName(), QApplication::applicationVersion())
            + portable::aboutText();
}

} // namespace tbh::app
