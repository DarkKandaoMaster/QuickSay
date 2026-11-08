#include "hotkey/hotkeyspec.h"

#include <QKeySequence>
#include <QStringList>

#include <windows.h>

namespace {

struct ModifierName {
    const char *name;
    int modifier;
    ModifierSide side;
};

const ModifierName kModifierNames[] = {
    {"Ctrl", HotkeyStroke::Ctrl, ModifierSide::Either},
    {"Shift", HotkeyStroke::Shift, ModifierSide::Either},
    {"Alt", HotkeyStroke::Alt, ModifierSide::Either},
    {"Meta", HotkeyStroke::Meta, ModifierSide::Either},
    {"LCtrl", HotkeyStroke::Ctrl, ModifierSide::Left},
    {"RCtrl", HotkeyStroke::Ctrl, ModifierSide::Right},
    {"LShift", HotkeyStroke::Shift, ModifierSide::Left},
    {"RShift", HotkeyStroke::Shift, ModifierSide::Right},
    {"LAlt", HotkeyStroke::Alt, ModifierSide::Left},
    {"RAlt", HotkeyStroke::Alt, ModifierSide::Right},
    {"LMeta", HotkeyStroke::Meta, ModifierSide::Left},
    {"RMeta", HotkeyStroke::Meta, ModifierSide::Right},
};

const Qt::KeyboardModifier kQtModifiers[HotkeyStroke::ModifierCount] = {Qt::ControlModifier, Qt::ShiftModifier, Qt::AltModifier, Qt::MetaModifier};

// 不分大小写：QKeySequence 认 ctrl+a、CTRL+A，手改过 json 的老数据不能因为换了解析器就失效。写回时一律用规范写法
bool modifierToken(const QString &token, int &modifier, ModifierSide &side) {
    for (const ModifierName &name : kModifierNames) {
        if (token.compare(QLatin1String(name.name), Qt::CaseInsensitive) == 0) {
            modifier = name.modifier;
            side = name.side;
            return true;
        }
    }
    return false;
}

QString modifierTokenName(int modifier, ModifierSide side) {
    for (const ModifierName &name : kModifierNames) {
        if (name.modifier == modifier && name.side == side) return QString::fromLatin1(name.name);
    }
    return QString();
}

quint8 leftBit(int modifier) {
    return quint8(1u << (modifier * 2));
}

quint8 rightBit(int modifier) {
    return quint8(1u << (modifier * 2 + 1));
}

quint32 sidedVk(int modifier, ModifierSide side) {
    const bool right = side == ModifierSide::Right;
    switch (modifier) {
    case HotkeyStroke::Ctrl:
        return right ? VK_RCONTROL : VK_LCONTROL;
    case HotkeyStroke::Shift:
        return right ? VK_RSHIFT : VK_LSHIFT;
    case HotkeyStroke::Alt:
        return right ? VK_RMENU : VK_LMENU;
    default:
        return right ? VK_RWIN : VK_LWIN;
    }
}

// 同一次按键能不能同时满足两种要求
bool sidesCompatible(ModifierSide a, ModifierSide b) {
    if (a == b) return true;
    if (a == ModifierSide::None || b == ModifierSide::None) return false;
    return a == ModifierSide::Either || b == ModifierSide::Either;
}

bool modifierSatisfied(ModifierSide required, bool left, bool right) {
    switch (required) {
    case ModifierSide::None:
        return !left && !right;
    case ModifierSide::Either:
        return left || right;
    case ModifierSide::Left:
        return left && !right;
    case ModifierSide::Right:
        return right && !left;
    }
    return false;
}

// 增强模式下普通键（QHotkeyAsIs 那条路）的 VK。照抄 QHotkey 的 nativeKeycode（qhotkey_win.cpp），
// 两种模式认出来的是同一个键；那边是私有类，调不到
quint32 plainVirtualKey(Qt::Key key) {
    if (key <= 0xFFFF) {
        const SHORT scanned = VkKeyScanW(static_cast<WCHAR>(key)); // 按当前键盘布局找字符所在的键
        if (scanned > -1) return LOBYTE(scanned);
    }
    switch (key) {
    case Qt::Key_Escape:
        return VK_ESCAPE;
    case Qt::Key_Tab:
    case Qt::Key_Backtab:
        return VK_TAB;
    case Qt::Key_Backspace:
        return VK_BACK;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        return VK_RETURN;
    case Qt::Key_Insert:
        return VK_INSERT;
    case Qt::Key_Delete:
        return VK_DELETE;
    case Qt::Key_Pause:
        return VK_PAUSE;
    case Qt::Key_Print:
    case Qt::Key_Printer:
        return VK_PRINT;
    case Qt::Key_Clear:
        return VK_CLEAR;
    case Qt::Key_Home:
        return VK_HOME;
    case Qt::Key_End:
        return VK_END;
    case Qt::Key_Left:
        return VK_LEFT;
    case Qt::Key_Up:
        return VK_UP;
    case Qt::Key_Right:
        return VK_RIGHT;
    case Qt::Key_Down:
        return VK_DOWN;
    case Qt::Key_PageUp:
        return VK_PRIOR;
    case Qt::Key_PageDown:
        return VK_NEXT;
    case Qt::Key_CapsLock:
        return VK_CAPITAL;
    case Qt::Key_NumLock:
        return VK_NUMLOCK;
    case Qt::Key_ScrollLock:
        return VK_SCROLL;
    case Qt::Key_Menu:
        return VK_APPS;
    case Qt::Key_Help:
        return VK_HELP;
    case Qt::Key_MediaNext:
        return VK_MEDIA_NEXT_TRACK;
    case Qt::Key_MediaPrevious:
        return VK_MEDIA_PREV_TRACK;
    case Qt::Key_MediaPlay:
        return VK_MEDIA_PLAY_PAUSE;
    case Qt::Key_MediaStop:
        return VK_MEDIA_STOP;
    case Qt::Key_VolumeDown:
        return VK_VOLUME_DOWN;
    case Qt::Key_VolumeUp:
        return VK_VOLUME_UP;
    case Qt::Key_VolumeMute:
        return VK_VOLUME_MUTE;
    case Qt::Key_Mode_switch:
        return VK_MODECHANGE;
    case Qt::Key_Select:
        return VK_SELECT;
    case Qt::Key_Execute:
        return VK_EXECUTE;
    case Qt::Key_Sleep:
        return VK_SLEEP;
    case Qt::Key_Period:
        return VK_DECIMAL;
    case Qt::Key_Play:
        return VK_PLAY;
    case Qt::Key_Cancel:
        return VK_CANCEL;
    case Qt::Key_Forward:
        return VK_BROWSER_FORWARD;
    case Qt::Key_Refresh:
        return VK_BROWSER_REFRESH;
    case Qt::Key_Stop:
        return VK_BROWSER_STOP;
    case Qt::Key_Search:
        return VK_BROWSER_SEARCH;
    case Qt::Key_Favorites:
        return VK_BROWSER_FAVORITES;
    case Qt::Key_HomePage:
        return VK_BROWSER_HOME;
    case Qt::Key_LaunchMail:
        return VK_LAUNCH_MAIL;
    case Qt::Key_LaunchMedia:
        return VK_LAUNCH_MEDIA_SELECT;
    case Qt::Key_Launch0:
        return VK_LAUNCH_APP1;
    case Qt::Key_Launch1:
        return VK_LAUNCH_APP2;
    default:
        break;
    }
    if (key >= Qt::Key_F1 && key <= Qt::Key_F24) return VK_F1 + (key - Qt::Key_F1);
    return key <= 0xFFFF ? quint32(quint8(key)) : 0;
}

bool parseStroke(const QString &text, HotkeyStroke &stroke) {
    stroke = HotkeyStroke();
    if (text.isEmpty()) return false;

    int tapModifier = 0;
    ModifierSide tapSide = ModifierSide::None;
    if (modifierToken(text, tapModifier, tapSide)) {
        stroke.tap = true;
        stroke.modifiers[tapModifier] = tapSide;
        stroke.text = modifierTokenName(tapModifier, tapSide);
        return true;
    }

    // 从左往右吃修饰键前缀，剩下的是主键。主键本身可能就是 "+"（Ctrl++），所以不能直接按 '+' 切
    bool keypad = false;
    int pos = 0;
    for (;;) {
        const int plus = text.indexOf('+', pos);
        if (plus < 0) break;
        const QString token = text.mid(pos, plus - pos);
        int modifier = 0;
        ModifierSide side = ModifierSide::None;
        if (modifierToken(token, modifier, side)) {
            if (stroke.modifiers[modifier] != ModifierSide::None) return false; // Ctrl+RCtrl+A 之类
            stroke.modifiers[modifier] = side;
        } else if (token.compare(QLatin1String("Num"), Qt::CaseInsensitive) == 0) {
            if (keypad) return false;
            keypad = true;
        } else {
            break;
        }
        pos = plus + 1;
    }
    const QString keyText = text.mid(pos);
    int dummyModifier = 0;
    ModifierSide dummySide = ModifierSide::None;
    if (keyText.isEmpty() || keyText.compare(QLatin1String("Num"), Qt::CaseInsensitive) == 0 || modifierToken(keyText, dummyModifier, dummySide)) return false;

    // 主键交给 QKeySequence 认，修饰键换成不分左右的写法一起交过去，得到普通模式注册用的组合
    QString sideless;
    Qt::KeyboardModifiers expected;
    for (int m = 0; m < HotkeyStroke::ModifierCount; ++m) {
        if (stroke.modifiers[m] == ModifierSide::None) continue;
        sideless += modifierTokenName(m, ModifierSide::Either) + '+';
        expected |= kQtModifiers[m];
    }
    if (keypad) {
        sideless += QLatin1String("Num+");
        expected |= Qt::KeypadModifier;
    }
    sideless += keyText;
    const QKeySequence sequence = QKeySequence::fromString(sideless, QKeySequence::PortableText);
    if (sequence.count() != 1) return false;
    const QKeyCombination combination = sequence[0];
    if (combination.key() == Qt::Key_unknown || combination.key() == 0 || combination.keyboardModifiers() != expected) return false;
    stroke.combination = combination;
    stroke.route = hotkeyRouteFor(combination, stroke.vk, stroke.extended);
    if (stroke.route == HotkeyRoute::QHotkeyAsIs) stroke.vk = plainVirtualKey(combination.key());

    stroke.text = hotkeyStrokeText(combination, stroke.modifiers);
    return !stroke.text.isEmpty();
}

// 换成另一种模式的写法：toSide 为 Left 时不分左右的改成左侧，为 Either 时左侧的改成不分左右（右侧的调用方已经排除）
QVector<HotkeyStroke> convertStrokes(const QVector<HotkeyStroke> &strokes, ModifierSide toSide) {
    QVector<HotkeyStroke> result = strokes;
    for (HotkeyStroke &stroke : result) {
        for (ModifierSide &side : stroke.modifiers) {
            if (side == ModifierSide::None) continue;
            if (toSide == ModifierSide::Left && side == ModifierSide::Either) side = ModifierSide::Left;
            else if (toSide == ModifierSide::Either && side == ModifierSide::Left) side = ModifierSide::Either;
        }
        stroke.text = stroke.tap ? modifierTokenName(stroke.tapModifier(), stroke.modifiers[stroke.tapModifier()]) : hotkeyStrokeText(stroke.combination, stroke.modifiers);
    }
    return result;
}

} // namespace

