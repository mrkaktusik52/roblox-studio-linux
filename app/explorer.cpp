#include "explorer.hpp"
#include <QDropEvent>
#include <QHeaderView>
#include <QKeyEvent>
#include <QListWidget>
#include <QMenu>
#include <QScreen>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QVBoxLayout>
#include <QWidgetAction>

namespace {
constexpr int Id = Qt::UserRole;
constexpr int Class = Id + 1;
constexpr int StoredName = Id + 2;
constexpr int Parent = Id + 3;
class NameEditor : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &index) const override {
        auto line = qobject_cast<QLineEdit *>(editor);
        if (!line || line->text().isEmpty())
            return;
        QStyledItemDelegate::setModelData(editor, model, index);
    }
};
} // namespace

InstanceTree::InstanceTree(QWidget *parent) : QTreeWidget(parent) {
    setObjectName("instanceTree");
    setHeaderHidden(true);
    setUniformRowHeights(true);
    setIndentation(16);
    setIconSize(QSize(16, 16));
    setSelectionMode(ExtendedSelection);
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setDragDropMode(InternalMove);
    setDefaultDropAction(Qt::MoveAction);
    setEditTriggers(EditKeyPressed);
    setExpandsOnDoubleClick(false);
    setItemDelegate(new NameEditor(this));
    setContextMenuPolicy(Qt::CustomContextMenu);
    setHorizontalScrollMode(ScrollPerPixel);
    setVerticalScrollMode(ScrollPerPixel);
    connect(this, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *item, int) {
        auto name = item->text(0);
        auto old = item->data(0, StoredName).toString();
        if (name == old)
            return;
        auto id = item->data(0, Id).toString();
        // Keep the model authoritative while a delegate is closing.
        {
            QSignalBlocker block(this);
            item->setText(0, old);
        }
        if (!name.isEmpty())
            emit renameRequested(id, name);
    });
}

QStringList InstanceTree::selectedIds() const {
    QStringList ids;
    for (auto *i : selectedItems())
        ids << i->data(0, Id).toString();
    return ids;
}

void InstanceTree::dropEvent(QDropEvent *e) {
    auto *target = itemAt(e->position().toPoint());
    auto ids = selectedIds();
    e->ignore();
    if (e->source() != this || !target || ids.isEmpty())
        return;
    const auto parent = target->data(0, Id).toString();
    if (!ids.contains(parent))
        emit moved(ids, parent);
}

void InstanceTree::keyPressEvent(QKeyEvent *e) {
    if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && currentItem() &&
        state() != EditingState) {
        emit itemDoubleClicked(currentItem(), 0);
        return;
    }
    QTreeWidget::keyPressEvent(e);
}

