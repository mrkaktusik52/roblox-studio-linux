#include "inspector.hpp"
#include <QColorDialog>
#include <QComboBox>
#include <QHeaderView>
#include <QRegularExpression>
#include <QScrollBar>
#include <QStyledItemDelegate>
#include <QTimer>
#include <QVBoxLayout>
#include <cmath>

namespace {
enum Role { Key = Qt::UserRole, Type, Choices, Value, Component, Section, RefIds };
const QList<QStringList> groups = {
    {"Name", "ClassName", "Value", "Archivable", "Source", "Disabled", "RunContext"},
    {"Position", "Orientation", "Size", "AnchorPoint", "Rotation", "PrimaryPart", "CFrame", "PivotOffset"},
    {"Color", "Material", "MaterialVariant", "Transparency", "Reflectance", "CastShadow", "Shape",
     "Brightness", "Range", "BackgroundColor3", "BackgroundTransparency", "Text", "TextColor3", "TextSize",
     "TextScaled", "ImageContent", "TextureContent", "MeshContent"},
    {"Anchored", "CanCollide", "CanTouch", "CanQuery", "Locked", "Massless", "CollisionGroup",
     "RootPriority"},
    {"Enabled", "Visible", "Active", "Gravity", "WalkSpeed", "Health", "JumpPower", "Part0", "Part1",
     "Attachment0", "Attachment1"},
    {"Tags", "Attributes"},
    {}};
QStringList titles() {
    return {L("Data", "Данные"),
            L("Transform", "Трансформация"),
            L("Appearance", "Внешний вид"),
            L("Physics", "Физика"),
            L("Behavior", "Поведение"),
            L("Tags and attributes", "Теги и атрибуты"),
            L("More properties", "Другие свойства")};
}

QString valueText(const QJsonValue &v, const QString &type) {
    if (type == "Source")
        return L("Edit script…", "Открыть скрипт…");
    if (type == "Bool")
        return {};
    if (v.isString())
        return v.toString();
    if (v.isDouble())
        return formatNumber(v.toDouble());
    if (v.isNull())
        return "None";
    if (v.isArray() && type != "Tags") {
        QStringList numbers;
        for (auto item : v.toArray())
            numbers << formatNumber(item.toDouble());
        return numbers.join(", ");
    }
    return QString::fromUtf8((v.isArray() ? QJsonDocument(v.toArray()) : QJsonDocument(v.toObject()))
                                 .toJson(QJsonDocument::Compact));
}

QJsonValue parseText(QString input, const QString &type, const QJsonValue &original) {
    if (type == "String" || type == "Content" || type == "ContentId" || type == "BrickColor" ||
        type == "Ref" || type == "Int64")
        return input;
    if (type.startsWith("Color3"))
        return input.trimmed();
    if (type == "Tags" || type == "Attributes") {
        auto doc = QJsonDocument::fromJson(input.toUtf8());
        if (type == "Tags" && doc.isArray())
            return doc.array();
        if (type == "Attributes" && doc.isObject())
            return doc.object();
        return QJsonValue::Undefined;
    }
    if (original.isArray()) {
        QStringList parts = input.split(QRegularExpression("[,;\\s]+"), Qt::SkipEmptyParts);
        if (parts.size() != original.toArray().size())
            return QJsonValue::Undefined;
        Array a;
        for (auto s : parts) {
            bool ok;
            double n = s.toDouble(&ok);
            if (!ok || !std::isfinite(n))
                return QJsonValue::Undefined;
            a.append(n);
        }
        return a;
    }
    if (type == "Enum")
        return input;
    bool ok;
    auto n = input.toDouble(&ok);
    return ok && std::isfinite(n) ? QJsonValue(n) : QJsonValue(QJsonValue::Undefined);
}

class ValueEditor : public QStyledItemDelegate {
  public:
    using QStyledItemDelegate::QStyledItemDelegate;
    QWidget *createEditor(QWidget *parent, const QStyleOptionViewItem &opt,
                          const QModelIndex &idx) const override {
        if (idx.column() != 1 || idx.data(Key).isNull())
            return nullptr;
        auto type = idx.data(Type).toString();
        if (type == "Source" || type == "Bool" || type == "ClassName")
            return nullptr;
        if (!idx.data(Choices).toStringList().isEmpty()) {
            auto combo = new QComboBox(parent);
            combo->setMaxVisibleItems(16);
            combo->addItems(idx.data(Choices).toStringList());
            auto self = const_cast<ValueEditor *>(this);
            connect(combo, &QComboBox::activated, self, [=] {
                emit self->commitData(combo);
                emit self->closeEditor(combo);
            });
            QTimer::singleShot(0, combo, &QComboBox::showPopup);
            return combo;
        }
        return QStyledItemDelegate::createEditor(parent, opt, idx);
    }
    void setEditorData(QWidget *editor, const QModelIndex &idx) const override {
        if (auto combo = qobject_cast<QComboBox *>(editor))
            combo->setCurrentText(idx.data().toString());
        else
            QStyledItemDelegate::setEditorData(editor, idx);
    }
    void setModelData(QWidget *editor, QAbstractItemModel *model, const QModelIndex &idx) const override {
        if (auto combo = qobject_cast<QComboBox *>(editor)) {
            auto refs = idx.data(RefIds).toStringList();
            model->setData(idx, refs.isEmpty() ? combo->currentText() : refs.value(combo->currentIndex()));
        } else
            QStyledItemDelegate::setModelData(editor, model, idx);
    }
};
} // namespace

