#include "scripteditor.hpp"
#include "controls.hpp"
#include <QAbstractItemView>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPainter>
#include <QRegularExpression>
#include <QScrollBar>
#include <QShortcut>
#include <QSyntaxHighlighter>
#include <QTextBlock>
#include <QVBoxLayout>

namespace {
const QStringList keywords = QString("and break continue do else elseif end export false for function if in "
                                     "local nil not or repeat return then true type until while")
                                 .split(' ');
const QStringList builtins =
    QString("assert error ipairs next pairs pcall print require select setmetatable tonumber tostring typeof "
            "unpack warn xpcall game script workspace math task string table os coroutine debug bit32 buffer "
            "utf8 Instance Enum Vector2 Vector3 CFrame Color3 ColorSequence NumberSequence UDim UDim2 "
            "BrickColor Rect TweenInfo Ray Random")
        .split(' ');
class LuauHighlighter : public QSyntaxHighlighter {
  public:
    using QSyntaxHighlighter::QSyntaxHighlighter;

  protected:
    void highlightBlock(const QString &s) override {
        static const QRegularExpression token(
            R"re(--\[\[|\[\[|--.*|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|`(?:\\.|[^`\\])*`|\b(?:0x[0-9a-fA-F_]+|0b[01_]+|\d[\d_]*\.?\d*(?:[eE][+-]?\d+)?)\b|[A-Za-z_]\w*)re");
        setCurrentBlockState(0);
        int start = 0;
        auto multiline = [&](int from, int state) {
            int end = s.indexOf("]]", from + (s.mid(from, 4) == "--[[" ? 4 : 2));
            QColor col(state == 1 ? "#86ad8b" : "#b3df99");
            if (end < 0) {
                setFormat(from, s.size() - from, col);
                setCurrentBlockState(state);
                start = s.size();
            } else {
                setFormat(from, end + 2 - from, col);
                start = end + 2;
            }
        };
        if (previousBlockState() > 0) {
            int end = s.indexOf("]]");
            setFormat(0, end < 0 ? s.size() : end + 2,
                      QColor(previousBlockState() == 1 ? "#86ad8b" : "#b3df99"));
            if (end < 0) {
                setCurrentBlockState(previousBlockState());
                return;
            }
            start = end + 2;
        }
        while (start < s.size()) {
            auto m = token.match(s, start);
            if (!m.hasMatch())
                break;
            auto word = m.captured();
            int at = m.capturedStart();
            start = m.capturedEnd();
            if (word == "--[[" || word == "[[") {
                multiline(at, word == "--[[" ? 1 : 2);
                continue;
            }
            QColor c;
            if (word.startsWith("--"))
                c = QColor("#86ad8b");
            else if (word.startsWith('"') || word.startsWith('\'') || word.startsWith(char(96)))
                c = QColor("#b3df99");
            else if (word.front().isDigit())
                c = QColor("#f9bd7a");
            else if (keywords.contains(word))
                c = QColor("#ff8b9b");
            else if (builtins.contains(word))
                c = QColor("#82c3ff");
            else if (start < s.size() && s.at(start) == '(')
                c = QColor("#f2d89b");
            else if (word.front().isUpper())
                c = QColor("#8ce0d4");
            if (c.isValid())
                setFormat(at, word.size(), c);
        }
    }
};
} // namespace

