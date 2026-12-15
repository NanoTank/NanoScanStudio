// SPDX-License-Identifier: GPL-3.0-or-later
#include "activejobstore.h"

#include "controlprotocol.h"

#include <QFile>
#include <QStandardPaths>
#include <QThreadPool>
#include <QUuid>
#include <QtEndian>

#include <cerrno>
#include <cstdio>
#include <dirent.h>
#include <fcntl.h>
#include <linux/magic.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/statfs.h>
#include <sys/statvfs.h>
#include <unistd.h>
#include <utility>

namespace NanoScanStudio::Capture {

struct Directory
{
    explicit Directory(int descriptor) : fd(descriptor) {}
    ~Directory()
    {
        const int error = errno;
        ::close(fd);
        errno = error;
    }
    Directory(const Directory &) = delete;
    Directory &operator=(const Directory &) = delete;
    int fd;
};

namespace {

using namespace Qt::StringLiterals;

constexpr char Part[] = "source.part";
constexpr char Raw[] = "source.raw";
constexpr int DirectoryFlags = O_DIRECTORY | O_RDONLY | O_NOFOLLOW | O_CLOEXEC;
constexpr mode_t PrivateDirectory = 0700;
constexpr mode_t PartialFile = 0600;
constexpr mode_t ClosedFile = 0400;

Problem storageError(Stage stage)
{
    switch (errno) {
    case ENOSPC: return {Error::NoSpace, stage, {}};
    case EDQUOT: return {Error::Quota, stage, {}};
    case EFBIG: return {Error::ResourceLimit, stage, {}};
    default: return {Error::Storage, stage, {}};
    }
}

QString newId()
{
    return QUuid::createUuid().toString(QUuid::Id128);
}

QByteArray instanceName(const QString &id)
{
    return "instance-" + id.toLatin1();
}

QByteArray jobName(const QString &id)
{
    return "job-" + id.toLatin1();
}

std::unique_ptr<Directory> directory(int parent, const char *name)
{
    const int fd = ::openat(parent, name, DirectoryFlags);
    return fd < 0 ? nullptr : std::make_unique<Directory>(fd);
}

bool privateDirectory(int fd)
{
    struct stat status{};
    if (::fstat(fd, &status) != 0)
        return false;
    if (status.st_uid == ::geteuid() && (status.st_mode & 07777) == PrivateDirectory)
        return true;
    errno = EACCES;
    return false;
}

bool sameFilesystem(int parent, int child)
{
    struct stat parentStatus{}, childStatus{};
    if (::fstat(parent, &parentStatus) != 0 || ::fstat(child, &childStatus) != 0)
        return false;
    if (parentStatus.st_dev == childStatus.st_dev)
        return true;
    errno = EXDEV;
    return false;
}

std::unique_ptr<Directory> privateChild(int parent, const char *name, bool create = false)
{
    if (create && ::mkdirat(parent, name, PrivateDirectory) != 0)
        return {};
    auto child = directory(parent, name);
    if (!child || !privateDirectory(child->fd) || !sameFilesystem(parent, child->fd))
        return {};
    return child;
}

bool diskFilesystem(int fd)
{
    struct statfs status{};
    if (::fstatfs(fd, &status) != 0)
        return false;
    switch (status.f_type) {
    case EXT4_SUPER_MAGIC:
    case XFS_SUPER_MAGIC:
    case BTRFS_SUPER_MAGIC:
    case F2FS_SUPER_MAGIC:
    case 0x2fc12fc1: // ZFS
        return true;
    default:
        errno = ENOTSUP;
        return false;
    }
}

std::unique_ptr<Directory> jobRoot(bool create)
{
    const auto cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation);
    const auto path = QFile::encodeName(cache + "/io.github.nanotank.NanoScanStudio-active-jobs-v1"_L1);
    if (!cache.startsWith(u'/') || cache.contains(u'\0')) {
        errno = EINVAL;
        return {};
    }
    auto parent = directory(AT_FDCWD, "/");
    const auto components = path.split('/');
    for (qsizetype i = 1; parent && i < components.size(); ++i) {
        const auto &name = components.at(i);
        if (name.isEmpty() && i != components.size() - 1)
            continue;
        if (name == "." || name == "..") {
            errno = EINVAL;
            return {};
        }
        auto child = directory(parent->fd, name.constData());
        if (!child && errno == ENOENT && create) {
            if (::mkdirat(parent->fd, name.constData(), PrivateDirectory) != 0 && errno != EEXIST)
                return {};
            child = directory(parent->fd, name.constData());
        }
        parent = std::move(child);
    }
    if (!parent || !privateDirectory(parent->fd) || !diskFilesystem(parent->fd))
        return {};
    return parent;
}

bool lock(int fd, int operation)
{
    int result;
    do {
        result = ::flock(fd, operation);
    } while (result < 0 && errno == EINTR);
    return result == 0;
}

bool privateFile(const struct stat &status, mode_t mode)
{
    return S_ISREG(status.st_mode) && status.st_uid == ::geteuid()
        && status.st_nlink == 1 && (status.st_mode & 07777) == mode;
}

bool validProfile(QByteArrayView profile, bool gray)
{
    // Validate the attachment envelope and its match to the sample layout.
    if (profile.isEmpty())
        return true;
    if (profile.size() < 132 || profile.size() > MaxIccProfileBytes
        || qFromBigEndian<quint32>(profile.data()) != profile.size()
        || profile.sliced(36, 4) != "acsp" || profile.sliced(16, 4) != (gray ? "GRAY" : "RGB "))
        return false;
    const auto count = qFromBigEndian<quint32>(profile.data() + 128);
    if (count > (profile.size() - 132) / 12)
        return false;
    for (quint32 n = 0; n < count; ++n) {
        const auto *tag = profile.data() + 132 + n * 12;
        const auto offset = qFromBigEndian<quint32>(tag + 4);
        const auto size = qFromBigEndian<quint32>(tag + 8);
        if (offset < 132 + count * 12 || offset > profile.size() || size > profile.size() - offset)
            return false;
    }
    return true;
}

template <typename Visitor>
void forEachDirectoryEntry(int fd, Visitor visit)
{
    const int descriptor = ::openat(fd, ".", DirectoryFlags);
    if (descriptor < 0)
        return;
    if (auto *stream = ::fdopendir(descriptor)) {
        while (const auto *entry = ::readdir(stream))
            visit(QByteArray(entry->d_name));
        ::closedir(stream);
    } else {
        ::close(descriptor);
    }
}

bool generatedName(const QByteArray &name, QByteArrayView prefix)
{
    return name.startsWith(prefix)
        && Control::validIdentifier(QString::fromLatin1(QByteArrayView(name).sliced(prefix.size())));
}

void removeJob(int instance, const QByteArray &name)
{
    const auto job = privateChild(instance, name.constData());
    if (!job || !lock(job->fd, LOCK_EX | LOCK_NB))
        return;
    for (const char *entry : {Part, Raw}) {
        struct stat status{};
        if (::fstatat(job->fd, entry, &status, AT_SYMLINK_NOFOLLOW) == 0
            && (privateFile(status, ClosedFile) || (entry == Part && privateFile(status, PartialFile))))
            ::unlinkat(job->fd, entry, 0);
    }
    ::unlinkat(instance, name.constData(), AT_REMOVEDIR);
}

// Called under the root lock. Unknown entries and unverified objects are left alone.
void removeStaleInstance(int root, const QByteArray &name)
{
    const auto instance = privateChild(root, name.constData());
    if (!instance || !lock(instance->fd, LOCK_EX | LOCK_NB))
        return;
    forEachDirectoryEntry(instance->fd, [&](const QByteArray &job) {
        if (generatedName(job, "job-"))
            removeJob(instance->fd, job);
    });
    ::unlinkat(root, name.constData(), AT_REMOVEDIR);
}

template <class T>
void deleteOnIoThread(T *object)
{
    QThreadPool::globalInstance()->start([object] { delete object; });
}

} // namespace

