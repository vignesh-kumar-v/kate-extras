// SPDX-License-Identifier: MIT
//
// Overleaf projects in Kate, through Overleaf's official Git integration:
// clone a project, then Sync (commit, pull, push) as you work. Kate never
// signs in to Overleaf; git asks for your Git token.

#pragma once

#include <KTextEditor/Plugin>

#include <QHash>
#include <QVariant>

namespace KTextEditor { class MainWindow; }
class GitSync;
class QLabel;
class QPlainTextEdit;
class QPushButton;
class QWidget;

class OverleafPlugin : public KTextEditor::Plugin
{
    Q_OBJECT
public:
    explicit OverleafPlugin(QObject *parent, const QVariantList & = QVariantList());
    QObject *createView(KTextEditor::MainWindow *mainWindow) override;

    GitSync *git() const { return m_git; }

    // settings
    static QString website();   // https://www.overleaf.com
    static QString gitServer(); // https://git.overleaf.com
    static QString projectsFolder();

private:
    GitSync *m_git; // one git operation at a time, across all windows
};

class OverleafView : public QObject
{
    Q_OBJECT
public:
    OverleafView(OverleafPlugin *plugin, KTextEditor::MainWindow *mw);
    ~OverleafView() override;

private:
    void updateCurrent();
    void appendLog(const QString &text, bool error);
    void cloneProject();
    void configure();
    QString currentRepo();
    void saveDocsUnder(const QString &dir);
    void reloadDocsUnder(const QString &dir);
    void openMainTex(const QString &dir);

    OverleafPlugin *m_plugin;
    KTextEditor::MainWindow *m_mw;
    QWidget *m_toolview = nullptr;
    QLabel *m_current = nullptr;
    QPushButton *m_syncBtn = nullptr;
    QPushButton *m_pullBtn = nullptr;
    QPushButton *m_continueBtn = nullptr;
    QPushButton *m_abortBtn = nullptr;
    QPushButton *m_webBtn = nullptr;
    QPlainTextEdit *m_log = nullptr;
    QHash<QString, QString> m_repoCache; // dir -> repo root ("" = none)
    bool m_ownsClone = false;            // this window started the running clone
};
