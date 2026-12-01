// SPDX-License-Identifier: MIT

#include "overleafplugin.h"
#include "gitsync.h"

#include <KConfigGroup>
#include <KPluginFactory>
#include <KSharedConfig>
#include <KTextEditor/Application>
#include <KTextEditor/Document>
#include <KTextEditor/Editor>
#include <KTextEditor/MainWindow>
#include <KTextEditor/View>

#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QIcon>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTime>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

K_PLUGIN_FACTORY_WITH_JSON(OverleafPluginFactory, "overleafplugin.json", registerPlugin<OverleafPlugin>();)

static KConfigGroup config()
{
    return KConfigGroup(KSharedConfig::openConfig(), QStringLiteral("Overleaf"));
}

OverleafPlugin::OverleafPlugin(QObject *parent, const QVariantList &)
    : KTextEditor::Plugin(parent)
    , m_git(new GitSync(this))
{
    m_git->setRememberedServer(gitServer());
}

QObject *OverleafPlugin::createView(KTextEditor::MainWindow *mainWindow)
{
    return new OverleafView(this, mainWindow);
}

QString OverleafPlugin::website()
{
    return config().readEntry("Website", QStringLiteral("https://www.overleaf.com"));
}

QString OverleafPlugin::gitServer()
{
    return config().readEntry("GitServer", QStringLiteral("https://git.overleaf.com"));
}

QString OverleafPlugin::projectsFolder()
{
    return config().readEntry("Folder", QString(QDir::homePath() + QStringLiteral("/Overleaf")));
}

// ---------------------------------------------------------------------------

