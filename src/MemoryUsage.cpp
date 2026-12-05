#include "MemoryUsage.h"

#include <QCoreApplication>
#include <QFile>
#include <QMetaObject>
#include <QTimer>

#include <atomic>

#include <unistd.h>

#ifdef __GLIBC__
#include <malloc.h>
#endif
#ifdef Q_OS_MACOS
#include <mach/mach.h>
#include <malloc/malloc.h>
#endif

namespace {

#ifdef __GLIBC__
// Enough for the decoder threads to rarely wait on each other, few enough
// that freed memory is found again instead of piling up per thread.
constexpr int kArenas = 2;
#endif
// Several releases in a row (a helper player and a file's caches) are one trim.
constexpr int kTrimDelayMs = 400;

std::atomic<bool> s_trimScheduled{false};

void trimNow()
{
    s_trimScheduled = false;
#ifdef __GLIBC__
    malloc_trim(0);
#elif defined(Q_OS_MACOS)
    // Every malloc zone hands back the pages it is keeping free.
    malloc_zone_pressure_relief(nullptr, 0);
#endif
}

#ifdef Q_OS_MACOS
// The kernel's memory accounting of this process; false if it won't say.
bool taskMemory(task_vm_info_data_t &info)
{
    mach_msg_type_number_t count = TASK_VM_INFO_COUNT;
    return task_info(mach_task_self(), TASK_VM_INFO, reinterpret_cast<task_info_t>(&info), &count) == KERN_SUCCESS;
}
#else
// A field of /proc/self/smaps_rollup in bytes, or -1.
qint64 rollupField(const char *name)
{
    QFile file(QStringLiteral("/proc/self/smaps_rollup"));
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text))
        return -1;
    const QByteArray prefix = QByteArray(name) + ':';
    for (const QByteArray &line : file.readAll().split('\n')) {
        if (line.startsWith(prefix)) {
            bool ok = false;
            const qint64 kib = line.mid(prefix.size()).trimmed().split(' ').value(0).toLongLong(&ok);
            return ok ? kib * 1024 : -1;
        }
    }
    return -1;
}
#endif

} // namespace

void MemoryUsage::tuneAllocator()
{
#ifdef __GLIBC__
    if (qEnvironmentVariableIsEmpty("MALLOC_ARENA_MAX"))
        mallopt(M_ARENA_MAX, kArenas);
#endif
}

void MemoryUsage::releaseFreed()
{
    if (s_trimScheduled.exchange(true))
        return;
    QCoreApplication *app = QCoreApplication::instance();
    if (!app) {
        trimNow();
        return;
    }
    // From any thread: the timer runs in the application's.
    QMetaObject::invokeMethod(app, [] { QTimer::singleShot(kTrimDelayMs, &trimNow); }, Qt::QueuedConnection);
}

qint64 MemoryUsage::residentBytes()
{
#ifdef Q_OS_MACOS
    task_vm_info_data_t info;
    return taskMemory(info) ? static_cast<qint64>(info.resident_size) : -1;
#else
    if (const qint64 rss = rollupField("Rss"); rss >= 0)
        return rss;
    // Kernels before 4.14 have no smaps_rollup.
    QFile statm(QStringLiteral("/proc/self/statm"));
    if (!statm.open(QIODevice::ReadOnly))
        return -1;
    bool ok = false;
    const qint64 pages = statm.readAll().split(' ').value(1).toLongLong(&ok);
    return ok ? pages * sysconf(_SC_PAGESIZE) : -1;
#endif
}

qint64 MemoryUsage::anonymousBytes()
{
#ifdef Q_OS_MACOS
    // "internal": the pages in memory that the process allocated itself.
    task_vm_info_data_t info;
    return taskMemory(info) ? static_cast<qint64>(info.internal) : -1;
#else
    return rollupField("Anonymous");
#endif
}