CodePane::CodePane(QWidget *parent) : QPlainTextEdit(parent) {
    setObjectName("codePane");
    auto f = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    f.setPixelSize(14);
    f.setStyleHint(QFont::Monospace);
    setFont(f);
    setTabStopDistance(4 * QFontMetricsF(f).horizontalAdvance(' '));
    setLineWrapMode(NoWrap);
    setFrameShape(QFrame::NoFrame);
    document()->setDocumentMargin(9);
    new LuauHighlighter(document());
    gutter = new QWidget(this);
    gutter->installEventFilter(this);
    setViewportMargins(gutterWidth(), 0, 0, 0);
    connect(this, &QPlainTextEdit::blockCountChanged, this,
            [this] { setViewportMargins(gutterWidth(), 0, 0, 0); });
    connect(this, &QPlainTextEdit::updateRequest, this, [this](QRect r, int dy) {
        if (dy)
            gutter->scroll(0, dy);
        else
            gutter->update(0, r.top(), gutterWidth(), r.height());
    });
    connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodePane::highlights);
    QStringList candidates = keywords + builtins + popularClasses() +
                             QString("GetService FindService WaitForChild FindFirstChild GetChildren "
                                     "GetDescendants GetAttribute SetAttribute "
                                     "GetPropertyChangedSignal Clone Destroy IsA Connect Disconnect Position "
                                     "Orientation Parent Name Size "
                                     "Anchored Material Transparency CFrame CanCollide CanTouch Touched "
                                     "Heartbeat RenderStepped PlayerAdded "
                                     "Players ReplicatedStorage ServerScriptService Workspace Lighting "
                                     "RunService LocalPlayer Character "
                                     "spawn wait delay defer new fromRGB fromOrientation Angles Lerp")
                                 .split(' ');
    candidates.removeDuplicates();
    completion = new QCompleter(candidates, this);
    completion->setWidget(this);
    completion->setCaseSensitivity(Qt::CaseInsensitive);
    completion->setCompletionMode(QCompleter::PopupCompletion);
    connect(completion, qOverload<const QString &>(&QCompleter::activated), this,
            [this](const QString &word) {
                auto cursor = textCursor();
                cursor.movePosition(QTextCursor::Left, QTextCursor::KeepAnchor,
                                    completion->completionPrefix().size());
                cursor.insertText(word);
                setTextCursor(cursor);
            });
    highlights();
}

int CodePane::gutterWidth() const {
    return 24 + fontMetrics().horizontalAdvance('9') * qMax(3, int(QString::number(blockCount()).size()));
}
void CodePane::resizeEvent(QResizeEvent *e) {
    QPlainTextEdit::resizeEvent(e);
    gutter->setGeometry(0, 0, gutterWidth(), height());
}
void CodePane::goTo(int line) {
    auto block = document()->findBlockByNumber(qMax(0, line - 1));
    if (block.isValid()) {
        setTextCursor(QTextCursor(block));
        centerCursor();
    }
    setFocus();
}
bool CodePane::eventFilter(QObject *watched, QEvent *e) {
    if (watched == gutter && e->type() == QEvent::Paint) {
        QPainter p(gutter);
        p.fillRect(gutter->rect(), QColor("#191c21"));
        auto block = firstVisibleBlock();
        while (block.isValid()) {
            int top = qRound(blockBoundingGeometry(block).translated(contentOffset()).top());
            if (top > height())
                break;
            int n = block.blockNumber();
            p.setPen(QColor(n + 1 == errorLine                ? "#ff787f"
                            : n == textCursor().blockNumber() ? "#e0e6f1"
                                                              : "#8892a6"));
            p.drawText(0, top, gutterWidth() - 10, fontMetrics().height(), Qt::AlignRight | Qt::AlignVCenter,
                       QString::number(n + 1));
            block = block.next();
        }
        return true;
    }
    return QPlainTextEdit::eventFilter(watched, e);
}
void CodePane::highlights() {
    QList<QTextEdit::ExtraSelection> extra;
    auto line = [&](QTextCursor c, const QColor &color) {
        QTextEdit::ExtraSelection s;
        s.cursor = c;
        s.cursor.clearSelection();
        s.format.setBackground(color);
        s.format.setProperty(QTextFormat::FullWidthSelection, true);
        extra << s;
    };
    line(textCursor(), QColor("#262d38"));
    if (errorLine > 0 && errorLine <= blockCount())
        line(QTextCursor(document()->findBlockByNumber(errorLine - 1)), QColor("#512835"));
    setExtraSelections(extra);
    gutter->update();
}
void CodePane::markError(int line) {
    errorLine = line;
    highlights();
}

