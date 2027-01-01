#pragma once
/* ══════════════════════════════════════════════════════════════════════════
 * ShitEngine 稳定 C ABI —— 阶段 2.1/2.2/2.3
 *
 * ┌─ 这个文件是什么 ────────────────────────────────────────────────────────┐
 * │ 引擎对"非 C++ 调用方"暴露的**唯一**接口面。                      │
 * │                                                                    │
 * │ 它必须能被 **纯 C11 编译器** 直接编译（`-std=c11`，零 C++ 头文件、  │
 * │ 零 `namespace`、零 `std::`），这是 `Tests/capi_smoke.c` 存在的意义：│
 * │ 那个测试只用 C 编译，它过不了就说明这个头已经不纯了。              │
 * └────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 为什么要它（而不是让调用方直接 include 引擎头）─────────────────────┐
 * │ 引擎公共头是 C++20：模板、`std::function`、`std::string`、异常。    │
 * │ 这些在 DLL 边界上全部不安全——本项目已经踩过两次：                  │
 * │   1. 跨 DLL 传 STL 容器 → 两套分配器/两套布局 → 崩溃；             │
 * │   2. `std::type_index` 跨编译器不稳定 → 组件身份串线。             │
 * │ C# 侧更彻底：它连"C++ 类型"这个概念都没有。                        │
 * │                                                                    │
 * │ 所以这一层只允许：整数、浮点、按值小结构体、以 NUL 结尾的 UTF-8    │
 * │ 字符串（**调用方缓冲区**，不是引擎分配）、不透明 64 位整数句柄。    │
 * └────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 三个硬约束（改这个文件前必须先读）──────────────────────────────────┐
 * │ 1. **只追加，不改布局**。                                            │
 * │    `ShitApiTable` 一经发布，成员顺序与类型就永久固定。新增函数只能   │
 * │    追加在**末尾**；要删/改某个函数，就让它留在表里、实现改成返回     │
 * │    假值，然后追加一个新的。删一个成员会让所有已编译的调用方         │
 * │    按错误的偏移读函数指针 → 调用到随机代码。                        │
 * │                                                                  │
 * │ 2. **`structSize` 与 `abiVersion` 必须是前两个成员**。               │
 * │    调用方先用它们判断"这个表里有多少个我能安全触碰的字段"，再决定    │
 * │    要不要读后面的成员。旧调用方碰上新引擎、或新调用方碰上旧引擎时    │
 * │    都靠这两个值活着。                                              │
 * │                                                                  │
 * │ 3. **句柄永不复用**。                                               │
 * │    对象/组件句柄是单调递增的整数，销毁后**永不**回收给后来者。       │
 * │    这条是"静默串身份"的唯一防线：若句柄会复用，一个已销毁对象的     │
 * │    旧句柄就会静默指向另一个新对象，而且**没有任何报错**——          │
 * │    这正是本项目在 `typeId` / `Component::uuid` 上已经确立的做法      │
 * │    （见 `TypeRegistry::allocateTypeId` 与 AGENTS.md）。             │
 * │    反例：不要用指针值当句柄。指针会被分配器复用。                    │
 * └────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 线程模型 ───────────────────────────────────────────────────────────┐
 * │ **全部函数只在主线程调用。** 引擎是同步单线程模型，没有任何一个     │
 * │ 子系统加锁（`EventBus` 是唯一例外）。托管侧的 `async`/`Task` 会破这个 │
 * │ 前提，所以 `Scripting/` 刻意不暴露异步 API。                        │
 * │ 从工作线程调用这里的任何函数都是未定义行为。                        │
 * └────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 错误约定（与引擎内 `Log.h` 的错误契约同构）──────────────────────────┐
 * │ 这层**不抛异常、不 abort、不设 errno**。                            │
 * │   查询失败      → 返回 `0` / `false` / 中性值（零向量等）           │
 * │   字符串查询失败 → 返回 `0` 长度，且 buffer[0] = '\0'                │
 * │   写操作作用于失效句柄 → **静默 no-op**，不报错                      │
 * │   类型不符（如把非刚体组件当刚体用）→ `false`，并打一条 WARN        │
 * │ 为什么不抛：跨 `extern "C"` 边界抛 C++ 异常等于进程崩溃。            │
 * │ 为什么不 abort：脚本里的笔误不该让整个游戏进程消失。                │
 * └────────────────────────────────────────────────────────────────────┘
 *
 * 消费者：
 *   - 纯 C 宿主（`Tests/capi_smoke.c`）
 *   - `ShitScriptHost.dll`（阶段 3.1）→ 把这张表转成托管侧的 delegate，
 *     再由 `Scripting/Runtime/Backends.cs` 的四个接口实现包一层。
 *   注意这四个接口的形状是**按这张表的形状定的**，不是反过来。
 */

#include <stdint.h>
#include <stddef.h>

/* ══════════════════════════════════════════════════════════════════════════
 * 导出宏 / 调用约定
 * ══════════════════════════════════════════════════════════════════════════ */

