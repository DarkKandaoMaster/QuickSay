#include "hotkey/hotkeyspec.h"

#include <QKeySequence>
#include <QTest>

#include <windows.h>

namespace {

using Token = EnhancedHotkeyMatcher::Token;
using Result = EnhancedHotkeyMatcher::Result;

// 模拟一块键盘：自己记着按住的修饰键，按键时把“这次按键之前”的修饰键快照交给状态机，和钩子里 GetAsyncKeyState 读到的一样
class Keyboard {
  public:
    EnhancedHotkeyMatcher matcher;
    quint32 time = 100000;
    quint8 modifiers = 0;

    void add(Token token, const QString &hotkey) {
        const HotkeySpec spec = HotkeySpec::parse(hotkey);
        QVERIFY2(spec.isValid(), qPrintable(hotkey));
        matcher.add(token, spec);
    }

    Result press(quint32 vk, quint32 afterMs = 10, bool extended = false) {
        time += afterMs;
        const Result result = matcher.keyEvent(vk, extended, true, time, modifiers);
        modifiers |= bitOf(vk);
        return result;
    }

    Result release(quint32 vk, quint32 afterMs = 10, bool extended = false) {
        time += afterMs;
        modifiers &= ~bitOf(vk);
        return matcher.keyEvent(vk, extended, false, time, modifiers);
    }

    // 按下又松开，返回松开那次的结果
    Result tap(quint32 vk, quint32 holdMs = 50, quint32 afterMs = 10) {
        press(vk, afterMs);
        return release(vk, holdMs);
    }

    bool claims(quint32 vk, bool skipNavigation, bool extended = false) const {
        return matcher.claimsKeyDown(vk, extended, time + 10, modifiers, skipNavigation);
    }

  private:
    static quint8 bitOf(quint32 vk) {
        switch (vk) {
        case VK_LCONTROL:
            return ModifierBits::LCtrl;
        case VK_RCONTROL:
            return ModifierBits::RCtrl;
        case VK_LSHIFT:
            return ModifierBits::LShift;
        case VK_RSHIFT:
            return ModifierBits::RShift;
        case VK_LMENU:
            return ModifierBits::LAlt;
        case VK_RMENU:
            return ModifierBits::RAlt;
        case VK_LWIN:
            return ModifierBits::LMeta;
        case VK_RWIN:
            return ModifierBits::RMeta;
        default:
            return 0;
        }
    }
};

QVector<Token> fired(std::initializer_list<Token> tokens) {
    return QVector<Token>(tokens);
}

} // namespace

class HotkeyTest : public QObject {
    Q_OBJECT

  private slots:
    // ---------------- HotkeySpec ----------------

    void roundTrip_data() {
        QTest::addColumn<QString>("text");
        for (const char *text : {"Ctrl+Shift+A", "Ctrl+Num+4", "Num+Ins", "Enter", "Ctrl+Enter", "Ctrl+Return", "F5", "Ins", "Ctrl+Num++", "Ctrl++", "Ctrl+,", "Alt+Left", "Num+Left", "Alt+F4",
                 "RCtrl", "Ctrl", "LShift", "RMeta", "RCtrl, RCtrl", "LCtrl, RCtrl", "Ctrl+K, Ctrl+D", "RShift, Ctrl+K", "Ctrl+K, LAlt", "RCtrl+V", "Ctrl+,, Ctrl+D"})
            QTest::newRow(text) << QString(text);
    }
    void roundTrip() {
        QFETCH(QString, text);
        const HotkeySpec spec = HotkeySpec::parse(text);
        QVERIFY(spec.isValid());
        QCOMPARE(spec.toString(), text);
    }

    // 普通组合键的规范写法必须和 QKeySequence 的一模一样，老数据才能零迁移
    void canonicalMatchesQKeySequence() {
        const Qt::KeyboardModifier all[] = {Qt::ControlModifier, Qt::AltModifier, Qt::ShiftModifier, Qt::MetaModifier};
        for (int mask = 0; mask < 16; ++mask) {
            Qt::KeyboardModifiers modifiers;
            for (int i = 0; i < 4; ++i) {
                if (mask & (1 << i)) modifiers |= all[i];
            }
            for (Qt::Key key : {Qt::Key_A, Qt::Key_4, Qt::Key_F3, Qt::Key_Plus}) {
                const QString text = QKeySequence(QKeyCombination(modifiers, key)).toString(QKeySequence::PortableText);
                QCOMPARE(HotkeySpec::parse(text).toString(), text);
                const QString keypad = QKeySequence(QKeyCombination(modifiers | Qt::KeypadModifier, key)).toString(QKeySequence::PortableText);
                if (key != Qt::Key_F3) QCOMPARE(HotkeySpec::parse(keypad).toString(), keypad);
            }
        }
    }

    void sidedTokensFollowQtModifierOrder() {
        const QString expected = QKeySequence::fromString("Ctrl+Shift+A").toString().replace("Ctrl", "RCtrl").replace("Shift", "LShift");
        QCOMPARE(HotkeySpec::parse("LShift+RCtrl+A").toString(), expected);
        const HotkeySpec spec = HotkeySpec::parse("RCtrl+V");
        QCOMPARE(spec.strokes().first().modifiers[HotkeyStroke::Ctrl], ModifierSide::Right);
        QCOMPARE(spec.strokes().first().combination, QKeyCombination(Qt::ControlModifier, Qt::Key_V));
    }

    void invalidStrings_data() {
        QTest::addColumn<QString>("text");
        for (const char *text : {"Ctrl+", "Ctrl+Shift", "Foo+A", "Ctrl+Foo", "Ctrl+K, Ctrl+D, Ctrl+E", ", Ctrl+A", "Ctrl+A, ", "RCtrl+RCtrl", "Ctrl+LCtrl+A", "Num", "Ctrl+Num", "Num+Num+4", "ctrl+num"})
            QTest::newRow(text) << QString(text);
    }
    void invalidStrings() {
        QFETCH(QString, text);
        QVERIFY(!HotkeySpec::parse(text).isValid());
    }

