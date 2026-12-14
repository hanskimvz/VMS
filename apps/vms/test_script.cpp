#include "test_script.h"

#include <QAbstractButton>
#include <QAbstractItemView>
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QContextMenuEvent>
#include <QDebug>
#include <QFile>
#include <QKeyEvent>
#include <QLabel>
#include <QScrollArea>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPointer>
#include <QShortcut>
#include <QTimer>
#include <QTreeView>
#include <QTreeWidget>
#include <QWheelEvent>
#include <algorithm>

namespace {

QString clean(QString text) {
    return text.remove('&').simplified();
}

// 한 줄을 낱말로 나눈다. "..." 안의 빈칸은 그대로 둔다.
QStringList splitWords(const QString& line) {
    QStringList words;
    QString word;
    bool quoted = false;
    bool any = false;
    for (const QChar c : line) {
        if (c == '"') {
            quoted = !quoted;
            any = true;
        } else if (c.isSpace() && !quoted) {
            if (any || !word.isEmpty()) {
                words.append(word);
            }
            word.clear();
            any = false;
        } else {
            word.append(c);
        }
    }
    if (any || !word.isEmpty()) {
        words.append(word);
    }
    return words;
}

// 메뉴와 그 하위 메뉴에서 글자가 같은 항목.
QAction* findAction(const QMenu* menu, const QString& text) {
    const QList<QAction*> actions = menu->actions();
    for (QAction* action : actions) {
        if (!action->isSeparator() && clean(action->text()) == text) {
            return action;
        }
    }
    for (QAction* action : actions) {
        if (action->menu()) {
            if (QAction* found = findAction(action->menu(), text)) {
                return found;
            }
        }
    }
    return nullptr;
}

void listActions(const QMenu* menu, const QString& indent) {
    const QList<QAction*> actions = menu->actions();
    for (const QAction* action : actions) {
        if (action->isSeparator()) {
            continue;
        }
        qInfo().noquote() << QString("UI script:   %1%2%3%4").arg(indent, clean(action->text()),
                                                               action->isEnabled() ? "" : " (off)",
                                                               action->isCheckable() && action->isChecked() ? " (checked)" : "");
        if (action->menu()) {
            listActions(action->menu(), indent + "  ");
        }
    }
}

} // namespace

UiScript::UiScript(QWidget* window, QObject* parent)
    : QObject(parent)
    , m_window(window)
{
}

bool UiScript::load(const QString& filePath) {
    QFile file(filePath);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning().noquote() << "UI script: cannot read" << filePath << ":" << file.errorString();
        return false;
    }
    const QStringList lines = QString::fromUtf8(file.readAll()).split('\n');
    for (const QString& raw : lines) {
        const QString line = raw.trimmed();
        if (line.isEmpty() || line.startsWith('#')) {
            continue;
        }
        m_commands.append(splitWords(line));
    }
    qInfo().noquote() << QString("UI script: %1 command(s) from %2").arg(m_commands.size()).arg(filePath);
    return true;
}

void UiScript::start() {
    QTimer::singleShot(GAP_MS, this, &UiScript::runNext);
}

void UiScript::runNext() {
    if (m_index >= m_commands.size()) {
        qInfo().noquote() << QString("UI script: finished, %1 command(s), %2 failed").arg(m_commands.size()).arg(m_failed);
        return;
    }
    const QStringList words = m_commands.at(m_index++);
    const bool wait = (words.value(0) == "wait");
    // 다음 줄을 먼저 건다: 이 줄이 대화상자나 메뉴를 띄우면 그것이 닫힐 때까지 돌아오지 않는다.
    QTimer::singleShot(wait ? qMax(1, words.value(1).toInt()) : GAP_MS, this, &UiScript::runNext);
    if (wait) {
        return;
    }
    const QString text = words.join(' ');
    qInfo().noquote() << "UI script: >" << text;
    if (!execute(words)) {
        ++m_failed;
        qWarning().noquote() << "UI script: FAILED:" << text;
    }
}

