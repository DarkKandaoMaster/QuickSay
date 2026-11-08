#include "hotkey/globalhotkey.h"

#include "core/phrase.h"
#include "output/keyinjector.h"
#include "output/outputrunner.h"

#include <QHash>
#include <QHotkey>
#include <QListWidget>
#include <QVector>

#include <windows.h>

namespace {

HHOOK g_hook = nullptr;
HHOOK g_mouseHook = nullptr;
bool g_enhanced = false;
QVector<GlobalHotkey *> g_hookHotkeys; // 普通模式下已注册、走钩子那条路的快捷键
EnhancedHotkeyMatcher g_matcher; // 增强模式下已注册的全部快捷键，Token 是 GlobalHotkey 指针

// 普通模式：已经被钩子当成快捷键吞掉、还没松开的键：键是 VK | (扩展位 << 16)，值是最后一次收到按下的时间。
// 按住不放时系统会不停发自动重复的按下消息，靠它认出来，不让快捷键连发。
QHash<quint32, DWORD> g_swallowedKeys;

bool isKeyDown(int vk) {
    return GetAsyncKeyState(vk) & 0x8000;
}

// 低级钩子里读到的是这次按键之前的状态，修饰键早已按下，读得准（修饰键从不被吞，键状态表里一定有）
quint8 modifierSnapshot() {
    quint8 state = 0;
    if (isKeyDown(VK_LCONTROL)) state |= ModifierBits::LCtrl;
    if (isKeyDown(VK_RCONTROL)) state |= ModifierBits::RCtrl;
    if (isKeyDown(VK_LSHIFT)) state |= ModifierBits::LShift;
    if (isKeyDown(VK_RSHIFT)) state |= ModifierBits::RShift;
    if (isKeyDown(VK_LMENU)) state |= ModifierBits::LAlt;
    if (isKeyDown(VK_RMENU)) state |= ModifierBits::RAlt;
    if (isKeyDown(VK_LWIN)) state |= ModifierBits::LMeta;
    if (isKeyDown(VK_RWIN)) state |= ModifierBits::RMeta;
    return state;
}

void emitLater(GlobalHotkey *hotkey) {
    // 钩子回调必须马上返回，真正的活丢回事件循环；hotkey 作上下文对象，它先被删了 Qt 会丢掉这次调用
    QMetaObject::invokeMethod(hotkey, [hotkey]() {
        emit hotkey->activated();
    },
        Qt::QueuedConnection);
}

LRESULT enhancedKey(int code, WPARAM wParam, LPARAM lParam) {
    const auto *info = reinterpret_cast<KBDLLHOOKSTRUCT *>(lParam);
    const bool down = wParam == WM_KEYDOWN || wParam == WM_SYSKEYDOWN;
    if (!down && wParam != WM_KEYUP && wParam != WM_SYSKEYUP) return CallNextHookEx(g_hook, code, wParam, lParam);
    const EnhancedHotkeyMatcher::Result result = g_matcher.keyEvent(info->vkCode, info->flags & LLKHF_EXTENDED, down, info->time, modifierSnapshot());
    // 钩子里 SendInput 的键会先于这次按键送到前台程序（实测），所以修饰键的松开放行之前补掩码键来得及
    if (result.sendMenuMask) KeyInjector::sendMenuMaskKey();
    for (EnhancedHotkeyMatcher::Token token : result.fired)
        emitLater(reinterpret_cast<GlobalHotkey *>(token));
    return result.swallow ? 1 : CallNextHookEx(g_hook, code, wParam, lParam);
}

LRESULT normalKey(int code, WPARAM wParam, LPARAM lParam) {
    const auto *info = reinterpret_cast<KBDLLHOOKSTRUCT *>(lParam);
    const bool extended = info->flags & LLKHF_EXTENDED;
    const quint32 keyId = info->vkCode | (extended ? 0x10000u : 0u); // 主键盘回车和小键盘回车分开记
    if (wParam == WM_KEYUP || wParam == WM_SYSKEYUP) {
        g_swallowedKeys.remove(keyId); // 松开消息照常放行，RegisterHotKey 也不吞松开
        return CallNextHookEx(g_hook, code, wParam, lParam);
    }
    if ((wParam != WM_KEYDOWN && wParam != WM_SYSKEYDOWN) || g_hookHotkeys.isEmpty()) return CallNextHookEx(g_hook, code, wParam, lParam);

    const bool ctrl = isKeyDown(VK_CONTROL);
    const bool shift = isKeyDown(VK_SHIFT);
    const bool alt = isKeyDown(VK_MENU);
    const bool meta = isKeyDown(VK_LWIN) || isKeyDown(VK_RWIN);

    // 不能用 GetAsyncKeyState(vk) 判断是不是还按着：被钩子吞掉的按下不会写进键状态表，读出来永远是“没按着”。
    // 所以看时间：自动重复每隔几十毫秒来一次，隔很久才又来的按下只能是松开消息丢了之后的新按下。
    bool autoRepeat = false;
    const auto swallowed = g_swallowedKeys.constFind(keyId);
    if (swallowed != g_swallowedKeys.constEnd()) {
        if (info->time - swallowed.value() <= EnhancedHotkeyMatcher::kStaleKeyMs) autoRepeat = true; // 无符号相减，计数器绕回 0 也算得对
        else g_swallowedKeys.remove(keyId);
    }

    bool matched = false;
    for (GlobalHotkey *hotkey : std::as_const(g_hookHotkeys)) {
        if (!hotkey->matches(info->vkCode, extended, ctrl, shift, alt, meta)) continue;
        matched = true;
        if (!autoRepeat) emitLater(hotkey);
    }
    if (!matched) return CallNextHookEx(g_hook, code, wParam, lParam);

    if (!autoRepeat && (alt || meta)) KeyInjector::sendMenuMaskKey();
    g_swallowedKeys.insert(keyId, info->time);
    return 1; // 吞掉，前台程序收不到（自动重复也一起吞）
}

LRESULT CALLBACK hookProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code != HC_ACTION) return CallNextHookEx(g_hook, code, wParam, lParam);
    const auto *info = reinterpret_cast<KBDLLHOOKSTRUCT *>(lParam);
    // 自家输出短语时模拟的按键不能反过来触发快捷键、也不能打断点按。别人注入的键照常认，和走 RegisterHotKey 的快捷键一致
    if (KeyInjector::isOwnInjection(info->flags, info->dwExtraInfo)) return CallNextHookEx(g_hook, code, wParam, lParam);
    return g_enhanced ? enhancedKey(code, wParam, lParam) : normalKey(code, wParam, lParam);
}