void CodePane::complete(bool manual) {
    auto c = textCursor();
    auto before = c.block().text().left(c.positionInBlock());
    static const QRegularExpression identifier("[A-Za-z_][A-Za-z0-9_]*$");
    auto prefix = identifier.match(before).captured();
    if (prefix.size() < 3 && !manual) {
        completion->popup()->hide();
        return;
    }
    completion->setCompletionPrefix(prefix);
    if (!completion->completionCount() ||
        (completion->completionCount() == 1 && prefix == completion->currentCompletion())) {
        completion->popup()->hide();
        return;
    }
    completion->popup()->setCurrentIndex(completion->completionModel()->index(0, 0));
    auto r = cursorRect();
    r.setWidth(270);
    completion->complete(r);
}
void CodePane::indentLines(bool outdent, bool comment) {
    auto cur = textCursor();
    auto first = document()->findBlock(cur.selectionStart());
    auto last = document()->findBlock(qMax(cur.selectionStart(), cur.selectionEnd() - 1));
    cur.beginEditBlock();
    int from = first.blockNumber(), to = last.blockNumber();
    for (int i = from; i <= to; i++) {
        QTextCursor start(document()->findBlockByNumber(i));
        auto text = start.block().text();
        if (comment) {
            if (text.startsWith("--")) {
                start.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor,
                                   text.startsWith("-- ") ? 3 : 2);
                start.removeSelectedText();
            } else
                start.insertText("-- ");
        } else if (outdent) {
            int n = text.startsWith('\t') ? 1 : 0;
            while (n < 4 && n < text.size() && text[n] == ' ')
                ++n;
            start.movePosition(QTextCursor::Right, QTextCursor::KeepAnchor, n);
            start.removeSelectedText();
        } else
            start.insertText("    ");
    }
    cur.endEditBlock();
    setTextCursor(cur);
}
void CodePane::keyPressEvent(QKeyEvent *e) {
    if (isReadOnly()) {
        QPlainTextEdit::keyPressEvent(e);
        return;
    }
    if (completion->popup()->isVisible()) {
        if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Escape ||
            e->key() == Qt::Key_Tab) {
            e->ignore();
            return;
        }
    }
    if (e->modifiers() & Qt::ControlModifier) {
        if (e->key() == Qt::Key_Space) {
            complete(true);
            return;
        }
        if (e->key() == Qt::Key_Slash) {
            indentLines(false, true);
            return;
        }
    }
    auto c = textCursor();
    if (e->key() == Qt::Key_Tab || e->key() == Qt::Key_Backtab) {
        if (c.hasSelection() || e->key() == Qt::Key_Backtab)
            indentLines(e->key() == Qt::Key_Backtab, false);
        else
            c.insertText(QString(4 - c.positionInBlock() % 4, ' '));
        return;
    }
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        auto before = c.block().text().left(c.positionInBlock());
        static const QRegularExpression spaces("^\\s*"),
            more("(\\b(then|do|repeat|else)|function\\b.*\\)|\\{)\\s*$");
        auto indent = spaces.match(before).captured();
        if (more.match(before).hasMatch())
            indent += "    ";
        c.insertText("\n" + indent);
        setTextCursor(c);
        return;
    }
    QPlainTextEdit::keyPressEvent(e);
    if (!e->text().isEmpty() && !(e->modifiers() & Qt::ControlModifier))
        complete(false);
}

