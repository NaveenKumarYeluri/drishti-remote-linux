#pragma once

#include <QByteArray>
#include <QMetaType>
#include <QObject>
#include <QString>

namespace drishti {

enum class TransportKind {
    DirectTcp,
    Relay,
    DirectUdp,
};

QString transportKindName(TransportKind kind);

/// A single ordered frame exchanged over any transport.
struct TransportFrame {
    enum class Kind { Text, Binary };

    Kind kind = Kind::Text;
    QString text;
    QByteArray binary;

    static TransportFrame makeText(const QString &value);
    static TransportFrame makeBinary(const QByteArray &value);
};

/// Abstract ordered frame transport used by the SRP handshake and encrypted sessions.
class Transport : public QObject {
    Q_OBJECT

public:
    static constexpr int kMaxFrameBytes = 16 * 1024 * 1024;

    explicit Transport(QObject *parent = nullptr);

    virtual TransportKind kind() const = 0;
    virtual bool isOpen() const = 0;

    /// Sends a UTF-8 text frame (pre-session handshake / P2P negotiation).
    virtual bool sendText(const QString &text) = 0;
    /// Sends a binary frame (sealed session packet).
    virtual bool sendBinary(const QByteArray &data) = 0;
    /// Closes the transport; safe to call more than once. Emits closed() once.
    virtual void close(const QString &reason = QStringLiteral("closed")) = 0;

signals:
    void frameReceived(const TransportFrame &frame);
    void closed(const QString &reason);
};

/// In-memory paired transports for tests and loopback simulations.
class MemoryTransport : public Transport {
    Q_OBJECT

public:
    explicit MemoryTransport(QObject *parent = nullptr);

    static void createPair(MemoryTransport *&first, MemoryTransport *&second, QObject *parent = nullptr);

    TransportKind kind() const override { return m_kind; }
    void setKind(TransportKind kind) { m_kind = kind; }
    bool isOpen() const override { return m_open; }
    bool sendText(const QString &text) override;
    bool sendBinary(const QByteArray &data) override;
    void close(const QString &reason = QStringLiteral("closed")) override;

    /// When set, sends fail (used to exercise failure paths).
    void setFailSends(bool fail) { m_failSends = fail; }

private:
    friend class MemoryTransportTestAccess;
    bool deliver(const TransportFrame &frame);
    TransportKind m_kind = TransportKind::DirectTcp;
    bool m_open = true;
    bool m_failSends = false;
};

} // namespace drishti

Q_DECLARE_METATYPE(drishti::TransportFrame)
Q_DECLARE_METATYPE(drishti::TransportKind)