#ifdef _WIN32
/* 引擎自身编译时 `SHIT_EXPORTS` 由 Engine/CMakeLists.txt 定义（与 C++ 侧的
 * `SHIT_API` 共用同一个宏），消费者侧自动变成 dllimport。
 * 不新造一个宏：两个宏一旦不同步，就会出现"引擎 dllexport 了但头里写
 * dllimport"的错配，症状是链接期找不到符号而编译期完全正常。 */
#ifdef SHIT_EXPORTS
#define SHIT_CAPI __declspec(dllexport)
#else
#define SHIT_CAPI __declspec(dllimport)
#endif
#else
#define SHIT_CAPI
#endif

/* 调用约定显式写出：默认约定可以被编译选项（`/Gz`、`-mrtd` 等）改掉，
 * 而这个头要跟"未知编译选项构建出来的宿主"对齐，所以不能依赖默认值。 */
#ifdef _WIN32
#define SHIT_CALL __cdecl
#else
#define SHIT_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ══════════════════════════════════════════════════════════════════════════
 * 版本
 * ══════════════════════════════════════════════════════════════════════════ */

/* 当前 ABI 版本。每次对 `ShitApiTable` 做**向后不兼容**改动时 +1。
 * 只追加函数**不需要**升版本（旧调用方按 structSize 就看不见新函数），
 * 但为了让宿主能在日志里看出"我面对的是哪一代"，追加成批时也顺手 +1。 */
#define SHIT_CAPI_ABI_VERSION 1

/* ══════════════════════════════════════════════════════════════════════════
 * 基础类型
 * ══════════════════════════════════════════════════════════════════════════ */

/* 布尔用 int32_t 而不是 C 的 `_Bool` / C++ 的 `bool` / uint8_t：
 * 三者在不同 ABI 上的传参宽度与寄存器填充规则不一致（尤其 Windows x64
 * 上 `bool` 是 1 字节但按 4 字节槽传递，某些编译器组合会读到脏高位）。
 * 用 int32_t 是唯一"零歧义"的选择——托管侧直接 `!= 0` 转 bool，不做任何
 * 封送（`[MarshalAs]` 一个都不用写，也就不可能写错）。 */
typedef int32_t ShitBool;
#define SHIT_TRUE 1
#define SHIT_FALSE 0

/* 不透明对象句柄。0 = 无效。
 * 语义：单调递增、永不复用、**不是指针**（见文件头约束 3）。
 * 不序列化：`.scene` 里的对象身份是数组下标，与这个运行时句柄无关。 */
typedef uint64_t ShitGameObject;

/* 不透明组件句柄。0 = 无效。
 * 值等于引擎内部的 `Component::getUuid()`（组件持久 ID）——那是本项目
 * 已有的、随 `.scene` 落盘的稳定身份，直接复用而不是新造一层。 */
typedef uint64_t ShitComponent;

#define SHIT_INVALID_HANDLE ((uint64_t)0)

/* ══════════════════════════════════════════════════════════════════════════
 * 值类型（布局必须与 C++ 侧逐字节一致）
 * ══════════════════════════════════════════════════════════════════════════ */

/** 二维向量。布局对齐 `Shit::Vector2` = `glm::vec2`：两个 float，共 8 字节。 */
typedef struct ShitVector2 {
    float x;
    float y;
} ShitVector2;

/** RGBA 颜色。布局对齐 `Shit::Color`：4 个 uint8，共 4 字节。
 *
 *  **注意不是** `glm::vec4`（16 字节浮点）。这是本项目最容易搞错的一处：
 *  引擎的 `Color` 是给 UI 着色用的 8 位通道结构。 */
typedef struct ShitColor {
    uint8_t red;
    uint8_t green;
    uint8_t blue;
    uint8_t alpha;
} ShitColor;

/** 矩形。布局对齐 `Shit::Rect`：x/y/w/h 四个 float，共 16 字节。 */
typedef struct ShitRect {
    float x;
    float y;
    float w;
    float h;
} ShitRect;

/* ══════════════════════════════════════════════════════════════════════════
 * 枚举（数值是跨语言二进制契约，不可重排）
 * ══════════════════════════════════════════════════════════════════════════ */

/** 日志等级。数值必须与 spdlog 等级、托管侧 `ScriptLogLevel` 完全一致：
 *  `Trace=0 … Critical=5`。改动这里的数字等于让脚本日志整体错档。 */
typedef enum ShitLogLevel {
    SHIT_LOG_LEVEL_TRACE    = 0,
    SHIT_LOG_LEVEL_DEBUG    = 1,
    SHIT_LOG_LEVEL_INFO     = 2,
    SHIT_LOG_LEVEL_WARN     = 3,
    SHIT_LOG_LEVEL_ERROR    = 4,
    SHIT_LOG_LEVEL_CRITICAL = 5
} ShitLogLevel;

/** 刚体类型。数值对齐 `Shit::RigidBody2D::Type`。 */
typedef enum ShitBodyType2D {
    SHIT_BODY_TYPE_STATIC    = 0, /**< 不受力、不可移动（默认） */
    SHIT_BODY_TYPE_KINEMATIC = 1, /**< 用户控制位置，可与 Dynamic 碰撞 */
    SHIT_BODY_TYPE_DYNAMIC   = 2  /**< 受重力/力/碰撞影响 */
} ShitBodyType2D;

