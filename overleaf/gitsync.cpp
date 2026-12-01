// SPDX-License-Identifier: MIT

#include "gitsync.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>

// LaTeX build output that must never be pushed to the shared project.
// Written to .git/info/exclude, which is local and not committed.
static const char *const kExcludeBlock =
    "# --- added by Kate's Overleaf plugin: LaTeX build output ---\n"
    "*.aux\n*.log\n*.out\n*.toc\n*.lof\n*.lot\n*.fls\n*.fdb_latexmk\n*.synctex.gz\n*.synctex(busy)\n"
    "*.bbl\n*.blg\n*.bcf\n*.run.xml\n*.nav\n*.snm\n*.vrb\n*.xdv\n*.dvi\n*.idx\n*.ilg\n*.ind\n"
    "*.glo\n*.gls\n*.glg\n*.acn\n*.acr\n*.alg\n*.ist\n*.loa\n*.lol\n*.thm\n*.listing\n"
    "*.auxlock\n*-blx.bib\n_minted*/\n.kateproject.d/\n"
    "# --- end ---\n";

GitSync::GitSync(QObject *parent)
    : QObject(parent)
{
    m_proc = new QProcess(this);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_proc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus st) {
        const QString out = QString::fromLocal8Bit(m_proc->readAll()).trimmed();
        if (st != QProcess::NormalExit)
            code = -1;
        Step step = m_steps.takeFirst();
        if (step.after) {
            if (!step.after(code, out))
                return; // the callback reported the failure
        } else if (code != 0) {
            fail(out.isEmpty() ? QStringLiteral("git %1 failed").arg(step.args.value(0)) : out);
            return;
        }
        next();
    });
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            fail(QStringLiteral("git not found. Install git."));
    });
}

QProcessEnvironment GitSync::environment() const
{
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GIT_TERMINAL_PROMPT"), QStringLiteral("0")); // no tty: never hang on a prompt
    env.insert(QStringLiteral("GIT_EDITOR"), QStringLiteral("true"));
    env.insert(QStringLiteral("LC_ALL"), QStringLiteral("C"));
    // Ask for the Overleaf token in a dialog. ksshaskpass (Plasma) can also
    // remember it in KWallet, so you're asked only once.
    if (!env.contains(QStringLiteral("GIT_ASKPASS")) && !env.contains(QStringLiteral("SSH_ASKPASS"))) {
        for (const char *p : {"ksshaskpass", "ssh-askpass", "x11-ssh-askpass"}) {
            const QString exe = QStandardPaths::findExecutable(QString::fromLatin1(p));
            if (!exe.isEmpty()) {
                env.insert(QStringLiteral("GIT_ASKPASS"), exe);
                break;
            }
        }
    }
    return env;
}

QString GitSync::quick(const QString &dir, const QStringList &args, int *exitCode)
{
    QProcess p;
    p.setWorkingDirectory(dir);
    p.start(QStringLiteral("git"), args);
    if (!p.waitForFinished(5000)) {
        p.kill();
        if (exitCode)
            *exitCode = -1;
        return {};
    }
    if (exitCode)
        *exitCode = p.exitStatus() == QProcess::NormalExit ? p.exitCode() : -1;
    return QString::fromLocal8Bit(p.readAllStandardOutput());
}

QString GitSync::repoRoot(const QString &path)
{
    QFileInfo fi(path);
    const QString dir = fi.isDir() ? fi.absoluteFilePath() : fi.absolutePath();
    if (!QFileInfo(dir).isDir())
        return {};
    int code = 0;
    const QString out = quick(dir, {QStringLiteral("rev-parse"), QStringLiteral("--show-toplevel")}, &code).trimmed();
    return code == 0 ? out : QString();
}

