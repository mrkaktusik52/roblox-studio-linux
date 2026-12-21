#pragma once
#include "controls.hpp"
#include <QLabel>
#include <QTreeWidget>

class Inspector : public QWidget {
    Q_OBJECT
    QLineEdit *filter;
    QTreeWidget *tree;
    QLabel *caption, *empty;
    Object data;
    int count = 0;
    QHash<QString, QString> references;
    QSet<int> folded;
    void rebuild(bool reset);
    void applyFilter();
    void change(QTreeWidgetItem *item);

  public:
    explicit Inspector(QWidget *parent = nullptr);
    void showInstance(const Object &instance, int selectionCount);
    void setReferences(const Array &nodes);
    void chooseColor();
  signals:
    void propertyChanged(QString name, QJsonValue value);
    void sourceRequested();
    void error(QString text);
};