QString hotkeyStrokeText(QKeyCombination combination, const ModifierSide modifiers[HotkeyStroke::ModifierCount]) {
    // 规范化写法照搬 QKeySequence 的修饰键顺序，只把分左右的那几个名字换进去
    const QString canonical = QKeySequence(combination).toString(QKeySequence::PortableText);
    const Qt::KeyboardModifiers qtModifiers = combination.keyboardModifiers();
    int prefixCount = (qtModifiers & Qt::KeypadModifier) ? 1 : 0;
    for (Qt::KeyboardModifier qtModifier : kQtModifiers)
        prefixCount += (qtModifiers & qtModifier) ? 1 : 0;
    QString text;
    int at = 0;
    for (int i = 0; i < prefixCount; ++i) {
        const int plus = canonical.indexOf('+', at);
        if (plus < 0) return QString();
        const QString token = canonical.mid(at, plus - at);
        int modifier = 0;
        ModifierSide side = ModifierSide::None;
        if (modifierToken(token, modifier, side)) text += modifierTokenName(modifier, modifiers[modifier] == ModifierSide::None ? ModifierSide::Either : modifiers[modifier]) + '+';
        else text += token + '+';
        at = plus + 1;
    }
    return text + canonical.mid(at);
}

HotkeyRoute hotkeyRouteFor(QKeyCombination combination, quint32 &vk, bool &extended) {
    vk = 0;
    extended = false;
    const Qt::Key key = combination.key();
    if (key == Qt::Key_unknown || key == 0) return HotkeyRoute::QHotkeyAsIs; // 交给 QHotkey，它自己会注册失败
    const bool keypad = combination.keyboardModifiers() & Qt::KeypadModifier;

    // 方向键这一族不管带不带 Num 都走钩子：否则主键盘←用 RegisterHotKey(VK_LEFT) 注册，小键盘←也会被它吞掉
    switch (key) {
    case Qt::Key_Left:
        vk = VK_LEFT;
        break;
    case Qt::Key_Right:
        vk = VK_RIGHT;
        break;
    case Qt::Key_Up:
        vk = VK_UP;
        break;
    case Qt::Key_Down:
        vk = VK_DOWN;
        break;
    case Qt::Key_Home:
        vk = VK_HOME;
        break;
    case Qt::Key_End:
        vk = VK_END;
        break;
    case Qt::Key_PageUp:
        vk = VK_PRIOR;
        break;
    case Qt::Key_PageDown:
        vk = VK_NEXT;
        break;
    case Qt::Key_Insert:
        vk = VK_INSERT;
        break;
    case Qt::Key_Delete:
        vk = VK_DELETE;
        break;
    case Qt::Key_Return: // 主键盘回车，没有扩展位
        vk = VK_RETURN;
        return HotkeyRoute::Hook;
    case Qt::Key_Enter: // 小键盘回车，带扩展位。Qt 只在扩展位为 1 时才产生 Key_Enter，所以不管带不带 Num 都当小键盘回车
        vk = VK_RETURN;
        extended = true;
        return HotkeyRoute::Hook;
    default:
        break;
    }
    if (vk != 0) {
        extended = !keypad; // 主键盘那一小块方向键区是扩展键；NumLock 关着时的小键盘方向键不是
        return HotkeyRoute::Hook;
    }
    if (!keypad) return HotkeyRoute::QHotkeyAsIs;

    if (key >= Qt::Key_0 && key <= Qt::Key_9) {
        vk = VK_NUMPAD0 + (key - Qt::Key_0);
        return HotkeyRoute::QHotkeyKeypadVk;
    }
    switch (key) {
    case Qt::Key_Asterisk:
        vk = VK_MULTIPLY;
        break;
    case Qt::Key_Plus:
        vk = VK_ADD;
        break;
    case Qt::Key_Minus:
        vk = VK_SUBTRACT;
        break;
    case Qt::Key_Slash:
        vk = VK_DIVIDE;
        break;
    case Qt::Key_Period:
    case Qt::Key_Comma:
        vk = VK_DECIMAL;
        break; // 有些布局下小键盘的点是逗号
    case Qt::Key_Clear:
        vk = VK_CLEAR;
        break; // NumLock 关着时的小键盘 5
    default:
        return HotkeyRoute::QHotkeyAsIs; // 其他带 Num 的键（比如 NumLock 本身）原样交给 QHotkey
    }
    return HotkeyRoute::QHotkeyKeypadVk;
}

