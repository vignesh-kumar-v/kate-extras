// SPDX-License-Identifier: MIT
//
// Git-based sync: Overleaf's Git integration (Premium), a GitHub repo linked
// to Overleaf, or any shared repository. Runs git as a subprocess, one step
// at a time, and never blocks the UI.

#pragma once

#include <QObject>
#include <QList>
#include <QProcessEnvironment>
#include <QStringList>

#include <functional>

class QProcess;

class GitSync : public QObject
{
    Q_OBJECT
public:
    explicit GitSync(QObject *parent = nullptr);

    // Top-level directory of the repository containing path, or empty.
    static QString repoRoot(const QString &path);
    // Turns an Overleaf project URL / ID into a git URL; other URLs pass through.
    static QString cloneUrlFor(const QString &input, const QString &gitBase);
    // URL of the "origin" remote, or empty.
    static QString remoteUrl(const QString &repo);
    // Overleaf project id (24 hex digits) in a URL, or empty.
    static QString projectIdIn(const QString &url);
    static bool rebaseInProgress(const QString &repo);

    bool isBusy() const { return m_busy; }
    QString repo() const { return m_repo; }

    void clone(const QString &url, const QString &targetDir);
    void sync(const QString &repo, const QString &message); // commit + pull --rebase + push
    void pull(const QString &repo);
    void continueRebase(const QString &repo);
    void abortRebase(const QString &repo);

    // Remember the password (Overleaf Git token) for this server in
    // ~/.git-credentials (git's "store" helper, readable only by you).
    // Only URLs under this prefix are affected, e.g. https://git.overleaf.com
    void setRememberedServer(const QString &urlPrefix) { m_rememberServer = urlPrefix; }
    // Deletes the saved token for that server. Returns false if git failed.
    bool forgetToken() const;

Q_SIGNALS:
    void progress(const QString &text);
    // ok == false: message says why. conflicts: files left with conflict markers.
    void finished(bool ok, const QString &message, const QStringList &conflicts);
    void treeChanged(const QString &repo); // files on disk may have changed

private:
    struct Step {
        QStringList args;
        QString label;
        // decides what happens next; return false to stop with failure
        std::function<bool(int exitCode, const QString &out)> after;
    };
    void run(const QString &dir, QList<Step> steps);
    void next();
    void fail(const QString &msg, const QStringList &conflicts = {});
    void succeed(const QString &msg);
    void ensureExcludes(const QString &repo);
    QList<Step> pullPushSteps(int retries);
    QProcessEnvironment environment() const;
    static QString quick(const QString &dir, const QStringList &args, int *exitCode = nullptr);
    static QStringList conflictedFiles(const QString &repo);

    QProcess *m_proc = nullptr;
    QString m_dir;
    QString m_repo;
    QList<Step> m_steps;
    bool m_busy = false;
    QString m_rememberServer;
    QStringList credentialArgs() const;
    bool m_changedTree = false;
    QString m_summary;
};