/* ══════════════════════════════════════════════════════════════════════════
 * 字符串约定
 *
 * 所有"引擎 → 调用方"的字符串都走**调用方缓冲区**，引擎从不返回需要
 * 释放的指针。理由：跨 DLL/跨运行时释放内存必须保证分配器一致，而这
 * 在 C# 的 GC 堆和 C++ 的 CRT 堆之间根本不成立（"谁分配谁释放"是唯一
 * 安全的规则，所以干脆让引擎不分配）。
 *
 * 带 `(char* buffer, uint32_t capacity)` 参数的函数统一遵循：
 *
 *   1. `buffer == NULL` 或 `capacity == 0` 是**合法**调用，仅查询所需长度；
 *   2. 返回值 = 完整内容在 UTF-8 下的**字节数（不含结尾 NUL）**；
 *   3. 容量不足时不报错：写入 `capacity - 1` 字节、末尾补 NUL、
 *      并且**在 UTF-8 码点边界截断**（绝不切半个汉字——本项目的对象名
 *      大量是中文，"截断出半个字符"会让编辑器显示成乱码方块）；
 *   4. 目标不存在/句柄失效 → 返回 0，且 capacity > 0 时 `buffer[0] = '\0'`。
 *
 * 典型调用（两趟协议）：
 *
 *     uint32_t need = api->GameObject_GetName(go, NULL, 0);
 *     char* buf = (char*)malloc(need + 1);
 *     api->GameObject_GetName(go, buf, need + 1);
 *
 * 输入字符串（`const char*` 参数）一律视为 UTF-8、以 NUL 结尾、**被立即
 * 拷贝**（引擎不保留调用方指针）。
 * ══════════════════════════════════════════════════════════════════════════ */

/* ══════════════════════════════════════════════════════════════════════════
 * 函数指针表
 * ══════════════════════════════════════════════════════════════════════════ */

/**
 * 引擎函数表。
 *
 * 成员命名规则：`<组>_<动作>`，组名与引擎里的类/概念同名。调用方写法：
 *
 *     ShitVector2 p = api->Transform_GetPosition(go);
 *
 * **所有成员都非 NULL**（引擎保证填满自己声明的那一份 structSize）。
 * 调用方仍应按 `structSize` 判断成员是否存在——那是给"旧调用方 + 新引擎"
 * 和"新调用方 + 旧引擎"两个方向的兼容用的。
 */