OverleafView::OverleafView(OverleafPlugin *plugin, KTextEditor::MainWindow *mw)
    : QObject(mw)
    , m_plugin(plugin)
    , m_mw(mw)
{
    m_toolview = mw->createToolView(plugin, QStringLiteral("overleaf_toolview"), KTextEditor::MainWindow::Left,
                                    QIcon(QStringLiteral(":/kateoverleaf/overleaf.svg")), // bundled, not from the icon theme
                                    QStringLiteral("Overleaf"));
    auto *root = new QWidget(m_toolview);
    auto *l = new QVBoxLayout(root);
    l->setContentsMargins(4, 4, 4, 4);

    // clone
    auto *top = new QHBoxLayout;
    auto *cloneBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("vcs-pull"), QIcon::fromTheme(QStringLiteral("download"))),
                                     QStringLiteral("Clone Project…"));
    cloneBtn->setToolTip(QStringLiteral("Clone an Overleaf project with Git. Paste its link (from the browser's address bar),\n"
                                        "its ID, or any other Git URL."));
    auto *menuBtn = new QToolButton;
    menuBtn->setIcon(QIcon::fromTheme(QStringLiteral("application-menu"), QIcon::fromTheme(QStringLiteral("configure"))));
    menuBtn->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(menuBtn);
    menu->addAction(QIcon::fromTheme(QStringLiteral("dialog-password")), QStringLiteral("Create a Git Token…"), this, [] {
        // Overleaf → Account Settings → Git Integration, in your own browser
        QDesktopServices::openUrl(QUrl(OverleafPlugin::website() + QStringLiteral("/user/settings")));
    });
    menu->addAction(QIcon::fromTheme(QStringLiteral("edit-delete")), QStringLiteral("Forget Saved Git Token"), this, [this] {
        if (m_plugin->git()->forgetToken())
            appendLog(QStringLiteral("Removed the saved token for %1 from ~/.git-credentials. Git will ask again next time.")
                          .arg(QUrl(OverleafPlugin::gitServer()).host()),
                      false);
        else
            appendLog(QStringLiteral("Could not remove the saved token."), true);
    });
    menu->addAction(QIcon::fromTheme(QStringLiteral("configure")), QStringLiteral("Settings…"), this, &OverleafView::configure);
    menuBtn->setMenu(menu);
    top->addWidget(cloneBtn, 1);
    top->addWidget(menuBtn);
    l->addLayout(top);

    auto *help = new QLabel(QStringLiteral(
        "<small>Uses Overleaf's Git integration (Premium; many university licences include it). "
        "When git asks for a password, paste a <b>Git token</b> from Overleaf → Account Settings → Git Integration "
        "(menu → <i>Create a Git Token</i>). It is asked once, then kept in <i>~/.git-credentials</i>, readable only by you. "
        "Kate never sees your Overleaf login.</small>"));
    help->setWordWrap(true);
    l->addWidget(help);

    // current file
    auto *cg = new QGroupBox(QStringLiteral("This file"));
    auto *cl = new QVBoxLayout(cg);
    m_current = new QLabel;
    m_current->setWordWrap(true);
    m_current->setTextFormat(Qt::RichText);
    cl->addWidget(m_current);
    auto *row = new QHBoxLayout;
    m_syncBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("view-refresh")), QStringLiteral("Sync"));
    m_syncBtn->setToolTip(QStringLiteral("Save, commit your changes, pull your co-authors' changes and push yours"));
    m_pullBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("vcs-pull"), QIcon::fromTheme(QStringLiteral("go-down"))), QStringLiteral("Pull"));
    m_pullBtn->setToolTip(QStringLiteral("Get your co-authors' changes without sending yours"));
    m_continueBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("dialog-ok")), QStringLiteral("Continue"));
    m_continueBtn->setToolTip(QStringLiteral("Conflicts fixed and saved: finish the sync"));
    m_abortBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("dialog-cancel")), QStringLiteral("Abort"));
    m_abortBtn->setToolTip(QStringLiteral("Undo the pull and go back to your version"));
    m_webBtn = new QPushButton(QIcon::fromTheme(QStringLiteral("internet-web-browser")), QStringLiteral("Open in Overleaf"));
    m_webBtn->setToolTip(QStringLiteral("Open this project in your web browser"));
    for (QPushButton *b : {m_syncBtn, m_pullBtn, m_continueBtn, m_abortBtn, m_webBtn})
        row->addWidget(b);
    row->addStretch();
    cl->addLayout(row);
    l->addWidget(cg);

    m_log = new QPlainTextEdit;
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(300);
    m_log->setPlaceholderText(QStringLiteral("Activity"));
    l->addWidget(m_log, 1);

    // wiring
    connect(cloneBtn, &QPushButton::clicked, this, &OverleafView::cloneProject);
    connect(m_mw, &KTextEditor::MainWindow::viewChanged, this, &OverleafView::updateCurrent);

    GitSync *git = m_plugin->git();
    connect(git, &GitSync::progress, this, [this](const QString &t) { m_current->setText(t.toHtmlEscaped()); });
    connect(git, &GitSync::treeChanged, this, &OverleafView::reloadDocsUnder);
    connect(git, &GitSync::finished, this, [this, git](bool ok, const QString &msg, const QStringList &conflicts) {
        if (!msg.isEmpty())
            appendLog(msg, !ok);
        else if (ok)
            appendLog(QStringLiteral("Everything is up to date."), false);
        for (const QString &f : conflicts) {
            appendLog(QStringLiteral("  conflict: %1").arg(f), true);
            m_mw->openUrl(QUrl::fromLocalFile(QDir(git->repo()).filePath(f)));
        }
        if (m_ownsClone) {
            m_ownsClone = false;
            if (ok)
                openMainTex(git->repo());
        }
        m_repoCache.clear();
        updateCurrent();
    });
    connect(m_syncBtn, &QPushButton::clicked, this, [this] {
        const QString repo = currentRepo();
        if (repo.isEmpty())
            return;
        saveDocsUnder(repo);
        m_plugin->git()->sync(repo, QStringLiteral("Update from Kate"));
        updateCurrent();
    });
    connect(m_pullBtn, &QPushButton::clicked, this, [this] {
        const QString repo = currentRepo();
        if (repo.isEmpty())
            return;
        saveDocsUnder(repo);
        m_plugin->git()->pull(repo);
        updateCurrent();
    });
    connect(m_continueBtn, &QPushButton::clicked, this, [this] {
        const QString repo = currentRepo();
        saveDocsUnder(repo);
        m_plugin->git()->continueRebase(repo);
    });
    connect(m_abortBtn, &QPushButton::clicked, this, [this] { m_plugin->git()->abortRebase(currentRepo()); });
    connect(m_webBtn, &QPushButton::clicked, this, [this] {
        const QString id = GitSync::projectIdIn(GitSync::remoteUrl(currentRepo()));
        if (!id.isEmpty())
            QDesktopServices::openUrl(QUrl(OverleafPlugin::website() + QStringLiteral("/project/") + id));
    });

    updateCurrent();
}