int HotkeyStroke::tapModifier() const {
    for (int m = 0; m < ModifierCount; ++m) {
        if (modifiers[m] != ModifierSide::None) return m;
    }
    return Ctrl;
}

bool HotkeyStroke::sided() const {
    for (ModifierSide side : modifiers) {
        if (side == ModifierSide::Left || side == ModifierSide::Right) return true;
    }
    return false;
}

bool HotkeyStroke::matchesKey(quint32 key, bool isExtended, quint8 modifierState) const {
    if (tap || vk == 0 || key != vk) return false;
    if (route == HotkeyRoute::Hook && isExtended != extended) return false;
    for (int m = 0; m < ModifierCount; ++m) {
        if (!modifierSatisfied(modifiers[m], modifierState & leftBit(m), modifierState & rightBit(m))) return false;
    }
    return true;
}

bool HotkeyStroke::matchesTap(int modifier, ModifierSide side) const {
    if (!tap || tapModifier() != modifier) return false;
    return modifiers[modifier] == ModifierSide::Either || modifiers[modifier] == side;
}

bool HotkeyStroke::overlaps(const HotkeyStroke &other) const {
    if (tap != other.tap) return false;
    if (tap) return tapModifier() == other.tapModifier() && sidesCompatible(modifiers[tapModifier()], other.modifiers[tapModifier()]);
    if (vk != 0 && other.vk != 0) {
        const bool hook = route == HotkeyRoute::Hook;
        if (vk != other.vk || hook != (other.route == HotkeyRoute::Hook) || (hook && extended != other.extended)) return false;
    } else if (combination.key() != other.combination.key() || (combination.keyboardModifiers() & Qt::KeypadModifier) != (other.combination.keyboardModifiers() & Qt::KeypadModifier)) {
        return false;
    }
    for (int m = 0; m < ModifierCount; ++m) {
        if (!sidesCompatible(modifiers[m], other.modifiers[m])) return false;
    }
    return true;
}