ScriptEditor::ScriptEditor(QString instance, QString source, QWidget *parent)
    : QWidget(parent), stored(source), id(instance) {
    auto layout = new QVBoxLayout(this);
    layout->setSpacing(0);
    layout->setContentsMargins(0, 0, 0, 0);
    findBar = new QWidget(this);
    auto row = new QHBoxLayout(findBar);
    row->setContentsMargins(8, 5, 8, 5);
    query = searchBox("Find", "Найти", findBar);
    replacement = new QLineEdit(findBar);
    auto prev = iconButton("previous", "Previous", "Назад", findBar);
    auto next = iconButton("next", "Next", "Далее", findBar);
    auto replace = iconButton("redo", "Replace", "Заменить", findBar);
    auto close = iconButton("close", "Close search", "Закрыть поиск", findBar);
    row->addWidget(query);
    row->addWidget(prev);
    row->addWidget(next);
    row->addWidget(replacement);
    row->addWidget(replace);
    row->addWidget(close);
    layout->addWidget(findBar);
    findBar->hide();
    code = new CodePane(this);
    code->setPlainText(source);
    layout->addWidget(code, 1);
    auto footer = new QHBoxLayout;
    footer->setContentsMargins(10, 4, 10, 5);
    diagnostics = new QLabel(this);
    diagnostics->setTextFormat(Qt::PlainText);
    diagnostics->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    position = new QLabel(this);
    footer->addWidget(diagnostics, 1);
    footer->addWidget(position);
    layout->addLayout(footer);
    auto updatePosition = [this] {
        auto c = code->textCursor();
        position->setText(
            L("Ln %1   Col %2", "Стр. %1   Стлб. %2").arg(c.blockNumber() + 1).arg(c.positionInBlock() + 1));
    };
    connect(code, &CodePane::cursorPositionChanged, this, updatePosition);
    localized(this, [=, this] {
        replacement->setPlaceholderText(L("Replace with", "Заменить на"));
        updatePosition();
    });
    connect(query, &QLineEdit::returnPressed, this, [this] { find(); });
    connect(next, &QToolButton::clicked, this, [this] { find(); });
    connect(prev, &QToolButton::clicked, this, [this] { find(true); });
    connect(replace, &QToolButton::clicked, this, [this] {
        auto c = code->textCursor();
        if (c.selectedText() == query->text() && !code->isReadOnly())
            c.insertText(replacement->text());
        find();
    });
    connect(close, &QToolButton::clicked, this, [this] {
        findBar->hide();
        code->setFocus();
    });
    auto esc = new QShortcut(QKeySequence(Qt::Key_Escape), findBar);
    esc->setContext(Qt::WidgetWithChildrenShortcut);
    connect(esc, &QShortcut::activated, close, &QToolButton::click);
    dirtyTimer.setSingleShot(true);
    dirtyTimer.setInterval(450);
    connect(&dirtyTimer, &QTimer::timeout, this, &ScriptEditor::commitRequested);
    connect(code, &QPlainTextEdit::textChanged, this, [this] {
        dirtyTimer.start();
        code->markError(-1);
        diagnostics->clear();
        emit modified();
    });
}
bool ScriptEditor::changed() const {
    return source() != stored;
}
QString ScriptEditor::source() const {
    return code->toPlainText();
}
void ScriptEditor::synchronize(const QString &src) {
    if (src == source()) {
        accepted();
        return;
    }
    int pos = code->textCursor().position(), scroll = code->verticalScrollBar()->value();
    QSignalBlocker guard(code);
    code->setPlainText(src);
    stored = src;
    auto c = code->textCursor();
    c.setPosition(qMin(pos, int(src.size())));
    code->setTextCursor(c);
    code->verticalScrollBar()->setValue(scroll);
    dirtyTimer.stop();
}
void ScriptEditor::accepted() {
    dirtyTimer.stop();
    stored = source();
    code->document()->setModified(false);
}
void ScriptEditor::showDiagnostic(const Object &result) {
    bool valid = result["valid"].toBool();
    auto text = valid ? L("Luau   ·   No syntax errors", "Luau   ·   Нет синтаксических ошибок")
                      : result["diagnostic"].toString();
    diagnostics->setText(text);
    diagnostics->setToolTip(text.toHtmlEscaped());
    diagnostics->setStyleSheet(valid ? "color:#91d9b1;" : "color:#ff9799;");
    auto m = QRegularExpression(":(\\d+):").match(text);
    code->markError(valid ? -1 : m.captured(1).toInt());
}
void ScriptEditor::search(bool replace) {
    findBar->show();
    replacement->setVisible(replace);
    if (auto selected = code->textCursor().selectedText(); !selected.isEmpty())
        query->setText(selected);
    query->selectAll();
    query->setFocus();
}
void ScriptEditor::find(bool backwards) {
    if (query->text().isEmpty())
        return;
    auto flags = backwards ? QTextDocument::FindBackward : QTextDocument::FindFlags();
    if (!code->find(query->text(), flags)) {
        auto old = code->textCursor();
        auto start = old;
        start.movePosition(backwards ? QTextCursor::End : QTextCursor::Start);
        code->setTextCursor(start);
        if (!code->find(query->text(), flags))
            code->setTextCursor(old);
    }
}
