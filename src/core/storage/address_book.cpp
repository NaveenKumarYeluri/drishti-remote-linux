#include "core/storage/address_book.h"

#include "core/net/endpoint_parser.h"

#include <QDateTime>
#include <QSet>
#include <QUrl>
#include <algorithm>

namespace drishti {

namespace {

bool isDirectMode(const QString &mode)
{
    return mode.compare(QStringLiteral("direct"), Qt::CaseInsensitive) == 0;
}

QString normalizedMode(const QString &mode)
{
    return isDirectMode(mode) ? QStringLiteral("direct") : QStringLiteral("relay");
}

bool matches(const SavedDevice &device, const QString &mode, const QString &target)
{
    return AddressBook::modeOf(device) == normalizedMode(mode) && AddressBook::targetOf(device) == target.trimmed();
}

} // namespace

QString AddressBook::normalizeDeviceIdInput(const QString &input)
{
    const QString trimmed = input.trimmed();
    QString digits;
    digits.reserve(trimmed.size());
    bool allowed = true;
    for (const QChar ch : trimmed) {
        if (ch.isDigit()) {
            digits.append(ch);
        } else if (ch != QLatin1Char(' ') && ch != QLatin1Char('-')) {
            allowed = false;
            break;
        }
    }
    if (allowed && digits.size() == 9) {
        return digits;
    }
    return trimmed;
}

QString AddressBook::canonicalDirectTarget(const QString &host, int port)
{
    const QString trimmed = host.trimmed();
    const bool needsBrackets = trimmed.contains(QLatin1Char(':')) && !trimmed.startsWith(QLatin1Char('['))
        && !trimmed.endsWith(QLatin1Char(']'));
    return QStringLiteral("%1:%2").arg(needsBrackets ? QStringLiteral("[%1]").arg(trimmed) : trimmed).arg(port);
}

QString AddressBook::modeOf(const SavedDevice &device)
{
    return normalizedMode(device.mode);
}

QString AddressBook::targetOf(const SavedDevice &device)
{
    return modeOf(device) == QLatin1String("direct") ? device.directAddress.trimmed() : device.deviceId.trimmed();
}

QString AddressBook::displayNameOf(const SavedDevice &device)
{
    const QString name = device.name.trimmed();
    return name.isEmpty() ? targetOf(device) : name;
}

SavedDevice *AddressBook::find(AppSettings &settings, const QString &mode, const QString &target)
{
    for (SavedDevice &device : settings.savedDevices) {
        if (matches(device, mode, target)) {
            return &device;
        }
    }
    return nullptr;
}

const SavedDevice *AddressBook::find(const AppSettings &settings, const QString &mode, const QString &target)
{
    for (const SavedDevice &device : settings.savedDevices) {
        if (matches(device, mode, target)) {
            return &device;
        }
    }
    return nullptr;
}

bool AddressBook::remove(AppSettings &settings, const QString &mode, const QString &target)
{
    for (int i = 0; i < settings.savedDevices.size(); ++i) {
        if (matches(settings.savedDevices.at(i), mode, target)) {
            settings.savedDevices.removeAt(i);
            return true;
        }
    }
    return false;
}

QString AddressBook::relayOverride(const AppSettings &settings, const QString &deviceId)
{
    const QString id = normalizeDeviceIdInput(deviceId);
    if (id.isEmpty()) {
        return {};
    }
    for (const SavedDevice &device : settings.savedDevices) {
        if (modeOf(device) == QLatin1String("relay") && targetOf(device) == id) {
            const QString relay = device.relayUrl.trimmed();
            if (!relay.isEmpty()) {
                return relay;
            }
        }
    }
    return {};
}

QString AddressBook::resolvedRelayUrl(const AppSettings &settings, const QString &deviceId)
{
    const QString override = relayOverride(settings, deviceId);
    return override.isEmpty() ? settings.relayUrl : override;
}

void AddressBook::recordConnection(AppSettings &settings, const QString &mode, const QString &target,
                                   const QString &hostName, const QString &usedRelayUrl)
{
    const QString normalized = normalizedMode(mode);
    const QString cleanTarget = target.trimmed();
    if (cleanTarget.isEmpty()) {
        return;
    }

    SavedDevice existing;
    bool hadExisting = false;
    for (int i = 0; i < settings.savedDevices.size(); ++i) {
        if (matches(settings.savedDevices.at(i), normalized, cleanTarget)) {
            existing = settings.savedDevices.takeAt(i);
            hadExisting = true;
            break;
        }
    }

    SavedDevice updated;
    updated.mode = normalized;
    if (normalized == QLatin1String("direct")) {
        updated.directAddress = cleanTarget;
    } else {
        updated.deviceId = cleanTarget;
    }

    QString name = hadExisting ? existing.name.trimmed() : QString();
    if (name.isEmpty()) {
        name = hostName.trimmed();
    }
    if (name.isEmpty()) {
        name = cleanTarget;
    }
    updated.name = name.left(AppSettings::kMaxSavedDeviceNameLength);
    updated.group = hadExisting ? existing.group.trimmed().left(AppSettings::kMaxSavedDeviceGroupLength) : QString();
    updated.isFavorite = hadExisting && existing.isFavorite;
    updated.lastConnectedUtc = QDateTime::currentDateTimeUtc();

    if (normalized == QLatin1String("relay")) {
        const QString existingRelay = hadExisting ? existing.relayUrl.trimmed() : QString();
        if (!existingRelay.isEmpty()) {
            updated.relayUrl = existingRelay;
        } else {
            const QString used = usedRelayUrl.trimmed();
            if (!used.isEmpty() && used != settings.relayUrl.trimmed()) {
                updated.relayUrl = used;
            }
        }
    }

    settings.savedDevices.prepend(updated);
    while (settings.savedDevices.size() > AppSettings::kMaxSavedDevices) {
        settings.savedDevices.removeLast();
    }
}

QStringList AddressBook::groups(const AppSettings &settings)
{
    QSet<QString> seen;
    QStringList result;
    for (const SavedDevice &device : settings.savedDevices) {
        const QString group = device.group.trimmed();
        if (group.isEmpty()) {
            continue;
        }
        const QString key = group.toLower();
        if (!seen.contains(key)) {
            seen.insert(key);
            result.append(group);
        }
    }
    std::sort(result.begin(), result.end(), [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) < 0;
    });
    return result;
}