HotkeySpec HotkeySpec::parse(const QString &text) {
    HotkeySpec spec;
    if (text.isEmpty()) return spec;
    const QStringList parts = text.split(QLatin1String(", ")); // "Ctrl+,, Ctrl+D" 也切得对：第一段的逗号后面不跟空格
    if (parts.size() > 2) return spec;
    for (const QString &part : parts) {
        HotkeyStroke stroke;
        if (!parseStroke(part, stroke)) {
            spec.strokes_.clear();
            return spec;
        }
        spec.strokes_.append(stroke);
    }
    spec.valid_ = true;
    return spec;
}

bool HotkeySpec::isEmpty() const {
    return strokes_.isEmpty();
}

bool HotkeySpec::isValid() const {
    return valid_;
}

QString HotkeySpec::toString() const {
    QStringList texts;
    for (const HotkeyStroke &stroke : strokes_)
        texts.append(stroke.text);
    return texts.join(QLatin1String(", "));
}

const QVector<HotkeyStroke> &HotkeySpec::strokes() const {
    return strokes_;
}

bool HotkeySpec::requiresEnhancedMode() const {
    if (strokes_.size() > 1) return true;
    for (const HotkeyStroke &stroke : strokes_) {
        if (stroke.tap || stroke.sided()) return true;
    }
    return false;
}

bool HotkeySpec::isPrefixOf(const HotkeySpec &other) const {
    return strokes_.size() == 1 && other.strokes_.size() == 2 && strokes_[0].overlaps(other.strokes_[0]);
}

bool HotkeySpec::prefixConflict(const HotkeySpec &a, const HotkeySpec &b) {
    return a.isPrefixOf(b) || b.isPrefixOf(a);
}

HotkeySpec HotkeySpec::toEnhancedForm() const {
    HotkeySpec spec = *this;
    spec.strokes_ = convertStrokes(strokes_, ModifierSide::Left);
    return spec;
}