JobStore::JobStore(QString id, std::unique_ptr<Directory> root, std::unique_ptr<Directory> instance)
    : m_id(std::move(id)), m_root(std::move(root)), m_instance(std::move(instance))
{
}

JobStore::~JobStore()
{
    if (lock(m_root->fd, LOCK_EX)) {
        m_instance.reset();
        removeStaleInstance(m_root->fd, instanceName(m_id));
    }
}

std::shared_ptr<JobStore> JobStore::create(Problem &problem)
{
    auto root = jobRoot(true);
    if (!root || !lock(root->fd, LOCK_EX)) {
        problem = storageError(Stage::Prepare);
        return {};
    }

    forEachDirectoryEntry(root->fd, [&](const QByteArray &name) {
        if (generatedName(name, "instance-"))
            removeStaleInstance(root->fd, name);
    });

    const auto id = newId();
    auto instance = privateChild(root->fd, instanceName(id).constData(), true);
    if (!instance || !lock(instance->fd, LOCK_SH)) {
        problem = storageError(Stage::Prepare);
        return {};
    }
    if (!lock(root->fd, LOCK_UN)) {
        problem = storageError(Stage::Prepare);
        return {};
    }
    return {new JobStore(id, std::move(root), std::move(instance)), deleteOnIoThread<JobStore>};
}

