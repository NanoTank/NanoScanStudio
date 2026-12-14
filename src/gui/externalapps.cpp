// SPDX-License-Identifier: GPL-3.0-or-later
// Include GIO before Qt's signals macro.
#include <gio/gdesktopappinfo.h>

#include "externalapps.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QPromise>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUrl>

#include <algorithm>
#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>

namespace NanoScanStudio::ExternalApps {
namespace {

using namespace Qt::StringLiterals;

constexpr auto TargetKey = "ExternalApplication/target"_L1;
constexpr auto HandoffName = "scan.tiff"_L1;
constexpr qint64 RetentionSeconds = 7 * 24 * 60 * 60;

std::optional<struct stat> fileStatus(const QString &path)
{
    struct stat status{};
    if (::lstat(QFile::encodeName(path).constData(), &status) != 0)
        return {};
    return status;
}

bool privateFolder(const struct stat &status)
{
    return S_ISDIR(status.st_mode) && status.st_uid == ::geteuid() && (status.st_mode & 07777) == 0700;
}

bool privateFile(const struct stat &status)
{
    return S_ISREG(status.st_mode) && status.st_uid == ::geteuid() && status.st_nlink == 1
        && (status.st_mode & 07777) == 0600;
}

QString handoffRoot(bool create)
{
    const auto cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    if (!QDir::isAbsolutePath(cache))
        return {};
    const auto root = cache + "/io.github.nanotank.NanoScanStudio-handoffs-v1"_L1;
    if (create && (!QDir().mkpath(cache)
        || (::mkdir(QFile::encodeName(root).constData(), 0700) != 0 && errno != EEXIST)))
        return {};
    const auto status = fileStatus(root);
    return status && privateFolder(*status) ? root : QString();
}

QStringList flatpakExportFolders()
{
    const auto userData = QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation);
    const auto userFlatpak = qEnvironmentVariable("FLATPAK_USER_DIR", userData + "/flatpak"_L1);
    QStringList folders{u"/var/lib/flatpak/exports/share"_s};
    if (QDir::isAbsolutePath(userFlatpak))
        folders.prepend(userFlatpak + "/exports/share"_L1);
    return folders;
}

struct DesktopUnref
{
    void operator()(GDesktopAppInfo *info) const { g_object_unref(info); }
};
using DesktopInfo = std::unique_ptr<GDesktopAppInfo, DesktopUnref>;

DesktopInfo desktopInfo(const QString &id)
{
    if (!id.endsWith(".desktop"_L1) || id.contains(u'/') || id.contains(u'\0'))
        return {};
    if (auto *info = g_desktop_app_info_new(id.toUtf8().constData()))
        return DesktopInfo(info);
    for (const auto &folder : flatpakExportFolders()) {
        const auto path = QFile::encodeName(folder + "/applications/"_L1 + id);
        if (auto *info = g_desktop_app_info_new_from_filename(path.constData()))
            return DesktopInfo(info);
    }
    return {};
}

bool acceptsFiles(GDesktopAppInfo *info)
{
    return !g_desktop_app_info_get_is_hidden(info) && (g_app_info_supports_files(G_APP_INFO(info))
        || g_app_info_supports_uris(G_APP_INFO(info)) || g_desktop_app_info_get_boolean(info, "DBusActivatable"));
}

bool manualProgram(const QString &path)
{
    if (!QDir::isAbsolutePath(path) || path.contains(u'\0'))
        return false;
    const QFileInfo program(path);
    return program.isFile() && program.isExecutable();
}

bool availableDesktop(GDesktopAppInfo *info)
{
    if (!acceptsFiles(info))
        return false;
    if (g_desktop_app_info_get_boolean(info, "DBusActivatable"))
        return true;
    const auto executable = QString::fromUtf8(g_app_info_get_executable(G_APP_INFO(info)));
    return QDir::isAbsolutePath(executable) ? manualProgram(executable)
        : !executable.isEmpty() && !QStandardPaths::findExecutable(executable).isEmpty();
}

QIcon flatpakIcon(const QString &name)
{
    if (name.isEmpty() || name.contains(u'/'))
        return {};
    for (const auto &folder : flatpakExportFolders()) {
        const auto root = folder + "/icons/hicolor/"_L1;
        const auto vector = root + "scalable/apps/"_L1 + name + ".svg"_L1;
        if (QFileInfo(vector).isFile())
            return QIcon(vector);
        QIcon icon;
        for (const int size : {16, 24, 32, 48, 64, 128, 256, 512}) {
            const auto side = QString::number(size);
            const auto path = root + side + u'x' + side + "/apps/"_L1 + name + ".png"_L1;
            if (QFileInfo(path).isFile())
                icon.addFile(path, QSize(size, size));
        }
        if (!icon.isNull())
            return icon;
    }
    return {};
}

QIcon applicationIcon(GDesktopAppInfo *info)
{
    auto *icon = g_app_info_get_icon(G_APP_INFO(info));
    if (G_IS_THEMED_ICON(icon)) {
        const auto names = g_themed_icon_get_names(G_THEMED_ICON(icon));
        for (auto current = names; current && *current; ++current)
            if (const auto themed = QIcon::fromTheme(QString::fromUtf8(*current)); !themed.isNull())
                return themed;
        // A session started without Flatpak's XDG paths can still use its
        // exported desktop entries and their installed application icons.
        if (g_desktop_app_info_has_key(info, "X-Flatpak"))
            for (auto current = names; current && *current; ++current)
                if (const auto exported = flatpakIcon(QString::fromUtf8(*current)); !exported.isNull())
                    return exported;
    } else if (G_IS_FILE_ICON(icon)) {
        auto *path = g_file_get_path(g_file_icon_get_file(G_FILE_ICON(icon)));
        const auto cleanup = qScopeGuard([path] { g_free(path); });
        const auto local = QFile::decodeName(path);
        if (QFileInfo(local).isFile())
            return QIcon(local);
    }
    return {};
}

Application describe(GDesktopAppInfo *info, const QString &id)
{
    auto *app = G_APP_INFO(info);
    return {{Kind::Desktop, id}, QString::fromUtf8(g_app_info_get_display_name(app)), applicationIcon(info)};
}

QString portalPath(const QByteArray &appId, const QString &path)
{
    const auto flatpak = QStandardPaths::findExecutable(u"flatpak"_s);
    if (flatpak.isEmpty() || !g_application_id_is_valid(appId.constData()))
        return {};
    QProcess portal;
    portal.setStandardErrorFile(QProcess::nullDevice());
    portal.start(flatpak, {u"document-export"_s, u"--transient"_s, u"--allow-read"_s,
                           u"--forbid-write"_s, u"--forbid-delete"_s, u"--forbid-grant-permission"_s,
                           u"--app="_s + QString::fromUtf8(appId), u"--"_s, path});
    if (!portal.waitForFinished(10000)) {
        if (portal.state() != QProcess::NotRunning) {
            portal.kill();
            portal.waitForFinished();
        }
        return {};
    }
    if (portal.exitStatus() != QProcess::NormalExit || portal.exitCode() != 0)
        return {};
    const auto output = QFile::decodeName(portal.readAllStandardOutput().trimmed());
    const QFileInfo file(output);
    return file.isAbsolute() && file.fileName() == HandoffName && file.isFile() ? output : QString();
}

bool launchDesktop(GDesktopAppInfo *desktop, const QString &path)
{
    // GIO expands Desktop Entry field codes and uses org.freedesktop.Application.Open
    // for D-Bus activation. Its asynchronous reply also reports activation errors.
    auto *context = g_main_context_new();
    auto *loop = g_main_loop_new(context, FALSE);
    auto *cancel = g_cancellable_new();
    g_main_context_push_thread_default(context);
    const auto cleanup = qScopeGuard([&] {
        g_main_context_pop_thread_default(context);
        g_object_unref(cancel);
        g_main_loop_unref(loop);
        g_main_context_unref(context);
    });
    auto *timeout = g_timeout_source_new_seconds(15);
    g_source_set_callback(timeout, [](gpointer data) -> gboolean {
        g_cancellable_cancel(G_CANCELLABLE(data));
        return G_SOURCE_REMOVE;
    }, cancel, nullptr);
    g_source_attach(timeout, context);
    const auto stopTimeout = qScopeGuard([&] {
        g_source_destroy(timeout);
        g_source_unref(timeout);
    });

    struct LaunchReply
    {
        GMainLoop *loop;
        bool success = false;
    } reply{loop};
    auto uri = QUrl::fromLocalFile(path).toEncoded();
    GList files{uri.data(), nullptr, nullptr};
    g_app_info_launch_uris_async(G_APP_INFO(desktop), &files, nullptr, cancel,
        [](GObject *app, GAsyncResult *result, gpointer data) {
            auto &state = *static_cast<LaunchReply *>(data);
            state.success = g_app_info_launch_uris_finish(G_APP_INFO(app), result, nullptr);
            g_main_loop_quit(state.loop);
        }, &reply);
    g_main_loop_run(loop);
    return reply.success;
}

LaunchError startApplication(const Target &target, const QString &path)
{
    if (target.kind == Kind::Program) {
        if (!manualProgram(target.value))
            return LaunchError::Unavailable;
        QProcess program;
        program.setProgram(target.value);
        program.setArguments({path});
        program.setStandardOutputFile(QProcess::nullDevice());
        program.setStandardErrorFile(QProcess::nullDevice());
        return program.startDetached() ? LaunchError::None : LaunchError::Launch;
    }
    if (target.kind != Kind::Desktop)
        return LaunchError::Unavailable;
    const auto desktop = desktopInfo(target.value);
    if (!desktop || !availableDesktop(desktop.get()))
        return LaunchError::Unavailable;
    auto *identifier = g_desktop_app_info_get_string(desktop.get(), "X-Flatpak");
    const auto releaseId = qScopeGuard([identifier] { g_free(identifier); });
    const auto file = identifier && *identifier ? portalPath(identifier, path) : path;
    if (file.isEmpty())
        return LaunchError::Portal;
    return launchDesktop(desktop.get(), file) ? LaunchError::None : LaunchError::Launch;
}

} // namespace

