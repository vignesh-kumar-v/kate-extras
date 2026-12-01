// SPDX-FileCopyrightText: 2026 Madhesh
// SPDX-License-Identifier: GPL-3.0-or-later

#pragma once

#include <KTextEditor/Plugin>

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariant>

namespace KTextEditor { class MainWindow; class View; class Document; }
namespace KParts { class ReadOnlyPart; }
namespace Okular { class ViewerInterface; }

class QAction;
class QCheckBox;
class QLabel;
class QPlainTextEdit;
class QProcess;
class QStackedWidget;
class QWebEngineView;
class QToolButton;

class TexMdPlugin : public KTextEditor::Plugin
{
    Q_OBJECT
public:
    explicit TexMdPlugin(QObject *parent, const QVariantList & = QVariantList());
    QObject *createView(KTextEditor::MainWindow *mainWindow) override;
};

class TexMdView : public QObject
{
    Q_OBJECT
public:
    TexMdView(TexMdPlugin *plugin, KTextEditor::MainWindow *mainWindow);
    ~TexMdView() override;

private Q_SLOTS:
    // inverse search: Shift+click in the PDF -> jump to source line
    void onSourceReference(const QString &absFileName, int line, int column);

private:
    enum class Kind { None, Markdown, Tex };

    void onViewChanged(KTextEditor::View *view);
    Kind kindOf(KTextEditor::Document *doc) const;

    // markdown
    void pushMarkdown();
    void onWebLoaded(bool ok);
    void syncMarkdownScroll(); // cursor line -> preview position
    int mdCursorLine() const;

    // latex
    void updateTexPage();       // pick the PDF to show for the current root
    void setTexIdleStatus();
    void compile();             // full build: real PDF next to the source
    void onCompileFinished(int exitCode);
    void buildClicked();        // save the project's documents, then compile()
    void liveBuild();           // preview build of the unsaved buffers, in the cache
    void onLiveFinished(int exitCode);
    void setLive(bool on);
    QString rootTexFile() const;
    QString magicComment(const QString &key) const;
    QString engineArg() const;
    void showErrors(const QString &output, const QString &root, bool live);
    void showPdf(const QString &pdfPath, bool forceReload = false);
    bool ensurePart();
    void forwardSearch(); // cursor line -> PDF location
    QString pdfForRoot(const QString &root) const;     // the built PDF
    QString livePdfForRoot(const QString &root) const; // the live-preview PDF
    QString previewPdfForRoot(const QString &root) const;
    QString liveDirFor(const QString &root) const;
    QString toLivePath(const QString &root, const QString &realPath) const;
    QString fromLivePath(const QString &root, const QString &path) const;

    KTextEditor::MainWindow *m_mw;
    QWidget *m_toolview = nullptr;
    QStackedWidget *m_stack = nullptr;

    QWidget *m_infoPage = nullptr;
    QLabel *m_infoLabel = nullptr;

    QWebEngineView *m_web = nullptr;
    bool m_webReady = false;
    QTimer m_mdTimer;

    QWidget *m_texPage = nullptr;
    QLabel *m_status = nullptr;
    QCheckBox *m_liveCheck = nullptr;
    QToolButton *m_compileBtn = nullptr;
    QAction *m_buildOnSaveAction = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QWidget *m_pdfHolder = nullptr;
    QPointer<KParts::ReadOnlyPart> m_part;
    Okular::ViewerInterface *m_viewer = nullptr; // same object as m_part, if it's Okular
    QAction *m_syncAction = nullptr;
    QTimer m_followTimer;            // debounce for cursor-follow
    int m_lastSyncedLine = -1;
    QLabel *m_pdfPlaceholder = nullptr;
    QProcess *m_proc = nullptr;      // full build
    bool m_recompileQueued = false;
    QString m_runningRoot;
    QProcess *m_liveProc = nullptr;  // live preview build
    bool m_liveQueued = false;
    QString m_liveRoot;
    QTimer m_liveTimer;              // debounce for live preview
    bool m_live = true;
    bool m_buildOnSave = false;
    bool m_savingForBuild = false;

    QPointer<KTextEditor::Document> m_doc;
    QPointer<KTextEditor::View> m_view;
    QList<QMetaObject::Connection> m_docConns;
    Kind m_kind = Kind::None;
};