typedef struct ShitApiTable {
    /** 引擎构建本表时的 `sizeof(ShitApiTable)`。调用方拿它和自己的
     *  `sizeof` 取较小值，就是"双方都认识的字段边界"。 */
    uint32_t structSize;

    /** 引擎的 `SHIT_CAPI_ABI_VERSION`。不等于调用方的值时，调用方应
     *  拒绝使用这张表（或至少降级到 structSize 交集内的函数）。 */
    uint32_t abiVersion;

    /* ──────────────────────────────────────────────────────────────────
     * 日志：调用方 → 引擎
     *
     * 脚本/宿主的日志必须和引擎日志进**同一个 sink**，否则编辑器的日志
     * 面板看不到脚本输出——那是 Unity 用户最常抱怨的一类体验问题。
     * 因此这里走引擎的 **client logger**（`Shit::Log`），不是 core logger。
     * ────────────────────────────────────────────────────────────────── */

    /** 写一条日志。`utf8Message` 为 NUL 结尾 UTF-8；`level` 越界按 INFO 处理。 */
    void (SHIT_CALL *Log_Write)(int32_t level, const char* utf8Message);

    /* ──────────────────────────────────────────────────────────────────
     * 时间
     * ────────────────────────────────────────────────────────────────── */

    /** 上一帧耗时（秒）。语义与 C++ `Time::GetDeltaTime()` 一致（已钳制在 0.1s 内）。 */
    float    (SHIT_CALL *Time_GetDeltaTime)(void);

    /** 引擎启动至今的总时长（秒）。 */
    double   (SHIT_CALL *Time_GetTotalTime)(void);

    /** 目标帧率上限（0 = 不限）。 */
    int32_t  (SHIT_CALL *Time_GetTargetFps)(void);

    /** 设帧率上限（0 = 不限）。 */
    void     (SHIT_CALL *Time_SetTargetFps)(int32_t fps);

    /* ──────────────────────────────────────────────────────────────────
     * 输入：键盘 / 鼠标（三态）
     *
     * 命名与 C++ `Shit::Input` **完全一致**：
     *   Down     = 刚按下（仅一帧）
     *   Pressed  = 持续按住
     *   Released = 刚松开（仅一帧）
     *
     * 注意这与 Unity 相反（Unity 的 GetKeyDown = 刚按下、GetKey = 按住）。
     * 两边用词一致比跟 Unity 一致更重要：脚本作者从 C++ 切过来时不该
     * 重新记一套语义。KeyCode 数值 = SDL3 scancode。
     * ────────────────────────────────────────────────────────────────── */

    ShitBool (SHIT_CALL *Input_IsKeyDown)(int32_t keyCode);
    ShitBool (SHIT_CALL *Input_IsKeyPressed)(int32_t keyCode);
    ShitBool (SHIT_CALL *Input_IsKeyReleased)(int32_t keyCode);

    ShitBool (SHIT_CALL *Input_IsMouseButtonDown)(int32_t mouseButton);
    ShitBool (SHIT_CALL *Input_IsMouseButtonPressed)(int32_t mouseButton);
    ShitBool (SHIT_CALL *Input_IsMouseButtonReleased)(int32_t mouseButton);

    /** 鼠标位置（逻辑坐标，已按 letterbox 从窗口坐标换算）。 */
    ShitVector2 (SHIT_CALL *Input_GetMousePosition)(void);

    /** 本帧滚轮增量。 */
    ShitVector2 (SHIT_CALL *Input_GetMouseScroll)(void);

    /* 动作映射（项目输入映射里配置的动作名）。名字未配置返回 false，不报错。 */
    ShitBool (SHIT_CALL *Input_IsActionDown)(const char* action);
    ShitBool (SHIT_CALL *Input_IsActionPressed)(const char* action);
    ShitBool (SHIT_CALL *Input_IsActionReleased)(const char* action);

    /** 轴值（-1 / 0 / 1）。轴名未配置返回 0。 */
    float    (SHIT_CALL *Input_GetAxis)(const char* axis);

    /* ──────────────────────────────────────────────────────────────────
     * 场景
     *
     * 全部作用于**当前活跃场景**（`SceneManager::GetCurrentScene()`）。
     * 没有场景时：查询返回 0/中性值，创建返回 0。
     * ────────────────────────────────────────────────────────────────── */

    /** 当前场景名（写入调用方缓冲区，返回完整长度）。 */
    int32_t (SHIT_CALL *Scene_GetName)(char* buffer, uint32_t capacity);

    /** 场景结构代数：任何对象/组件增删、改名、改父、改启用态都会递增。 */
    uint64_t (SHIT_CALL *Scene_GetGeneration)(void);

    /**
     * 枚举当前场景的全部对象句柄（含"运行态已创建但本帧尚未并入正式容器"的延迟对象）。
     *
     * 语义与字符串输出函数同一套两趟协议：
     *   - `buffer == NULL` 或 `capacity == 0` → 仅查询总数；
     *   - 返回值为**总数**（可能大于 capacity）；
     *   - 只写入前 `capacity` 个，**不做部分元素截断**（句柄是定长值，没有
     *     "半个元素"的问题，越界就不会被写）。
     *
     * 为什么是"一次性填调用方缓冲区"而不是 `Count` + `At(index)`：
     * 后者在每次 `At` 里都要重新定位第 index 个对象，全量枚举退化成 O(n²)。
     * 对象数上千的场景（刷图游戏很常见）每帧枚举一次就是实打实的卡顿。
     *
     * 为什么这个形状顺便解决了"边遍历边删"：缓冲区是**快照**。调用方拿到
     * 一组句柄之后，即使循环体里销毁了其中某个对象，也只会让那个句柄变成
     * 失效（后续调用返回中性值），不会踩到迭代器失效——那种写法在本项目的
     * C++ 侧崩过多次（见 AGENTS.md）。
     *
     * 顺序：按对象创建顺序（即句柄升序），跨调用稳定。
     */
    int32_t (SHIT_CALL *Scene_GetGameObjects)(ShitGameObject* buffer, uint32_t capacity);

    /** 按名查找对象；找不到返回 0。同名多个时返回**创建最早**的那个。 */
    ShitGameObject (SHIT_CALL *Scene_FindGameObject)(const char* name);

    /** 创建对象；失败返回 0。创建即属于场景（立即入容器并触发组件 onAttach），运行态与编辑态一致。 */
    ShitGameObject (SHIT_CALL *Scene_CreateGameObject)(const char* name);

    /** 从 `.scene` 文件加载并替换当前场景。成功返回非 0。 */
    ShitBool (SHIT_CALL *Scene_LoadFromFile)(const char* utf8Path);

    /* ── 场景系统（对应 C++ `Scene::registerSystem(name)` 一族）─────────
     * 返回的是系统**类型名**，不是句柄：系统由场景拥有、生命周期跟随场景，
     * 且系统没有持久身份，给它造句柄只会得到一个永远不失效的假句柄。 */

    /**
     * 枚举已注册系统的类型名（顺序 = 优先级顺序，即执行顺序）。
     *
     * 名字是不定长字符串，所以这里只能走"逐条按需取"的两趟协议：
     *   `Scene_GetSystemCount()` → 循环 `Scene_GetSystemNameAt(i, buf, cap)`。
     * 系统数量是个位数（内置 3 个，插件通常再加 1~2 个），O(n²) 在这里
     * 不构成问题；对象枚举则不同（见 `Scene_GetGameObjects` 的说明）。
     */
    int32_t (SHIT_CALL *Scene_GetSystemCount)(void);
    /** 第 index 个系统的类型名；越界或查询失败返回 0。 */
    int32_t (SHIT_CALL *Scene_GetSystemNameAt)(int32_t index, char* buffer, uint32_t capacity);
    /** 按类型名注册系统（幂等）。成功返回非 0。 */
    ShitBool (SHIT_CALL *Scene_RegisterSystem)(const char* typeName);
    /** 按类型名延迟移除系统。 */
    void     (SHIT_CALL *Scene_UnregisterSystem)(const char* typeName);
    /** 调整系统优先级（下一帧生效）。 */
    void     (SHIT_CALL *Scene_SetSystemPriority)(const char* typeName, int32_t priority);

    /* ──────────────────────────────────────────────────────────────────
     * GameObject
     *
     * 全部函数对失效句柄是**静默 no-op / 中性值**，绝不崩溃、绝不抛。
     * 这是托管侧"句柄永不悬垂"契约的服务端一半。
     * ────────────────────────────────────────────────────────────────── */

    /** 对象是否仍然存活。已标记销毁但引擎尚未清理时**仍返回真**（与 C++ 语义一致）。 */
    ShitBool (SHIT_CALL *GameObject_IsAlive)(ShitGameObject self);

    int32_t  (SHIT_CALL *GameObject_GetName)(ShitGameObject self, char* buffer, uint32_t capacity);
    void     (SHIT_CALL *GameObject_SetName)(ShitGameObject self, const char* utf8Name);

    int32_t  (SHIT_CALL *GameObject_GetTag)(ShitGameObject self, char* buffer, uint32_t capacity);
    void     (SHIT_CALL *GameObject_SetTag)(ShitGameObject self, const char* utf8Tag);

    /** 自身启用标志（不含父链）。 */
    ShitBool (SHIT_CALL *GameObject_IsActive)(ShitGameObject self);
    /** 设自身启用标志（Unity 语义：父失活子随失活）。 */
    void     (SHIT_CALL *GameObject_SetActive)(ShitGameObject self, ShitBool active);

    /** 层级生效状态（自身与所有祖先都启用）。 */
    ShitBool (SHIT_CALL *GameObject_IsActiveInHierarchy)(ShitGameObject self);

    /** 标记销毁（帧末由引擎统一清理）。级联标记所有子物体。 */
    void     (SHIT_CALL *GameObject_Destroy)(ShitGameObject self);

    ShitGameObject (SHIT_CALL *GameObject_GetParent)(ShitGameObject self);
    /** 设父物体（0 = 解除父子关系）。跨场景/成环会被拒绝并打 WARN。 */
    void     (SHIT_CALL *GameObject_SetParent)(ShitGameObject self, ShitGameObject parent);

    /**
     * 枚举子物体句柄（两趟协议，同 `Scene_GetGameObjects`：查询总数 / 填缓冲区，返回总数）。
     *
     * **顺序按 `m_children` 的向量序**，也就是添加顺序，跨调用稳定——
     * 与 `Scene_GetGameObjects` 的句柄升序不同。这里不排序是刻意的：
     * 场景树面板要显示"添加顺序"，那也是 `setParent` 保持的顺序；
     * 按 ID 排会让每次重新挂父都看起来像"子物体跳到了别处"。
     */
    int32_t (SHIT_CALL *GameObject_GetChildren)(ShitGameObject self, ShitGameObject* buffer, uint32_t capacity);

    /* ──────────────────────────────────────────────────────────────────
     * 组件（按**类型名**寻址，不按类型 ID）
     *
     * 用类型名而不是 typeId 作为参数，是因为跨语言时名字可读、可写进配置、
     * 可在日志里看懂；typeId 是引擎内部身份，调用方拿它当参数只会写死魔数。
     * 名字解析走 `TypeRegistry::Get`（限定名优先、裸名兜底），
     * 因此 `"TransformComponent"` 与 `"Shit::TransformComponent"` 都能命中。
     * ────────────────────────────────────────────────────────────────── */

    /** 取组件句柄；不存在返回 0。 */
    ShitComponent (SHIT_CALL *GameObject_GetComponent)(ShitGameObject self, const char* typeName);

    /** 添加组件并返回句柄；已存在同类型时返回已有的；失败（类型未注册/抽象）返回 0。 */
    ShitComponent (SHIT_CALL *GameObject_AddComponent)(ShitGameObject self, const char* typeName);

    /** 移除组件。成功返回非 0。 */
    ShitBool (SHIT_CALL *GameObject_RemoveComponent)(ShitGameObject self, const char* typeName);

    ShitBool (SHIT_CALL *GameObject_HasComponent)(ShitGameObject self, const char* typeName);

    /**
     * 枚举对象上的全部组件句柄（两趟协议，同 `Scene_GetGameObjects`）。
     *
     * **顺序按稳定类型 ID 升序**（≈ 类型注册顺序），绝不是 `unordered_map` 的
     * 遍历序——那个顺序会随 rehash 变化，取下标会得到随机结果。
     * 排序在这里是必须的：调用方按"第 i 个组件"缓存索引时（编辑器检查器就
     * 这么干），不稳定的顺序会让每次刷新都重新绑定一遍控件。
     */
    int32_t (SHIT_CALL *GameObject_GetComponents)(ShitGameObject self, ShitComponent* buffer, uint32_t capacity);

    /** 组件是否存活（所属对象未销毁、组件未被移除）。 */
    ShitBool (SHIT_CALL *Component_IsAlive)(ShitComponent self);

    /** 组件类型名（写入调用方缓冲区）。 */
    int32_t  (SHIT_CALL *Component_GetTypeName)(ShitComponent self, char* buffer, uint32_t capacity);

    /** 组件稳定类型 ID（跨语言身份，`0` = 未挂载）。 */
    uint32_t (SHIT_CALL *Component_GetTypeId)(ShitComponent self);

    /** 组件所属对象句柄；无效返回 0。 */
    ShitGameObject (SHIT_CALL *Component_GetOwner)(ShitComponent self);

    /* ──────────────────────────────────────────────────────────────────
     * Transform（按 GameObject 寻址，因为"对象的变换"是本项目的默认前提：
     * `SceneSerializer` 保证每个对象都有 TransformComponent）
     *
     * 旋转是**角度制**（度），与 C++ `TransformComponent::getRotation()` 一致。
     * ────────────────────────────────────────────────────────────────── */

    ShitVector2 (SHIT_CALL *Transform_GetPosition)(ShitGameObject self);
    void        (SHIT_CALL *Transform_SetPosition)(ShitGameObject self, ShitVector2 position);

    ShitVector2 (SHIT_CALL *Transform_GetScale)(ShitGameObject self);
    void        (SHIT_CALL *Transform_SetScale)(ShitGameObject self, ShitVector2 scale);

    float       (SHIT_CALL *Transform_GetRotation)(ShitGameObject self);
    void        (SHIT_CALL *Transform_SetRotation)(ShitGameObject self, float degrees);

    /* ──────────────────────────────────────────────────────────────────
     * Renderer（`RendererComponent` 基类字段：所有渲染组件共有）
     * ────────────────────────────────────────────────────────────────── */

    /** 渲染层级，值越大越靠上。非渲染组件返回 0 / no-op。 */
    int32_t  (SHIT_CALL *Renderer_GetZIndex)(ShitComponent self);
    void     (SHIT_CALL *Renderer_SetZIndex)(ShitComponent self, int32_t zIndex);

    ShitBool (SHIT_CALL *Renderer_IsVisible)(ShitComponent self);
    void     (SHIT_CALL *Renderer_SetVisible)(ShitComponent self, ShitBool visible);

    /* ──────────────────────────────────────────────────────────────────
     * SpriteRenderer
     * ────────────────────────────────────────────────────────────────── */

    /** 纹理路径（项目内相对路径）。 */
    int32_t (SHIT_CALL *Sprite_GetTexturePath)(ShitComponent self, char* buffer, uint32_t capacity);
    /** 设纹理路径并**立即尝试加载**（失败打 WARN，路径仍会被记住）。 */
    void    (SHIT_CALL *Sprite_SetTexturePath)(ShitComponent self, const char* utf8Path);

    /** 是否水平翻转。 */
    ShitBool (SHIT_CALL *Sprite_IsFlipped)(ShitComponent self);
    void     (SHIT_CALL *Sprite_SetFlipped)(ShitComponent self, ShitBool flipped);

    /* ──────────────────────────────────────────────────────────────────
     * AudioSource（`Behavior` 派生：由 BehaviorSystem 驱动）
     * ────────────────────────────────────────────────────────────────── */

    int32_t  (SHIT_CALL *AudioSource_GetAudioPath)(ShitComponent self, char* buffer, uint32_t capacity);
    void     (SHIT_CALL *AudioSource_SetAudioPath)(ShitComponent self, const char* utf8Path);

    void     (SHIT_CALL *AudioSource_Play)(ShitComponent self);
    void     (SHIT_CALL *AudioSource_Stop)(ShitComponent self);
    void     (SHIT_CALL *AudioSource_Pause)(ShitComponent self);

    /** 音量 0~1。 */
    float    (SHIT_CALL *AudioSource_GetVolume)(ShitComponent self);
    void     (SHIT_CALL *AudioSource_SetVolume)(ShitComponent self, float volume);

    ShitBool (SHIT_CALL *AudioSource_IsLoop)(ShitComponent self);
    void     (SHIT_CALL *AudioSource_SetLoop)(ShitComponent self, ShitBool loop);

    /* ──────────────────────────────────────────────────────────────────
     * RigidBody2D —— 物理**查询与驱动**（阶段 2.3）
     *
     * 碰撞事件不在这张表里（见末尾"刻意不做的部分"）。
     * ────────────────────────────────────────────────────────────────── */

    /** 物理体是否已创建（组件顺序不定时可能为假，物理 API 调用前会自愈补建）。 */
    ShitBool (SHIT_CALL *RigidBody_HasValidBody)(ShitComponent self);

    int32_t  (SHIT_CALL *RigidBody_GetBodyType)(ShitComponent self);
    void     (SHIT_CALL *RigidBody_SetBodyType)(ShitComponent self, int32_t bodyType);

    float    (SHIT_CALL *RigidBody_GetGravityScale)(ShitComponent self);
    void     (SHIT_CALL *RigidBody_SetGravityScale)(ShitComponent self, float scale);

    float    (SHIT_CALL *RigidBody_GetLinearDamping)(ShitComponent self);
    void     (SHIT_CALL *RigidBody_SetLinearDamping)(ShitComponent self, float damping);

    ShitBool (SHIT_CALL *RigidBody_IsFixedRotation)(ShitComponent self);
    void     (SHIT_CALL *RigidBody_SetFixedRotation)(ShitComponent self, ShitBool fixed);

    ShitVector2 (SHIT_CALL *RigidBody_GetLinearVelocity)(ShitComponent self);
    void        (SHIT_CALL *RigidBody_SetLinearVelocity)(ShitComponent self, ShitVector2 velocity);

    void     (SHIT_CALL *RigidBody_ApplyForce)(ShitComponent self, ShitVector2 force, ShitBool wake);
    void     (SHIT_CALL *RigidBody_ApplyForceToCenter)(ShitComponent self, ShitVector2 force, ShitBool wake);
    void     (SHIT_CALL *RigidBody_ApplyImpulse)(ShitComponent self, ShitVector2 impulse, ShitBool wake);

    /** 传送（直接驱动 Box2D 刚体；下一帧物理回写 Transform）。角度制。 */
    void     (SHIT_CALL *RigidBody_SetTransform)(ShitComponent self, ShitVector2 position, float rotationDegrees);

    /* ──────────────────────────────────────────────────────────────────
     * 资源路径（阶段 2.3）
     * ────────────────────────────────────────────────────────────────── */

    /** 设资产根目录（空串清除）。编辑器打开项目时指向项目根。 */
    void     (SHIT_CALL *Resource_SetAssetRoot)(const char* utf8Root);
    int32_t  (SHIT_CALL *Resource_GetAssetRoot)(char* buffer, uint32_t capacity);

    /**
     * 解析资产路径：绝对路径原样返回；相对路径先试资产根（存在才用），
     * 否则按进程 cwd 语义原样返回。写入调用方缓冲区。
     *
     * 为什么需要它：脚本里写的 `"player.png"` 在编辑器和导出包里的解析
     * 基准不同，若脚本自己拼路径，两处行为必然不一致。
     */
    int32_t  (SHIT_CALL *Resource_ResolvePath)(const char* utf8Path, char* buffer, uint32_t capacity);

    /* ──────────────────────────────────────────────────────────────────
     * 反射字段 / 属性通用访问（C# 包装类用）
     *
     * 值统一是 JSON 文本，形状与 `FieldCodec` / `.scene` 落盘逐 kind 一致：
     *   标量 → 数字 / 布尔 / 字符串；Vector2 → [x,y]；Color → [r,g,b,a]；
     *   Rect → [x,y,w,h]；枚举 → 整数；ComponentRef → 组件 UUID 数字；
     *   容器 → JSON 数组；聚合体 → JSON 对象。
     *
     * 为什么放在 C ABI：C# 包装类需要读写引擎内建组件的属性（Camera 的 zoom、
     * RigidBody2D 刚体参数等）。与其为每个组件逐个追加专用函数，不如复用已经
     * 被 `.scene` 往返验证过的 `FieldCodec`——形状只有一份真相，新组件天然可用。
     * 仍然不暴露 `Shit::FieldValue` 联合体（跨语言布局噩梦），只传 JSON 文本。
     * ────────────────────────────────────────────────────────────────── */

    /** 读组件反射字段；成功返回 JSON 文本（两趟协议），失败返回 0 */
    int32_t (SHIT_CALL *Component_GetFieldJson)(ShitComponent self, const char* fieldName,
                                                char* buffer, uint32_t capacity);
    /** 写组件反射字段；成功后调用 `onFieldChanged(fieldName)` 同步运行时状态 */
    ShitBool (SHIT_CALL *Component_SetFieldJson)(ShitComponent self, const char* fieldName,
                                                 const char* jsonText);
    /** 读组件反射属性（SHIT_PROPERTY getter/setter 对）；成功返回 JSON 文本 */
    int32_t (SHIT_CALL *Component_GetPropertyJson)(ShitComponent self, const char* propertyName,
                                                   char* buffer, uint32_t capacity);
    /** 写组件反射属性；成功后调用 `onFieldChanged(propertyName)` */
    ShitBool (SHIT_CALL *Component_SetPropertyJson)(ShitComponent self, const char* propertyName,
                                                    const char* jsonText);

    /* ──────────────────────────────────────────────────────────────────
     * Prefab 实例化（`.prefab` 资产路径 → 新 GameObject 句柄）
     * name 为 NULL/空串时沿用 Prefab 里的根名（重名自动去重由编辑器的
     * Prefab 逻辑负责；运行时直接实例化）
     * ────────────────────────────────────────────────────────────────── */
    ShitGameObject (SHIT_CALL *Scene_InstantiatePrefab)(const char* utf8Path, const char* utf8Name);

    /* ──────────────────────────────────────────────────────────────────
     * Animator 状态机（Behavior 派生组件，按组件句柄寻址）
     * ────────────────────────────────────────────────────────────────── */
    void     (SHIT_CALL *Animator_SetFloat)(ShitComponent self, const char* name, float value);
    void     (SHIT_CALL *Animator_SetBool)(ShitComponent self, const char* name, ShitBool value);
    void     (SHIT_CALL *Animator_SetTrigger)(ShitComponent self, const char* name);
    int32_t  (SHIT_CALL *Animator_GetStateCount)(ShitComponent self);
    int32_t  (SHIT_CALL *Animator_GetCurrentStateIndex)(ShitComponent self);
    int32_t  (SHIT_CALL *Animator_GetCurrentStateName)(ShitComponent self, char* buffer, uint32_t capacity);
    void     (SHIT_CALL *Animator_SetCurrentState)(ShitComponent self, int32_t index);

    /* ──────────────────────────────────────────────────────────────────
     * AnimationComponent 播放控制
     * ────────────────────────────────────────────────────────────────── */
    ShitBool (SHIT_CALL *Animation_Play)(ShitComponent self, const char* clipName);
    void     (SHIT_CALL *Animation_Stop)(ShitComponent self);
    void     (SHIT_CALL *Animation_Pause)(ShitComponent self);
    void     (SHIT_CALL *Animation_Resume)(ShitComponent self);
    ShitBool (SHIT_CALL *Animation_IsPlaying)(ShitComponent self);
    int32_t  (SHIT_CALL *Animation_GetCurrentName)(ShitComponent self, char* buffer, uint32_t capacity);

    /* ──────────────────────────────────────────────────────────────────
     * Camera 坐标转换
     * ────────────────────────────────────────────────────────────────── */
    ShitVector2 (SHIT_CALL *Camera_WorldToScreen)(ShitComponent self, ShitVector2 worldPosition);
    ShitVector2 (SHIT_CALL *Camera_ScreenToWorld)(ShitComponent self, ShitVector2 screenPosition);

    /* ──────────────────────────────────────────────────────────────────
     * 以下为未来扩展预留（追加在这里，绝不插到上面）
     * ────────────────────────────────────────────────────────────────── */
} ShitApiTable;