std::shared_ptr<Job> JobStore::createJob(Problem &problem) const
{
    Target target{m_id, newId(), newId()};
    auto job = privateChild(m_instance->fd, jobName(target.job).constData(), true);
    if (!job) {
        problem = storageError(Stage::Prepare);
        return {};
    }
    return {new Job(shared_from_this(), std::move(target), std::move(job)), deleteOnIoThread<Job>};
}

Job::Job(std::shared_ptr<const JobStore> store, Target target, std::unique_ptr<Directory> directory)
    : m_store(std::move(store)), m_target(std::move(target)), m_directory(std::move(directory))
{
}

Job::~Job()
{
    // Validation may have held a shared lock on this descriptor.
    m_directory.reset();
    removeJob(m_store->m_instance->fd, jobName(m_target.job));
}

Result Job::validate(const QJsonObject &metadata, QByteArray iccProfile) const
{
    auto image = decodeImage(metadata);
    const Result invalid{{Error::InvalidData, Stage::Validate, {}}, {}};
    if (!image || !validProfile(iccProfile, image->frames.front().format == Format::Gray)
        || !lock(m_directory->fd, LOCK_SH | LOCK_NB))
        return invalid;

    const int fd = ::openat(m_directory->fd, Raw, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) {
        if (errno == ENOENT || errno == ELOOP)
            return invalid;
        return {storageError(Stage::Validate), {}};
    }
    struct stat status{};
    if (::fstat(fd, &status) != 0) {
        const auto problem = storageError(Stage::Validate);
        ::close(fd);
        return {problem, {}};
    }
    if (privateFile(status, ClosedFile) && status.st_size == image->bytes && sameFilesystem(m_directory->fd, fd))
        return {{}, PageRef(new Page(shared_from_this(), std::move(*image), fd, std::move(iccProfile)))};
    ::close(fd);
    return invalid;
}

Page::Page(std::shared_ptr<const Job> job, Image image, int fd, QByteArray iccProfile,
           std::optional<MultiSampling> multiSampling)
    : m_job(std::move(job)), m_image(std::move(image)), m_fd(fd), m_iccProfile(std::move(iccProfile)),
      m_multiSampling(multiSampling)
{
}

Page::~Page()
{
    ::close(m_fd);
}

PageRef Page::withScannerProfile(QByteArray iccProfile) const
{
    const QByteArrayView data(iccProfile);
    if (!data.isEmpty()
        && (!validProfile(data, m_image.frames.front().format == Format::Gray) || data.sliced(12, 4) != "scnr"
            || (data.sliced(20, 4) != "XYZ " && data.sliced(20, 4) != "Lab ")
            || qFromBigEndian<quint32>(data.data() + 128) == 0))
        return {};
    const int fd = ::fcntl(m_fd, F_DUPFD_CLOEXEC, 0);
    if (fd < 0)
        return {};
    return PageRef(new Page(m_job, m_image, fd, std::move(iccProfile), m_multiSampling));
}

PageRef Page::withMultiSampling(MultiSampling info) const
{
    if (m_image.frames.front().depth != 16 || (info.scannerDepth != 8 && info.scannerDepth != 16)
        || (info.requestedPasses != 3 && info.requestedPasses != 5)
        || info.usedPasses < 2 || info.usedPasses > info.requestedPasses)
        return {};
    const int fd = ::fcntl(m_fd, F_DUPFD_CLOEXEC, 0);
    if (fd < 0)
        return {};
    return PageRef(new Page(m_job, m_image, fd, m_iccProfile, info));
}