HotkeySpec HotkeySpec::toNormalForm() const {
    // 含右侧修饰键的整个不转换：普通模式分不出左右，硬转会让“只认右 Ctrl”变成两边都认，留着显示为已失效
    for (const HotkeyStroke &stroke : strokes_) {
        for (ModifierSide side : stroke.modifiers) {
            if (side == ModifierSide::Right) return *this;
        }
    }
    HotkeySpec spec = *this;
    spec.strokes_ = convertStrokes(strokes_, ModifierSide::Either);
    return spec;
}

QString hotkeyForMode(const QString &hotkey, bool enhanced) {
    const HotkeySpec spec = HotkeySpec::parse(hotkey);
    if (!spec.isValid()) return hotkey; // 空的、认不出来的原样留着
    const QString converted = (enhanced ? spec.toEnhancedForm() : spec.toNormalForm()).toString();
    return converted == spec.toString() ? hotkey : converted; // 不用改的连大小写都不动
}

QStringList convertHotkeysForMode(const QStringList &hotkeys, bool enhanced) {
    QStringList result = hotkeys;
    if (enhanced) {
        for (QString &hotkey : result)
            hotkey = hotkeyForMode(hotkey, true);
        return result;
    }
    auto canonical = [](const QString &hotkey) {
        const HotkeySpec spec = HotkeySpec::parse(hotkey);
        return spec.isValid() ? spec.toString() : hotkey;
    };
    QStringList converted;
    for (const QString &hotkey : hotkeys)
        converted.append(hotkeyForMode(hotkey, false));
    for (int i = 0; i < hotkeys.size(); ++i) {
        if (converted[i] == hotkeys[i]) continue;
        // 换完和已有的同名快捷键撞上（LCtrl+V 和手改出来的 Ctrl+V 并存）就不转换，留着左侧写法在普通模式下休眠。
        // 已有的：排在前面的（已处理完）和后面那些本来就不用转换的；后面要转换的轮到它们时再让着前面。
        // 只比同名：RCtrl+V 这种不转换的在普通模式下本来就休眠，不算撞
        const QString wanted = canonical(converted[i]);
        bool clash = false;
        for (int j = 0; j < hotkeys.size() && !clash; ++j) {
            if (j == i || (j > i && converted[j] != hotkeys[j])) continue;
            clash = !result[j].isEmpty() && canonical(result[j]) == wanted;
        }
        if (!clash) result[i] = converted[i];
    }
    return result;
}

int countSleepingHotkeys(const QStringList &hotkeys, bool enhanced) {
    if (enhanced) return 0;
    int count = 0;
    for (const QString &hotkey : convertHotkeysForMode(hotkeys, false)) {
        if (!hotkey.isEmpty() && HotkeySpec::parse(hotkey).requiresEnhancedMode()) ++count;
    }
    return count;
}

bool HotkeySpec::sameTrigger(const HotkeySpec &a, const HotkeySpec &b) {
    if (a.strokes_.isEmpty() || a.strokes_.size() != b.strokes_.size()) return false;
    for (int i = 0; i < a.strokes_.size(); ++i) {
        if (!a.strokes_[i].overlaps(b.strokes_[i])) return false;
    }
    return true;
}