OverleafView::~OverleafView()
{
    delete m_toolview;
}

void OverleafView::appendLog(const QString &text, bool error)
{
    const QString line = QTime::currentTime().toString(QStringLiteral("HH:mm  ")) + text;
    m_log->appendHtml(error ? QStringLiteral("<span style='color:#d33'>%1</span>").arg(line.toHtmlEscaped()) : line.toHtmlEscaped());
}

QString OverleafView::currentRepo()
{
    KTextEditor::View *v = m_mw->activeView();
    if (!v || !v->document()->url().isLocalFile())
        return {};
    const QString dir = QFileInfo(v->document()->url().toLocalFile()).absolutePath();
    if (!m_repoCache.contains(dir))
        m_repoCache.insert(dir, GitSync::repoRoot(dir));
    return m_repoCache.value(dir);
}

void OverleafView::updateCurrent()
{
    for (QPushButton *b : {m_syncBtn, m_pullBtn, m_continueBtn, m_abortBtn, m_webBtn})
        b->hide();
    KTextEditor::View *v = m_mw->activeView();
    if (!v || !v->document()->url().isLocalFile()) {
        m_current->setText(QStringLiteral("No file open."));
        return;
    }
    const QString repo = currentRepo();
    if (repo.isEmpty()) {
        m_current->setText(QStringLiteral("Not in a Git repository. Clone a project to start."));
        return;
    }
    if (m_plugin->git()->isBusy()) {
        m_current->setText(QStringLiteral("Git: working…"));
        return;
    }
    const QString projectId = GitSync::projectIdIn(GitSync::remoteUrl(repo));
    const bool rebasing = GitSync::rebaseInProgress(repo);
    m_current->setText(QStringLiteral("%1 <b>%2</b>%3")
                           .arg(projectId.isEmpty() ? QStringLiteral("Git repository") : QStringLiteral("Overleaf project"),
                                QFileInfo(repo).fileName().toHtmlEscaped(),
                                rebasing ? QStringLiteral("<br><b style='color:#d33'>Sync stopped on a conflict.</b> Fix the marked "
                                                          "sections, save, then Continue.")
                                         : QString()));
    m_continueBtn->setVisible(rebasing);
    m_abortBtn->setVisible(rebasing);
    m_syncBtn->setVisible(!rebasing);
    m_pullBtn->setVisible(!rebasing);
    m_webBtn->setVisible(!projectId.isEmpty());
}

static bool dirIsEmpty(const QString &dir)
{
    return !QFileInfo::exists(dir) || QDir(dir).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
}