const Target &Page::target() const
{
    return m_job->target();
}

qint64 Page::read(qint64 offset, std::span<char> buffer) const
{
    if (offset < 0 || offset > m_image.bytes || buffer.size() > BlockBytes)
        return -1;
    const auto count = qMin(qint64(buffer.size()), m_image.bytes - offset);
    ssize_t result;
    do {
        result = ::pread(m_fd, buffer.data(), size_t(count), off_t(offset));
    } while (result < 0 && errno == EINTR);
    return result;
}

Writer::Writer(std::unique_ptr<Directory> instance, std::unique_ptr<Directory> job, int fd)
    : m_instance(std::move(instance)), m_job(std::move(job)), m_fd(fd)
{
}

Writer::~Writer()
{
    if (m_fd >= 0)
        ::close(m_fd);
    ::unlinkat(m_job->fd, Part, 0);
}

std::unique_ptr<Writer> Writer::open(const Target &target, Problem &problem)
{
    if (!Control::validIdentifier(target.instance) || !Control::validIdentifier(target.job)
        || !Control::validIdentifier(target.image)) {
        problem = {Error::InvalidData, Stage::Prepare, {}};
        return {};
    }
    const auto root = jobRoot(false);
    if (!root || !lock(root->fd, LOCK_EX)) {
        problem = storageError(Stage::Prepare);
        return {};
    }
    auto instance = privateChild(root->fd, instanceName(target.instance).constData());
    if (!instance || !lock(instance->fd, LOCK_SH | LOCK_NB)) {
        problem = storageError(Stage::Prepare);
        return {};
    }
    auto job = privateChild(instance->fd, jobName(target.job).constData());
    if (!job || !lock(job->fd, LOCK_EX | LOCK_NB)) {
        problem = storageError(Stage::Prepare);
        return {};
    }
    const int fd = ::openat(job->fd, Part, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, PartialFile);
    if (fd < 0) {
        problem = storageError(Stage::Prepare);
        return {};
    }
    return std::unique_ptr<Writer>(new Writer(std::move(instance), std::move(job), fd));
}

Problem Writer::checkSpace(qint64 bytes, Stage stage) const
{
    if (bytes <= 0 || bytes > MaxImageBytes - m_written)
        return {Error::ResourceLimit, stage, {}};
    struct statvfs space{};
    if (::fstatvfs(m_fd, &space) < 0)
        return storageError(stage);
    if (!space.f_frsize)
        return {Error::Storage, stage, {}};
    const auto wanted = quint64(bytes + StorageReserve);
    const auto blocks = wanted / space.f_frsize + (wanted % space.f_frsize != 0);
    if (space.f_bavail < blocks)
        return {Error::NoSpace, stage, {}};
    return {};
}

Problem Writer::append(QByteArrayView block)
{
    if (block.isEmpty() || block.size() > BlockBytes)
        return {Error::ResourceLimit, Stage::Write, {}};
    if (auto problem = checkSpace(block.size(), Stage::Write); problem.error != Error::None)
        return problem;
    ssize_t count;
    do {
        count = ::write(m_fd, block.data(), size_t(block.size()));
    } while (count < 0 && errno == EINTR);
    if (count < 0)
        return storageError(Stage::Write);
    if (count != block.size())
        return {Error::ShortWrite, Stage::Write, {}};
    m_written += count;
    return {};
}

Problem Writer::finish(qint64 bytes)
{
    struct stat status{};
    if (::fstat(m_fd, &status) != 0)
        return storageError(Stage::Finalize);
    if (!privateFile(status, PartialFile) || bytes <= 0 || m_written != bytes || status.st_size != bytes)
        return {Error::ShortWrite, Stage::Finalize, {}};
    if (::fchmod(m_fd, ClosedFile) != 0 || ::fsync(m_fd) != 0)
        return storageError(Stage::Finalize);
    if (::close(std::exchange(m_fd, -1)) != 0
        || ::renameat2(m_job->fd, Part, m_job->fd, Raw, RENAME_NOREPLACE) != 0)
        return storageError(Stage::Finalize);
    return {};
}

} // namespace NanoScanStudio::Capture