LRESULT CALLBACK mouseProc(int code, WPARAM wParam, LPARAM lParam) {
    if (code == HC_ACTION) {
        switch (wParam) {
        case WM_LBUTTONDOWN:
        case WM_RBUTTONDOWN:
        case WM_MBUTTONDOWN:
        case WM_XBUTTONDOWN:
        case WM_MOUSEWHEEL:
        case WM_MOUSEHWHEEL:
            g_matcher.mouseEvent();
            break;
        default:
            break; // 鼠标移动不算，手搭在鼠标上难免碰到
        }
    }
    return CallNextHookEx(g_mouseHook, code, wParam, lParam);
}

// 鼠标钩子每个鼠标事件都要绕一圈，只在真有点按快捷键时才挂
void updateMouseHook() {
    const bool needed = g_enhanced && g_matcher.hasTapHotkeys();
    if (needed && !g_mouseHook) {
        g_mouseHook = SetWindowsHookExW(WH_MOUSE_LL, mouseProc, GetModuleHandleW(nullptr), 0);
    } else if (!needed && g_mouseHook) {
        UnhookWindowsHookEx(g_mouseHook);
        g_mouseHook = nullptr;
    }
}

} // namespace

GlobalHotkey::GlobalHotkey(const QString &hotkey, bool autoRegister, QObject *parent) : QObject(parent) {
    setShortcut(hotkey, autoRegister);
}

GlobalHotkey::~GlobalHotkey() {
    setRegistered(false); // 否则钩子会拿着野指针去比对
}

void GlobalHotkey::setEnhancedMode(bool enhanced) {
    if (g_enhanced == enhanced) return;
    g_enhanced = enhanced;
    g_matcher.resetState();
    g_swallowedKeys.clear();
    updateMouseHook();
}

bool GlobalHotkey::enhancedMode() {
    return g_enhanced;
}

QString GlobalHotkey::hotkey() const {
    return hotkey_;
}

const HotkeySpec &GlobalHotkey::spec() const {
    return spec_;
}

