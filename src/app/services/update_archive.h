#pragma once

#include <QString>

namespace drishti {

/// Safe, bounded tar.gz extraction for downloaded update bundles.
/// Rejects absolute/traversal paths, links, device entries, corrupt headers,
/// oversized entries, and archives with too many entries.
class UpdateArchive {
public:
    static constexpr int kMaxEntries = 20000;
    static constexpr qint64 kMaxEntryBytes = 512LL * 1024 * 1024;
    static constexpr qint64 kMaxTotalBytes = 1024LL * 1024 * 1024;

    static bool extractTarGz(const QString &archivePath, const QString &destinationDirectory,
                             QString *errorMessage = nullptr);
};

} // namespace drishti