Explorer::Explorer(QWidget *parent) : QWidget(parent) {
    setObjectName("explorer");
    setMinimumWidth(220);
    auto layout = new QVBoxLayout(this);
    layout->setSpacing(0);
    layout->setContentsMargins(0, 0, 0, 0);
    auto bar = new QHBoxLayout;
    bar->setContentsMargins(7, 6, 7, 6);
    bar->setSpacing(5);
    filter = searchBox("Filter by name or class", "Поиск по имени или классу", this);
    filter->setObjectName("explorerSearch");
    auto insert = iconButton("plus", "Insert object (Ctrl+I)", "Вставить объект (Ctrl+I)", this);
    insert->setObjectName("insertInstance");
    bar->addWidget(filter);
    bar->addWidget(insert);
    layout->addLayout(bar);
    tree = new InstanceTree(this);
    layout->addWidget(tree);
    connect(filter, &QLineEdit::textChanged, this, &Explorer::applyFilter);
    connect(insert, &QToolButton::clicked, this, [=, this] {
        emit insertRequested(tree->selectedIds().value(0), insert->mapToGlobal(QPoint(0, insert->height())));
    });
    connect(tree, &QTreeWidget::itemSelectionChanged, this,
            [this] { emit selectionRequested(tree->selectedIds()); });
    connect(tree, &QTreeWidget::itemDoubleClicked, this, [this](auto *item, int) {
        auto id = item->data(0, Id).toString();
        if (item->childCount() && !scriptClass(classFor(id)))
            item->setExpanded(!item->isExpanded());
        emit activated(id);
    });
    connect(
        tree, &InstanceTree::moved, this,
        [this](const QStringList &ids, const QString &dest) {
            emit editRequested({{"op", "reparent"}, {"ids", Array::fromStringList(ids)}, {"parent", dest}});
        },
        Qt::QueuedConnection);
    connect(
        tree, &InstanceTree::renameRequested, this,
        [this](const QString &id, const QString &name) {
            emit editRequested({{"op", "set"}, {"id", id}, {"properties", Object{{"Name", name}}}});
        },
        Qt::QueuedConnection);
    connect(tree, &QWidget::customContextMenuRequested, this, [this](QPoint p) {
        auto item = tree->itemAt(p);
        if (item && !item->isSelected())
            tree->setCurrentItem(item, 0, QItemSelectionModel::ClearAndSelect);
        emit contextRequested(tree->viewport()->mapToGlobal(p));
    });
}
void Explorer::populate(const Array &nodes, bool reset) {
    QSignalBlocker guard(tree);
    tree->setUpdatesEnabled(false);
    int scroll = tree->verticalScrollBar()->value();
    QSet<QString> expanded;
    if (!reset) {
        for (auto it = items.cbegin(); it != items.cend(); ++it)
            if (it.value()->isExpanded())
                expanded.insert(it.key());
    } else {
        filter->clear();
        filtering = false;
        expandedBeforeFilter.clear();
        scroll = 0;
    }
    tree->clear();
    items.clear();
    for (const auto &v : nodes) {
        auto n = v.toObject();
        auto id = n["id"].toString(), type = n["class"].toString(), name = n["name"].toString(),
             parent = n["parent"].toString();
        auto item = new QTreeWidgetItem;
        item->setText(0, name);
        item->setIcon(0, classIcon(type));
        item->setData(0, Id, id);
        item->setData(0, Class, type);
        item->setData(0, StoredName, name);
        item->setData(0, Parent, parent);
        item->setToolTip(0, QString("%1  ·  %2").arg(name.toHtmlEscaped(), type.toHtmlEscaped()));
        item->setFlags(item->flags() | Qt::ItemIsEditable | Qt::ItemIsDropEnabled | Qt::ItemIsDragEnabled);
        if (n["disabled"].toBool())
            item->setForeground(0, QColor("#8994a4"));
        if (auto *p = items.value(parent))
            p->addChild(item);
        else
            tree->addTopLevelItem(item);
        item->setExpanded(expanded.contains(id) || (reset && type == "Workspace"));
        items[id] = item;
    }
    applyFilter();
    tree->setUpdatesEnabled(true);
    tree->verticalScrollBar()->setValue(scroll);
}
void Explorer::applyFilter() {
    auto needle = filter->text().trimmed();
    bool active = !needle.isEmpty();
    if (!filtering && active) {
        expandedBeforeFilter.clear();
        for (auto it = items.cbegin(); it != items.cend(); ++it)
            if (it.value()->isExpanded())
                expandedBeforeFilter.insert(it.key());
    }
    QSignalBlocker guard(tree);
    for (auto it = items.cbegin(); it != items.cend(); ++it) {
        it.value()->setHidden(active);
        if (!active && filtering)
            it.value()->setExpanded(expandedBeforeFilter.contains(it.key()));
    }
    if (active)
        for (auto *item : std::as_const(items)) {
            if (!item->text(0).contains(needle, Qt::CaseInsensitive) &&
                !item->data(0, Class).toString().contains(needle, Qt::CaseInsensitive))
                continue;
            item->setHidden(false);
            for (auto p = item->parent(); p; p = p->parent()) {
                p->setHidden(false);
                p->setExpanded(true);
            }
        }
    filtering = active;
}
void Explorer::select(const QStringList &ids, bool reveal) {
    QSignalBlocker guard(tree);
    tree->clearSelection();
    QTreeWidgetItem *first = nullptr;
    for (const auto &id : ids) {
        auto *item = items.value(id);
        if (!item)
            continue;
        if (!first)
            first = item;
        if (reveal)
            for (auto p = item->parent(); p; p = p->parent())
                p->setExpanded(true);
        item->setSelected(true);
    }
    if (first) {
        tree->setCurrentItem(first, 0, QItemSelectionModel::NoUpdate);
        if (reveal)
            tree->scrollToItem(first);
    } else
        tree->setCurrentItem(nullptr);
}
void Explorer::rename() {
    if (auto item = tree->currentItem())
        tree->editItem(item, 0);
}
QString Explorer::classFor(const QString &id) const {
    return items.contains(id) ? items[id]->data(0, Class).toString() : QString();
}
QString Explorer::nameFor(const QString &id) const {
    return items.contains(id) ? items[id]->text(0) : QString();
}
QString Explorer::parentFor(const QString &id) const {
    return items.contains(id) ? items[id]->data(0, Parent).toString() : QString();
}

void chooseClass(QWidget *owner, QPoint global, const QStringList &classes,
                 const std::function<void(QString)> &selected) {
    auto menu = new QMenu(owner);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto widget = new QWidget(menu);
    auto layout = new QVBoxLayout(widget);
    layout->setContentsMargins(6, 5, 6, 6);
    auto filter = searchBox("Insert object", "Вставить объект", widget);
    filter->setObjectName("classFilter");
    auto list = new QListWidget(widget);
    list->setObjectName("classList");
    list->setFixedSize(278, 300);
    list->setIconSize(QSize(16, 16));
    list->setUniformItemSizes(true);
    layout->addWidget(filter);
    layout->addWidget(list);
    auto widgetAction = new QWidgetAction(menu);
    widgetAction->setDefaultWidget(widget);
    menu->addAction(widgetAction);
    auto all = popularClasses();
    for (auto c : classes)
        if (!all.contains(c))
            all << c;
    for (const auto &c : all)
        if (classes.contains(c))
            list->addItem(new QListWidgetItem(classIcon(c), c));
    list->setCurrentRow(0);
    QObject::connect(filter, &QLineEdit::textChanged, menu, [list](const QString &q) {
        int first = -1;
        for (int i = 0; i < list->count(); ++i) {
            auto *item = list->item(i);
            bool match = item->text().contains(q, Qt::CaseInsensitive);
            item->setHidden(!match);
            if (match && (first < 0 || item->text().compare(q, Qt::CaseInsensitive) == 0))
                first = i;
        }
        list->setCurrentRow(first);
    });
    auto pick = [=](QListWidgetItem *item) {
        if (!item || item->isHidden())
            return;
        auto type = item->text();
        menu->close();
        selected(type);
    };
    QObject::connect(list, &QListWidget::itemClicked, menu, pick);
    QObject::connect(list, &QListWidget::itemActivated, menu, pick);
    QObject::connect(filter, &QLineEdit::returnPressed, menu, [=] { pick(list->currentItem()); });
    menu->popup(global);
    filter->setFocus();
}