Inspector::Inspector(QWidget *parent) : QWidget(parent) {
    auto col = new QVBoxLayout(this);
    col->setContentsMargins(0, 0, 0, 0);
    col->setSpacing(0);
    caption = new QLabel(this);
    caption->setObjectName("inspectorCaption");
    caption->setTextFormat(Qt::PlainText);
    caption->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    col->addWidget(caption);
    auto bar = new QHBoxLayout;
    bar->setContentsMargins(7, 4, 7, 6);
    filter = searchBox("Filter properties", "Поиск свойств", this);
    filter->setObjectName("propertySearch");
    bar->addWidget(filter);
    col->addLayout(bar);
    empty = new QLabel(this);
    empty->setObjectName("emptyInspector");
    empty->setAlignment(Qt::AlignCenter);
    empty->setWordWrap(true);
    col->addWidget(empty, 1);
    tree = new QTreeWidget(this);
    tree->setObjectName("propertyTree");
    tree->setColumnCount(2);
    tree->setIndentation(12);
    tree->setHeaderHidden(true);
    tree->setUniformRowHeights(true);
    tree->setAlternatingRowColors(true);
    tree->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    tree->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    tree->setItemDelegate(new ValueEditor(tree));
    tree->header()->setSectionResizeMode(0, QHeaderView::Interactive);
    tree->header()->resizeSection(0, 144);
    col->addWidget(tree, 1);
    folded.insert(6);
    connect(filter, &QLineEdit::textChanged, this, &Inspector::applyFilter);
    connect(tree, &QTreeWidget::itemChanged, this, [this](auto *item, int column) {
        if (column == 1)
            change(item);
    });
    connect(tree, &QTreeWidget::itemExpanded, this, [this](auto *item) {
        if (!item->parent())
            folded.remove(item->data(0, Section).toInt());
    });
    connect(tree, &QTreeWidget::itemCollapsed, this, [this](auto *item) {
        if (!item->parent())
            folded.insert(item->data(0, Section).toInt());
    });
    connect(tree, &QTreeWidget::itemClicked, this, [this](auto *item, int col) {
        if (col != 1)
            return;
        auto key = item->data(1, Key).toString(), type = item->data(1, Type).toString();
        if (type == "Source") {
            emit sourceRequested();
            return;
        }
        if (type.startsWith("Color3")) {
            auto old = item->data(1, Value).toJsonValue().toString();
            auto color = QColorDialog::getColor(QColor(old), this, key, QColorDialog::DontUseNativeDialog);
            if (color.isValid() && color.name() != old)
                emit propertyChanged(key, color.name());
        } else if (!item->data(1, Choices).toStringList().isEmpty())
            tree->editItem(item, 1);
    });
    localized(this, [this] {
        empty->setText(L("Select an object in the viewport or Explorer to edit its properties.",
                         "Выберите объект в сцене или в обозревателе, чтобы изменить его свойства."));
        rebuild(false);
    });
}
void Inspector::setReferences(const Array &nodes) {
    references.clear();
    for (auto val : nodes) {
        auto n = val.toObject();
        auto id = n["id"].toString();
        references[id] = n["name"].toString() + "  ·  " + id.left(6);
    }
}
void Inspector::showInstance(const Object &instance, int selectionCount) {
    bool reset = data["id"] != instance["id"];
    data = instance;
    count = selectionCount;
    rebuild(reset);
}