/* ══════════════════════════════════════════════════════════════════════════
 * 入口
 * ══════════════════════════════════════════════════════════════════════════ */

/**
 * 取函数表。
 *
 * @param requestedAbiVersion 调用方编译时用的 `SHIT_CAPI_ABI_VERSION`。
 *        引擎只做**记录性**校验（版本不同并不拒绝，因为只追加的改动是兼容的），
 *        版本不符时会打一条 INFO 说明双方版本，便于定位"某个函数指针是空的"
 *        这类问题。
 * @return 指向进程级静态表的指针（**永不释放、永不失效**）；引擎不可用时返回 NULL。
 *
 * 永远不要缓存返回值的成员到调用方自己的全局变量里再跨版本使用——
 * 表本身不变，但调用方的结构体定义可能变。
 */
SHIT_CAPI const ShitApiTable* SHIT_CALL Shit_GetApi(uint32_t requestedAbiVersion);

/**
 * 初始化反射类型表（内置标量类型 + 全部 `SHIT_REFLECT` 引擎类型）。
 *
 * **幂等**，可重复调用。仅在"宿主没有走 `Shit::Game::Init()`"时需要显式调用
 * （纯 C 宿主、单元测试）；正常 Runtime/编辑器流程里 `Game::Init()` 已经做了。
 *
 * 不调用它的后果是**静默的**：按类型名加组件会全部返回 0、`.scene` 里的
 * 组件一个都恢复不出来——因为 `TypeRegistry::Get` 查不到东西。
 *
 * 刻意不包含 `SDL_Init` / 建窗口：那会让 headless 环境（CI、纯服务端）
 * 无法使用引擎的对象模型，而这个能力恰恰是最该能脱离图形栈测试的部分。
 */
