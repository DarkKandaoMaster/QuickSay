#pragma once

#include <QHash>
#include <QKeyCombination>
#include <QString>
#include <QVector>
#include <QtGlobal>

// 快捷键字符串的解析和增强模式的匹配，全是纯逻辑，不碰钩子、不碰 Qt 对象，tests 直接拿来测。
//
// 磁盘格式（settings.json 的 summon_hotkey/capture_hotkey、phrases.json 的 hotkey）：
//   - 普通组合键就是 QKeySequence 的 PortableText，原样不动：Ctrl+Shift+A、Ctrl+Num+4、Num+Ins、Enter
//   - 分左右的修饰键：LCtrl RCtrl LShift RShift LAlt RAlt LMeta RMeta，也能写进组合键（RCtrl+V）
//   - 单独一个修饰键就是“点按”：RCtrl、Ctrl（不分左右，哪边都算）
//   - 最多两段，用 ", " 隔开（和 QKeySequence 的分隔符一样）：Ctrl+K, Ctrl+D、RCtrl, RCtrl（双击）、RShift, Ctrl+K

// 组合键对某个修饰键的要求；点按时表示点的是哪一侧
enum class ModifierSide : quint8 {
    None,
    Either,
    Left,
    Right,
};

// 低级钩子里读到的修饰键快照，每个修饰键左右各一位
namespace ModifierBits {
enum : quint8 {
    LCtrl = 0x01,
    RCtrl = 0x02,
    LShift = 0x04,
    RShift = 0x08,
    LAlt = 0x10,
    RAlt = 0x20,
    LMeta = 0x40,
    RMeta = 0x80,
};
} // namespace ModifierBits

// 普通模式下按键位分的三条注册路，见 GlobalHotkey
enum class HotkeyRoute {
    QHotkeyAsIs,
    QHotkeyKeypadVk,
    Hook,
};

// 判断组合键该走哪条路；走钩子或小键盘 VK 时顺便算出 VK 码和钩子要核对的扩展位（QHotkeyAsIs 时 vk 为 0）
HotkeyRoute hotkeyRouteFor(QKeyCombination combination, quint32 &vk, bool &extended);

// 快捷键的一段
struct HotkeyStroke {
    enum Modifier {
        Ctrl,
        Shift,
        Alt,
        Meta,
        ModifierCount,
    };

    bool tap = false; // 点按：只有 modifiers 里的一项不是 None，没有主键
    ModifierSide modifiers[ModifierCount] = {ModifierSide::None, ModifierSide::None, ModifierSide::None, ModifierSide::None};
    QKeyCombination combination; // 组合键：不分左右、带 KeypadModifier 的 Qt 写法，普通模式拿它注册
    HotkeyRoute route = HotkeyRoute::QHotkeyAsIs;
    quint32 vk = 0; // 主键 VK，增强模式匹配用
    bool extended = false; // 只在 route == Hook 时核对
    QString text; // 规范化后的写法

    int tapModifier() const; // 点按的是哪个修饰键
    bool sided() const; // 含有分左右的修饰键
    bool matchesKey(quint32 key, bool isExtended, quint8 modifierState) const;
    bool matchesTap(int modifier, ModifierSide side) const;
    // 存在同一次按键能同时命中两者的情况（Ctrl 点按和 RCtrl 点按、Ctrl+A 和 LCtrl+A）
    bool overlaps(const HotkeyStroke &other) const;
};

class HotkeySpec {
  public:
    // 空串得到空的 HotkeySpec；认不出来或多于两段时 isValid() 为 false
    static HotkeySpec parse(const QString &text);

    bool isEmpty() const;
    bool isValid() const;
    QString toString() const; // 规范化写法，parse 的往返
    const QVector<HotkeyStroke> &strokes() const;

    // 点按、分左右、两段，任一项都只有增强模式才认
    bool requiresEnhancedMode() const;
    // 单段的 this 和两段的 other 的第一段撞上了：按下 this 时没法判断该立即触发还是等第二段
    bool isPrefixOf(const HotkeySpec &other) const;
    static bool prefixConflict(const HotkeySpec &a, const HotkeySpec &b);
    // 段数相同且每段都 overlaps：同一串按键会同时触发两者（Ctrl 点按和 RCtrl 点按、Ctrl+V 和 LCtrl+V、两个一样的）
    static bool sameTrigger(const HotkeySpec &a, const HotkeySpec &b);

