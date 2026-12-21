#pragma once
#include "common.hpp"
#include <QCompleter>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTimer>

class CodePane : public QPlainTextEdit {
    Q_OBJECT
    QWidget *gutter;
    QCompleter *completion;
    int errorLine = -1;
    int gutterWidth() const;
    void highlights();
    void complete(bool manual);
    void indentLines(bool outdent, bool comment);

  protected:
    void resizeEvent(QResizeEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    bool eventFilter(QObject *, QEvent *) override;

  public:
    explicit CodePane(QWidget *parent = nullptr);
    void markError(int line);
    void goTo(int line);
};

class ScriptEditor : public QWidget {
    Q_OBJECT
    QWidget *findBar;
    QLineEdit *query, *replacement;
    QLabel *diagnostics, *position;
    QTimer dirtyTimer;
    QString stored;
    void find(bool backwards = false);

  public:
    QString id;
    CodePane *code;
    explicit ScriptEditor(QString id, QString source, QWidget *parent = nullptr);
    bool changed() const;
    QString original() const { return stored; }
    QString source() const;
    void synchronize(const QString &source);
    void accepted();
    void showDiagnostic(const Object &result);
    void search(bool replace = false);
  signals:
    void commitRequested();
    void modified();
};
