#include "hotkey/hotkeyinput.h"

#include "output/keyinjector.h"

#include <QApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMessageBox>

#include <windows.h>

namespace {

const quint32 kMenuMaskVk = 0xE8; // KeyInjector::sendMenuMaskKey 发的那个无用途按键
const int kRestorePollMs = 30;
const qint64 kRestoreGiveUpMs = 10000; // 某个键的状态一直显示按着（卡键）时也别永远不恢复

bool isModifierQtKey(int key) {
    return key == Qt::Key_Control || key == Qt::Key_Shift || key == Qt::Key_Alt || key == Qt::Key_Meta || key == Qt::Key_AltGr;
}

Qt::KeyboardModifier ownModifier(int key) {
    switch (key) {
    case Qt::Key_Control:
        return Qt::ControlModifier;
    case Qt::Key_Shift:
        return Qt::ShiftModifier;
    case Qt::Key_Alt:
        return Qt::AltModifier;
    default:
        return Qt::MetaModifier;
    }
}

// 点按一律记左右。Qt 在 Windows 上的 nativeScanCode 是 lParam 的低 9 位，带着扩展位，左右 Ctrl/Alt 靠它分；
// 左右 Shift、Win 本来就是不同的扫描码。万一扫描码对不上（远程桌面、某些虚拟键盘发来的是 0）就问系统现在哪一侧按着
QString sidedModifierToken(const QKeyEvent *event) {
    const quint32 scanCode = event->nativeScanCode();
    int rightVk = 0;
    QString name;
    switch (event->key()) {
    case Qt::Key_Control:
        if (scanCode == 0x1D) return "LCtrl";
        if (scanCode == 0x11D) return "RCtrl";
        rightVk = VK_RCONTROL;
        name = "Ctrl";
        break;
    case Qt::Key_Shift:
        if (scanCode == 0x2A) return "LShift";
        if (scanCode == 0x36) return "RShift";
        rightVk = VK_RSHIFT;
        name = "Shift";
        break;
    case Qt::Key_Alt:
        if (scanCode == 0x38) return "LAlt";
        if (scanCode == 0x138) return "RAlt";
        rightVk = VK_RMENU;
        name = "Alt";
        break;
    default:
        if (scanCode == 0x15B) return "LMeta";
        if (scanCode == 0x15C) return "RMeta";
        rightVk = VK_RWIN;
        name = "Meta";
        break;
    }
    return ((GetAsyncKeyState(rightVk) & 0x8000) ? "R" : "L") + name;
}

// 主键按下的这一刻查修饰键按着的是哪一侧；两侧都按着（或都查不到）记成不分左右的
ModifierSide pressedSide(int leftVk, int rightVk) {
    const bool left = GetAsyncKeyState(leftVk) & 0x8000;
    const bool right = GetAsyncKeyState(rightVk) & 0x8000;
    if (left != right) return left ? ModifierSide::Left : ModifierSide::Right;
    return ModifierSide::Either;
}

// 一次按键录成一段的规范写法；认不出来的返回空串。sided 时组合键里的修饰键也分左右（增强模式）
QString strokeFromKeyEvent(const QKeyEvent *event, bool sided) {
    int key = event->key();
    if (key == Qt::Key_unknown || key == 0) return QString();
    Qt::KeyboardModifiers modifiers = event->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier | Qt::KeypadModifier);
    if (key == Qt::Key_Backtab) { // Qt 把 Shift+Tab 报成 Backtab
        key = Qt::Key_Tab;
        modifiers |= Qt::ShiftModifier;
    }
    if (key == Qt::Key_NumLock) modifiers &= ~Qt::KeypadModifier;
    if (modifiers & Qt::KeypadModifier) {
        // 小键盘回车录成 "Ctrl+Enter" 而不是 "Ctrl+Num+Enter"：Key_Enter 只可能来自小键盘回车，
        // 带不带 Num 是同一个键，两种写法并存会让按字符串查重失效
        if (key == Qt::Key_Enter) modifiers &= ~Qt::KeypadModifier;
    } else if ((modifiers & Qt::ShiftModifier) && key >= 0x20 && key < 0x01000000) {
        // 按着 Shift 时 Qt 报的是上档字符（Ctrl+Shift+1 报成 Ctrl+!），换回这个键的下档字符，和 Shift 一起记
        const UINT mapped = MapVirtualKeyW(event->nativeVirtualKey(), MAPVK_VK_TO_CHAR) & 0xFFFF; // 最高位是死键标志，已经切掉
        if (mapped >= 0x20) key = QChar(char16_t(mapped)).toUpper().unicode();
    }
    const QKeyCombination combination(modifiers, Qt::Key(key));
    if (!sided) return QKeySequence(combination).toString(QKeySequence::PortableText);
    ModifierSide sides[HotkeyStroke::ModifierCount] = {ModifierSide::None, ModifierSide::None, ModifierSide::None, ModifierSide::None};
    if (modifiers & Qt::ControlModifier) sides[HotkeyStroke::Ctrl] = pressedSide(VK_LCONTROL, VK_RCONTROL);
    if (modifiers & Qt::ShiftModifier) sides[HotkeyStroke::Shift] = pressedSide(VK_LSHIFT, VK_RSHIFT);
    if (modifiers & Qt::AltModifier) sides[HotkeyStroke::Alt] = pressedSide(VK_LMENU, VK_RMENU);
    if (modifiers & Qt::MetaModifier) sides[HotkeyStroke::Meta] = pressedSide(VK_LWIN, VK_RWIN);
    return hotkeyStrokeText(combination, sides);
}