Target configuredTarget()
{
    const auto fields = QSettings().value(TargetKey).toMap();
    const auto value = fields.value(u"value"_s).toString();
    const auto kind = fields.value(u"kind"_s).toString();
    if (!value.isEmpty() && kind == "desktop"_L1)
        return {Kind::Desktop, value};
    if (!value.isEmpty() && kind == "program"_L1)
        return {Kind::Program, value};
    return {};
}

void setConfiguredTarget(const Target &target)
{
    QSettings settings;
    if (target.kind == Kind::None)
        settings.remove(TargetKey);
    else
        settings.setValue(TargetKey, QVariantMap{{u"kind"_s, target.kind == Kind::Desktop ? u"desktop"_s : u"program"_s},
                                                 {u"value"_s, target.value}});
}

std::optional<Application> application(const Target &target)
{
    if (target.kind == Kind::Desktop) {
        const auto desktop = desktopInfo(target.value);
        if (desktop && availableDesktop(desktop.get()))
            return describe(desktop.get(), target.value);
    } else if (target.kind == Kind::Program && manualProgram(target.value)) {
        return Application{target, QFileInfo(target.value).fileName(), {}};
    }
    return {};
}

QList<Application> installedApplications()
{
    QList<Application> result;
    QSet<QString> seen;
    auto *apps = g_app_info_get_all();
    const auto cleanup = qScopeGuard([apps] { g_list_free_full(apps, g_object_unref); });
    for (auto *entry = apps; entry; entry = entry->next) {
        auto *app = G_APP_INFO(entry->data);
        const auto id = QString::fromUtf8(g_app_info_get_id(app));
        if (G_IS_DESKTOP_APP_INFO(app) && !id.isEmpty()) {
            seen.insert(id);
            if (g_app_info_should_show(app) && availableDesktop(G_DESKTOP_APP_INFO(app)))
                result.append(describe(G_DESKTOP_APP_INFO(app), id));
        }
    }
    for (const auto &folder : flatpakExportFolders()) {
        const auto files = QDir(folder + "/applications"_L1).entryList({u"*.desktop"_s}, QDir::Files);
        for (const auto &id : files) {
            if (seen.contains(id))
                continue;
            seen.insert(id);
            const auto desktop = desktopInfo(id);
            if (desktop && g_app_info_should_show(G_APP_INFO(desktop.get())) && availableDesktop(desktop.get()))
                result.append(describe(desktop.get(), id));
        }
    }
    std::ranges::sort(result, [](const auto &a, const auto &b) {
        const int cmp = a.name.localeAwareCompare(b.name);
        return cmp == 0 ? a.target.value < b.target.value : cmp < 0;
    });
    return result;
}

