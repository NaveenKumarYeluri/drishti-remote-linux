#pragma once

#include <QByteArray>
#include <QString>

namespace drishti {

/// .NET Guid interoperability helpers. .NET writes GUIDs as Data1/Data2/Data3
/// little-endian followed by the raw 8-byte node, while text forms and QUuid use
/// the canonical big-endian textual order.
QString canonicalGuid(const QString &value);
QString guidKey(const QString &value);
QString newGuid();
QByteArray guidToWireBytes(const QString &value);
QString guidFromWireBytes(const QByteArray &bytes);

} // namespace drishti