    // 打开增强快捷键时的写法：不分左右的修饰键一律改成左侧（Ctrl+Shift+A → LCtrl+LShift+A，点按 Ctrl → LCtrl）
    HotkeySpec toEnhancedForm() const;
    // 关掉增强快捷键时的写法：左侧的改成不分左右（LCtrl+LShift+A → Ctrl+Shift+A，点按 LCtrl → Ctrl）；
    // 含任何右侧修饰键的（RCtrl+D、RCtrl+LShift+A）整个保持原样。点按、两段照旧需要增强模式
    HotkeySpec toNormalForm() const;

  private:
    QVector<HotkeyStroke> strokes_;
    bool valid_ = false;
};

// 一段的规范写法：主键和小键盘标志看 combination，修饰键按 QKeySequence 的顺序排，modifiers 里分左右的换成 LCtrl/RCtrl 之类
QString hotkeyStrokeText(QKeyCombination combination, const ModifierSide modifiers[HotkeyStroke::ModifierCount]);

// 单个快捷键换成另一种模式的写法；空的、认不出来的、不用改的原样返回
QString hotkeyForMode(const QString &hotkey, bool enhanced);
// 切换模式时把全部快捷键一起换（顺序：呼出、存短语、各条短语）。关掉增强快捷键时，换完会和别的快捷键撞上的
// （只可能来自手改数据，比如 LCtrl+V 和 Ctrl+V 并存）排在后面的那个保持原样，在普通模式下显示为已失效。打开时全部换成左侧，冲突由调用方再查
QStringList convertHotkeysForMode(const QStringList &hotkeys, bool enhanced);
// 换成 enhanced 模式的写法之后有几条只有增强模式才认（增强模式下恒为 0）。设置窗口的灰字和关掉开关时的提示用
int countSleepingHotkeys(const QStringList &hotkeys, bool enhanced);

// 显示给用户看的写法：小键盘的 "Num+" 写成 "Num "（Ctrl+Num+4 → Ctrl+Num 4），其余原样。存盘和查重仍用原字符串
QString hotkeyDisplayText(const QString &stored);
// 在 hotkeyDisplayText 基础上，普通模式下只有增强模式才认的快捷键后面加“ 已失效”。输入框、批量编辑这些展示快捷键状态的地方用
QString hotkeyStatusText(const QString &stored, bool enhanced);

// 快捷键写法本身合不合规，不合规返回给用户看的原因，合规返回空串（查重、冲突另外查）：
//   - 不能为空、要认得出来，最多两段
//   - 每段要么是至少一个修饰键加一个主键（或者单独的 F1~F11、Insert），要么是点按
//   - mustWorkNow 且普通模式（!enhanced）时不收只有增强模式才认的写法（点按、分左右、两段）：用户录的呼出快捷键必须现在就能用。
//     别的快捷键（以及切模式换出来的呼出快捷键）在普通模式下照收，存下来不注册、显示为已失效
QString hotkeyRuleError(const QString &hotkey, bool enhanced, bool mustWorkNow);

// 校验时拿来查冲突的“别的快捷键”：快捷键原文 + 给用户看的归属（“呼出主窗口”、短语“你好”）
struct HotkeyUse {
    QString hotkey;
    QString owner;
};

// hotkey 和 other 能不能并存：构成前缀，或者会被同一串按键同时触发，就返回给用户看的原因；能并存（或任一方无效、为空）返回空串。
// 不分普通/增强模式都要查：普通模式下休眠的增强快捷键，一开增强模式就会和它一起触发
QString hotkeyConflictMessage(const QString &hotkey, const HotkeyUse &other);
// 两两查一遍，每对冲突一行（“短语“a”的“Ctrl+K”和呼出主窗口的“Ctrl+K, Ctrl+D””）。打开增强快捷键之前用
QStringList hotkeyConflicts(const QVector<HotkeyUse> &uses);

