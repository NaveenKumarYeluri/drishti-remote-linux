#include "core/transport/transport.h"

#include <QMetaObject>
#include <QPointer>
#include <QVariant>

namespace drishti {

QString transportKindName(TransportKind kind)
{
    switch (kind) {
    case TransportKind::DirectTcp:
        return QStringLiteral("direct");
    case TransportKind::Relay:
        return QStringLiteral("relay");
    case TransportKind::DirectUdp:
        return QStringLiteral("p2p");
    }
    return QStringLiteral("direct");
}

TransportFrame TransportFrame::makeText(const QString &value)
{
    TransportFrame frame;
    frame.kind = Kind::Text;
    frame.text = value;
    return frame;
}

TransportFrame TransportFrame::makeBinary(const QByteArray &value)
{
    TransportFrame frame;
    frame.kind = Kind::Binary;
    frame.binary = value;
    return frame;
}

Transport::Transport(QObject *parent)
    : QObject(parent)
{
}

// ---- MemoryTransport ----

namespace {

struct MemoryBridge {
    QPointer<MemoryTransport> peers[2];
    bool closed[2] = {false, false};
};

} // namespace

MemoryTransport::MemoryTransport(QObject *parent)
    : Transport(parent)
{
}

void MemoryTransport::createPair(MemoryTransport *&first, MemoryTransport *&second, QObject *parent)
{
    first = new MemoryTransport(parent);
    second = new MemoryTransport(parent);
    // Each transport keeps a weak pointer to its peer. Delete-safe through QPointer.
    first->setProperty("_drishti_peer", QVariant::fromValue<QObject *>(second));
    second->setProperty("_drishti_peer", QVariant::fromValue<QObject *>(first));
}

bool MemoryTransport::deliver(const TransportFrame &frame)
{
    auto *peer = qobject_cast<MemoryTransport *>(property("_drishti_peer").value<QObject *>());
    if (!peer || !peer->m_open) {
        return false;
    }
    QPointer<MemoryTransport> target(peer);
    QMetaObject::invokeMethod(
        peer,
        [target, frame]() {
            if (target && target->m_open) {
                emit target->frameReceived(frame);
            }
        },
        Qt::QueuedConnection);
    return true;
}

bool MemoryTransport::sendText(const QString &text)
{
    if (!m_open || m_failSends) {
        return false;
    }
    if (text.toUtf8().size() > kMaxFrameBytes) {
        return false;
    }
    return deliver(TransportFrame::makeText(text));
}

bool MemoryTransport::sendBinary(const QByteArray &data)
{
    if (!m_open || m_failSends) {
        return false;
    }
    if (data.size() > kMaxFrameBytes) {
        return false;
    }
    return deliver(TransportFrame::makeBinary(data));
}

void MemoryTransport::close(const QString &reason)
{
    if (!m_open) {
        return;
    }
    m_open = false;
    if (auto *peer = qobject_cast<MemoryTransport *>(property("_drishti_peer").value<QObject *>())) {
        QPointer<MemoryTransport> target(peer);
        const QString why = reason;
        QMetaObject::invokeMethod(
            peer,
            [target, why]() {
                if (target && target->m_open) {
                    target->m_open = false;
                    emit target->closed(QStringLiteral("peer_closed"));
                }
            },
            Qt::QueuedConnection);
        Q_UNUSED(why);
    }
    emit closed(reason);
}

} // namespace drishti