std::shared_ptr<QTemporaryDir> createHandoff()
{
    const auto root = handoffRoot(true);
    if (root.isEmpty())
        return {};
    auto directory = std::make_shared<QTemporaryDir>(root + "/handoff-XXXXXX"_L1);
    return directory->isValid() ? directory : nullptr;
}

QString handoffPath(const QTemporaryDir &directory)
{
    return directory.filePath(QString(HandoffName));
}

void cleanOldHandoffs()
{
    const auto root = handoffRoot(false);
    if (root.isEmpty())
        return;
    const QDir folder(root);
    const auto cutoff = QDateTime::currentSecsSinceEpoch() - RetentionSeconds;
    const QRegularExpression generated(u"^handoff-[A-Za-z0-9]{6}$"_s);
    const QRegularExpression staged(u"^\\.nanoscan-[A-Za-z0-9]{6}$"_s);
    const auto entries = folder.entryList({u"handoff-*"_s}, QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks);
    for (const auto &name : entries) {
        const auto path = folder.filePath(name);
        const auto status = fileStatus(path);
        if (!generated.match(name).hasMatch() || !status || !privateFolder(*status) || status->st_mtim.tv_sec >= cutoff)
            continue;
        const QDir candidate(path);
        const auto files = candidate.entryList(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
        const auto safe = [&](const QString &file) {
            const auto entry = fileStatus(candidate.filePath(file));
            return (file == HandoffName || staged.match(file).hasMatch()) && entry && privateFile(*entry);
        };
        if (!std::ranges::all_of(files, safe))
            continue;
        for (const auto &file : files)
            QFile::remove(candidate.filePath(file));
        folder.rmdir(name);
    }
}

QFuture<LaunchError> launch(const Target &target, std::shared_ptr<QTemporaryDir> directory)
{
    auto promise = std::make_shared<QPromise<LaunchError>>();
    promise->start();
    auto future = promise->future();
    QThreadPool::globalInstance()->start([target, directory = std::move(directory), promise]() mutable {
        const auto result = startApplication(target, handoffPath(*directory));
        // A D-Bus activation can time out after the request was delivered.
        if (result == LaunchError::None || (result == LaunchError::Launch && target.kind == Kind::Desktop))
            directory->setAutoRemove(false);
        directory.reset();
        promise->addResult(result);
        promise->finish();
    });
    return future;
}

} // namespace NanoScanStudio::ExternalApps
