// SPDX-License-Identifier: BSD-3-Clause
#include "item_locator.hpp"

#include <QHash>
#include <QMetaMethod>
#include <QQuickItem>
#include <QQuickWindow>

#include <algorithm>
#include <cmath>

namespace edi_app {

namespace {

// The children in the order they are drawn: by z, and in their own order among equal z.
QList<QQuickItem*> drawnOrder(const QQuickItem* item) {
    QList<QQuickItem*> children = item->childItems();
    std::stable_sort(children.begin(), children.end(),
                     [](const QQuickItem* a, const QQuickItem* b) { return a->z() < b->z(); });
    return children;
}

QQuickItem* findAnyIn(QQuickItem* item, const QString& objectName) {
    if (item->objectName() == objectName) {
        return item;
    }
    for (QQuickItem* child : drawnOrder(item)) {
        if (QQuickItem* found = findAnyIn(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

QQuickItem* findIn(QQuickItem* item, const QString& objectName) {
    // A hidden item hides everything inside it.
    if (!item->isVisible()) {
        return nullptr;
    }
    if (item->objectName() == objectName && isItemShown(item)) {
        return item;
    }
    for (QQuickItem* child : drawnOrder(item)) {
        if (QQuickItem* found = findIn(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

}  // namespace

QQuickItem* findNamedItem(QQuickWindow* window, const QString& objectName) {
    if (window == nullptr || window->contentItem() == nullptr || objectName.isEmpty()) {
        return nullptr;
    }
    return findIn(window->contentItem(), objectName);
}

QQuickItem* findNamedItemAnywhere(QQuickWindow* window, const QString& objectName) {
    if (window == nullptr || window->contentItem() == nullptr || objectName.isEmpty()) {
        return nullptr;
    }
    return findAnyIn(window->contentItem(), objectName);
}

QRectF shownArea(const QQuickItem* area, const QQuickItem* item) {
    const QRectF clip = area->clipRect();
    const double above = area->property("coveredAbove").toDouble();
    const double below = area->property("coveredBelow").toDouble();
    if (above <= 0 && below <= 0) return clip;
    for (const QQuickItem* at = item; at != nullptr && at != area; at = at->parentItem()) {
        const QQuickItem* group = at->parentItem();
        if (group != nullptr && group->property("titleOffset").isValid() && group->property("contentItem").value<QQuickItem*>() == at) {
            return clip.adjusted(0, above, 0, -below);
        }
    }
    return clip;
}

QRectF visibleSceneRect(const QQuickItem* item) {
    if (item == nullptr || item->window() == nullptr) {
        return {};
    }
    QRectF visible = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
    visible &= QRectF(0, 0, item->window()->width(), item->window()->height());
    for (const QQuickItem* ancestor = item; ancestor != nullptr && !visible.isEmpty(); ancestor = ancestor->parentItem()) {
        if (!ancestor->isVisible() || ancestor->opacity() <= 0) {
            return {};
        }
        if (ancestor->clip()) {
            visible &= ancestor->mapRectToScene(shownArea(ancestor, item));
        }
    }
    // Less than a pixel either way is not something to point at.
    return visible.width() >= 1 && visible.height() >= 1 ? visible : QRectF();
}

QQuickItem* findNamedItemUnder(QQuickItem* root, const QString& objectName) {
    return root == nullptr || objectName.isEmpty() ? nullptr : findAnyIn(root, objectName);
}

bool isItemShown(const QQuickItem* item) { return !visibleSceneRect(item).isEmpty(); }

QRectF itemSceneRect(const QQuickItem* item) {
    if (item == nullptr) {
        return {};
    }
    return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
}

QQuickItem* ItemLocator::find(QQuickWindow* window, const QString& objectName) const {
    return findNamedItem(window, objectName);
}

QQuickItem* ItemLocator::findAnywhere(QQuickWindow* window, const QString& objectName) const {
    return findNamedItemAnywhere(window, objectName);
}

QQuickItem* ItemLocator::findUnder(QQuickItem* root, const QString& objectName) const {
    return findNamedItemUnder(root, objectName);
}

namespace {
template <typename Wanted>
void appendItems(QQuickItem* item, const Wanted& wanted, QVariantList& found) {
    if (wanted(item->objectName())) found.append(QVariant::fromValue(item));
    for (QQuickItem* child : item->childItems()) appendItems(child, wanted, found);
}

// What an item is to a card, by its type.
struct CardRole {
    bool plot = false, control = false, group = false;
};
CardRole card_role(const QQuickItem* item) {
    const QMetaObject* type = item->metaObject();
    CardRole role;
    for (int index = type->methodCount() - 1; index >= 0 && !role.plot; --index)
        role.plot = type->method(index).name() == "tutorialPlotted";
    role.control = item->inherits("QQuickAbstractButton") || item->inherits("QQuickComboBox") || item->inherits("QQuickTextInput");
    role.group = type->indexOfProperty("collapsible") >= 0;
    return role;
}

struct CardObstacles {
    double title_height = 0;
    QHash<const QMetaObject*, CardRole> roles;
    QVariantList plots, controls;
    void read(QQuickItem* item) {
        if (!item->isVisible()) return;
        auto role = roles.constFind(item->metaObject());
        if (role == roles.constEnd()) role = roles.insert(item->metaObject(), card_role(item));
        const CardRole is = *role;
        if (is.plot && isItemShown(item)) plots.append(QVariant::fromValue(item));
        if (is.control || is.group) {
            QRectF seen = visibleSceneRect(item);
            if (!seen.isEmpty()) {
                if (is.group) seen.setHeight(std::min(seen.height(), title_height));
                controls.append(seen);
            }
            if (!is.group) return;
        }
        for (QQuickItem* child : item->childItems()) read(child);
    }
};
}  // namespace

QVariantList ItemLocator::named(QQuickItem* root, const QString& name) const {
    QVariantList found;
    if (root != nullptr) appendItems(root, [&](const QString& given) { return given == name; }, found);
    return found;
}

QVariantList ItemLocator::namedFrom(QQuickItem* root, const QString& start) const {
    QVariantList found;
    if (root != nullptr) appendItems(root, [&](const QString& given) { return given.startsWith(start); }, found);
    return found;
}

QVariantMap ItemLocator::cardObstacles(QQuickItem* root, double titleHeight) const {
    CardObstacles obstacles;
    obstacles.title_height = titleHeight;
    if (root != nullptr) obstacles.read(root);
    return {{QStringLiteral("plots"), obstacles.plots}, {QStringLiteral("controls"), obstacles.controls}};
}

bool ItemLocator::shown(QQuickItem* item) const { return isItemShown(item); }

QRectF ItemLocator::sceneRect(QQuickItem* item) const { return itemSceneRect(item); }

QRectF ItemLocator::visibleRect(QQuickItem* item) const { return visibleSceneRect(item); }

namespace {
void appendObjects(const QObject& parent, const QString& name, QList<QObject*>& found) {
    for (QObject* child : parent.children()) {
        if (child == nullptr) continue;
        if (name.isNull() || child->objectName() == name) found.append(child);
        appendObjects(*child, name, found);
    }
}
}  // namespace

QList<QObject*> objectsBelow(const QObject& root, const QString& name) {
    QList<QObject*> found;
    appendObjects(root, name, found);
    return found;
}

}  // namespace edi_app