QString GitSync::cloneUrlFor(const QString &input, const QString &gitBase)
{
    const QString s = input.trimmed();
    // a 24-hex Overleaf project id, bare or inside a project/git URL
    static const QRegularExpression idRe(QStringLiteral("^(?:https?://[^/]+/(?:project/|git/)?)?([0-9a-f]{24})/?$"));
    const auto m = idRe.match(s);
    if (m.hasMatch()) {
        QString base = gitBase.trimmed();
        while (base.endsWith(QLatin1Char('/')))
            base.chop(1);
        // Overleaf's git user is always "git"; the password is your token
        base.replace(QRegularExpression(QStringLiteral("^https://(?!git@)")), QStringLiteral("https://git@"));
        return base + QLatin1Char('/') + m.captured(1);
    }
    return s;
}

QString GitSync::remoteUrl(const QString &repo)
{
    return quick(repo, {QStringLiteral("remote"), QStringLiteral("get-url"), QStringLiteral("origin")}).trimmed();
}

QString GitSync::projectIdIn(const QString &url)
{
    static const QRegularExpression re(QStringLiteral("(?:^|/)([0-9a-f]{24})(?:\\.git)?/?$"));
    const auto m = re.match(url.trimmed());
    return m.hasMatch() ? m.captured(1) : QString();
}

QStringList GitSync::conflictedFiles(const QString &repo)
{
    return quick(repo, {QStringLiteral("diff"), QStringLiteral("--name-only"), QStringLiteral("--diff-filter=U")})
        .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
}

bool GitSync::rebaseInProgress(const QString &repo)
{
    for (const char *d : {"rebase-merge", "rebase-apply"}) {
        const QString p = quick(repo, {QStringLiteral("rev-parse"), QStringLiteral("--git-path"), QString::fromLatin1(d)}).trimmed();
        if (!p.isEmpty() && QFileInfo(QDir(repo), p).isDir())
            return true;
    }
    return false;
}

void GitSync::ensureExcludes(const QString &repo)
{
    const QString rel = quick(repo, {QStringLiteral("rev-parse"), QStringLiteral("--git-path"), QStringLiteral("info/exclude")}).trimmed();
    if (rel.isEmpty())
        return;
    const QString path = QFileInfo(QDir(repo), rel).absoluteFilePath();
    QFile f(path);
    QByteArray cur;
    if (f.open(QIODevice::ReadOnly)) {
        cur = f.readAll();
        f.close();
    }
    if (cur.contains("added by Kate's Overleaf plugin"))
        return;
    QDir().mkpath(QFileInfo(path).absolutePath());
    if (f.open(QIODevice::Append)) {
        if (!cur.isEmpty() && !cur.endsWith('\n'))
            f.write("\n");
        f.write(kExcludeBlock);
    }
}

QStringList GitSync::credentialArgs() const
{
    QUrl u(m_rememberServer.trimmed());
    if (!u.isValid() || u.host().isEmpty() || u.scheme() != QLatin1String("https"))
        return {};
    // e.g. credential.https://git.overleaf.com.helper=store
    const QString key = QStringLiteral("credential.https://") + u.host() + QStringLiteral(".helper");
    return {QStringLiteral("-c"), key + QStringLiteral("=store")};
}

bool GitSync::forgetToken() const
{
    const QUrl u(m_rememberServer.trimmed());
    if (u.host().isEmpty())
        return false;
    QProcess p;
    p.setProcessEnvironment(environment());
    p.start(QStringLiteral("git"), credentialArgs() + QStringList{QStringLiteral("credential"), QStringLiteral("reject")});
    // without a username, every saved login for that host is removed
    p.write(QByteArray("protocol=https\nhost=") + u.host().toUtf8() + QByteArray("\n\n"));
    p.closeWriteChannel();
    return p.waitForFinished(5000) && p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0;
}

void GitSync::run(const QString &dir, QList<Step> steps)
{
    m_dir = dir;
    m_steps = steps;
    m_busy = true;
    m_changedTree = false;
    m_summary.clear();
    m_proc->setProcessEnvironment(environment());
    next();
}

void GitSync::next()
{
    if (m_steps.isEmpty()) {
        succeed(m_summary);
        return;
    }
    const Step &s = m_steps.first();
    Q_EMIT progress(s.label);
    m_proc->setWorkingDirectory(m_dir);
    m_proc->start(QStringLiteral("git"), credentialArgs() + s.args);
}