namespace {

// 普通的一段：至少一个修饰键加一个主键，或者单独的 F1~F11、Insert
bool isAcceptedNormalStroke(const HotkeyStroke &stroke) {
    for (ModifierSide side : stroke.modifiers) {
        if (side != ModifierSide::None) return true;
    }
    // "Num+Ins" 是 NumLock 关着时小键盘 0 录出来的 Insert，和主键盘 Insert 同等对待
    static const QStringList standaloneKeys = {"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "Ins", "Num+Ins"};
    return standaloneKeys.contains(stroke.text);
}

} // namespace

QString hotkeyRuleError(const QString &hotkey, bool enhanced, bool mustWorkNow) {
    if (hotkey.isEmpty()) return QStringLiteral("快捷键不能为空  ");
    const HotkeySpec spec = HotkeySpec::parse(hotkey);
    const QString shown = hotkeyDisplayText(hotkey);
    if (!spec.isValid()) return QString("无法识别快捷键“%1”  ").arg(shown);
    if (!enhanced && mustWorkNow) {
        if (spec.strokes().size() != 1) return QString("“%1”是两段组合，需要开启增强快捷键才能使用；  \n这个快捷键必须在关闭增强快捷键时也能用，请换一个普通的组合键。  ").arg(shown);
        if (spec.requiresEnhancedMode()) return QString("“%1”需要开启增强快捷键才能使用；  \n这个快捷键必须在关闭增强快捷键时也能用，请换一个普通的组合键。  ").arg(shown);
    }
    for (const HotkeyStroke &stroke : spec.strokes()) {
        if (stroke.tap || isAcceptedNormalStroke(stroke)) continue;
        QString message = "快捷键必须包含至少一个修饰键（Ctrl/Alt/Shift/Meta）和一个主键；  \n或者是一个单独的F1~F11、Insert。  ";
        if (enhanced) message += "\n也可以单击一个修饰键。  ";
        return message;
    }
    return QString();
}

QString hotkeyConflictMessage(const QString &hotkey, const HotkeyUse &other) {
    const HotkeySpec spec = HotkeySpec::parse(hotkey);
    const HotkeySpec otherSpec = HotkeySpec::parse(other.hotkey);
    if (!spec.isValid() || !otherSpec.isValid()) return QString();
    const QString shown = hotkeyDisplayText(hotkey);
    const QString otherShown = hotkeyDisplayText(other.hotkey);
    // 单段的松开就触发，两段的第一段松开后要等第二段，两者撞上就没法决定
    if (spec.isPrefixOf(otherSpec))
        return QString("“%1”是%2的快捷键“%3”的第一段，  \n按下它时无法判断是立即触发还是等待第二段，两者不能同时使用。  ").arg(shown, other.owner, otherShown);
    if (otherSpec.isPrefixOf(spec))
        return QString("“%1”的第一段就是%2的快捷键“%3”，  \n按下它时无法判断是立即触发还是等待第二段，两者不能同时使用。  ").arg(shown, other.owner, otherShown);
    if (HotkeySpec::sameTrigger(spec, otherSpec)) return QString("“%1”和%2的快捷键“%3”会被同一次按键同时触发，两者不能同时使用。  ").arg(shown, other.owner, otherShown);
    return QString();
}

QStringList hotkeyConflicts(const QVector<HotkeyUse> &uses) {
    QStringList lines;
    for (int i = 0; i < uses.size(); ++i) {
        for (int j = i + 1; j < uses.size(); ++j) {
            if (hotkeyConflictMessage(uses[i].hotkey, uses[j]).isEmpty()) continue;
            lines.append(QString("%1的“%2”和%3的“%4”").arg(uses[i].owner, hotkeyDisplayText(uses[i].hotkey), uses[j].owner, hotkeyDisplayText(uses[j].hotkey)));
        }
    }
    return lines;
}

QString hotkeyDisplayText(const QString &stored) {
    QString text = stored;
    for (int at = text.indexOf(QLatin1String("Num+")); at >= 0; at = text.indexOf(QLatin1String("Num+"), at + 4)) {
        if (at == 0 || text[at - 1] == '+' || text[at - 1] == ' ') text[at + 3] = ' ';
    }
    return text;
}

QString hotkeyStatusText(const QString &stored, bool enhanced) {
    QString text = hotkeyDisplayText(stored);
    if (!enhanced && HotkeySpec::parse(stored).requiresEnhancedMode()) text += QStringLiteral(" 已失效");
    return text;
}

// ---------------- EnhancedHotkeyMatcher ----------------

namespace {

quint32 keyIdOf(quint32 vk, bool extended) {
    return vk | (extended ? 0x10000u : 0u); // 主键盘回车和小键盘回车分开记
}

const quint8 kAltOrMeta = ModifierBits::LAlt | ModifierBits::RAlt | ModifierBits::LMeta | ModifierBits::RMeta;

void appendUnique(QVector<EnhancedHotkeyMatcher::Token> &tokens, EnhancedHotkeyMatcher::Token token) {
    if (!tokens.contains(token)) tokens.append(token);
}

} // namespace

void EnhancedHotkeyMatcher::add(Token token, const HotkeySpec &spec) {
    remove(token);
    if (!spec.isValid() || spec.isEmpty()) return;
    entries_.append({token, spec});
}

void EnhancedHotkeyMatcher::remove(Token token) {
    for (int i = entries_.size() - 1; i >= 0; --i) {
        if (entries_[i].token == token) entries_.remove(i);
    }
    pending_.removeAll(token);
    // 吞着的键留着，只是不再触发它：松开消息照样要吞，否则前台程序会收到一个没有按下的松开
    for (Armed &armed : armed_) {
        for (int i = armed.matches.size() - 1; i >= 0; --i) {
            if (armed.matches[i].token == token) armed.matches.remove(i);
        }
    }
}

void EnhancedHotkeyMatcher::resetState() {
    armed_.clear();
    pressed_.clear();
    pending_.clear();
    tap_ = Tap();
}

bool EnhancedHotkeyMatcher::isEmpty() const {
    return entries_.isEmpty();
}

bool EnhancedHotkeyMatcher::hasTapHotkeys() const {
    for (const Entry &entry : entries_) {
        for (const HotkeyStroke &stroke : entry.spec.strokes()) {
            if (stroke.tap) return true;
        }
    }
    return false;
}

bool EnhancedHotkeyMatcher::modifierKey(quint32 vk, bool extended, int &modifier, ModifierSide &side) {
    switch (vk) {
    case VK_LCONTROL:
    case VK_RCONTROL:
    case VK_CONTROL:
        modifier = HotkeyStroke::Ctrl;
        side = vk == VK_RCONTROL || (vk == VK_CONTROL && extended) ? ModifierSide::Right : ModifierSide::Left;
        return true;
    case VK_LSHIFT:
    case VK_RSHIFT:
    case VK_SHIFT:
        modifier = HotkeyStroke::Shift;
        side = vk == VK_RSHIFT ? ModifierSide::Right : ModifierSide::Left;
        return true;
    case VK_LMENU:
    case VK_RMENU:
    case VK_MENU:
        modifier = HotkeyStroke::Alt;
        side = vk == VK_RMENU || (vk == VK_MENU && extended) ? ModifierSide::Right : ModifierSide::Left;
        return true;
    case VK_LWIN:
    case VK_RWIN:
        modifier = HotkeyStroke::Meta;
        side = vk == VK_RWIN ? ModifierSide::Right : ModifierSide::Left;
        return true;
    default:
        return false;
    }
}

const EnhancedHotkeyMatcher::Entry *EnhancedHotkeyMatcher::find(Token token) const {
    for (const Entry &entry : entries_) {
        if (entry.token == token) return &entry;
    }
    return nullptr;
}

bool EnhancedHotkeyMatcher::pendingValid(quint32 time) const {
    return !pending_.isEmpty() && time - pendingTime_ <= kChordTimeoutMs; // 无符号相减，计数器绕回 0 也算得对
}

bool EnhancedHotkeyMatcher::otherKeyHeld(quint32 time) const {
    for (auto it = pressed_.constBegin(); it != pressed_.constEnd(); ++it) {
        if (time - it.value() <= kStaleKeyMs) return true;
    }
    return false;
}

QVector<EnhancedHotkeyMatcher::Match> EnhancedHotkeyMatcher::keyMatches(quint32 vk, bool extended, quint32 time, quint8 modifiers, bool skipNavigationFirstStroke, bool &second) const {
    QVector<Match> matches;
    second = false;
    if (pendingValid(time)) {
        for (Token token : pending_) {
            const Entry *entry = find(token);
            if (entry && entry->spec.strokes().size() > 1 && entry->spec.strokes()[1].matchesKey(vk, extended, modifiers)) matches.append({token, 1});
        }
        if (!matches.isEmpty()) {
            second = true; // 正在等的第二段优先，不再当第一段去匹配别的快捷键
            return matches;
        }
    }
    for (const Entry &entry : entries_) {
        const HotkeyStroke &first = entry.spec.strokes().first();
        if (skipNavigationFirstStroke && first.route == HotkeyRoute::Hook) continue;
        if (first.matchesKey(vk, extended, modifiers)) matches.append({entry.token, 0});
    }
    return matches;
}

EnhancedHotkeyMatcher::Result EnhancedHotkeyMatcher::keyEvent(quint32 vk, bool extended, bool down, quint32 time, quint8 modifiers) {
    Result result;
    int modifier = 0;
    ModifierSide side = ModifierSide::Either;
    if (modifierKey(vk, extended, modifier, side)) {
        const quint8 ownBit = side == ModifierSide::Right ? rightBit(modifier) : leftBit(modifier);
        if (down) modifierDown(sidedVk(modifier, side), modifier, side, time, ownBit, modifiers);
        else modifierUp(sidedVk(modifier, side), time, result);
        return result;
    }
    if (down) keyDown(vk, extended, time, modifiers, result);
    else keyUp(vk, extended, time, result);
    return result;
}

void EnhancedHotkeyMatcher::mouseEvent() {
    tap_.clean = false;
}

void EnhancedHotkeyMatcher::noteForeignKeyDown(quint32 vk, bool extended, quint32 time) {
    int modifier = 0;
    ModifierSide side = ModifierSide::Either;
    if (modifierKey(vk, extended, modifier, side)) return; // 浏览钩子不吞修饰键
    pressed_.insert(keyIdOf(vk, extended), time); // 它的松开照常经过快捷键钩子，到时候从这里删掉
    tap_.clean = false;
}

bool EnhancedHotkeyMatcher::claimsKeyDown(quint32 vk, bool extended, quint32 time, quint8 modifiers, bool skipNavigationFirstStroke) const {
    int modifier = 0;
    ModifierSide side = ModifierSide::Either;
    if (modifierKey(vk, extended, modifier, side)) return false;
    const auto armed = armed_.constFind(keyIdOf(vk, extended));
    if (armed != armed_.constEnd() && time - armed->lastDown <= kStaleKeyMs) return true; // 按住不放的自动重复
    bool second = false;
    return !keyMatches(vk, extended, time, modifiers, skipNavigationFirstStroke, second).isEmpty();
}

void EnhancedHotkeyMatcher::keyDown(quint32 vk, bool extended, quint32 time, quint8 modifiers, Result &result) {
    const quint32 keyId = keyIdOf(vk, extended);
    pressed_.insert(keyId, time);
    tap_.clean = false; // Ctrl+C 里的 Ctrl 不是点按

    // 被吞掉的按下不会写进系统键状态表，没法问“是不是还按着”。所以看时间：自动重复每隔几十毫秒来一次，
    // 隔很久才又来的按下只能是松开消息丢了之后的新按下
    const auto armed = armed_.find(keyId);
    if (armed != armed_.end()) {
        if (time - armed->lastDown <= kStaleKeyMs) {
            armed->lastDown = time;
            result.swallow = true;
            return;
        }
        armed_.erase(armed);
    }

    bool second = false;
    const QVector<Match> matches = keyMatches(vk, extended, time, modifiers, false, second);
    pending_.clear(); // 按了别的键就不再等第二段；命中了第二段也到此为止
    if (!second) {
        // 第一段按下时就开始等第二段，不等它松开：手快的人第一段主键还没松就会按第二段（按着 Ctrl 打 K、K 没松就按 D）。
        // 前缀冲突校验时已经拦掉了，能命中两段的第一段就不会还有单段的要在这次松开时触发
        for (const Match &match : matches) {
            const Entry *entry = find(match.token);
            if (entry && entry->spec.strokes().size() > 1) {
                appendUnique(pending_, match.token);
                pendingTime_ = time;
            }
        }
    }
    if (matches.isEmpty()) return;
    Armed entry;
    entry.matches = matches;
    entry.lastDown = time;
    armed_.insert(keyId, entry);
    result.swallow = true;
    // 主键吞掉以后前台程序只看到 Alt/Win 按下又松开，会激活菜单栏、弹开始菜单
    result.sendMenuMask = modifiers & kAltOrMeta;
}

void EnhancedHotkeyMatcher::keyUp(quint32 vk, bool extended, quint32 time, Result &result) {
    const quint32 keyId = keyIdOf(vk, extended);
    pressed_.remove(keyId);
    // 松开也算碰了别的键：键盘浏览钩子吞掉的按下这里收不到，只收得到松开
    tap_.clean = false;

    const auto armed = armed_.find(keyId);
    if (armed == armed_.end()) return;
    const QVector<Match> matches = armed->matches;
    armed_.erase(armed);
    result.swallow = true;
    for (const Match &match : matches) {
        const Entry *entry = find(match.token);
        if (!entry) continue;
        if (match.stroke == entry->spec.strokes().size() - 1) {
            appendUnique(result.fired, match.token);
        } else if (pending_.contains(match.token)) {
            // 第一段松开时还在等第二段的话，从松开起重新计时。已经被第二段（或别的键）用掉的不能再加回来，
            // 否则 K 没松就按完 Ctrl+D 之后，K 一松又进入等第二段，紧接着再按 Ctrl+D 会莫名触发
            pendingTime_ = time;
        }
    }
}

void EnhancedHotkeyMatcher::modifierDown(quint32 vk, int modifier, ModifierSide side, quint32 time, quint8 ownBit, quint8 modifiers) {
    if (tap_.active && tap_.vk == vk) {
        // 按住不放的自动重复，别重新计时。隔很久才又来的按下是松开丢了（Win+L 锁屏、Ctrl+Alt+Del、UAC 安全桌面），按新按下处理
        if (time - tap_.lastDown <= kStaleKeyMs) {
            tap_.lastDown = time;
            return;
        }
        tap_ = Tap();
    }
    // 正在跟踪的修饰键还没超时就又按了一个：两者都不算点按。超时的那个反正已经不可能是点按了
    if (tap_.active && time - tap_.downTime <= kTapMaxMs) {
        tap_.clean = false;
        return;
    }
    tap_ = Tap();
    // 按下时手上还按着别的键。它自己那一位不算：只可能是松开丢了以后键状态表里的残留
    if ((modifiers & ~ownBit) != 0 || otherKeyHeld(time)) return;
    tap_.active = true;
    tap_.vk = vk;
    tap_.modifier = modifier;
    tap_.side = side;
    tap_.downTime = time;
    tap_.lastDown = time;
    tap_.clean = true;
}

void EnhancedHotkeyMatcher::modifierUp(quint32 vk, quint32 time, Result &result) {
    if (!tap_.active || tap_.vk != vk) return;
    const bool isTap = tap_.clean && time - tap_.downTime < kTapMaxMs;
    const int modifier = tap_.modifier;
    const ModifierSide side = tap_.side;
    tap_ = Tap();
    if (!isTap) return;

    bool hit = false;
    if (pendingValid(time)) {
        for (Token token : pending_) {
            const Entry *entry = find(token);
            if (entry && entry->spec.strokes().size() > 1 && entry->spec.strokes()[1].matchesTap(modifier, side)) {
                appendUnique(result.fired, token);
                hit = true;
            }
        }
    }
    if (hit) {
        pending_.clear();
    } else {
        // 没命中第二段的点按不打断“等第二段”，除非它自己触发了什么或者开始了新的两段
        QVector<Token> started;
        for (const Entry &entry : entries_) {
            if (!entry.spec.strokes().first().matchesTap(modifier, side)) continue;
            if (entry.spec.strokes().size() == 1) appendUnique(result.fired, entry.token);
            else appendUnique(started, entry.token);
        }
        hit = !result.fired.isEmpty() || !started.isEmpty();
        if (hit) {
            pending_ = started;
            pendingTime_ = time;
        }
    }
    // 松开放行之前补掩码键，前台程序看到的是 Alt 按下、掩码键、Alt 松开，就不会激活菜单栏
    if (hit && (modifier == HotkeyStroke::Alt || modifier == HotkeyStroke::Meta)) result.sendMenuMask = true;
}