// 除修饰键外还有没有键按着（鼠标键不算：点别处让出焦点时鼠标正按着）
bool anyNonModifierKeyDown() {
    for (int vk = 0x08; vk <= 0xFE; ++vk) {
        switch (vk) {
        case VK_SHIFT:
        case VK_CONTROL:
        case VK_MENU:
        case VK_LSHIFT:
        case VK_RSHIFT:
        case VK_LCONTROL:
        case VK_RCONTROL:
        case VK_LMENU:
        case VK_RMENU:
        case VK_LWIN:
        case VK_RWIN:
        case kMenuMaskVk:
            continue;
        default:
            if (GetAsyncKeyState(vk) & 0x8000) return true;
        }
    }
    return false;
}

} // namespace

bool validateHotkey(const QString &hotkey, bool enhanced, bool mustWorkNow, const HotkeyRegistry &registry, QWidget *parent, const GlobalHotkey *except, const QVector<HotkeyUse> &others) {
    auto fail = [parent](const QString &message) {
        QMessageBox::warning(parent, "快捷键不合规", message);
        return false;
    };
    const QString ruleError = hotkeyRuleError(hotkey, enhanced, mustWorkNow);
    if (!ruleError.isEmpty()) return fail(ruleError);
    if (registry.isUsedByPhrase(hotkey, except)) return fail("快捷键已被使用  ");
    for (const HotkeyUse &use : others) {
        const QString conflict = hotkeyConflictMessage(hotkey, use);
        if (!conflict.isEmpty()) return fail(conflict);
    }
    return true;
}

HotkeyEdit::HotkeyEdit(HotkeyRegistry &registry, GlobalHotkey *alsoSuspend, QWidget *parent)
    : QLineEdit(parent), registry_(registry), alsoSuspend_(alsoSuspend) {
    // 键盘输入全由 keyPressEvent 接管，别的能往框里塞字的路（输入法、拖放、右键粘贴）都堵上
    setAttribute(Qt::WA_InputMethodEnabled, false);
    setAcceptDrops(false);
    setPlaceholderText("按下快捷键");
    secondStrokeTimer_.setSingleShot(true);
    secondStrokeTimer_.setInterval(kSecondStrokeMs);
    connect(&secondStrokeTimer_, &QTimer::timeout, this, [this]() {
        finishRecording(true);
    });
    restoreTimer_.setInterval(kRestorePollMs);
    connect(&restoreTimer_, &QTimer::timeout, this, &HotkeyEdit::restoreHotkeysWhenKeysReleased);
    // 只有清除按钮会发 textEdited（键盘输入不交给 QLineEdit）
    connect(this, &QLineEdit::textEdited, this, [this](const QString &text) {
        if (!text.isEmpty()) {
            refreshText();
            return;
        }
        strokes_.clear();
        secondStrokeTimer_.stop();
        setHotkey(QString());
    });
}