// 지금 사용자가 만질 수 있는 위젯: 대화상자가 떠 있으면 그 안의 것, 아니면 메인 창의 것.
template <typename T>
QList<T*> UiScript::visibleWidgets() const {
    QList<T*> found;
    const QWidget* modal = QApplication::activeModalWidget();
    const QWidget* root = modal ? modal : m_window;
    const QList<T*> all = root->findChildren<T*>();
    for (T* widget : all) {
        if (widget->isVisible() && widget->window() == root->window()) {
            found.append(widget);
        }
    }
    return found;
}

QWidget* UiScript::videoCell(int index) const {
    QList<QWidget*> cells;
    const QList<QWidget*> all = visibleWidgets<QWidget>();
    for (QWidget* widget : all) {
        if (widget->inherits("VideoWidget")) {
            cells.append(widget);
        }
    }
    // 화면에 보이는 순서: 위에서 아래, 왼쪽에서 오른쪽.
    std::sort(cells.begin(), cells.end(), [](const QWidget* a, const QWidget* b) {
        const QPoint pa = a->mapToGlobal(QPoint(0, 0));
        const QPoint pb = b->mapToGlobal(QPoint(0, 0));
        return pa.y() != pb.y() ? pa.y() < pb.y() : pa.x() < pb.x();
    });
    return cells.value(index);
}

QAbstractItemView* UiScript::listView(const QString& where) const {
    const QList<QAbstractItemView*> views = visibleWidgets<QAbstractItemView>();
    for (QAbstractItemView* view : views) {
        if (!where.isEmpty()) {
            bool inside = false;
            for (const QObject* object = view; object && !inside; object = object->parent()) {
                inside = (object->objectName() == where || where == object->metaObject()->className());
            }
            if (!inside) {
                continue;
            }
        }
        // 콤보의 펼침 목록과 트리(카메라 트리)는 뺀다.
        if (!qobject_cast<QTreeView*>(view) && !view->window()->inherits("QComboBoxPrivateContainer") && view->model()
                && view->model()->rowCount() > 0) {
            return view;
        }
    }
    return nullptr;
}

bool UiScript::click(QWidget* widget, const QPoint& pos, Qt::MouseButton button, bool twice) {
    if (!widget || !widget->isEnabled()) {
        return false;
    }
    const QPointF local(pos);
    const QPointF global(widget->mapToGlobal(pos));
    QPointer<QWidget> guard(widget);
    const auto send = [&](QEvent::Type type, Qt::MouseButtons buttons) {
        if (guard) {
            QMouseEvent event(type, local, global, button, buttons, Qt::NoModifier);
            QApplication::sendEvent(guard, &event);
        }
    };
    send(QEvent::MouseButtonPress, button);
    send(QEvent::MouseButtonRelease, Qt::NoButton);
    if (twice) {
        send(QEvent::MouseButtonDblClick, button);
        send(QEvent::MouseButtonRelease, Qt::NoButton);
    }
    return true;
}

void UiScript::closePopups() {
    for (int i = 0; i < 10; ++i) {
        QWidget* popup = QApplication::activePopupWidget();
        if (!popup) {
            break;
        }
        popup->close();
    }
}

