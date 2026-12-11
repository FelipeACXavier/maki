#pragma once

#include <QJsonObject>
#include <QMap>
#include <QStringList>
#include <QVector>

namespace maki
{
struct RosGraphEndpoint
{
  QString node;
  QString role;
};

struct RosGraphInterface
{
  QString kind;
  QString name;
  QStringList types;
  QVector<RosGraphEndpoint> endpoints;
};

// Normalized graph shared by the tree and diagram, independent of ROS/Qt GUI.
class RosGraphModel
{
public:
  QMap<QString, QString> nodes;  // fully qualified name -> discovery error
  QMap<QString, RosGraphInterface> interfaces;

  static QString key(const QString& kind, const QString& name);
  static bool internalNode(const QString& name);
  static bool internalInterface(const RosGraphInterface& interface);
  static RosGraphModel fromSnapshot(const QJsonObject& snapshot);
  QVector<RosGraphInterface> interfacesOf(const QString& node, bool showInternal) const;
};
}  // namespace maki