QString HotkeyEdit::hotkey() const {
    return hotkey_;
}

void HotkeyEdit::setHotkey(const QString &hotkey) {
    strokes_.clear();
    secondStrokeTimer_.stop();
    const bool changed = hotkey != hotkey_;
    hotkey_ = hotkey;
    refreshText();
    if (changed) emit hotkeyChanged(hotkey_);
}

void HotkeyEdit::clear() {
    setHotkey(QString());
}

void HotkeyEdit::setEnhancedMode(bool enhanced) {
    enhanced_ = enhanced;
    strokes_.clear();
    secondStrokeTimer_.stop();
    tapToken_.clear();
    refreshText();
}

void HotkeyEdit::setFocusOutHandler(std::function<void()> handler) {
    focusOutHandler_ = std::move(handler);
}

bool HotkeyEdit::event(QEvent *event) {
    switch (event->type()) {
    case QEvent::KeyPress:
        keyPressEvent(static_cast<QKeyEvent *>(event)); // Tab 也要录，不能让 QWidget::event 拿去切焦点
        return true;
    case QEvent::ShortcutOverride:
        event->accept(); // 窗口里的快捷键别抢在录入前面
        return true;
    default:
        return QLineEdit::event(event);
    }
}

void HotkeyEdit::keyPressEvent(QKeyEvent *event) {
    event->accept();
    if (event->nativeVirtualKey() == kMenuMaskVk) return; // 下面自己补的掩码键，不能让它打断点按
    const int key = event->key();
    if (isModifierQtKey(key)) {
        if (event->isAutoRepeat()) return; // 按住修饰键不放
        // 单独点一下 Win 会弹开始菜单抢走焦点（Alt 会激活窗口菜单），录不成点按，更录不成 RMeta, RMeta。
        // 按下时补一个掩码键，系统就不当它是单独点按
        if (enhanced_ && (key == Qt::Key_Meta || key == Qt::Key_Alt)) KeyInjector::sendMenuMaskKey();
        // 等第二段时按下修饰键，多半是要接着按 Ctrl+D 之类，重新计时，免得松开再按 Ctrl 的工夫就超时定格了
        if (!strokes_.isEmpty()) secondStrokeTimer_.start();
        const Qt::KeyboardModifiers othersHeld = event->modifiers() & (Qt::ControlModifier | Qt::ShiftModifier | Qt::AltModifier | Qt::MetaModifier) & ~ownModifier(key);
        // AltGr 在 Windows 上是假的 LCtrl + RAlt，不当点按
        if (!enhanced_ || key == Qt::Key_AltGr || !tapToken_.isEmpty() || othersHeld) {
            tapToken_.clear();
            return;
        }
        tapToken_ = sidedModifierToken(event);
        tapTimer_.start();
        tapClean_ = true;
        return;
    }
    tapToken_.clear(); // Ctrl+C 里的 Ctrl 不是点按
    if (event->isAutoRepeat()) return;
    const QString stroke = strokeFromKeyEvent(event, enhanced_);
    if (!stroke.isEmpty()) addStroke(stroke);
}

void HotkeyEdit::keyReleaseEvent(QKeyEvent *event) {
    event->accept();
    if (event->nativeVirtualKey() == kMenuMaskVk || event->isAutoRepeat() || !isModifierQtKey(event->key()) || tapToken_.isEmpty()) return;
    const QString token = tapToken_;
    tapToken_.clear();
    if (tapClean_ && sidedModifierToken(event) == token && tapTimer_.elapsed() < qint64(EnhancedHotkeyMatcher::kTapMaxMs)) addStroke(token);
}