void GitSync::fail(const QString &msg, const QStringList &conflicts)
{
    m_steps.clear();
    m_busy = false;
    if (m_changedTree)
        Q_EMIT treeChanged(m_repo);
    Q_EMIT finished(false, msg, conflicts);
}

void GitSync::succeed(const QString &msg)
{
    m_busy = false;
    if (m_changedTree)
        Q_EMIT treeChanged(m_repo);
    Q_EMIT finished(true, msg, {});
}

QList<GitSync::Step> GitSync::pullPushSteps(int retries)
{
    QList<Step> steps;
    steps << Step{{QStringLiteral("pull"), QStringLiteral("--rebase"), QStringLiteral("--no-edit")},
                  QStringLiteral("Pulling collaborators' changes…"),
                  [this](int code, const QString &out) {
                      m_changedTree = true;
                      if (code == 0) {
                          if (!out.contains(QLatin1String("up to date"), Qt::CaseInsensitive))
                              m_summary = QStringLiteral("Pulled changes.");
                          return true;
                      }
                      const QStringList c = conflictedFiles(m_repo);
                      if (!c.isEmpty())
                          fail(QStringLiteral("Your changes conflict with a collaborator's. Fix the marked "
                                              "sections (<<<<<<< … >>>>>>>), save, then click Continue."),
                               c);
                      else
                          fail(out);
                      return false;
                  }};
    steps << Step{{QStringLiteral("push")},
                  QStringLiteral("Pushing your changes…"),
                  [this, retries](int code, const QString &out) {
                      if (code == 0) {
                          if (!out.contains(QLatin1String("Everything up-to-date")))
                              m_summary = m_summary.isEmpty() ? QStringLiteral("Pushed your changes.")
                                                              : QStringLiteral("Pulled and pushed changes.");
                          return true;
                      }
                      // someone pushed in between: pull again and retry
                      if (retries > 0 && (out.contains(QLatin1String("fetch first")) || out.contains(QLatin1String("non-fast-forward")))) {
                          m_steps.append(pullPushSteps(retries - 1));
                          return true;
                      }
                      if (out.contains(QLatin1String("Authentication failed")) || out.contains(QLatin1String("could not read Password")))
                          fail(QStringLiteral("Authentication failed. For Overleaf, the password is a Git token "
                                              "(Overleaf → Account Settings → Git Integration)."));
                      else
                          fail(out);
                      return false;
                  }};
    return steps;
}

void GitSync::clone(const QString &url, const QString &targetDir)
{
    if (m_busy)
        return;
    m_repo = targetDir;
    const QFileInfo t(targetDir);
    QDir().mkpath(t.absolutePath());
    run(t.absolutePath(),
        {Step{{QStringLiteral("clone"), url, t.absoluteFilePath()},
              QStringLiteral("Cloning…"),
              [this, url](int code, const QString &out) {
                  if (code != 0) {
                      if (out.contains(QLatin1String("Authentication failed")) || out.contains(QLatin1String("could not read")))
                          fail(QStringLiteral("Authentication failed. Use a Git token from Overleaf → Account Settings → "
                                              "Git Integration as the password."));
                      else
                          fail(out);
                      return false;
                  }
                  ensureExcludes(m_repo);
                  m_summary = QStringLiteral("Cloned into %1").arg(m_repo);
                  return true;
              }}});
}