    // 手改过 json 的老数据：QKeySequence 不分大小写，换了解析器也得认，并且写回规范写法
    void caseInsensitive_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("canonical");
        QTest::newRow("lower") << "ctrl+a" << "Ctrl+A";
        QTest::newRow("upper") << "CTRL+SHIFT+A" << "Ctrl+Shift+A";
        QTest::newRow("keypad") << "Ctrl+num+4" << "Ctrl+Num+4";
        QTest::newRow("tap") << "rctrl" << "RCtrl";
        QTest::newRow("double tap") << "rctrl, RCTRL" << "RCtrl, RCtrl";
        QTest::newRow("sided combo") << "lctrl+v" << "LCtrl+V";
    }
    void caseInsensitive() {
        QFETCH(QString, text);
        QFETCH(QString, canonical);
        const HotkeySpec spec = HotkeySpec::parse(text);
        QVERIFY(spec.isValid());
        QCOMPARE(spec.toString(), canonical);
    }

    void emptyString() {
        const HotkeySpec spec = HotkeySpec::parse(QString());
        QVERIFY(spec.isEmpty());
        QVERIFY(!spec.isValid());
        QVERIFY(!spec.requiresEnhancedMode());
    }

    void requiresEnhancedMode_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<bool>("enhanced");
        QTest::newRow("combo") << "Ctrl+A" << false;
        QTest::newRow("keypad") << "Ctrl+Num+4" << false;
        QTest::newRow("standalone") << "Num+Ins" << false;
        QTest::newRow("enter") << "Ctrl+Enter" << false;
        QTest::newRow("tap") << "RCtrl" << true;
        QTest::newRow("sideless tap") << "Ctrl" << true;
        QTest::newRow("sided combo") << "RCtrl+V" << true;
        QTest::newRow("two strokes") << "Ctrl+K, Ctrl+D" << true;
        QTest::newRow("double tap") << "RCtrl, RCtrl" << true;
    }
    void requiresEnhancedMode() {
        QFETCH(QString, text);
        QFETCH(bool, enhanced);
        QCOMPARE(HotkeySpec::parse(text).requiresEnhancedMode(), enhanced);
    }

    void prefixConflict_data() {
        QTest::addColumn<QString>("a");
        QTest::addColumn<QString>("b");
        QTest::addColumn<bool>("conflict");
        QTest::newRow("single is first stroke") << "Ctrl+K" << "Ctrl+K, Ctrl+D" << true;
        QTest::newRow("reverse order") << "Ctrl+K, Ctrl+D" << "Ctrl+K" << true;
        QTest::newRow("single is second stroke") << "Ctrl+D" << "Ctrl+K, Ctrl+D" << false;
        QTest::newRow("different key") << "Ctrl+J" << "Ctrl+K, Ctrl+D" << false;
        QTest::newRow("both two strokes") << "Ctrl+K, Ctrl+D" << "Ctrl+K, Ctrl+E" << false;
        QTest::newRow("both single") << "Ctrl+K" << "Ctrl+K" << false; // 这是重复，不是前缀
        QTest::newRow("sideless tap vs double tap") << "Ctrl" << "RCtrl, RCtrl" << true;
        QTest::newRow("same side tap") << "RCtrl" << "RCtrl, RCtrl" << true;
        QTest::newRow("other side tap") << "LCtrl" << "RCtrl, RCtrl" << false;
        QTest::newRow("keypad vs main") << "Ctrl+Num+4" << "Ctrl+4, Ctrl+D" << false;
        QTest::newRow("sided combo") << "RCtrl+K" << "Ctrl+K, Ctrl+D" << true;
        QTest::newRow("opposite sided combo") << "RCtrl+K" << "LCtrl+K, Ctrl+D" << false;
        QTest::newRow("main vs keypad enter") << "Ctrl+Return" << "Ctrl+Enter, Ctrl+D" << false;
    }
    void prefixConflict() {
        QFETCH(QString, a);
        QFETCH(QString, b);
        QFETCH(bool, conflict);
        QCOMPARE(HotkeySpec::prefixConflict(HotkeySpec::parse(a), HotkeySpec::parse(b)), conflict);
    }

    void sameTrigger_data() {
        QTest::addColumn<QString>("a");
        QTest::addColumn<QString>("b");
        QTest::addColumn<bool>("same");
        QTest::newRow("sideless tap vs sided tap") << "Ctrl" << "RCtrl" << true;
        QTest::newRow("left vs right tap") << "LCtrl" << "RCtrl" << false;
        QTest::newRow("sideless vs sided combo") << "Ctrl+V" << "LCtrl+V" << true;
        QTest::newRow("left vs right combo") << "LCtrl+V" << "RCtrl+V" << false;
        QTest::newRow("identical double tap") << "RCtrl, RCtrl" << "RCtrl, RCtrl" << true;
        QTest::newRow("double tap sideless") << "Ctrl, Ctrl" << "LCtrl, RCtrl" << true;
        QTest::newRow("different second stroke") << "Ctrl+K, Ctrl+D" << "Ctrl+K, Ctrl+E" << false;
        QTest::newRow("prefix is not same") << "Ctrl+K" << "Ctrl+K, Ctrl+D" << false;
        QTest::newRow("tap vs combo") << "Ctrl" << "Ctrl+A" << false;
    }
    void sameTrigger() {
        QFETCH(QString, a);
        QFETCH(QString, b);
        QFETCH(bool, same);
        QCOMPARE(HotkeySpec::sameTrigger(HotkeySpec::parse(a), HotkeySpec::parse(b)), same);
    }

    void conflictMessage() {
        const QString prefix = hotkeyConflictMessage("Ctrl+K", {"Ctrl+K, Ctrl+D", "短语“a”"});
        QVERIFY(prefix.contains("第一段"));
        QVERIFY(prefix.contains("短语“a”"));
        QVERIFY(prefix.contains("Ctrl+K, Ctrl+D"));
        QVERIFY(hotkeyConflictMessage("Ctrl+K, Ctrl+D", {"Ctrl+K", "呼出主窗口"}).contains("第一段就是呼出主窗口"));
        QVERIFY(hotkeyConflictMessage("RCtrl", {"Ctrl", "呼出主窗口"}).contains("同时触发"));
        QVERIFY(hotkeyConflictMessage("Ctrl+V", {"LCtrl+V", "短语“b”"}).contains("同时触发"));
        // 普通模式下给短语设 Ctrl+K，也要拦住休眠着的 Ctrl+K, Ctrl+D（模式无关，校验总是查）
        QVERIFY(!hotkeyConflictMessage("Ctrl+K", {"Ctrl+K, Ctrl+D", "短语“a”"}).isEmpty());
        QVERIFY(hotkeyConflictMessage("Ctrl+J", {"Ctrl+K, Ctrl+D", "短语“a”"}).isEmpty());
        QVERIFY(hotkeyConflictMessage("LCtrl", {"RCtrl, RCtrl", "短语“a”"}).isEmpty());
        QVERIFY(hotkeyConflictMessage("Ctrl+K", {"Foo+", "短语“坏”"}).isEmpty()); // 认不出来的不管
        QCOMPARE(hotkeyDisplayText("Ctrl+Num+4"), QString("Ctrl+Num 4"));
        QVERIFY(hotkeyConflictMessage("Ctrl+Num+4", {"Ctrl+Num+4", "呼出主窗口"}).contains("“Ctrl+Num 4”")); // 提示里用显示写法
    }

    void conflictList() {
        const QVector<HotkeyUse> uses = {
            {"Ctrl+K, Ctrl+D", "呼出主窗口"},
            {"Ctrl+K", "短语“b”"},
            {"Ctrl+J", "短语“c”"},
            {"RCtrl, RCtrl", "短语“d”"},
            {"Ctrl, Ctrl", "短语“e”"},
            {"", "“把选中的文字存为新短语”"},
        };
        const QStringList conflicts = hotkeyConflicts(uses);
        QCOMPARE(conflicts.size(), 2);
        QCOMPARE(conflicts[0], QString("呼出主窗口的“Ctrl+K, Ctrl+D”和短语“b”的“Ctrl+K”"));
        QCOMPARE(conflicts[1], QString("短语“d”的“RCtrl, RCtrl”和短语“e”的“Ctrl, Ctrl”"));
        QVERIFY(hotkeyConflicts({{"Ctrl+A", "x"}, {"Ctrl+B", "y"}}).isEmpty());
    }

    // 增强模式录组合键时修饰键也分左右，顺序照 QKeySequence
    void strokeTextWithSides() {
        const ModifierSide right[] = {ModifierSide::Right, ModifierSide::Right, ModifierSide::None, ModifierSide::None};
        QCOMPARE(hotkeyStrokeText(QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_A), right), QString("RCtrl+RShift+A"));
        const ModifierSide mixed[] = {ModifierSide::Either, ModifierSide::None, ModifierSide::None, ModifierSide::Left};
        const QString qtOrder = QKeySequence(QKeyCombination(Qt::ControlModifier | Qt::MetaModifier, Qt::Key_A)).toString(QKeySequence::PortableText);
        QCOMPARE(hotkeyStrokeText(QKeyCombination(Qt::ControlModifier | Qt::MetaModifier, Qt::Key_A), mixed), QString(qtOrder).replace("Meta", "LMeta"));
        const ModifierSide none[] = {ModifierSide::None, ModifierSide::None, ModifierSide::None, ModifierSide::None};
        QCOMPARE(hotkeyStrokeText(QKeyCombination(Qt::ControlModifier | Qt::KeypadModifier, Qt::Key_4), none), QString("Ctrl+Num+4")); // 没给侧别的记成不分左右
        const ModifierSide left[] = {ModifierSide::Left, ModifierSide::None, ModifierSide::None, ModifierSide::None};
        QCOMPARE(hotkeyStrokeText(QKeyCombination(Qt::ControlModifier, Qt::Key_Plus), left), QString("LCtrl++"));
        QVERIFY(HotkeySpec::parse(hotkeyStrokeText(QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_A), right)).isValid());
    }

    void toEnhancedForm_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected"); // 修饰键顺序随便写，比较前按规范写法排
        QTest::newRow("combo") << "Ctrl+D" << "LCtrl+D";
        QTest::newRow("two modifiers") << "Ctrl+Shift+A" << "LCtrl+LShift+A";
        QTest::newRow("tap") << "Ctrl" << "LCtrl";
        QTest::newRow("meta") << "Meta+Shift+F5" << "LMeta+LShift+F5";
        QTest::newRow("keypad") << "Ctrl+Num+4" << "LCtrl+Num+4";
        QTest::newRow("keypad enter") << "Ctrl+Enter" << "LCtrl+Enter";
        QTest::newRow("no modifier") << "Num+Ins" << "Num+Ins";
        QTest::newRow("enter alone") << "Enter" << "Enter";
        QTest::newRow("two strokes") << "Ctrl+K, Ctrl+D" << "LCtrl+K, LCtrl+D";
        QTest::newRow("double tap") << "Ctrl, Ctrl" << "LCtrl, LCtrl";
        QTest::newRow("already sided") << "RCtrl+V" << "RCtrl+V";
        QTest::newRow("mixed sides") << "Ctrl+Alt+RShift+A" << "LCtrl+LAlt+RShift+A";
        QTest::newRow("tap then combo") << "RShift, Ctrl+K" << "RShift, LCtrl+K";
    }
    void toEnhancedForm() {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        const HotkeySpec converted = HotkeySpec::parse(text).toEnhancedForm();
        QVERIFY(converted.isValid());
        QCOMPARE(converted.toString(), HotkeySpec::parse(expected).toString());
        QCOMPARE(HotkeySpec::parse(converted.toString()).toString(), converted.toString()); // 转换结果本身能往返
        QCOMPARE(converted.toEnhancedForm().toString(), converted.toString()); // 再转一次不变
    }

    void toNormalForm_data() {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected");
        QTest::newRow("left combo") << "LCtrl+D" << "Ctrl+D";
        QTest::newRow("two left") << "LCtrl+LShift+A" << "Ctrl+Shift+A";
        QTest::newRow("left tap") << "LCtrl" << "Ctrl"; // 仍是点按，仍需增强模式
        QTest::newRow("left meta keypad") << "LMeta+Num+4" << "Meta+Num+4";
        QTest::newRow("left enter") << "LCtrl+Enter" << "Ctrl+Enter";
        QTest::newRow("left two strokes") << "LCtrl+K, LCtrl+D" << "Ctrl+K, Ctrl+D";
        QTest::newRow("right combo stays") << "RCtrl+D" << "RCtrl+D";
        QTest::newRow("right tap stays") << "RCtrl" << "RCtrl";
        QTest::newRow("any right stays") << "RCtrl+LShift+A" << "RCtrl+LShift+A";
        QTest::newRow("right in second stroke") << "LCtrl+K, RCtrl+D" << "LCtrl+K, RCtrl+D";
        QTest::newRow("double right tap") << "RCtrl, RCtrl" << "RCtrl, RCtrl";
        QTest::newRow("already normal") << "Ctrl+Shift+A" << "Ctrl+Shift+A";
        QTest::newRow("no modifier") << "Enter" << "Enter";
    }
    void toNormalForm() {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        QCOMPARE(HotkeySpec::parse(text).toNormalForm().toString(), HotkeySpec::parse(expected).toString());
    }

    void modeConversionRoundTrip() {
        for (const char *text : {"Ctrl+D", "Ctrl+Shift+A", "Meta+Alt+Num+5", "Ctrl+Enter", "Ctrl", "Ctrl+K, Ctrl+D", "Shift, Ctrl+K", "Num+Ins"}) {
            const HotkeySpec spec = HotkeySpec::parse(text);
            QCOMPARE(spec.toEnhancedForm().toNormalForm().toString(), spec.toString());
        }
        QVERIFY(HotkeySpec::parse("Ctrl+D").toEnhancedForm().requiresEnhancedMode()); // 开着时是分左右的
        QVERIFY(!HotkeySpec::parse("LCtrl+D").toNormalForm().requiresEnhancedMode()); // 关掉后又能注册
        QVERIFY(HotkeySpec::parse("LCtrl").toNormalForm().requiresEnhancedMode()); // 点按转了也还是点按
    }

    void hotkeyForModeKeepsUnchangedText() {
        QCOMPARE(hotkeyForMode("ctrl+a", false), QString("ctrl+a")); // 不用改的连大小写都不动
        QCOMPARE(hotkeyForMode("ctrl+a", true), QString("LCtrl+A"));
        QCOMPARE(hotkeyForMode("", true), QString());
        QCOMPARE(hotkeyForMode("Foo+", true), QString("Foo+"));
        QCOMPARE(hotkeyForMode("RCtrl+V", false), QString("RCtrl+V"));
    }

    void convertAllForMode() {
        // 打开：全部换成左侧，空的原样
        QCOMPARE(convertHotkeysForMode({"Ctrl+Shift+V", "", "RCtrl", "Ctrl+K, Ctrl+D"}, true), QStringList({"LCtrl+LShift+V", "", "RCtrl", "LCtrl+K, LCtrl+D"}));
        // 打开后才冲突的（Ctrl+V 和 LCtrl+V 都成了 LCtrl+V）由调用方 hotkeyConflicts 拦
        const QStringList on = convertHotkeysForMode({"Ctrl+V", "LCtrl+V"}, true);
        QVERIFY(!hotkeyConflicts({{on[0], "a"}, {on[1], "b"}}).isEmpty());
        // 关掉：左侧的换，右侧的不动
        QCOMPARE(convertHotkeysForMode({"LCtrl+Shift+V", "", "RCtrl+V", "LCtrl+V"}, false), QStringList({"Ctrl+Shift+V", "", "RCtrl+V", "Ctrl+V"}));
    }

    // 关掉时换完和已有的同名快捷键撞上（只可能来自手改数据）：要转换的那个保持原样，显示为已失效
    void convertToNormalClashKeepsLaterOriginal() {
        QCOMPARE(convertHotkeysForMode({"LCtrl+V", "Ctrl+V"}, false), QStringList({"LCtrl+V", "Ctrl+V"})); // 后面那个本来就不用换，算已有的
        QCOMPARE(convertHotkeysForMode({"Ctrl+V", "LCtrl+V"}, false), QStringList({"Ctrl+V", "LCtrl+V"}));
        QCOMPARE(convertHotkeysForMode({"LCtrl+V", "LCtrl+V"}, false), QStringList({"Ctrl+V", "LCtrl+V"})); // 两个都要换：前面的换，后面的让
        QCOMPARE(convertHotkeysForMode({"LCtrl, LCtrl", "Ctrl, Ctrl"}, false), QStringList({"LCtrl, LCtrl", "Ctrl, Ctrl"}));
        QCOMPARE(hotkeyStatusText("LCtrl+V", false), QString("LCtrl+V 已失效"));
    }

    void ruleError_data() {
        QTest::addColumn<QString>("hotkey");
        QTest::addColumn<bool>("enhanced");
        QTest::addColumn<bool>("mustWorkNow");
        QTest::addColumn<bool>("ok");
        // 普通模式下只有呼出快捷键（mustWorkNow）拒收需要增强模式的写法；存短语、短语快捷键照收
        QTest::newRow("tap, normal, summon") << "Ctrl" << false << true << false;
        QTest::newRow("tap, normal, phrase") << "Ctrl" << false << false << true;
        QTest::newRow("sided, normal, summon") << "LCtrl+D" << false << true << false;
        QTest::newRow("sided, normal, capture") << "LCtrl+D" << false << false << true;
        QTest::newRow("two strokes, normal, summon") << "Ctrl+K, Ctrl+D" << false << true << false;
        QTest::newRow("two strokes, normal, phrase") << "Ctrl+K, Ctrl+D" << false << false << true;
        QTest::newRow("tap, enhanced, summon") << "RCtrl" << true << true << true;
        QTest::newRow("combo, normal, summon") << "Ctrl+Shift+V" << false << true << true;
        QTest::newRow("standalone F5") << "F5" << false << true << true;
        QTest::newRow("keypad ins") << "Num+Ins" << false << true << true;
        // 其余规则不分模式、不分用途
        QTest::newRow("empty") << "" << false << false << false;
        QTest::newRow("invalid") << "Foo+" << true << false << false;
        QTest::newRow("bare key, normal") << "A" << false << false << false;
        QTest::newRow("bare key, enhanced") << "A" << true << false << false;
        QTest::newRow("bare key in second stroke") << "Ctrl+K, D" << true << false << false;
        QTest::newRow("bare F12") << "F12" << false << false << false;
    }
    void ruleError() {
        QFETCH(QString, hotkey);
        QFETCH(bool, enhanced);
        QFETCH(bool, mustWorkNow);
        QFETCH(bool, ok);
        QCOMPARE(hotkeyRuleError(hotkey, enhanced, mustWorkNow).isEmpty(), ok);
    }

    // 应用时关掉增强快捷键：呼出快捷键换出来仍要增强模式的（点按、含右侧、两段）不按 mustWorkNow 拒绝，照常保存、提示已失效。
    // 设置窗口应用时按 mustWorkNow = false 校验，只有用户录入失焦时才用 true
    void summonConvertedToNormalIsKeptButSleeping() {
        const QStringList summons = {"LCtrl", "RCtrl+V", "RCtrl, RCtrl", "LCtrl+K, LCtrl+D"};
        for (const QString &stored : summons) {
            const QString converted = convertHotkeysForMode({stored, ""}, false).first();
            QVERIFY2(HotkeySpec::parse(converted).requiresEnhancedMode(), qPrintable(converted));
            QVERIFY2(hotkeyRuleError(converted, false, false).isEmpty(), qPrintable(converted)); // 应用路径：放行
            QVERIFY2(!hotkeyRuleError(converted, false, true).isEmpty(), qPrintable(converted)); // 录入路径：拒收
            QVERIFY(hotkeyStatusText(converted, false).endsWith(" 已失效"));
        }
        QCOMPARE(convertHotkeysForMode({"LCtrl", ""}, false).first(), QString("Ctrl"));
        // 换完能注册的不失效，也就不提示
        QVERIFY(!HotkeySpec::parse(convertHotkeysForMode({"LCtrl+LShift+R", ""}, false).first()).requiresEnhancedMode());
    }

    // 设置窗口取消勾选那一刻灰字的 N：先按目标模式换算再数，和应用后一致
    void sleepingCountAfterConversion() {
        const QStringList data = {"LCtrl+LShift+R", "RCtrl", "LCtrl+D", "", "Ctrl+K, Ctrl+D", "LCtrl"};
        QCOMPARE(countSleepingHotkeys(data, false), 3); // RCtrl、两段、LCtrl→Ctrl 点按；LCtrl+LShift+R、LCtrl+D 换完能注册
        QCOMPARE(countSleepingHotkeys(data, true), 0);
        QCOMPARE(countSleepingHotkeys({"LCtrl+V", "Ctrl+V"}, false), 1); // 同名撞车，LCtrl+V 不换、休眠
        // 来回勾是幂等的：开 → 关回到原来的写法
        const QStringList original = {"Ctrl+Shift+R", "RCtrl", "", "Ctrl+K, Ctrl+D"};
        QCOMPARE(convertHotkeysForMode(convertHotkeysForMode(original, true), false), original);
        const QStringList on = convertHotkeysForMode(original, true);
        QCOMPARE(convertHotkeysForMode(on, true), on);
    }

    void statusText_data() {
        QTest::addColumn<QString>("stored");
        QTest::addColumn<bool>("enhanced");
        QTest::addColumn<QString>("shown");
        QTest::newRow("double tap off") << "RCtrl, RCtrl" << false << "RCtrl, RCtrl 已失效";
        QTest::newRow("double tap on") << "RCtrl, RCtrl" << true << "RCtrl, RCtrl";
        QTest::newRow("sided off") << "RCtrl+D" << false << "RCtrl+D 已失效";
        QTest::newRow("sideless tap off") << "Ctrl" << false << "Ctrl 已失效";
        QTest::newRow("two strokes off") << "Ctrl+K, Num+5" << false << "Ctrl+K, Num 5 已失效";
        QTest::newRow("normal combo off") << "Ctrl+Num+4" << false << "Ctrl+Num 4";
        QTest::newRow("normal combo on") << "Ctrl+Shift+A" << true << "Ctrl+Shift+A";
        QTest::newRow("empty") << "" << false << "";
        QTest::newRow("invalid") << "Foo+" << false << "Foo+";
    }
    void statusText() {
        QFETCH(QString, stored);
        QFETCH(bool, enhanced);
        QFETCH(QString, shown);
        QCOMPARE(hotkeyStatusText(stored, enhanced), shown);
    }

    void routesAndVirtualKeys() {
        auto stroke = [](const QString &text) {
            return HotkeySpec::parse(text).strokes().first();
        };
        QCOMPARE(stroke("Ctrl+Num+4").route, HotkeyRoute::QHotkeyKeypadVk);
        QCOMPARE(stroke("Ctrl+Num+4").vk, quint32(VK_NUMPAD4));
        QCOMPARE(stroke("Num+Left").route, HotkeyRoute::Hook);
        QCOMPARE(stroke("Num+Left").extended, false);
        QCOMPARE(stroke("Ctrl+Left").extended, true);
        QCOMPARE(stroke("Ctrl+Enter").vk, quint32(VK_RETURN));
        QCOMPARE(stroke("Ctrl+Enter").extended, true);
        QCOMPARE(stroke("Ctrl+Return").extended, false);
        QCOMPARE(stroke("Ctrl+A").route, HotkeyRoute::QHotkeyAsIs);
        QCOMPARE(stroke("Ctrl+A").vk, quint32('A'));
        QCOMPARE(stroke("Ctrl+F5").vk, quint32(VK_F5));
        QVERIFY(stroke("RCtrl").tap);
        QCOMPARE(stroke("RCtrl").tapModifier(), int(HotkeyStroke::Ctrl));
    }

    void displayText_data() {
        QTest::addColumn<QString>("stored");
        QTest::addColumn<QString>("shown");
        QTest::newRow("keypad digit") << "Ctrl+Num+4" << "Ctrl+Num 4";
        QTest::newRow("keypad ins") << "Num+Ins" << "Num Ins";
        QTest::newRow("keypad plus") << "Ctrl+Num++" << "Ctrl+Num +";
        QTest::newRow("second stroke") << "Ctrl+K, Num+5" << "Ctrl+K, Num 5";
        QTest::newRow("plain") << "Ctrl+Shift+A" << "Ctrl+Shift+A";
        QTest::newRow("tap") << "RCtrl" << "RCtrl";
        QTest::newRow("double tap") << "RCtrl, RCtrl" << "RCtrl, RCtrl";
        QTest::newRow("two strokes") << "Ctrl+K, Ctrl+D" << "Ctrl+K, Ctrl+D";
        QTest::newRow("empty") << "" << "";
    }
    void displayText() {
        QFETCH(QString, stored);
        QFETCH(QString, shown);
        QCOMPARE(hotkeyDisplayText(stored), shown);
    }

    // ---------------- EnhancedHotkeyMatcher ----------------

    void comboFiresOnReleaseAndSwallowsKey() {
        Keyboard k;
        k.add(1, "Ctrl+K");
        QVERIFY(!k.press(VK_LCONTROL).swallow); // 修饰键绝不吞
        const Result down = k.press('K');
        QVERIFY(down.swallow);
        QVERIFY(down.fired.isEmpty()); // 按下不触发
        QVERIFY(!down.sendMenuMask);
        const Result up = k.release('K');
        QVERIFY(up.swallow);
        QCOMPARE(up.fired, fired({1}));
        const Result ctrlUp = k.release(VK_LCONTROL);
        QVERIFY(!ctrlUp.swallow);
        QVERIFY(ctrlUp.fired.isEmpty());
    }

    void comboNeedsExactModifiers() {
        Keyboard k;
        k.add(1, "Ctrl+K");
        k.press(VK_LCONTROL);
        k.press(VK_LSHIFT);
        QVERIFY(!k.press('K').swallow); // Ctrl+Shift+K 不是 Ctrl+K
        QVERIFY(!k.release('K').swallow);
        k.release(VK_LSHIFT);
        k.release(VK_LCONTROL);
        QVERIFY(!k.press('K').swallow); // 单独的 K 更不是
    }

    void autoRepeatDoesNotRefire() {
        Keyboard k;
        k.add(1, "Ctrl+K");
        k.press(VK_LCONTROL);
        QVERIFY(k.press('K').swallow);
        QVERIFY(k.press('K', 500).swallow); // 自动重复
        QVERIFY(k.press('K', 30).swallow);
        QVERIFY(k.press('K', 30).fired.isEmpty());
        QCOMPARE(k.release('K').fired, fired({1})); // 只触发一次
    }

    void staleArmedKeyIsNewPress() {
        Keyboard k;
        k.add(1, "Ctrl+K");
        k.press(VK_LCONTROL);
        QVERIFY(k.press('K').swallow);
        k.release(VK_LCONTROL);
        // 松开消息丢了，过了很久再按 K（这回没按 Ctrl）：按新按下处理，不再当快捷键吞掉
        QVERIFY(!k.press('K', EnhancedHotkeyMatcher::kStaleKeyMs + 100).swallow);
    }

    void removedWhileHeldStillSwallowsRelease() {
        Keyboard k;
        k.add(1, "Ctrl+K");
        k.press(VK_LCONTROL);
        QVERIFY(k.press('K').swallow);
        k.matcher.remove(1);
        const Result up = k.release('K');
        QVERIFY(up.swallow);
        QVERIFY(up.fired.isEmpty());
    }

    void ctrlCIsNotCtrlTap() {
        Keyboard k;
        k.add(1, "Ctrl");
        k.press(VK_LCONTROL);
        QVERIFY(!k.press('C').swallow);
        k.release('C');
        QVERIFY(k.release(VK_LCONTROL).fired.isEmpty());
    }

    void tapTimeLimitAndSide() {
        Keyboard k;
        k.add(1, "RCtrl");
        Result r = k.tap(VK_RCONTROL, 100);
        QCOMPARE(r.fired, fired({1}));
        QVERIFY(!r.swallow);
        QVERIFY(!r.sendMenuMask);
        QVERIFY(k.tap(VK_RCONTROL, EnhancedHotkeyMatcher::kTapMaxMs + 50, 2000).fired.isEmpty()); // 按太久
        QVERIFY(k.tap(VK_LCONTROL, 100, 2000).fired.isEmpty()); // 左边不算
        k.add(2, "Ctrl");
        QCOMPARE(k.tap(VK_LCONTROL, 100, 2000).fired, fired({2})); // 不分左右的哪边都算
    }

    void tapAutoRepeatKeepsTiming() {
        Keyboard k;
        k.add(1, "RCtrl");
        k.press(VK_RCONTROL);
        k.press(VK_RCONTROL, 300); // 按住超过重复延迟会有自动重复的按下，不能重新计时
        QVERIFY(k.release(VK_RCONTROL, 300).fired.isEmpty());
    }

    void tapWhileOtherModifierHeld() {
        Keyboard k;
        k.add(1, "RCtrl");
        k.press(VK_LSHIFT);
        QVERIFY(k.tap(VK_RCONTROL, 50).fired.isEmpty());
        k.release(VK_LSHIFT);
        k.press(VK_RCONTROL);
        k.press(VK_LSHIFT); // 跟踪着的点按期间又按了别的修饰键
        k.release(VK_LSHIFT);
        QVERIFY(k.release(VK_RCONTROL).fired.isEmpty());
    }

    void tapWhileKeyHeld() {
        Keyboard k;
        k.add(1, "RCtrl");
        k.press('A');
        QVERIFY(k.tap(VK_RCONTROL, 30).fired.isEmpty()); // 按着 A 时点 Ctrl
        k.release('A');
        QCOMPARE(k.tap(VK_RCONTROL, 30, 100).fired, fired({1}));
    }

    // Win+L 锁屏、Ctrl+Alt+Del 之后修饰键的松开丢了，下一次点同一个键不能被当成自动重复吞掉
    void lostModifierReleaseIsStale() {
        Keyboard k;
        k.add(1, "RCtrl");
        k.press(VK_RCONTROL); // 松开丢了，键盘模拟器里它的位也还留着
        QCOMPARE(k.tap(VK_RCONTROL, 50, EnhancedHotkeyMatcher::kStaleKeyMs + 500).fired, fired({1}));
    }

    void resetStateDropsTracking() {
        Keyboard k;
        k.add(1, "RCtrl");
        k.press(VK_RCONTROL);
        k.matcher.resetState(); // 锁屏
        k.modifiers = 0;
        // 没有 reset 的话这次按下在 kStaleKeyMs 之内，会被当成自动重复，按住时间从 1000ms 前算起
        QCOMPARE(k.tap(VK_RCONTROL, 50, 1000).fired, fired({1}));
    }

    void resetStateDropsPendingChord() {
        Keyboard k;
        k.add(1, "Ctrl+K, Ctrl+D");
        k.press(VK_LCONTROL);
        k.press('K');
        k.release('K');
        k.matcher.resetState();
        QVERIFY(!k.press('D').swallow);
    }

    // 主窗口的键盘浏览钩子吞掉的按下（方向键）快捷键钩子看不到，由它转告
    void browseHookSwallowedKeyCancelsTap() {
        Keyboard k;
        k.add(1, "RCtrl");
        k.press(VK_RCONTROL);
        k.matcher.noteForeignKeyDown(VK_DOWN, true, k.time + 10);
        QVERIFY(k.release(VK_RCONTROL, 50).fired.isEmpty()); // 先松 RCtrl，方向键还按着
        k.release(VK_DOWN, 10, true);
        QCOMPARE(k.tap(VK_RCONTROL, 50).fired, fired({1}));
    }

    void foreignKeyHeldBlocksTap() {
        Keyboard k;
        k.add(1, "RCtrl");
        k.matcher.noteForeignKeyDown(VK_DOWN, true, k.time);
        QVERIFY(k.tap(VK_RCONTROL, 50).fired.isEmpty()); // 按着方向键时点 Ctrl
    }

    void mouseMakesTapDirty() {
        Keyboard k;
        k.add(1, "LCtrl");
        k.press(VK_LCONTROL);
        k.matcher.mouseEvent(); // Ctrl+滚轮
        QVERIFY(k.release(VK_LCONTROL, 100).fired.isEmpty());
        QCOMPARE(k.tap(VK_LCONTROL, 100).fired, fired({1}));
    }

    void keyReleaseMakesTapDirty() {
        // 键盘浏览钩子吞掉的按下这里收不到，只收得到松开，也得让点按作废
        Keyboard k;
        k.add(1, "LCtrl");
        k.press(VK_LCONTROL);
        k.release('1');
        QVERIFY(k.release(VK_LCONTROL).fired.isEmpty());
    }

    void doubleTap() {
        Keyboard k;
        k.add(1, "RCtrl, RCtrl");
        Result r = k.tap(VK_RCONTROL, 60);
        QVERIFY(r.fired.isEmpty());
        QCOMPARE(k.tap(VK_RCONTROL, 60, 150).fired, fired({1}));
        QVERIFY(k.tap(VK_RCONTROL, 60, 150).fired.isEmpty()); // 第三下重新开始算第一段
        QCOMPARE(k.tap(VK_RCONTROL, 60, 150).fired, fired({1}));
        k.tap(VK_RCONTROL, 60, 2000);
        QVERIFY(k.tap(VK_RCONTROL, 60, EnhancedHotkeyMatcher::kChordTimeoutMs + 100).fired.isEmpty()); // 第二下来晚了
    }

    void twoStrokes() {
        Keyboard k;
        k.add(1, "Ctrl+K, Ctrl+D");
        k.press(VK_LCONTROL);
        QVERIFY(k.press('K').swallow);
        Result r = k.release('K');
        QVERIFY(r.swallow);
        QVERIFY(r.fired.isEmpty());
        QVERIFY(k.press('D').swallow);
        QCOMPARE(k.release('D').fired, fired({1}));
        k.release(VK_LCONTROL);
        // 单独的 Ctrl+D 不触发
        k.press(VK_LCONTROL, 2000);
        QVERIFY(!k.press('D').swallow);
        k.release('D');
        k.release(VK_LCONTROL);
    }

    // 手快的人第一段主键还没松就按第二段：按着 Ctrl 打 K，K 没松就按 D
    void secondStrokeWhileFirstKeyHeld() {
        Keyboard k;
        k.add(1, "Ctrl+K, Ctrl+D");
        k.press(VK_LCONTROL);
        QVERIFY(k.press('K').swallow);
        const Result d = k.press('D');
        QVERIFY(d.swallow); // 不能把真实的 Ctrl+D 放给前台程序
        QVERIFY(d.fired.isEmpty());
        QCOMPARE(k.release('D').fired, fired({1}));
        const Result kUp = k.release('K');
        QVERIFY(kUp.swallow);
        QVERIFY(kUp.fired.isEmpty());
        // K 松开不能重新进入等第二段，紧接着的 Ctrl+D 是普通按键
        QVERIFY(!k.press('D').swallow);
        QVERIFY(k.release('D').fired.isEmpty());
    }

    void longFirstStrokeRestartsWaitOnRelease() {
        Keyboard k;
        k.add(1, "Ctrl+K, Ctrl+D");
        k.press(VK_LCONTROL);
        k.press('K');
        k.press('K', 600); // 按住不放
        k.press('K', 600);
        k.release('K', 300); // 从按下算已经 1500ms，从松开重新计时
        QVERIFY(k.press('D', 300).swallow);
        QCOMPARE(k.release('D').fired, fired({1}));
    }

    void twoStrokesTimeout() {
        Keyboard k;
        k.add(1, "Ctrl+K, Ctrl+D");
        k.press(VK_LCONTROL);
        k.press('K');
        k.release('K');
        QVERIFY(!k.press('D', EnhancedHotkeyMatcher::kChordTimeoutMs + 100).swallow);
        QVERIFY(k.release('D').fired.isEmpty());
    }

    void twoStrokesInterruptedByOtherKey() {
        Keyboard k;
        k.add(1, "Ctrl+K, Ctrl+D");
        k.press(VK_LCONTROL);
        k.press('K');
        k.release('K');
        QVERIFY(!k.press('X').swallow); // 按了别的键：放行，不再等第二段
        k.release('X');
        QVERIFY(!k.press('D').swallow);
    }

    void secondStrokeBeatsOtherFirstStroke() {
        Keyboard k;
        k.add(1, "Ctrl+K, Ctrl+D");
        k.add(2, "Ctrl+D");
        k.press(VK_LCONTROL);
        k.press('K');
        k.release('K');
        k.press('D');
        QCOMPARE(k.release('D').fired, fired({1}));
        k.press('D');
        QCOMPARE(k.release('D').fired, fired({2})); // 不在等第二段时照常触发
    }

    void tapThenCombo() {
        Keyboard k;
        k.add(1, "RShift, Ctrl+K");
        QVERIFY(k.tap(VK_RSHIFT).fired.isEmpty());
        k.press(VK_LCONTROL);
        QVERIFY(k.press('K').swallow);
        QCOMPARE(k.release('K').fired, fired({1}));
    }

    void comboThenTap() {
        Keyboard k;
        k.add(1, "Ctrl+K, LAlt");
        k.press(VK_LCONTROL);
        k.press('K');
        k.release('K');
        k.release(VK_LCONTROL);
        const Result r = k.tap(VK_LMENU, 60);
        QCOMPARE(r.fired, fired({1}));
        QVERIFY(r.sendMenuMask);
    }

    void sidedCombo() {
        Keyboard k;
        k.add(1, "RCtrl+V");
        k.press(VK_LCONTROL);
        QVERIFY(!k.press('V').swallow); // 左 Ctrl 不算
        k.release('V');
        k.press(VK_RCONTROL);
        QVERIFY(!k.press('V').swallow); // 两边都按着也不算
        k.release('V');
        k.release(VK_LCONTROL);
        QVERIFY(k.press('V').swallow);
        QCOMPARE(k.release('V').fired, fired({1}));
    }

    void sidelessComboAcceptsEitherSide() {
        Keyboard k;
        k.add(1, "Ctrl+K");
        k.press(VK_RCONTROL);
        QVERIFY(k.press('K').swallow);
        QCOMPARE(k.release('K').fired, fired({1}));
    }

    void altAndWinNeedMenuMask() {
        Keyboard k;
        k.add(1, "LAlt");
        k.add(2, "RMeta");
        k.add(3, "LCtrl");
        Result r = k.tap(VK_LMENU);
        QCOMPARE(r.fired, fired({1}));
        QVERIFY(r.sendMenuMask);
        r = k.tap(VK_RWIN, 50, 100);
        QCOMPARE(r.fired, fired({2}));
        QVERIFY(r.sendMenuMask);
        r = k.tap(VK_LCONTROL, 50, 100);
        QCOMPARE(r.fired, fired({3}));
        QVERIFY(!r.sendMenuMask);
        QVERIFY(!k.tap(VK_RMENU, 50, 100).sendMenuMask); // 没命中的点按不补
    }

    void altComboNeedsMenuMaskOnPress() {
        Keyboard k;
        k.add(1, "Alt+Q");
        k.press(VK_LMENU);
        const Result down = k.press('Q');
        QVERIFY(down.swallow);
        QVERIFY(down.sendMenuMask);
        QVERIFY(!k.press('Q', 500).sendMenuMask); // 自动重复不再补
    }

    void extendedBitDistinguishesEnter() {
        Keyboard k;
        k.add(1, "Ctrl+Enter"); // 小键盘回车
        k.press(VK_LCONTROL);
        QVERIFY(!k.press(VK_RETURN, 10, false).swallow);
        k.release(VK_RETURN, 10, false);
        QVERIFY(k.press(VK_RETURN, 10, true).swallow);
        QCOMPARE(k.release(VK_RETURN, 10, true).fired, fired({1}));
    }

    void keypadDigit() {
        Keyboard k;
        k.add(1, "Ctrl+Num+4");
        k.press(VK_LCONTROL);
        QVERIFY(!k.press('4').swallow);
        k.release('4');
        QVERIFY(k.press(VK_NUMPAD4).swallow);
        QCOMPARE(k.release(VK_NUMPAD4).fired, fired({1}));
    }

    void browseHookClaims() {
        Keyboard k;
        k.add(1, "Ctrl+Left");
        k.add(2, "Ctrl+K, Left");
        k.add(3, "Ctrl+Q");
        k.press(VK_LCONTROL);
        QVERIFY(!k.claims(VK_LEFT, true, true)); // 方向键第一段照旧让给键盘浏览
        QVERIFY(k.claims(VK_LEFT, false, true));
        QVERIFY(k.claims('Q', true));
        QVERIFY(!k.claims('W', true));
        k.press('K');
        k.release('K');
        k.release(VK_LCONTROL);
        QVERIFY(k.claims(VK_LEFT, true, true)); // 正在等第二段时一律让
        QVERIFY(!k.claims(VK_LCONTROL, false)); // 修饰键不归它管
    }

    void ownTapTrackingIgnoresStaleTracking() {
        Keyboard k;
        k.add(1, "LShift");
        k.press(VK_RCONTROL);
        k.release(VK_RCONTROL, 600); // 按太久，不是点按
        QCOMPARE(k.tap(VK_LSHIFT, 50).fired, fired({1}));
    }
};

QObject *createHotkeyTest() {
    return new HotkeyTest;
}

#include "tst_hotkey.moc"