void HotkeyEdit::focusInEvent(QFocusEvent *event) {
    restoreTimer_.stop(); // 上次失去焦点后还在等键松开的话，不用恢复了
    registry_.setPhraseHotkeysRegistered(false);
    if (alsoSuspend_) alsoSuspend_->setRegistered(false);
    strokes_.clear();
    tapToken_.clear();
    recorded_ = false;
    QLineEdit::focusInEvent(event);
    refreshText();
}

void HotkeyEdit::focusOutEvent(QFocusEvent *event) {
    finishRecording(false); // 等第二段时点走了：录到哪算哪
    tapToken_.clear();
    refreshText();
    if (focusOutHandler_) focusOutHandler_();
    restoreWait_.start();
    restoreHotkeysWhenKeysReleased();
    QLineEdit::focusOutEvent(event);
}

// 录完立刻让出焦点时，刚录的键多半还按着。这时就恢复快捷键的话，钩子没见过这个键的第一次按下，
// 按住超过重复延迟后的自动重复会被当成新按下，把用着同一个键的那条快捷键触发了
void HotkeyEdit::restoreHotkeysWhenKeysReleased() {
    if (hasFocus()) {
        restoreTimer_.stop();
        return;
    }
    if (anyNonModifierKeyDown() && restoreWait_.elapsed() < kRestoreGiveUpMs) {
        if (!restoreTimer_.isActive()) restoreTimer_.start();
        return;
    }
    restoreTimer_.stop();
    // 焦点直接跳到了另一个快捷键输入框：短语快捷键归它管，它失去焦点时再恢复
    if (!qobject_cast<HotkeyEdit *>(QApplication::focusWidget())) registry_.setPhraseHotkeysRegistered(true);
    if (alsoSuspend_ && !alsoSuspend_->hotkey().isEmpty()) alsoSuspend_->setRegistered(true); // 没启用的快捷键别去注册
}

void HotkeyEdit::mousePressEvent(QMouseEvent *event) {
    tapClean_ = false;
    QLineEdit::mousePressEvent(event);
}

void HotkeyEdit::wheelEvent(QWheelEvent *event) {
    tapClean_ = false; // Ctrl+滚轮不是 Ctrl 点按
    QLineEdit::wheelEvent(event);
}

void HotkeyEdit::contextMenuEvent(QContextMenuEvent *event) {
    event->accept(); // 右键菜单里的粘贴、撤销会绕过录入
}

void HotkeyEdit::inputMethodEvent(QInputMethodEvent *event) {
    event->ignore();
}

void HotkeyEdit::addStroke(const QString &stroke) {
    if (!enhanced_) {
        // 普通模式只有一段，单独的修饰键也不会走到这里
        strokes_ = {stroke};
        finishRecording(true);
        return;
    }
    strokes_.append(stroke);
    if (strokes_.size() >= 2) {
        finishRecording(true);
        return;
    }
    refreshText();
    secondStrokeTimer_.start();
}

void HotkeyEdit::finishRecording(bool releaseFocus) {
    secondStrokeTimer_.stop();
    if (!strokes_.isEmpty()) {
        const QString value = strokes_.join(", ");
        strokes_.clear();
        recorded_ = true;
        const bool changed = value != hotkey_;
        hotkey_ = value;
        refreshText();
        if (changed) emit hotkeyChanged(hotkey_);
    }
    if (releaseFocus) clearFocus(); // 失去焦点时恢复快捷键、校验，都在 focusOutEvent 里
}

void HotkeyEdit::refreshText() {
    if (!strokes_.isEmpty()) setText(hotkeyDisplayText(strokes_.join(", ") + ", ..."));
    else if (hasFocus()) setText(hotkeyDisplayText(hotkey_)); // 录入时不显示“已失效”
    else setText(hotkeyStatusText(hotkey_, enhanced_));
}
