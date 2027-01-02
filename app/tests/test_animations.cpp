// SPDX-License-Identifier: BSD-3-Clause
// TestAnimations (QML singleton, import edi.app.test): an item that has lost the animations of its own properties, as
// one that is half taken down, with other data where they were.
#include <QCoreApplication>
#include <QQmlEngine>
#include <QQuickItem>

#include <cstring>
#include <memory>
#include <vector>

namespace {

class TestAnimations : public QObject {
    Q_OBJECT

   public:
    using QObject::QObject;

    // How many there were.
    Q_INVOKABLE int remove(QQuickItem* item) {
        int removed = 0;
        // A list of its own: the loop takes children away.
        const auto children = item->findChildren<QObject*>(Qt::FindDirectChildrenOnly);
        for (QObject* const child : children) {
            if (!child->inherits("QQuickBehavior")) continue;
            delete child;
            ++removed;
        }
        for (std::size_t size = 16; size <= 256; size += 16) {
            for (int i = 0; i < 64; ++i) {
                filled_.push_back(std::make_unique<char[]>(size));
                std::memset(filled_.back().get(), 0xa5, size);
            }
        }
        return removed;
    }

   private:
    std::vector<std::unique_ptr<char[]>> filled_;
};

void register_test_animations() {
    qmlRegisterSingletonType<TestAnimations>("edi.app.test", 1, 0, "TestAnimations",
                                             [](QQmlEngine*, QJSEngine*) -> QObject* { return new TestAnimations; });
}
Q_COREAPP_STARTUP_FUNCTION(register_test_animations)

}  // namespace

#include "test_animations.moc"