void OverleafView::cloneProject()
{
    if (m_plugin->git()->isBusy()) {
        appendLog(QStringLiteral("Git is busy, try again in a moment."), true);
        return;
    }
    bool ok = false;
    const QString input = QInputDialog::getText(m_mw->window(), QStringLiteral("Clone Project"),
                                                QStringLiteral("Overleaf project link or ID (or any Git URL):"), QLineEdit::Normal,
                                                QString(), &ok)
                              .trimmed();
    if (!ok || input.isEmpty())
        return;
    const QString url = GitSync::cloneUrlFor(input, OverleafPlugin::gitServer());
    QString name = GitSync::projectIdIn(url);
    if (name.isEmpty())
        name = QUrl(url).fileName().remove(QRegularExpression(QStringLiteral("\\.git$")));
    if (name.isEmpty())
        name = QStringLiteral("project");
    const QString dir = QInputDialog::getText(m_mw->window(), QStringLiteral("Clone Project"),
                                              QStringLiteral("Clone <b>%1</b> into this folder (rename it if you like):").arg(url.toHtmlEscaped()),
                                              QLineEdit::Normal, OverleafPlugin::projectsFolder() + QLatin1Char('/') + name, &ok)
                            .trimmed();
    if (!ok || dir.isEmpty())
        return;
    if (!dirIsEmpty(dir)) {
        appendLog(QStringLiteral("%1 already exists and isn't empty.").arg(dir), true);
        return;
    }
    appendLog(QStringLiteral("Cloning %1 … When asked for a password, paste your Overleaf Git token.").arg(url), false);
    m_ownsClone = true;
    m_plugin->git()->clone(url, dir);
}

void OverleafView::openMainTex(const QString &dir)
{
    QString best;
    QDirIterator it(dir, {QStringLiteral("*.tex")}, QDir::Files, QDirIterator::Subdirectories);
    while (best.isEmpty() && it.hasNext()) {
        const QString f = it.next();
        if (f.contains(QLatin1String("/.")))
            continue;
        QFile file(f);
        if (file.open(QIODevice::ReadOnly) && file.read(8192).contains("\\documentclass"))
            best = f;
    }
    if (!best.isEmpty())
        m_mw->openUrl(QUrl::fromLocalFile(best));
}

void OverleafView::saveDocsUnder(const QString &dir)
{
    if (dir.isEmpty())
        return;
    for (KTextEditor::Document *d : KTextEditor::Editor::instance()->application()->documents()) {
        if (d->isModified() && d->url().isLocalFile() && d->url().toLocalFile().startsWith(dir + QLatin1Char('/')))
            d->documentSave();
    }
}

void OverleafView::reloadDocsUnder(const QString &dir)
{
    // after a pull: show the new contents without "file changed on disk" prompts
    for (KTextEditor::Document *d : KTextEditor::Editor::instance()->application()->documents()) {
        if (d->isModified() || !d->url().isLocalFile() || !d->url().toLocalFile().startsWith(dir + QLatin1Char('/')))
            continue;
        QFile f(d->url().toLocalFile());
        if (f.open(QIODevice::ReadOnly) && QString::fromUtf8(f.readAll()) != d->text())
            d->documentReload();
    }
}

void OverleafView::configure()
{
    QDialog dlg(m_mw->window());
    dlg.setWindowTitle(QStringLiteral("Overleaf Settings"));
    auto *form = new QFormLayout(&dlg);
    auto *web = new QLineEdit(OverleafPlugin::website());
    auto *git = new QLineEdit(OverleafPlugin::gitServer());
    auto *folder = new QLineEdit(OverleafPlugin::projectsFolder());
    form->addRow(QStringLiteral("Website:"), web);
    form->addRow(QStringLiteral("Git server:"), git);
    form->addRow(QStringLiteral("Clone into:"), folder);
    auto *note = new QLabel(QStringLiteral("<small>Change these only for a self-hosted Overleaf Server Pro, whose Git server "
                                           "is usually <i>https://your-server/git</i>.</small>"));
    note->setWordWrap(true);
    form->addRow(note);
    auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(bb);
    connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    if (dlg.exec() != QDialog::Accepted)
        return;
    KConfigGroup g = config();
    g.writeEntry("Website", web->text().trimmed());
    g.writeEntry("GitServer", git->text().trimmed());
    g.writeEntry("Folder", folder->text().trimmed());
    g.sync();
    m_plugin->git()->setRememberedServer(OverleafPlugin::gitServer());
}

#include "overleafplugin.moc"
