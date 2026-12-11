#pragma once

#include "verification_node.h"

class ResultNode : public VerificationNode
{
public:
  using VerificationNode::VerificationNode;

  enum class Status { NotVerified, Satisfied, Violated, Inconclusive, Error };
  Status status() const;
  void setResult(Status status, const QString& detail = {});

protected:
  void paint(QPainter* painter, const QStyleOptionGraphicsItem* style, QWidget* widget) override;

private:
  Status mStatus = Status::NotVerified;
};
