#pragma once

#include <QObject>

class QUdpSocket;

namespace drishti {

/// UDP reflection endpoint for P2P hole punching: replies to DRR1+nonce with DRA1+nonce+observed address.
class RelayUdpReflector : public QObject {
    Q_OBJECT

public:
    explicit RelayUdpReflector(QObject *parent = nullptr);
    ~RelayUdpReflector() override;

    bool bind(quint16 port = 0);
    quint16 port() const { return m_port; }

private slots:
    void onReadyRead();

private:
    QUdpSocket *m_socket = nullptr;
    quint16 m_port = 0;
};

} // namespace drishti
