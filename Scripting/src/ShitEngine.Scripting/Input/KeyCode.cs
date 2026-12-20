namespace ShitEngine
{
    /// <summary>
    /// 键盘键码 —— 与 C++ <c>Shit::KeyCode</c> 逐一对应。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>数值必须与 C++ 侧相等</b>：两边都是 SDL3 的物理扫描码
    /// （<c>SDL_Scancode</c>），<b>不是</b>字符编码。这一点很重要——
    /// 扫描码只表示「键盘上那个物理位置」，不随键盘布局变化，因此
    /// 法语 AZERTY 键盘上按 <c>KeyCode.Q</c> 仍然能触发 <c>Q</c> 绑定的动作。
    /// </para>
    /// <para>
    /// 托管侧只镜像 C++ <c>KeyCode</c> 里实际列出的那些项（未列出的扫描码
    /// 可以通过强转 <c>(KeyCode)value</c> 使用，但不在公开 API 表面上）。
    /// 完整表见 C++ <c>Engine/include/ShitEngine/Input/KeyCode.h</c>。
    /// </para>
    /// <para>
    /// <b>优先用动作映射</b>（<c>Input.IsActionDown("Jump")</c>）而不是裸键码：
    /// 键位到动作的绑定在项目设置里配置，玩家可改键，脚本不用动。
    /// </para>
    /// </remarks>
    public enum KeyCode
    {
        /// <summary>未知 / 无效。</summary>
        Unknown = 0,

        // ── 字母 ──
        /// <summary>A 键。</summary>
        A = 4,
        /// <summary>B 键。</summary>
        B = 5,
        /// <summary>C 键。</summary>
        C = 6,
        /// <summary>D 键。</summary>
        D = 7,
        /// <summary>E 键。</summary>
        E = 8,
        /// <summary>F 键。</summary>
        F = 9,
        /// <summary>G 键。</summary>
        G = 10,
        /// <summary>H 键。</summary>
        H = 11,
        /// <summary>I 键。</summary>
        I = 12,
        /// <summary>J 键。</summary>
        J = 13,
        /// <summary>K 键。</summary>
        K = 14,
        /// <summary>L 键。</summary>
        L = 15,
        /// <summary>M 键。</summary>
        M = 16,
        /// <summary>N 键。</summary>
        N = 17,
        /// <summary>O 键。</summary>
        O = 18,
        /// <summary>P 键。</summary>
        P = 19,
        /// <summary>Q 键。</summary>
        Q = 20,
        /// <summary>R 键。</summary>
        R = 21,
        /// <summary>S 键。</summary>
        S = 22,
        /// <summary>T 键。</summary>
        T = 23,
        /// <summary>U 键。</summary>
        U = 24,
        /// <summary>V 键。</summary>
        V = 25,
        /// <summary>W 键。</summary>
        W = 26,
        /// <summary>X 键。</summary>
        X = 27,
        /// <summary>Y 键。</summary>
        Y = 28,
        /// <summary>Z 键。</summary>
        Z = 29,

        // ── 数字（主键盘区） ──
        /// <summary>数字 1。</summary>
        Num1 = 30,
        /// <summary>数字 2。</summary>
        Num2 = 31,
        /// <summary>数字 3。</summary>
        Num3 = 32,
        /// <summary>数字 4。</summary>
        Num4 = 33,
        /// <summary>数字 5。</summary>
        Num5 = 34,
        /// <summary>数字 6。</summary>
        Num6 = 35,
        /// <summary>数字 7。</summary>
        Num7 = 36,
        /// <summary>数字 8。</summary>
        Num8 = 37,
        /// <summary>数字 9。</summary>
        Num9 = 38,
        /// <summary>数字 0。</summary>
        Num0 = 39,

        // ── 空白 / 控制 ──
        /// <summary>回车。</summary>
        Return = 40,
        /// <summary>Esc。</summary>
        Escape = 41,
        /// <summary>退格。</summary>
        Backspace = 42,
        /// <summary>Tab。</summary>
        Tab = 43,
        /// <summary>空格。</summary>
        Space = 44,

        // ── 标点 ──
        /// <summary>减号 / 下划线。</summary>
        Minus = 45,
        /// <summary>等号 / 加号。</summary>
        Equals = 46,
        /// <summary>左方括号。</summary>
        LeftBracket = 47,
        /// <summary>右方括号。</summary>
        RightBracket = 48,
        /// <summary>反斜杠。</summary>
        Backslash = 49,
        /// <summary>非美式键盘的井号键。</summary>
        NonUsHash = 50,
        /// <summary>分号。</summary>
        Semicolon = 51,
        /// <summary>单引号。</summary>
        Apostrophe = 52,
        /// <summary>反引号。</summary>
        Grave = 53,
        /// <summary>逗号。</summary>
        Comma = 54,
        /// <summary>句点。</summary>
        Period = 55,
        /// <summary>斜杠。</summary>
        Slash = 56,

        /// <summary>Caps Lock。</summary>
        CapsLock = 57,

        // ── 功能键 ──
        /// <summary>F1。</summary>
        F1 = 58,
        /// <summary>F2。</summary>
        F2 = 59,
        /// <summary>F3。</summary>
        F3 = 60,
        /// <summary>F4。</summary>
        F4 = 61,
        /// <summary>F5。</summary>
        F5 = 62,
        /// <summary>F6。</summary>
        F6 = 63,
        /// <summary>F7。</summary>
        F7 = 64,
        /// <summary>F8。</summary>
        F8 = 65,
        /// <summary>F9。</summary>
        F9 = 66,
        /// <summary>F10。</summary>
        F10 = 67,
        /// <summary>F11。</summary>
        F11 = 68,
        /// <summary>F12。</summary>
        F12 = 69,
        /// <summary>F13。</summary>
        F13 = 104,
        /// <summary>F14。</summary>
        F14 = 105,
        /// <summary>F15。</summary>
        F15 = 106,
        /// <summary>F16。</summary>
        F16 = 107,
        /// <summary>F17。</summary>
        F17 = 108,
        /// <summary>F18。</summary>
        F18 = 109,
        /// <summary>F19。</summary>
        F19 = 110,
        /// <summary>F20。</summary>
        F20 = 111,
        /// <summary>F21。</summary>
        F21 = 112,
        /// <summary>F22。</summary>
        F22 = 113,
        /// <summary>F23。</summary>
        F23 = 114,
        /// <summary>F24。</summary>
        F24 = 115,

        // ── 编辑 / 导航 ──
        /// <summary>Print Screen。</summary>
        PrintScreen = 70,
        /// <summary>Scroll Lock。</summary>
        ScrollLock = 71,
        /// <summary>Pause。</summary>
        Pause = 72,
        /// <summary>Insert。</summary>
        Insert = 73,
        /// <summary>Home。</summary>
        Home = 74,
        /// <summary>Page Up。</summary>
        PageUp = 75,
        /// <summary>Delete。</summary>
        Delete = 76,
        /// <summary>End。</summary>
        End = 77,
        /// <summary>Page Down。</summary>
        PageDown = 78,
        /// <summary>方向键右。</summary>
        Right = 79,
        /// <summary>方向键左。</summary>
        Left = 80,
        /// <summary>方向键下。</summary>
        Down = 81,
        /// <summary>方向键上。</summary>
        Up = 82,

        /// <summary>Num Lock / Clear。</summary>
        NumLockClear = 83,

        // ── 小键盘 ──
        /// <summary>小键盘 /。</summary>
        KeypadDivide = 84,
        /// <summary>小键盘 *。</summary>
        KeypadMultiply = 85,
        /// <summary>小键盘 -。</summary>
        KeypadMinus = 86,
        /// <summary>小键盘 +。</summary>
        KeypadPlus = 87,
        /// <summary>小键盘 Enter。</summary>
        KeypadEnter = 88,
        /// <summary>小键盘 1。</summary>
        Keypad1 = 89,
        /// <summary>小键盘 2。</summary>
        Keypad2 = 90,
        /// <summary>小键盘 3。</summary>
        Keypad3 = 91,
        /// <summary>小键盘 4。</summary>
        Keypad4 = 92,
        /// <summary>小键盘 5。</summary>
        Keypad5 = 93,
        /// <summary>小键盘 6。</summary>
        Keypad6 = 94,
        /// <summary>小键盘 7。</summary>
        Keypad7 = 95,
        /// <summary>小键盘 8。</summary>
        Keypad8 = 96,
        /// <summary>小键盘 9。</summary>
        Keypad9 = 97,
        /// <summary>小键盘 0。</summary>
        Keypad0 = 98,
        /// <summary>小键盘 .。</summary>
        KeypadPeriod = 99,
        /// <summary>小键盘 =。</summary>
        KeypadEquals = 103,
        /// <summary>非美式键盘的反斜杠。</summary>
        NonUsBackslash = 100,
        /// <summary>菜单键。</summary>
        Application = 101,
        /// <summary>电源键。</summary>
        Power = 102,

        // ── 修饰键 ──
        /// <summary>左 Ctrl。</summary>
        LeftControl = 224,
        /// <summary>左 Shift。</summary>
        LeftShift = 225,
        /// <summary>左 Alt。</summary>
        LeftAlt = 226,
        /// <summary>左 Win / Command。</summary>
        LeftGui = 227,
        /// <summary>右 Ctrl。</summary>
        RightControl = 228,
        /// <summary>右 Shift。</summary>
        RightShift = 229,
        /// <summary>右 Alt。</summary>
        RightAlt = 230,
        /// <summary>右 Win / Command。</summary>
        RightGui = 231,

        /// <summary>AltGr / Mode。</summary>
        Mode = 257,
    }

    /// <summary>
    /// 鼠标按键 —— 与 C++ <c>Shit::MouseButton</c> 逐一对应。
    /// </summary>
    public enum MouseButton
    {
        /// <summary>左键。</summary>
        Left = 1,

        /// <summary>中键。</summary>
        Middle = 2,

        /// <summary>右键。</summary>
        Right = 3,

        /// <summary>侧键 1。</summary>
        XButton1 = 4,

        /// <summary>侧键 2。</summary>
        XButton2 = 5,
    }
}
