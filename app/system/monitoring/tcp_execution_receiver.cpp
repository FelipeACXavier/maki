#include "tcp_execution_receiver.h"

#include <QPointer>
#include <string_view>

namespace maki
{

TcpExecutionReceiver::TcpExecutionReceiver(quint16 port, const QHostAddress& address, QObject* parent)
    : IExecutionReceiver(parent)
    , mServer(new QTcpServer(this))
    , mPort(port)
    , mAddress(address)
{
  qRegisterMetaType<maki::ExecutionEvent>();

  connect(mServer, &QTcpServer::newConnection, this, &TcpExecutionReceiver::onNewConnection);

  connect(mServer, &QTcpServer::acceptError, this, [this](QAbstractSocket::SocketError) { emit errorOccurred(mServer->errorString()); });
}

TcpExecutionReceiver::~TcpExecutionReceiver()
{
  stop();
}

bool TcpExecutionReceiver::start()
{
  if (isRunning())
    return true;

  if (!mServer->listen(mAddress, mPort))
  {
    emit errorOccurred(mServer->errorString());
    return false;
  }

  return true;
}

void TcpExecutionReceiver::stop()
{
  mServer->close();

  const auto sockets = mBuffers.keys();

  mBuffers.clear();

  for (auto* socket : sockets)
  {
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
  }

  while (mServer->hasPendingConnections())
  {
    auto* socket = mServer->nextPendingConnection();

    if (socket)
    {
      socket->abort();
      socket->deleteLater();
    }
  }
}

bool TcpExecutionReceiver::isRunning() const
{
  return mServer->isListening();
}

void TcpExecutionReceiver::onNewConnection()
{
  while (mServer->hasPendingConnections())
  {
    auto* socket = mServer->nextPendingConnection();

    if (!socket)
      continue;

    if (mBuffers.size() >= MAX_CLIENTS)
    {
      socket->abort();
      socket->deleteLater();
      continue;
    }

    socket->setReadBufferSize(MAX_MESSAGE_SIZE * 2);

    mBuffers.insert(socket, QByteArray{});

    connect(socket, &QTcpSocket::readyRead, this, &TcpExecutionReceiver::onReadyRead);

    connect(socket, &QTcpSocket::disconnected, this, &TcpExecutionReceiver::onDisconnected);

    if (socket->bytesAvailable() > 0)
    {
      // Process data already available when accepting the client.
      QMetaObject::invokeMethod(socket, [socket] { emit socket->readyRead(); }, Qt::QueuedConnection);
    }
  }
}

void TcpExecutionReceiver::onReadyRead()
{
  auto* socket = qobject_cast<QTcpSocket*>(sender());

  if (!socket || !mBuffers.contains(socket))
    return;

  QPointer<QTcpSocket> guard(socket);

  constexpr auto messageSize = static_cast<qsizetype>(sizeof(ExecutionEvent));

  mBuffers[socket].append(socket->readAll());

  while (guard && mBuffers.contains(socket))
  {
    auto& buffer = mBuffers[socket];

    if (buffer.size() < messageSize)
      return;

    const auto message = buffer.left(messageSize);

    buffer.remove(0, messageSize);

    processMessage(message);
  }
}

void TcpExecutionReceiver::onDisconnected()
{
  auto* socket = qobject_cast<QTcpSocket*>(sender());

  if (!socket)
    return;

  mBuffers.remove(socket);

  socket->deleteLater();
}

#include <cstring>

void TcpExecutionReceiver::processMessage(const QByteArray& message)
{
  if (message.size() != sizeof(ExecutionEvent))
    return;

  ExecutionEvent event{};

  std::memcpy(&event, message.constData(), sizeof(event));

  // Ensure that both identifiers are null-terminated.
  event.domain[sizeof(event.domain) - 1] = '\0';
  event.artifactId[sizeof(event.artifactId) - 1] = '\0';
  event.kind[sizeof(event.kind) - 1] = '\0';
  event.id[sizeof(event.id) - 1] = '\0';

  switch (event.state)
  {
    case ExecutionState::Started:
    case ExecutionState::Succeeded:
    case ExecutionState::Failed:
    case ExecutionState::Aborted:
      emit eventReceived(event);
      break;

    default:
      break;
  }
}

}  // namespace maki