void GitSync::sync(const QString &repo, const QString &message)
{
    if (m_busy)
        return;
    m_repo = repo;
    if (rebaseInProgress(repo)) {
        fail(QStringLiteral("A previous sync stopped on a conflict. Resolve it and click Continue, or Abort."), conflictedFiles(repo));
        return;
    }
    ensureExcludes(repo);

    // stage tracked changes, plus new files that aren't build output
    QStringList add{QStringLiteral("add"), QStringLiteral("--")};
    const QStringList untracked =
        quick(repo, {QStringLiteral("ls-files"), QStringLiteral("--others"), QStringLiteral("--exclude-standard")})
            .split(QLatin1Char('\n'), Qt::SkipEmptyParts);
    for (const QString &f : untracked) {
        const QFileInfo fi(QDir(repo), f);
        // main.pdf next to main.tex is compiler output, figure.pdf is not
        if (fi.suffix().compare(QLatin1String("pdf"), Qt::CaseInsensitive) == 0
            && QFileInfo::exists(fi.absolutePath() + QLatin1Char('/') + fi.completeBaseName() + QStringLiteral(".tex")))
            continue;
        add << f;
    }

    QList<Step> steps;
    steps << Step{{QStringLiteral("add"), QStringLiteral("-u")}, QStringLiteral("Staging changes…"), {}};
    if (add.size() > 2)
        steps << Step{add, QStringLiteral("Adding new files…"), {}};
    steps << Step{{QStringLiteral("diff"), QStringLiteral("--cached"), QStringLiteral("--quiet")},
                  QStringLiteral("Checking for changes…"),
                  [this, message](int code, const QString &) {
                      if (code == 1) { // staged changes: commit them first
                          QStringList commit;
                          // Overleaf doesn't care who you are, but git refuses without a name
                          if (quick(m_repo, {QStringLiteral("config"), QStringLiteral("user.email")}).trimmed().isEmpty()) {
                              const QString user = qEnvironmentVariable("USER", QStringLiteral("kate"));
                              commit << QStringLiteral("-c") << QStringLiteral("user.name=") + user << QStringLiteral("-c")
                                     << QStringLiteral("user.email=") + user + QStringLiteral("@localhost");
                          }
                          commit << QStringLiteral("commit") << QStringLiteral("-m") << message;
                          m_steps.prepend(Step{commit, QStringLiteral("Committing…"), {}});
                      }
                      return true;
                  }};
    steps << pullPushSteps(2);
    run(repo, steps);
}

void GitSync::pull(const QString &repo)
{
    if (m_busy)
        return;
    m_repo = repo;
    if (rebaseInProgress(repo)) {
        fail(QStringLiteral("A previous sync stopped on a conflict. Resolve it and click Continue, or Abort."), conflictedFiles(repo));
        return;
    }
    QList<Step> steps = pullPushSteps(0);
    steps.removeLast(); // no push
    // keep local uncommitted edits across the pull
    steps.first().args << QStringLiteral("--autostash");
    run(repo, steps);
}

void GitSync::continueRebase(const QString &repo)
{
    if (m_busy)
        return;
    m_repo = repo;
    if (!conflictedFiles(repo).isEmpty()) {
        // still unmerged: check the markers are gone, then stage
        QStringList left;
        for (const QString &f : conflictedFiles(repo)) {
            QFile file(QDir(repo).filePath(f));
            if (file.open(QIODevice::ReadOnly) && file.readAll().contains("<<<<<<< "))
                left << f;
        }
        if (!left.isEmpty()) {
            fail(QStringLiteral("These files still have conflict markers:"), left);
            return;
        }
    }
    QList<Step> steps;
    steps << Step{{QStringLiteral("add"), QStringLiteral("-u")}, QStringLiteral("Staging resolved files…"), {}};
    steps << Step{{QStringLiteral("-c"), QStringLiteral("core.editor=true"), QStringLiteral("rebase"), QStringLiteral("--continue")},
                  QStringLiteral("Continuing…"),
                  [this](int code, const QString &out) {
                      m_changedTree = true;
                      if (code == 0)
                          return true;
                      const QStringList c = conflictedFiles(m_repo);
                      fail(c.isEmpty() ? out : QStringLiteral("More conflicts to resolve:"), c);
                      return false;
                  }};
    steps << pullPushSteps(2).mid(1); // push
    run(repo, steps);
}

void GitSync::abortRebase(const QString &repo)
{
    if (m_busy)
        return;
    m_repo = repo;
    run(repo,
        {Step{{QStringLiteral("rebase"), QStringLiteral("--abort")},
              QStringLiteral("Aborting…"),
              [this](int code, const QString &out) {
                  m_changedTree = true;
                  if (code != 0) {
                      fail(out);
                      return false;
                  }
                  m_summary = QStringLiteral("Sync aborted. Your commit is kept locally; Sync again when ready.");
                  return true;
              }}});
}
