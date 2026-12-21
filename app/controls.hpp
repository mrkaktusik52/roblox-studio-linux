#pragma once
#include "common.hpp"
#include <QDockWidget>
#include <QIcon>
#include <QLineEdit>
#include <QToolButton>

QIcon glyph(const QString &key, QString color = {});
QIcon classIcon(const QString &className);
QToolButton *iconButton(const QString &key, const char *en, const char *ru, QWidget *parent = nullptr);
QLineEdit *searchBox(const char *en, const char *ru, QWidget *parent);
QDockWidget *panel(QWidget *owner, const QString &name, const char *en, const char *ru, QWidget *widget,
                   const QList<QWidget *> &actions = {});
bool scriptClass(const QString &name);
QStringList popularClasses();