bool AddressBook::applyEdit(AppSettings &settings, const QString &mode, const QString &target,
                            const QString &name, const QString &group, bool favorite,
                            const QString &relayUrl, QString *error)
{
    SavedDevice *device = find(settings, mode, target);
    if (!device) {
        if (error) {
            *error = QStringLiteral("This saved device no longer exists.");
        }
        return false;
    }
    const QString cleanName = name.trimmed();
    if (cleanName.size() > AppSettings::kMaxSavedDeviceNameLength) {
        if (error) {
            *error = QStringLiteral("Name must be %1 characters or fewer.")
                         .arg(AppSettings::kMaxSavedDeviceNameLength);
        }
        return false;
    }
    const QString cleanGroup = group.trimmed();
    if (cleanGroup.size() > AppSettings::kMaxSavedDeviceGroupLength) {
        if (error) {
            *error = QStringLiteral("Group must be %1 characters or fewer.")
                         .arg(AppSettings::kMaxSavedDeviceGroupLength);
        }
        return false;
    }
    QString cleanRelay;
    if (modeOf(*device) == QLatin1String("relay")) {
        const QString input = relayUrl.trimmed();
        if (!input.isEmpty()) {
            QUrl normalized;
            if (!EndpointParser::tryNormalizeRelayUrl(input, normalized)) {
                if (error) {
                    *error = QStringLiteral(
                        "Relay URL is not valid. Use a ws:// or wss:// address, for example ws://relay.example.com.");
                }
                return false;
            }
            cleanRelay = normalized.toString(QUrl::StripTrailingSlash);
        }
    }
    device->name = cleanName;
    device->group = cleanGroup;
    device->isFavorite = favorite;
    if (modeOf(*device) == QLatin1String("relay")) {
        device->relayUrl = cleanRelay;
    }
    if (error) {
        error->clear();
    }
    return true;
}

QList<SavedDevice> AddressBook::filtered(const AppSettings &settings, const QString &search,
                                         const QString &groupFilter)
{
    const QString term = search.trimmed();
    const QString filter = groupFilter.trimmed();
    QList<SavedDevice> result;
    for (const SavedDevice &device : settings.savedDevices) {
        const QString target = targetOf(device);
        if (target.isEmpty()) {
            continue;
        }
        const QString name = displayNameOf(device);
        const QString group = device.group.trimmed();
        if (!term.isEmpty()) {
            const bool match = name.contains(term, Qt::CaseInsensitive)
                || target.contains(term, Qt::CaseInsensitive)
                || group.contains(term, Qt::CaseInsensitive)
                || device.relayUrl.trimmed().contains(term, Qt::CaseInsensitive);
            if (!match) {
                continue;
            }
        }
        if (filter.compare(favoritesFilter(), Qt::CaseInsensitive) == 0) {
            if (!device.isFavorite) {
                continue;
            }
        } else if (filter.compare(ungroupedFilter(), Qt::CaseInsensitive) == 0) {
            if (!group.isEmpty()) {
                continue;
            }
        } else if (!filter.isEmpty() && filter.compare(allFilter(), Qt::CaseInsensitive) != 0) {
            if (group.compare(filter, Qt::CaseInsensitive) != 0) {
                continue;
            }
        }
        result.append(device);
    }

    std::stable_sort(result.begin(), result.end(), [](const SavedDevice &a, const SavedDevice &b) {
        if (a.isFavorite != b.isFavorite) {
            return a.isFavorite;
        }
        const QString ga = a.group.trimmed();
        const QString gb = b.group.trimmed();
        if (ga.isEmpty() != gb.isEmpty()) {
            return !ga.isEmpty();
        }
        const int groupCompare = ga.compare(gb, Qt::CaseInsensitive);
        if (groupCompare != 0) {
            return groupCompare < 0;
        }
        if (a.lastConnectedUtc != b.lastConnectedUtc) {
            return a.lastConnectedUtc > b.lastConnectedUtc;
        }
        return displayNameOf(a).compare(displayNameOf(b), Qt::CaseInsensitive) < 0;
    });
    return result;
}

} // namespace drishti