SHIT_CAPI void SHIT_CALL Shit_InitReflectionTypes(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ══════════════════════════════════════════════════════════════════════════
 * 刻意不做的部分（不是遗漏，是决定）
 *
 * 1. **不暴露 `FieldValue` 联合体 / 字段内存偏移**。字段读写走 JSON 文本
 *    （`Component_Get/SetFieldJson`、`Component_Get/SetPropertyJson`），
 *    形状复用 `FieldCodec` 与 `.scene` 的逐 kind 契约。C# 侧读写自己的
 *    `[Export]` 字段仍是纯托管操作；包装类访问引擎内建组件字段才走这条
 *    通用通道。把 17 种 `FieldKind` + 容器 + 结构化元素搬成一个跨语言
 *    `ShitValue` 联合体是刻意避免的（布局与版本漂移风险远大于收益）。
 *
 * 2. **EventBus 不跨语言。**
 *    跨语言发布/订阅需要事件类型注册 + 载荷编解码 + 生命周期/退订语义，
 *    本质是一套"跨语言消息 ABI"，属于阶段 4.x（与资产数据库同期）。
 *    当前脚本层能做到等价效果：脚本直接调组件 API 改变状态，
 *    或由宿主在引擎侧的 `EventBus` 回调里转发——两条路都不需要新 ABI。
 *    先在这里塞一个 `Publish(name, json)` 会发明一套与引擎 `EventBus`
 *    **并行**的事件模型，然后两套长期共存（`ARCHITECTURE_ROADMAP.md`
 *    §7 明确列为"不要做的事"）。
 *
 * 3. **不暴露 `Component*` / `GameObject*` 指针。**
 *    指针会被分配器复用，一旦当成句柄就会静默串身份。句柄必须单调递增、
 *    永不复用（见文件头约束 3）。
 *
 * 4. **不暴露"引擎分配、调用方释放"的任何内存。**
 *    跨 CRT 释放是崩溃级错误。所有输出走调用方缓冲区或按值返回。
 * ══════════════════════════════════════════════════════════════════════════ */
