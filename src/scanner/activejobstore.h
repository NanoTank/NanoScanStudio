// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "captureprotocol.h"

#include <QByteArrayView>

#include <memory>
#include <span>

namespace NanoScanStudio::Capture {

class Job;
class JobStore;
struct Directory;
inline constexpr int MaxIccProfileBytes = 8 * 1024 * 1024;

struct MultiSampling
{
    int scannerDepth;
    int requestedPasses;
    int usedPasses;
};

class Page final
{
public:
    ~Page();
    const Target &target() const;
    const Image &image() const { return m_image; }
    const QByteArray &iccProfile() const { return m_iccProfile; }
    const std::optional<MultiSampling> &multiSampling() const { return m_multiSampling; }
    std::shared_ptr<const Page> withMultiSampling(MultiSampling info) const;
    // Reuse the validated samples, geometry and lease with a different ICC attachment.
    // An empty attachment clears it.
    std::shared_ptr<const Page> withScannerProfile(QByteArray iccProfile) const;

    // Positional reads of at most BlockBytes, for use by a background consumer.
    // Returns the number read, or -1 on error or an invalid request.
    qint64 read(qint64 offset, std::span<char> buffer) const;

private:
    friend class Job;
    Page(std::shared_ptr<const Job> job, Image image, int fd, QByteArray iccProfile,
         std::optional<MultiSampling> multiSampling = {});
    Page(const Page &) = delete;
    Page &operator=(const Page &) = delete;

    std::shared_ptr<const Job> m_job;
    Image m_image;
    int m_fd;
    QByteArray m_iccProfile;
    std::optional<MultiSampling> m_multiSampling;
};

using PageRef = std::shared_ptr<const Page>;

struct Result
{
    Problem problem;
    PageRef page;
};

// Controller-owned lease. Releasing the last reference schedules cleanup.
class Job final : public std::enable_shared_from_this<Job>
{
public:
    ~Job();
    const Target &target() const { return m_target; }
    Result validate(const QJsonObject &metadata, QByteArray iccProfile = {}) const;

private:
    friend class JobStore;
    Job(std::shared_ptr<const JobStore> store, Target target, std::unique_ptr<Directory> directory);

    std::shared_ptr<const JobStore> m_store;
    Target m_target;
    std::unique_ptr<Directory> m_directory;
};

// Use from an I/O thread. The instance stays live for all retained jobs/pages.
class JobStore final : public std::enable_shared_from_this<JobStore>
{
public:
    ~JobStore();
    static std::shared_ptr<JobStore> create(Problem &problem);
    std::shared_ptr<Job> createJob(Problem &problem) const;

private:
    friend class Job;
    JobStore(QString id, std::unique_ptr<Directory> root, std::unique_ptr<Directory> instance);

    QString m_id;
    std::unique_ptr<Directory> m_root;
    std::unique_ptr<Directory> m_instance;
};

// Worker-only writer. It holds a separate instance lease while using the job.
class Writer final
{
public:
    ~Writer();
    static std::unique_ptr<Writer> open(const Target &target, Problem &problem);
    Problem checkSpace(qint64 bytes, Stage stage) const;
    Problem append(QByteArrayView block);
    Problem finish(qint64 bytes);

private:
    Writer(std::unique_ptr<Directory> instance, std::unique_ptr<Directory> job, int fd);

    std::unique_ptr<Directory> m_instance;
    std::unique_ptr<Directory> m_job;
    int m_fd;
    qint64 m_written = 0;
};

} // namespace NanoScanStudio::Capture

Q_DECLARE_METATYPE(NanoScanStudio::Capture::Result)
