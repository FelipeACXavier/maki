#pragma once
#include <QDesktopServices>
#include <QUrl>

#ifdef Q_OS_LINUX
#include <QDBusConnection>
#include <QDBusMessage>
#endif

namespace maki
{
bool openUrl(const QUrl& url)
{
#ifdef Q_OS_LINUX
  const auto address = qEnvironmentVariable("MAKI_HOST_BUS_ADDRESS");

  if (!address.isEmpty())
  {
    auto bus = QDBusConnection::connectToBus(address, "maki-host-portal");
    if (!bus.isConnected())
      return false;

    auto message = QDBusMessage::createMethodCall("org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop", "org.freedesktop.portal.OpenURI",
                                                  "OpenURI");

    message << QString() << url.toString(QUrl::FullyEncoded) << QVariantMap{};
    const auto reply = bus.call(message, QDBus::Block, 3000);
    return reply.type() == QDBusMessage::ReplyMessage;
  }
#endif

  return QDesktopServices::openUrl(url);
}
}  // namespace maki