bool UiScript::execute(const QStringList& words) {
    const QString command = words.value(0);
    const QString arg = words.value(1);

    if (command == "click") {
        const QList<QAbstractButton*> buttons = visibleWidgets<QAbstractButton>();
        QAbstractButton* target = nullptr;
        for (QAbstractButton* button : buttons) {
            if (clean(button->text()) == arg || (!arg.isEmpty() && button->objectName() == arg)) {
                target = button;
                break;
            }
        }
        if (!target) {
            QList<QAbstractButton*> partial;
            for (QAbstractButton* button : buttons) {
                if (clean(button->text()).contains(arg)) {
                    partial.append(button);
                }
            }
            if (partial.size() == 1) {
                target = partial.first();
            }
        }
        if (!target) {
            qWarning().noquote() << "UI script:   no visible button with that text (or more than one contains it)";
            return false;
        }
        if (!target->isEnabled()) {
            qWarning().noquote() << "UI script:   the button is disabled";
            return false;
        }
        return click(target, target->rect().center(), Qt::LeftButton, false);
    }

    if (command == "combo") {
        const QList<QComboBox*> combos = visibleWidgets<QComboBox>();
        for (QComboBox* combo : combos) {
            const int index = combo->findText(arg);
            if (index >= 0 && combo->isEnabled()) {
                combo->setCurrentIndex(index);
                QMetaObject::invokeMethod(combo, "activated", Qt::DirectConnection, Q_ARG(int, index));
                return true;
            }
        }
        qWarning().noquote() << "UI script:   no visible combo has that item";
        return false;
    }

    if (command == "type") {
        const QList<QLineEdit*> edits = visibleWidgets<QLineEdit>();
        const int wantedIndex = arg.startsWith('@') ? arg.mid(1).toInt() : -1;
        for (int i = 0; i < edits.size(); ++i) {
            QLineEdit* edit = edits.at(i);
            if (wantedIndex >= 0 && i != wantedIndex) {
                continue;
            }
            if (!edit->isEnabled() || edit->isReadOnly()) {
                continue;
            }
            if (wantedIndex >= 0 || arg.isEmpty() || edit->placeholderText() == arg || edit->objectName() == arg) {
                edit->setFocus();
                edit->setText(words.value(2));
                QMetaObject::invokeMethod(edit, "textEdited", Qt::DirectConnection, Q_ARG(QString, words.value(2)));
                return true;
            }
        }
        qWarning().noquote() << "UI script:   no such input box";
        return false;
    }

    if (command == "key") {
        const QKeySequence sequence(arg);
        if (sequence.isEmpty()) {
            return false;
        }
        // 단축키: 켜져 있고 주인 위젯이 보이는 것. (Qt 는 진짜 키 입력에서 같은 조건으로 고른다.)
        const QWidget* modal = QApplication::activeModalWidget();
        const QList<QShortcut*> shortcuts = (modal ? modal : m_window)->findChildren<QShortcut*>();
        for (QShortcut* shortcut : shortcuts) {
            const QWidget* owner = qobject_cast<QWidget*>(shortcut->parent());
            if (shortcut->key() == sequence && shortcut->isEnabled() && owner && owner->isVisible()) {
                QMetaObject::invokeMethod(shortcut, "activated", Qt::DirectConnection);
                qInfo().noquote() << "UI script:   shortcut of" << owner->metaObject()->className();
                return true;
            }
        }
        QWidget* target = QApplication::activePopupWidget();
        if (!target) {
            target = QApplication::focusWidget();
        }
        if (!target) {
            target = modal ? const_cast<QWidget*>(modal) : m_window;
        }
        const QKeyCombination combination = sequence[0];
        QPointer<QWidget> guard(target);
        QKeyEvent press(QEvent::KeyPress, combination.key(), combination.keyboardModifiers());
        QApplication::sendEvent(target, &press);
        if (guard) {
            QKeyEvent release(QEvent::KeyRelease, combination.key(), combination.keyboardModifiers());
            QApplication::sendEvent(guard, &release);
        }
        qInfo().noquote() << "UI script:   key sent to" << target->metaObject()->className();
        return true;
    }

    if (command == "row" || command == "dblrow") {
        QAbstractItemView* view = listView(words.value(2));
        if (!view) {
            qWarning().noquote() << "UI script:   no visible list with rows";
            return false;
        }
        const QModelIndex index = view->model()->index(arg.toInt(), 0);
        if (!index.isValid()) {
            qWarning().noquote() << "UI script:   the list has only" << view->model()->rowCount() << "row(s)";
            return false;
        }
        view->scrollTo(index);
        return click(view->viewport(), view->visualRect(index).center(), Qt::LeftButton, command == "dblrow");
    }

    if (command == "context" && arg == "video") {
        QWidget* cell = videoCell(words.value(2).toInt());
        if (!cell) {
            return false;
        }
        QContextMenuEvent event(QContextMenuEvent::Mouse, cell->rect().center(), cell->mapToGlobal(cell->rect().center()));
        QApplication::sendEvent(cell, &event);
        return true;
    }

    if (command == "context" && arg == "tree") {
        const QList<QTreeWidget*> trees = visibleWidgets<QTreeWidget>();
        for (QTreeWidget* tree : trees) {
            const QList<QTreeWidgetItem*> items = tree->findItems(words.value(2), Qt::MatchStartsWith | Qt::MatchRecursive);
            if (!items.isEmpty()) {
                tree->setCurrentItem(items.first());
                const QPoint pos = tree->visualItemRect(items.first()).center();
                QContextMenuEvent event(QContextMenuEvent::Mouse, pos, tree->viewport()->mapToGlobal(pos));
                QApplication::sendEvent(tree->viewport(), &event);
                return true;
            }
        }
        qWarning().noquote() << "UI script:   no tree item starts with that text";
        return false;
    }

    if (command == "menu" || command == "menu-list" || command == "menu-close") {
        // 하위 메뉴가 떠 있으면 activePopupWidget 은 그 하위 메뉴다: 맨 위 메뉴까지 올라간다.
        QMenu* menu = qobject_cast<QMenu*>(QApplication::activePopupWidget());
        while (menu && qobject_cast<QMenu*>(menu->parentWidget()) && menu->parentWidget()->isVisible()) {
            menu = qobject_cast<QMenu*>(menu->parentWidget());
        }
        if (!menu) {
            qWarning().noquote() << "UI script:   no menu is open";
            return false;
        }
        if (command == "menu-list") {
            listActions(menu, QString());
            return true;
        }
        if (command == "menu-close") {
            closePopups();
            return true;
        }
        QAction* action = findAction(menu, arg);
        if (!action) {
            qWarning().noquote() << "UI script:   the open menu has no such item";
            return false;
        }
        if (!action->isEnabled()) {
            qWarning().noquote() << "UI script:   the menu item is disabled";
            return false;
        }
        // 메뉴를 먼저 닫는다 (사용자가 고르면 메뉴가 닫히고 나서 동작한다). exec() 가 돌려주는 값을 쓰는 코드도
        // 있으므로 닫기 전에 그 항목을 고른 것으로 해 둔다.
        menu->setActiveAction(action);
        QPointer<QAction> guard(action);
        QKeyEvent press(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
        QWidget* owner = action->menu() ? nullptr : qobject_cast<QWidget*>(QApplication::activePopupWidget());
        const QMenu* holder = nullptr;
        const QList<QMenu*> open = menu->findChildren<QMenu*>();
        for (const QMenu* sub : open) {
            if (sub->actions().contains(action)) {
                holder = sub;
            }
        }
        if (!holder || holder == menu) {
            QApplication::sendEvent(menu, &press);   // 맨 위 메뉴의 항목: Enter 로 고른다 (exec 의 반환값도 맞다)
        } else {
            // 하위 메뉴의 항목: 하위 메뉴는 열려 있지 않을 수 있으므로 직접 실행하고 메뉴를 닫는다.
            closePopups();
            if (guard) {
                guard->trigger();
            }
        }
        Q_UNUSED(owner);
        return true;
    }

    if ((command == "wheel" || command == "drag" || command == "mclick" || command == "dblclick") && arg == "video") {
        QWidget* cell = videoCell(words.value(2).toInt());
        if (!cell) {
            return false;
        }
        const QPoint center = cell->rect().center();
        if (command == "wheel") {
            QWheelEvent event(QPointF(center), QPointF(cell->mapToGlobal(center)), QPoint(), QPoint(0, 120 * words.value(3).toInt()),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QApplication::sendEvent(cell, &event);
            return true;
        }
        if (command == "mclick") {
            return click(cell, center, Qt::MiddleButton, false);
        }
        if (command == "dblclick") {
            return click(cell, center, Qt::LeftButton, true);
        }
        const QPoint to = center + QPoint(words.value(3).toInt(), words.value(4).toInt());
        QPointer<QWidget> guard(cell);
        QMouseEvent press(QEvent::MouseButtonPress, QPointF(center), QPointF(cell->mapToGlobal(center)), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(cell, &press);
        for (int step = 1; step <= 4 && guard; ++step) {
            const QPoint at = center + (to - center) * step / 4;
            QMouseEvent move(QEvent::MouseMove, QPointF(at), QPointF(cell->mapToGlobal(at)), Qt::NoButton, Qt::LeftButton, Qt::NoModifier);
            QApplication::sendEvent(cell, &move);
        }
        if (guard) {
            QMouseEvent release(QEvent::MouseButtonRelease, QPointF(to), QPointF(cell->mapToGlobal(to)), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
            QApplication::sendEvent(cell, &release);
        }
        return true;
    }

    if (command == "label") {
        const QList<QLabel*> labels = visibleWidgets<QLabel>();
        for (const QLabel* label : labels) {
            if (label->text().contains(arg)) {
                qInfo().noquote() << "UI script:   found:" << label->text().simplified().left(200);
                return true;
            }
        }
        const QList<QAbstractButton*> buttons = visibleWidgets<QAbstractButton>();
        for (const QAbstractButton* button : buttons) {
            if (button->text().contains(arg)) {
                qInfo().noquote() << "UI script:   found (button):" << button->text().simplified().left(200);
                return true;
            }
        }
        qWarning().noquote() << "UI script:   no visible label or button contains that text";
        return false;
    }

    if (command == "show") {
        // 스크롤 영역 안에서 화면 밖에 있는 것을 보이는 곳으로 가져온다 (긴 설정 페이지의 아래쪽을 screenshot 으로 보려는 것).
        QWidget* target = nullptr;
        for (QLabel* label : visibleWidgets<QLabel>()) {
            if (label->text().contains(arg)) { target = label; break; }
        }
        if (!target) {
            for (QAbstractButton* button : visibleWidgets<QAbstractButton>()) {
                if (button->text().contains(arg)) { target = button; break; }
            }
        }
        if (!target) {
            qWarning().noquote() << "UI script:   no visible label or button contains that text";
            return false;
        }
        for (QWidget* parent = target->parentWidget(); parent; parent = parent->parentWidget()) {
            if (auto* area = qobject_cast<QScrollArea*>(parent)) {
                area->ensureWidgetVisible(target, 20, 120);
                return true;
            }
        }
        qWarning().noquote() << "UI script:   it is not inside a scroll area";
        return false;
    }

    if (command == "dump") {
        const QList<QAbstractButton*> buttons = visibleWidgets<QAbstractButton>();
        for (const QAbstractButton* button : buttons) {
            if (!clean(button->text()).isEmpty()) {
                qInfo().noquote() << QString("UI script:   button \"%1\"%2%3").arg(clean(button->text()), button->isEnabled() ? "" : " (off)",
                                                                                   button->isChecked() ? " (checked)" : "");
            }
        }
        const QList<QComboBox*> combos = visibleWidgets<QComboBox>();
        for (const QComboBox* combo : combos) {
            QStringList items;
            for (int i = 0; i < combo->count() && i < 12; ++i) {
                items.append(combo->itemText(i));
            }
            qInfo().noquote() << QString("UI script:   combo [%1] now \"%2\"").arg(items.join(" | "), combo->currentText());
        }
        const QList<QLineEdit*> edits = visibleWidgets<QLineEdit>();
        for (int i = 0; i < edits.size(); ++i) {
            const QLineEdit* edit = edits.at(i);
            // 비밀번호 칸의 내용은 로그에 적지 않는다.
            const bool secret = edit->echoMode() != QLineEdit::Normal;
            qInfo().noquote() << QString("UI script:   input @%1 \"%2\" = \"%3\"%4").arg(i).arg(edit->placeholderText(),
                                                                                          secret ? QString(edit->text().size(), '*') : edit->text(),
                                                                                          secret ? " (password)" : "");
        }
        if (const QAbstractItemView* view = listView()) {
            qInfo().noquote() << QString("UI script:   list with %1 row(s)").arg(view->model()->rowCount());
        }
        return true;
    }

    if (command == "screenshot" || command == "screenshot-active") {
        QWidget* target = m_window;
        if (command == "screenshot-active") {
            if (QApplication::activeModalWidget()) {
                target = QApplication::activeModalWidget();
            } else if (QApplication::activePopupWidget()) {
                target = QApplication::activePopupWidget();
            }
        }
        const bool saved = target->grab().save(arg, "PNG");
        qInfo().noquote() << (saved ? "UI script:   saved" : "UI script:   cannot save") << arg;
        return saved;
    }

    if (command == "quit") {
        qInfo().noquote() << QString("UI script: quit after %1 command(s), %2 failed").arg(m_index).arg(m_failed);
        closePopups();
        for (int i = 0; i < 5 && QApplication::activeModalWidget(); ++i) {
            QApplication::activeModalWidget()->close();
        }
        m_index = m_commands.size();
        const int code = m_failed > 0 ? 1 : 0;
        QTimer::singleShot(0, qApp, [code]() { QApplication::exit(code); });
        return true;
    }

    qWarning().noquote() << "UI script:   unknown command";
    return false;
}