// 增强模式的状态机。低级钩子只做薄封装：把每个按键事件（含修饰键快照）和鼠标事件喂进来，照结果吞键、补菜单掩码键、触发快捷键。
//   - 快捷键一律松开时触发；命中的主键按下和松开都吞掉，自动重复的按下也吞掉、不连发
//   - 两段快捷键第一段松开后等第二段，过期按时间戳判断，不用定时器
//   - 修饰键单独按下又松开、期间没碰别的键和鼠标、按住不超过 kTapMaxMs 算点按。修饰键的按下松开一律放行
class EnhancedHotkeyMatcher {
  public:
    using Token = quintptr; // 调用方给每个快捷键的标识（钩子里就是 GlobalHotkey 指针）

    static constexpr quint32 kTapMaxMs = 400;
    static constexpr quint32 kChordTimeoutMs = 1000; // 第一段松开后等第二段的时间
    // 距离上次按下超过这么久还没收到松开，就当成残留（比如按着快捷键时锁屏，松开消息丢了），按新按下处理。
    // 必须比系统“重复延迟”最长的 1000ms 还长，否则按住不放会被误判成新按下
    static constexpr quint32 kStaleKeyMs = 1500;

    struct Result {
        bool swallow = false;
        bool sendMenuMask = false; // 放行这次按键之前先补一次菜单掩码键（Alt/Win 不激活菜单栏、开始菜单）
        QVector<Token> fired;
    };

    void add(Token token, const HotkeySpec &spec); // 无效的忽略
    void remove(Token token);
    void resetState(); // 丢掉进行中的点按、等第二段、吞着的键
    bool isEmpty() const;
    bool hasTapHotkeys() const;

    // time 是 KBDLLHOOKSTRUCT::time；modifiers 是这次按键之前的修饰键快照（ModifierBits）
    Result keyEvent(quint32 vk, bool extended, bool down, quint32 time, quint8 modifiers);
    // 鼠标按键按下、滚轮：正在跟踪的点按作废（Ctrl+滚轮缩放不能算 Ctrl 点按）
    void mouseEvent();
    // 键盘浏览钩子先执行，它吞掉的按下这里收不到：由它转告，当成按着一个别的键（点按作废、也不算“没按着别的键”）
    void noteForeignKeyDown(quint32 vk, bool extended, quint32 time);
    // 键盘浏览钩子用：这次非修饰键按下会不会被吞（不改状态）。skipNavigationFirstStroke 时第一段落在
    // 方向键、Home/End、回车这一族（普通模式下走钩子的那些）上的不算，它们照旧让给键盘浏览
    bool claimsKeyDown(quint32 vk, bool extended, quint32 time, quint8 modifiers, bool skipNavigationFirstStroke) const;

    // vk 是不是修饰键；是的话给出哪个修饰键、哪一侧（VK_CONTROL 之类不分左右的按扩展位判断）
    static bool modifierKey(quint32 vk, bool extended, int &modifier, ModifierSide &side);

  private:
    struct Entry {
        Token token;
        HotkeySpec spec;
    };
    struct Match {
        Token token;
        int stroke;
    };
    struct Armed {
        QVector<Match> matches;
        quint32 lastDown = 0;
    };
    struct Tap {
        bool active = false;
        quint32 vk = 0; // 分左右的 VK
        int modifier = 0;
        ModifierSide side = ModifierSide::Either;
        quint32 downTime = 0;
        quint32 lastDown = 0; // 最近一次按下（含自动重复），认松开丢失用
        bool clean = false;
    };

    const Entry *find(Token token) const;
    bool pendingValid(quint32 time) const;
    bool otherKeyHeld(quint32 time) const;
    QVector<Match> keyMatches(quint32 vk, bool extended, quint32 time, quint8 modifiers, bool skipNavigationFirstStroke, bool &second) const;
    void keyDown(quint32 vk, bool extended, quint32 time, quint8 modifiers, Result &result);
    void keyUp(quint32 vk, bool extended, quint32 time, Result &result);
    void modifierDown(quint32 vk, int modifier, ModifierSide side, quint32 time, quint8 ownBit, quint8 modifiers);
    void modifierUp(quint32 vk, quint32 time, Result &result);

    QVector<Entry> entries_;
    QHash<quint32, Armed> armed_; // 键是 VK | (扩展位 << 16)
    QHash<quint32, quint32> pressed_; // 按着的非修饰键 → 最后一次按下的时间
    QVector<Token> pending_; // 第一段已经松开、在等第二段的快捷键
    quint32 pendingTime_ = 0;
    Tap tap_;
};
