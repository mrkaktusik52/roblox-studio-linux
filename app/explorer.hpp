#pragma once
#include "controls.hpp"
#include <QTreeWidget>

class InstanceTree : public QTreeWidget {
    Q_OBJECT
  public:
    explicit InstanceTree(QWidget *parent = nullptr);
    QStringList selectedIds() const;
  signals:
    void moved(const QStringList &ids, const QString &parentId);
    void renameRequested(const QString &id, const QString &name);

  protected:
    void dropEvent(QDropEvent *e) override;
    void keyPressEvent(QKeyEvent *e) override;
};

class Explorer : public QWidget {
    Q_OBJECT
    QLineEdit *filter;
    QHash<QString, QTreeWidgetItem *> items;
    QSet<QString> expandedBeforeFilter;
    bool filtering = false;
    void applyFilter();

  public:
    InstanceTree *tree;
    explicit Explorer(QWidget *parent = nullptr);
    void populate(const Array &nodes, bool reset = false);
    void select(const QStringList &ids, bool reveal = true);
    void rename();
    QString classFor(const QString &id) const;
    QString nameFor(const QString &id) const;
    QString parentFor(const QString &id) const;
    QStringList allIds() const { return items.keys(); }
  signals:
    void selectionRequested(const QStringList &ids);
    void editRequested(const Object &request);
    void activated(const QString &id);
    void insertRequested(const QString &id, QPoint pos);
    void contextRequested(QPoint global);
};

void chooseClass(QWidget *owner, QPoint global, const QStringList &classes,
                 const std::function<void(QString)> &selected);