bool GlobalHotkey::setRegistered(bool registered) {
    if (!registered) {
        switch (registration_) {
        case Registration::QHotkey:
            qhotkey_->setRegistered(false);
            break;
        case Registration::Hook:
            g_hookHotkeys.removeAll(this);
            break;
        case Registration::Enhanced:
            g_matcher.remove(reinterpret_cast<EnhancedHotkeyMatcher::Token>(this));
            updateMouseHook();
            break;
        case Registration::None:
            break;
        }
        registration_ = Registration::None;
        return true;
    }

    if (registration_ != Registration::None) return true;
    if (!spec_.isValid() || spec_.isEmpty()) return false;
    if (g_enhanced) {
        g_matcher.add(reinterpret_cast<EnhancedHotkeyMatcher::Token>(this), spec_);
        registration_ = Registration::Enhanced;
        updateMouseHook();
        return true; // 钩子这条路不会和别的程序冲突
    }
    if (spec_.requiresEnhancedMode()) return false; // 数据留着，开了增强快捷键才生效

    const HotkeyStroke &stroke = spec_.strokes().first();
    if (stroke.route == HotkeyRoute::Hook) {
        g_hookHotkeys.append(this);
        registration_ = Registration::Hook;
        return true;
    }
    if (!qhotkey_) {
        if (stroke.route == HotkeyRoute::QHotkeyKeypadVk) {
            const Qt::KeyboardModifiers modifiers = stroke.combination.keyboardModifiers();
            quint32 nativeModifiers = 0;
            if (modifiers & Qt::ControlModifier) nativeModifiers |= MOD_CONTROL;
            if (modifiers & Qt::ShiftModifier) nativeModifiers |= MOD_SHIFT;
            if (modifiers & Qt::AltModifier) nativeModifiers |= MOD_ALT;
            if (modifiers & Qt::MetaModifier) nativeModifiers |= MOD_WIN;
            // 不要加 MOD_NOREPEAT：qhotkey_win.cpp 注册时自己会“+ MOD_NOREPEAT”，再加一次就错了
            qhotkey_ = new QHotkey(QHotkey::NativeShortcut(stroke.vk, nativeModifiers), false, this);
        } else {
            qhotkey_ = new QHotkey(QKeySequence(stroke.combination), false, this);
        }
        connect(qhotkey_, &QHotkey::activated, this, &GlobalHotkey::activated);
    }
    if (!qhotkey_->setRegistered(true)) return false;
    registration_ = Registration::QHotkey;
    return true;
}

bool GlobalHotkey::setShortcut(const QString &hotkey, bool autoRegister) {
    setRegistered(false);
    delete qhotkey_;
    qhotkey_ = nullptr;
    hotkey_ = hotkey;
    spec_ = HotkeySpec::parse(hotkey);
    return autoRegister ? setRegistered(true) : true;
}

bool GlobalHotkey::matches(quint32 vk, bool extended, bool ctrl, bool shift, bool alt, bool meta) const {
    if (registration_ != Registration::Hook) return false;
    const HotkeyStroke &stroke = spec_.strokes().first();
    const Qt::KeyboardModifiers modifiers = stroke.combination.keyboardModifiers();
    return vk == stroke.vk && extended == stroke.extended && ctrl == bool(modifiers & Qt::ControlModifier) && shift == bool(modifiers & Qt::ShiftModifier) &&
        alt == bool(modifiers & Qt::AltModifier) && meta == bool(modifiers & Qt::MetaModifier);
}

bool GlobalHotkey::matchesSystemHotkey(quint32 vk, bool ctrl, bool shift, bool alt, bool meta) const {
    if (registration_ != Registration::QHotkey || !qhotkey_->isRegistered()) return false;
    const QHotkey::NativeShortcut native = qhotkey_->currentNativeShortcut(); // modifier 里不含 MOD_NOREPEAT，注册时才加
    if (!native.isValid() || native.key != vk) return false;
    return bool(native.modifier & MOD_CONTROL) == ctrl && bool(native.modifier & MOD_SHIFT) == shift && bool(native.modifier & MOD_ALT) == alt && bool(native.modifier & MOD_WIN) == meta;
}

namespace HotkeyHook {

void install() {
    if (!g_hook) g_hook = SetWindowsHookExW(WH_KEYBOARD_LL, hookProc, GetModuleHandleW(nullptr), 0);
    updateMouseHook();
}

void reinstall() {
    if (g_hook) {
        UnhookWindowsHookEx(g_hook); // 已经被系统摘掉的话这里会失败，无所谓
        g_hook = nullptr;
    }
    if (g_mouseHook) {
        UnhookWindowsHookEx(g_mouseHook);
        g_mouseHook = nullptr;
    }
    install();
}

void resetState() {
    g_matcher.resetState();
    g_swallowedKeys.clear();
}

void noteSwallowedKeyDown(quint32 vk, bool extended, quint32 time) {
    if (g_enhanced) g_matcher.noteForeignKeyDown(vk, extended, time);
}

} // namespace HotkeyHook

void HotkeyRegistry::setShowHotkey(GlobalHotkey *hotkey) {
    showHotkey_ = hotkey;
}

GlobalHotkey *HotkeyRegistry::showHotkey() const {
    return showHotkey_;
}

void HotkeyRegistry::setCaptureHotkey(GlobalHotkey *hotkey) {
    captureHotkey_ = hotkey;
}

GlobalHotkey *HotkeyRegistry::captureHotkey() const {
    return captureHotkey_;
}