void Inspector::rebuild(bool reset) {
    QSignalBlocker guard(tree);
    int scroll = reset ? 0 : tree->verticalScrollBar()->value();
    tree->setUpdatesEnabled(false);
    tree->clear();
    empty->setVisible(count == 0);
    tree->setVisible(count > 0);
    caption->setVisible(count > 0);
    filter->setEnabled(count > 0);
    if (!count) {
        tree->setUpdatesEnabled(true);
        return;
    }
    auto props = data["properties"].toObject();
    caption->setText(count == 1 ? data["name"].toString() + "   ·   " + data["class"].toString()
                                : L("%1 selected", "Выбрано объектов — %1").arg(count));
    auto sections = titles();
    QStringList remaining = props.keys();
    for (int g = 0; g < groups.size(); g++) {
        auto keys = g == groups.size() - 1 ? remaining : groups[g];
        QTreeWidgetItem *category = nullptr;
        for (auto key : keys) {
            if (!remaining.removeOne(key))
                continue;
            auto info = props[key].toObject();
            auto value = info["value"];
            auto type = key == "Source" ? QString("Source") : info["type"].toString();
            if (count > 1 && type == "Source")
                continue;
            if (!category) {
                category = new QTreeWidgetItem(tree, {sections[g]});
                category->setData(0, Section, g);
                category->setFirstColumnSpanned(true);
                category->setFlags(Qt::ItemIsEnabled);
                category->setExpanded(!folded.contains(g));
                category->setBackground(0, QColor("#30343d"));
                auto font = tree->font();
                font.setWeight(QFont::DemiBold);
                category->setFont(0, font);
            }
            auto entry = new QTreeWidgetItem(category, {key, valueText(value, type)});
            entry->setData(1, Key, key);
            entry->setData(1, Type, type);
            entry->setData(1, Value, QVariant::fromValue(value));
            entry->setForeground(0, QColor("#c1c9d6"));
            entry->setToolTip(0, info["declaredBy"].toString() + "." + key + " (" + type + ")");
            if (type == "Bool")
                entry->setCheckState(1, value.toBool() ? Qt::Checked : Qt::Unchecked);
            else if (type == "Source")
                entry->setForeground(1, QColor("#82bbff"));
            else
                entry->setFlags(entry->flags() | Qt::ItemIsEditable);
            if (type.startsWith("Color3")) {
                QPixmap swatch(48, 32);
                swatch.fill(QColor(value.toString()));
                entry->setIcon(1, QIcon(swatch));
            }
            if (info.contains("choices"))
                entry->setData(1, Choices, strings(info["choices"].toArray()));
            if (type == "Ref") {
                QStringList labels = {"None"}, ids = {""};
                if (references.size() <= 5000) {
                    for (auto it = references.cbegin(); it != references.cend(); ++it) {
                        ids << it.key();
                        labels << it.value();
                    }
                    entry->setText(1, references.value(value.toString(), "None"));
                    entry->setData(1, Choices, labels);
                    entry->setData(1, RefIds, ids);
                }
            }
            if (type == "Vector3" || type == "Vector2" || type == "UDim2") {
                auto a = value.toArray();
                QStringList labels = type == "UDim2"
                                         ? QStringList{"X Scale", "X Offset", "Y Scale", "Y Offset"}
                                         : QStringList{"X", "Y", "Z"};
                for (int i = 0; i < a.size(); i++) {
                    auto axis =
                        new QTreeWidgetItem(entry, {labels.value(i), formatNumber(a.at(i).toDouble())});
                    axis->setData(1, Key, key);
                    axis->setData(1, Component, i);
                    axis->setData(1, Type, "Float32");
                    axis->setData(1, Value, QVariant::fromValue(a.at(i)));
                    axis->setFlags(axis->flags() | Qt::ItemIsEditable);
                    axis->setForeground(0, QColor(i == 0 ? "#fa8585" : i == 1 ? "#83d59d" : "#82b3fd"));
                }
            }
        }
    }
    applyFilter();
    tree->setUpdatesEnabled(true);
    tree->verticalScrollBar()->setValue(scroll);
}

void Inspector::change(QTreeWidgetItem *item) {
    auto key = item->data(1, Key).toString();
    if (key.isEmpty())
        return;
    auto type = item->data(1, Type).toString();
    auto old = item->data(1, Value).toJsonValue();
    QJsonValue value =
        type == "Bool" ? QJsonValue(item->checkState(1) == Qt::Checked) : parseText(item->text(1), type, old);
    if (value == old)
        return;
    if (value.isUndefined()) {
        emit error(L("Invalid value for ", "Недопустимое значение свойства ") + key);
        QTimer::singleShot(0, this, [this] { rebuild(false); });
        return;
    }
    if (item->data(1, Component).isValid()) {
        Array array = item->parent()->data(1, Value).toJsonValue().toArray();
        array[item->data(1, Component).toInt()] = value;
        value = array;
    }
    emit propertyChanged(key, value);
}
void Inspector::applyFilter() {
    auto text = filter->text().trimmed();
    QSignalBlocker guard(tree);
    for (int i = 0; i < tree->topLevelItemCount(); i++) {
        auto g = tree->topLevelItem(i);
        bool any = false;
        for (int j = 0; j < g->childCount(); j++) {
            auto row = g->child(j);
            bool show = row->text(0).contains(text, Qt::CaseInsensitive) ||
                        g->text(0).contains(text, Qt::CaseInsensitive);
            any |= show;
            row->setHidden(!show);
        }
        g->setHidden(!any);
        g->setExpanded(!text.isEmpty() || !folded.contains(g->data(0, Section).toInt()));
    }
}
void Inspector::chooseColor() {
    auto props = data["properties"].toObject();
    auto key = props.contains("Color") ? QString("Color") : QString("BackgroundColor3");
    if (!props.contains(key))
        return;
    auto c = QColorDialog::getColor(QColor(props[key].toObject()["value"].toString()), this,
                                    L("Color", "Цвет"), QColorDialog::DontUseNativeDialog);
    if (c.isValid())
        emit propertyChanged(key, c.name());
}
