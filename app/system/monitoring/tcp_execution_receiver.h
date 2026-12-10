#pragma once

#include <QByteArray>
#include <QHash>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>

#include "iexecution_receiver.h"

namespace maki
{

class TcpExecutionReceiver final : public IExecutionReceiver
{
  Q_OBJECT

public:
  explicit TcpExecutionReceiver(quint16 port = 5555, const QHostAddress& address = QHostAddress::LocalHost, QObject* parent = nullptr);

  ~TcpExecutionReceiver() override;

  bool start() override;
  void stop() override;

  bool isRunning() const override;

private slots:
  void onNewConnection();
  void onReadyRead();
  void onDisconnected();

private:
  void processMessage(const QByteArray& message);

  QTcpServer* mServer = nullptr;

  QHash<QTcpSocket*, QByteArray> mBuffers;

  quint16 mPort;
  QHostAddress mAddress;

  static constexpr qsizetype MAX_MESSAGE_SIZE = 4096;
  static constexpr int MAX_CLIENTS = 64;
};

}  // namespace maki