void HotkeyRegistry::rebuildPhraseHotkeys(QListWidget &list) {
    for (GlobalHotkey *hotkey : std::as_const(phraseHotkeys_)) {
        if (!hotkey) continue;
        hotkey->setRegistered(false);
        delete hotkey;
    }
    phraseHotkeys_.clear();
    phraseNames_.clear();

    for (int i = 0; i < list.count(); ++i) {
        QListWidgetItem *item = list.item(i);
        const QString sequence = PhraseItem::hotkey(item);
        if (sequence.isEmpty()) {
            phraseHotkeys_.append(nullptr);
            phraseNames_.append(QString());
            continue;
        }
        auto *hotkey = new GlobalHotkey(sequence, true, this);
        // 按下时才读正文，所以修改正文后不重建也能输出新内容
        connect(hotkey, &GlobalHotkey::activated, hotkey, [item]() {
            OutputRunner::start(PhraseItem::text(item));
        });
        phraseHotkeys_.append(hotkey);
        QString name = PhraseItem::remark(item);
        if (name.isEmpty()) name = PhraseItem::text(item).section('\n', 0, 0);
        if (name.size() > 20) name = name.left(20) + "…";
        phraseNames_.append(QString("短语“%1”").arg(name));
    }
}

GlobalHotkey *HotkeyRegistry::phraseHotkeyAt(int row) const {
    return row >= 0 && row < phraseHotkeys_.size() ? phraseHotkeys_[row] : nullptr;
}

void HotkeyRegistry::setPhraseHotkeysRegistered(bool registered) {
    for (GlobalHotkey *hotkey : std::as_const(phraseHotkeys_)) {
        if (hotkey) hotkey->setRegistered(registered);
    }
}

void HotkeyRegistry::setEnhancedMode(bool enhanced) {
    if (GlobalHotkey::enhancedMode() == enhanced) return;
    setPhraseHotkeysRegistered(false);
    if (showHotkey_) showHotkey_->setRegistered(false);
    if (captureHotkey_) captureHotkey_->setRegistered(false);
    GlobalHotkey::setEnhancedMode(enhanced);
    setPhraseHotkeysRegistered(true);
    if (showHotkey_) showHotkey_->setRegistered(true);
    if (captureHotkey_ && !captureHotkey_->hotkey().isEmpty()) captureHotkey_->setRegistered(true); // 没启用的快捷键别去注册
}

bool HotkeyRegistry::isUsedByPhrase(const QString &hotkey, const GlobalHotkey *except) const {
    // 比规范化写法，免得同一个快捷键因为大小写、修饰键顺序不同被当成两个
    const HotkeySpec spec = HotkeySpec::parse(hotkey);
    const QString wanted = spec.isValid() ? spec.toString() : hotkey;
    for (const GlobalHotkey *phraseHotkey : phraseHotkeys_) {
        if (!phraseHotkey || phraseHotkey == except) continue;
        const QString existing = phraseHotkey->spec().isValid() ? phraseHotkey->spec().toString() : phraseHotkey->hotkey();
        if (existing == wanted) return true;
    }
    return false;
}

QVector<HotkeyUse> HotkeyRegistry::uses(std::initializer_list<const GlobalHotkey *> excluded) const {
    QVector<HotkeyUse> result;
    auto add = [&result, excluded](const GlobalHotkey *hotkey, const QString &owner) {
        if (!hotkey || hotkey->hotkey().isEmpty()) return;
        for (const GlobalHotkey *skip : excluded) {
            if (skip == hotkey) return;
        }
        result.append({hotkey->hotkey(), owner});
    };
    add(showHotkey_, "呼出主窗口");
    add(captureHotkey_, "“把选中的文字存为新短语”");
    for (int i = 0; i < phraseHotkeys_.size(); ++i)
        add(phraseHotkeys_[i], phraseNames_.value(i));
    return result;
}

QString HotkeyRegistry::phraseOwner(int row) const {
    return phraseNames_.value(row);
}

bool HotkeyRegistry::isSystemHotkey(quint32 vk, bool ctrl, bool shift, bool alt, bool meta) const {
    if (showHotkey_ && showHotkey_->matchesSystemHotkey(vk, ctrl, shift, alt, meta)) return true;
    if (captureHotkey_ && captureHotkey_->matchesSystemHotkey(vk, ctrl, shift, alt, meta)) return true;
    for (const GlobalHotkey *hotkey : phraseHotkeys_) {
        if (hotkey && hotkey->matchesSystemHotkey(vk, ctrl, shift, alt, meta)) return true;
    }
    return false;
}

bool HotkeyRegistry::yieldsToHotkey(quint32 vk, bool extended, quint32 time) const {
    if (!g_enhanced) return isSystemHotkey(vk, isKeyDown(VK_CONTROL), isKeyDown(VK_SHIFT), isKeyDown(VK_MENU), isKeyDown(VK_LWIN) || isKeyDown(VK_RWIN));
    return g_matcher.claimsKeyDown(vk, extended, time, modifierSnapshot(), true);
}
