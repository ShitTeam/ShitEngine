#pragma once
/* ══════════════════════════════════════════════════════════════════════════
 * ShitEngine 脚本宿主反向 ABI —— 阶段 3.1/3.2
 *
 * ┌─ 这个文件是什么 ────────────────────────────────────────────────────────┐
 * │ `ShitApi.h` 是「引擎 → 调用方」的函数表（C 宿主 / C# 都从它取引擎能力）。│
 * │ 本文件是**反向**的那一张：引擎持有的、由 `ShitScriptHost.dll` 实现的     │
 * │ 函数表 —— 引擎靠它驱动托管脚本。                                    │
 * │                                                                    │
 * │ 两张表合起来才是完整的跨语言契约：                                  │
 * │                                                                    │
 * │     ShitApiTable      ：引擎能力 → 托管侧（GetName / SetPosition…）  │
 * │     ShitScriptHostApi ：托管脚本 → 引擎侧（建实例 / 调钩子 / 读写字段）│
 * │                                                                    │
 * │ 与 `ShitApi.h` 一样：**纯 C11**，零 C++ 头、零 `namespace`、零 `std::`。│
 * │ `Tests/capi_smoke.c` 同样的方式验证它（C 编译器直接编译）。          │
 * └────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 为什么是「反向表」而不是让引擎直接引用托管侧的头 ────────────────────┐
 * │ 引擎（`ShitEngine.dll`）绝不能 `#include` 任何托管相关的东西：        │
 * │   - 引擎必须能在**完全没有 .NET** 的机器上编译和运行（CI 四平台、     │
 * │     纯 C++ 项目、headless 单元测试）；                              │
 * │   - 反过来，托管宿主必须能在**没有引擎源码**的机器上重新构建。        │
 * │ 两张 C 表是唯一能让两边各自独立编译、运行时靠指针表缝合的形状。        │
 * │ 这也是本项目已经验证过的模式（`ShitApi.h` + `PluginManager` 的        │
 * │ 4 个导出函数），这里只是把方向补齐。                                │
 * └────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 三个硬约束（改这个文件前必须先读）──────────────────────────────────┐
 * │ 1. **只追加，不改布局**。与 `ShitApiTable` 同规矩：新函数一律追加在   │
 * │    末尾；`structSize` / `abiVersion` 必须是前两个成员。删一个成员 =   │
 * │    引擎按错误偏移读函数指针 → 调用到随机代码。                       │
 * │                                                                    │
 * │ 2. **引擎不持有托管对象引用**。托管实例在引擎眼里是一个不透明的       │
 * │    `uint64_t`（`ShitScriptInstance`），绝不把它变成 `GCHandle` /      │
 * │    `IntPtr` 暴露给 C++ 侧。句柄单调递增、永不复用（与 GameObject 句柄 │
 * │    同一条纪律），于是「脚本已卸载但组件还在」这种情况有明确否定答案，  │
 * │    而不是悬垂。                                                     │
 * │                                                                    │
 * │ 3. **字符串一律走调用方缓冲区（两趟协议）**，与 `ShitApi.h` 逐字同规矩。│
 * │    托管侧的 GC 堆与 C++ 的 CRT 堆之间"谁分配谁释放"不成立，因此       │
 * │    **任何方向都不允许一方分配、另一方释放**。                        │
 * └────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 类型描述符与字段值为什么走 JSON，而不是又设计一个跨语言结构体 ────────┐
 * │ 引擎内部有 `FieldValue`（17 种 `FieldKind` + 容器 + 嵌套聚合体），托管侧│
 * │ 有它自己的对等物。要在 C ABI 上把它们对上，只有两条路：              │
 * │                                                                    │
 * │   ① 设计一个跨语言 `ShitValue` 联合体；                              │
 * │   ② 走 JSON。                                                       │
 * │                                                                    │
 * │ 选 ②，理由是**它已经是本项目的序列化格式**：`.scene` 就是 JSON，      │
 * │ `FieldCodec` 已经把「FieldValue ↔ JSON」的每一种 kind 写过一遍并     │
 * │ 被测试钉住。再造一个跨语言变体类型，等于把那张已经验证过的映射表       │
 * │ 手抄第二遍 —— 而"两份实现慢慢漂移"正是 Phase 1 花整轮删掉的东西       │
 * │ （`AUDIT.md` S3/S7/S8）。JSON 这条路让托管侧只需产出与 `FieldCodec`    │
 * │ 同形的 JSON，正确性由现有测试与 `FieldCodec` 单向承担。               │
 * │                                                                    │
 * │ 代价是字段读写有 JSON 编解码开销。**这不在每帧热路径上**：钩子        │
 * │ （onUpdate 等）是纯函数调用，只有检查器回读与场景存盘走 JSON。        │
 * │ 将来真成瓶颈，正确做法是给**标量**加一组专用快速函数追加在表末尾      │
 * │ （只追加不改布局的规则让这条路一直敞着），而不是现在就为它设计        │
 * │ 一套新结构。                                                       │
 * └────────────────────────────────────────────────────────────────────┘
 *
 * 线程模型：与 `ShitApi.h` 完全相同 —— **全部函数只在主线程调用**。
 * 托管侧的 `async`/`Task` 会破坏引擎的同步单线程前提（`Scripting/` 刻意
 * 不暴露任何异步 API）。宿主入口做线程断言，非主线程调用是未定义行为。
 *
 * 消费者：`Engine/src/ShitEngine/Scripting/ScriptBridge.cpp`（引擎侧，唯一使用者）。
 * 实现者：`ShitScriptHost.dll` 内的托管宿主（阶段 3.1）。
 */

#include <stdint.h>
#include <stddef.h>

/* ── 导出宏 / 调用约定 ──
 *
 * 与 `ShitApi.h` 的 `SHIT_CAPI` / `SHIT_CALL` **刻意不同名**：这两张表分属
 * 两个 DLL（`ShitEngine.dll` 与 `ShitScriptHost.dll`），导出方向相反。
 * 共用一个宏会让"哪边是 dllexport"变成一道要靠 -D 顺序猜的题，而猜错的
 * 症状是链接期找不到符号、编译期完全正常。
 *
 *   SHIT_SCRIPT_HOST_EXPORTS 由 CGI 宿主自己的 CMakeLists 定义（构建 DLL 时）
 *   SHIT_SCRIPT_HOST_CAPI    消费方（引擎）自动变成 dllimport
 */
#ifdef _WIN32
#ifdef SHIT_SCRIPT_HOST_EXPORTS
#define SHIT_SCRIPT_HOST_CAPI __declspec(dllexport)
#else
#define SHIT_SCRIPT_HOST_CAPI __declspec(dllimport)
#endif
#define SHIT_SCRIPT_HOST_CALL __cdecl
#else
#define SHIT_SCRIPT_HOST_CAPI
#define SHIT_SCRIPT_HOST_CALL
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* ══════════════════════════════════════════════════════════════════════════
 * 版本
 * ══════════════════════════════════════════════════════════════════════════ */

/* 反向 ABI 版本。与 `SHIT_CAPI_ABI_VERSION` **独立编号**：两张表演进节奏不同
 * （引擎能力表跟着引擎走，本表跟着脚本宿主走）。只追加不需要升版本；
 * 向后不兼容改动时 +1。 */
#define SHIT_SCRIPT_HOST_ABI_VERSION 1

/* ══════════════════════════════════════════════════════════════════════════
 * 基础类型
 * ══════════════════════════════════════════════════════════════════════════ */

/* 布尔用 int32_t，理由与 `ShitApi.h` 完全相同（各 ABI 上 bool 的传参宽度
 * 与寄存器填充规则不一致；int32_t 是唯一零歧义的选择，托管侧不做任何封送）。 */
typedef int32_t ShitBool;
#ifndef SHIT_TRUE
#define SHIT_TRUE 1
#endif
#ifndef SHIT_FALSE
#define SHIT_FALSE 0
#endif

/* 托管脚本实例的不透明句柄。0 = 无效。
 * 单调递增、**永不复用**（与 ShitGameObject 同一条纪律）：
 * 若句柄会复用，一个已被销毁脚本的旧句柄就会静默指向另一份新实例，
 * 所有调用都成功但语义全错 —— 这正是 `typeId` / `uuid` 当初要解决的问题。 */
typedef uint64_t ShitScriptInstance;

/* ══════════════════════════════════════════════════════════════════════════
 * 生命周期钩子编号
 *
 * 数值是**跨语言二进制契约**，不可重排（与 `FieldKind` 同规矩）：
 * 引擎按编号调用，托管侧按编号分派。加钩子只能追加在末尾。
 *
 * 顺序刻意与 `Scripting/CONVENTIONS.md` 里那条继承链一致：
 *   onCreate → onAttach → onStart → (固定步)onFixedUpdate / (每帧)onUpdate
 *   → onDetach → onDestroy
 * 外加碰撞三态与两个"事后"钩子。这不是"随便排的编号表"：它就是文档里
 * 那条生命周期的机器可读形式。
 * ══════════════════════════════════════════════════════════════════════════ */

typedef enum ShitScriptHook {
    /* ���命周期（与 C++ Component/Behavior 虚函数一一对应） */
    SHIT_HOOK_CREATE             = 0,  /**< onCreate：实例刚建好，owner 已绑定 */
    SHIT_HOOK_ATTACH             = 1,  /**< onAttach：进入活动场景 */
    SHIT_HOOK_START              = 2,  /**< onStart：首次 update 前一次 */
    SHIT_HOOK_FIXED_UPDATE       = 3,  /**< onFixedUpdate(fixedDt)：number = fixedDt */
    SHIT_HOOK_UPDATE             = 4,  /**< onUpdate：每渲染帧 */
    SHIT_HOOK_DETACH             = 5,  /**< onDetach */
    SHIT_HOOK_DESTROY            = 6,  /**< onDestroy */

    /* 碰撞（由 PhysicsSystem2D 在物理步进后派发；other = 对方对象句柄） */
    SHIT_HOOK_COLLISION_ENTER    = 7,
    SHIT_HOOK_COLLISION_STAY     = 8,
    SHIT_HOOK_COLLISION_EXIT     = 9,

    /* 事后钩子 */
    SHIT_HOOK_AFTER_DESERIALIZE  = 10, /**< onAfterDeserialize：字段已写入 */
    SHIT_HOOK_FIELD_CHANGED      = 11  /**< onFieldChanged(text = 成员名) */
} ShitScriptHook;

/* ══════════════════════════════════════════════════════════════════════════
 * 函数表
 * ══════════════════════════════════════════════════════════════════════════ */

/**
 * 脚本宿主函数表（由 `ShitScriptHost.dll` 填满，引擎只读）。
 *
 * 成员命名规则 `Host_*` / `Script_*`：
 *   `Host_*`   —— 宿主级（类型枚举、初始化、热重载），**不带实例**
 *   `Script_*` —— 实例级，第一个参数恒为 `ShitScriptInstance`
 *
 * **所有成员都非 NULL**（宿主保证填满自己声明的那一份 structSize）。
 * 引擎仍应按 `structSize` 判断成员是否存在——那是给"新引擎 + 旧宿主"
 * 与"旧引擎 + 新宿主"两个方向的兼容用的。
 */
typedef struct ShitScriptHostApi {
    /** 宿主构建本表时的 `sizeof(ShitScriptHostApi)`。 */
    uint32_t structSize;

    /** 宿主的 `SHIT_SCRIPT_HOST_ABI_VERSION`。 */
    uint32_t abiVersion;

    /* ──────────────────────────────────────────────────────────────────
     * 宿主级
     * ────────────────────────────────────────────────────────────────── */

    /**
     * 宿主是否已就绪（CLR 已起、脚本程序集已加载、类型表已建成）。
     *
     * 引擎在调用其它任何成员前先查它：**没有它就是没起**，
     * 而不是"每个函数各返回一次失败"——后者会让排查变成逐个试错。
     */
    ShitBool (SHIT_SCRIPT_HOST_CALL *Host_IsReady)(void);

    /**
     * 已加载的可注册脚本类型数量（`ScriptBehaviour` 派生 + `[ScriptComponent]`）。
     *
     * 与 `ShitApi.h` 的枚举形状一致：总数查询与按下标取描述符分开
     * （`Scene_GetSystemCount` + `Scene_GetSystemNameAt` 同一套）。
     * 类型数量是个位数到几十，O(n²) 不构成问题；而描述符本身是不定长
     * JSON，只能一条一条取。
     */
    int32_t (SHIT_SCRIPT_HOST_CALL *Host_GetTypeCount)(void);

    /**
     * 取第 `typeIndex` 个类型的**完整描述符（JSON）**，写入调用方缓冲区。
     *
     * 返回值 = JSON 全文的字节数（不含 NUL），遵循 `ShitApi.h` 的两趟协议：
     * `buffer == NULL` 或 `capacity == 0` 时仅查询长度；容量不足时在 UTF-8
     * 码点边界截断（**截断后的 JSON 是无效的**，调用方必须按返回值判断
     * 是否拿全 —— 这与字符串截断语义不冲突，因为调用方本来就该先查长度）。
     *
     * 描述符形状见本文件末尾「类型描述符 JSON 契约」。
     * 越界或宿主未就绪 → 返回 0，且 capacity > 0 时 `buffer[0] = '\0'`。
     */
    int32_t (SHIT_SCRIPT_HOST_CALL *Host_GetTypeDescriptor)(int32_t typeIndex, char* buffer, uint32_t capacity);

    /**
     * 热重载：卸载旧脚本程序集、重新加载、重建类型表。
     *
     * @param utf8AssemblyPath 脚本程序集路径（UTF-8，NUL 结尾）；NULL = 用上次的。
     * @return 成功返回非 0。
     *
     * **调用顺序是引擎的责任**（阶段 3.5）：先销毁场景内所有 `ManagedComponent`
     * → 再调本函数 → 再按 `.scene` 快照重建。顺序错了就是 UAF：
     * 旧程序集已被卸载，而组件还持有它的 `GCHandle`。
     * 本函数只做"卸载 + 重载"，不碰场景——引擎侧的世界它看不见。
     */
    ShitBool (SHIT_SCRIPT_HOST_CALL *Host_Reload)(const char* utf8AssemblyPath);

    /** 最近一次宿主级失败的描述（UTF-8，调用方缓冲区）。成功时为 0 长度。 */
    int32_t (SHIT_SCRIPT_HOST_CALL *Host_GetLastError)(char* buffer, uint32_t capacity);

    /* ──────────────────────────────────────────────────────────────────
     * 实例级
     * ────────────────────────────────────────────────────────────────── */

    /**
     * 创建一个脚本实例。
     *
     * @param typeIndex      `Host_GetTypeDescriptor` 用过的下标。
     * @param componentUuid  引擎侧组件的持久 UUID（`Component::getUuid()`），
     *                       托管侧 `Component.Uuid` 直接用它——**不要另发一套身份**，
     *                       否则 `ComponentRef<T>` 的引用解析会两套 ID 并存。
     * @param ownerHandle    所属对象的句柄（`GameObject::getUuid()`），
     *                       托管侧 `Component.Owner` 用它。
     * @return 实例句柄；失败返回 0（失败会经 `Host_GetLastError` 说明原因）。
     *
     * **注意**：创建时组件尚未进场景的 uuid 索引，因此托管侧在这一刻
     * `Component.IsValid` 为假（`World.GetComponentOwner(uuid)` 查不到）。
     * 这是刻意的顺序（索引要等 `onCreate` 返回后由引擎建立），不要在这里
     * 让 `IsValid` 返回真——那会诱使脚本在 `OnCreate` 里访问场景。
     */
    ShitScriptInstance (SHIT_SCRIPT_HOST_CALL *Host_CreateInstance)(
        int32_t typeIndex, uint64_t componentUuid, uint64_t ownerHandle);

    /**
     * 销毁脚本实例（释放 `GCHandle`，调用 `OnDestroy`）。
     *
     * 引擎在 `ManagedComponent::onDestroy` 里调它。失效句柄是**静默 no-op**
     * （与 `ShitApi.h` 的错误约定同构：不抛、不 abort、不报错）。
     */
    void (SHIT_SCRIPT_HOST_CALL *Host_DestroyInstance)(ShitScriptInstance script);

    /**
     * 调用一个生命周期钩子。
     *
     * @param script  实例句柄。
     * @param hook    `ShitScriptHook` 编号；越界按 no-op 处理。
     * @param number  数值参数（`FIXED_UPDATE` 传 fixedDt；其余忽略）。
     * @param other   对象句柄参数（碰撞三态传对方；其余忽略，0 = 无）。
     * @param text    字符串参数（`FIELD_CHANGED` 传成员名；其余忽略，可为 NULL）。
     *
     * **托管异常绝不会穿透到这里**：托管侧所有钩子都经 `ScriptDispatcher.Invoke`
     * 包裹，异常转成带堆栈的日志（`ARCHITECTURE_ROADMAP.md` 附录「异常穿透」）。
     * 因此本函数**不需要**返回值表示成败——失败了引擎也无法补救，
     * 而要区分成败会诱使引擎去"重试脚本"，那是错的（见下）。
     *
     * 连续失败熔断也在托管侧（`ScriptDispatcher.MaxConsecutiveFailures`）：
     * 一个必崩的 `OnUpdate` 会在 3 帧内被禁用，而不是在 144 FPS 下每秒
     * 写 144 条堆栈把日志文件撑爆。**熔断判定不该由引擎做** —— 引擎看不到
     * 托管异常，它只能看到"钩子返回了"。
     */
    void (SHIT_SCRIPT_HOST_CALL *Script_Invoke)(
        ShitScriptInstance script, int32_t hook, float number, uint64_t other, const char* text);

    /**
     * 读一个 `[Export]` 成员的当前值（JSON，写入调用方缓冲区）。
     *
     * @param memberName 成员名（C# 声明名，原样匹配；见 `ExportedMember.Name`）。
     * @return JSON 字节数；成员不存在/实例失效 → 返回 0 且 `buffer[0] = '\0'`。
     *
     * 两趟协议同上。JSON 形状必须与 `Shit::FieldCodec::ToJson` 逐种 kind 一致
     * （见本文件末尾「字段值 JSON 契约」）—— 引擎侧把它喂给
     * `FieldCodec::FromJson(kind, j)` 还原成 `FieldValue`。
     */
    int32_t (SHIT_SCRIPT_HOST_CALL *Script_ReadField)(
        ShitScriptInstance script, const char* memberName, char* buffer, uint32_t capacity);

    /**
     * 写一个 `[Export]` 成员的值（输入 JSON）。
     *
     * @return 成功返回非 0。失败（成员不存在/只读/类型不符/JSON 非法）**必须
     *         保持成员原值不变**——与 C++ `FieldWriteFn` 的契约逐字相同。
     *
     * 为什么按**成员名**寻址而不是成员下标：热重载后成员表会重排，
     * 下标跨版本不稳定；而名字是 `.scene` 里的键，本来就必须稳定。
     */
    ShitBool (SHIT_SCRIPT_HOST_CALL *Script_WriteField)(
        ShitScriptInstance script, const char* memberName, const char* json);

    /**
     * 实例是否仍然有效（宿主侧还持有它）。
     *
     * 引擎侧用它做防御性判定：`ManagedComponent` 的析构与宿主卸载的顺序
     * 若被打乱，这里会返回假，于是"访问一个已卸载脚本"有明确否定答案
     * 而不是悬垂 `GCHandle`。
     */
    ShitBool (SHIT_SCRIPT_HOST_CALL *Script_IsAlive)(ShitScriptInstance script);

    /* ──────────────────────────────────────────────────────────────────
     * 以下为未来扩展预留（追加在这里，绝不插到上面）
     * ────────────────────────────────────────────────────────────────── */
} ShitScriptHostApi;

/* ══════════════════════════════════════════════════════════════════════════
 * 宿主 DLL 的导出入口
 * ══════════════════════════════════════════════════════════════════════════ */

/* `ShitScriptHost.dll` 唯一需要导出的符号（`extern "C"`，无修饰）。
 * 引擎侧 `ScriptBridge` 用 `GetProcAddress` 取它。
 *
 * 语义：
 *   1. 首次调用时**启动 CoreCLR（hostfxr）**、加载托管宿主程序集、
 *      把引擎的 `ShitApiTable`（经 `Shit_GetApi` 取得）交给托管侧；
 *   2. 返回宿主填好的函数表指针（指向 DLL 内的静态存储，**永不释放**）；
 *   3. 幂等：重复调用返回同一张表（重复初始化 CLR 会失败，这里吞掉）。
 *
 * @param requestedAbiVersion 引擎编译时用的 `SHIT_SCRIPT_HOST_ABI_VERSION`。
 *        只做记录性校验（与 `Shit_GetApi` 同策略：版本不同并不拒绝，
 *        因为只追加的改动是兼容的），不符时打 INFO 说明双方版本。
 * @return 函数表指针；宿主无法启动（无 .NET、程序集缺失）时返回 NULL。
 *
 * **返回 NULL 是完全正常的一种结果**：没有 .NET 运行时的机器上，引擎必须
 * 照常工作（纯 C++ 项目、CI 四平台、headless 测试）。因此引擎把 NULL 当作
 * "脚本功能不可用"处理，而不是初始化失败。
 */
SHIT_SCRIPT_HOST_CAPI const ShitScriptHostApi* SHIT_SCRIPT_HOST_CALL
Shit_CreateScriptHostApi(uint32_t requestedAbiVersion);

#ifdef __cplusplus
} /* extern "C" */
#endif

/* ══════════════════════════════════════════════════════════════════════════
 * 类型描述符 JSON 契约（`Host_GetTypeDescriptor` 的返回值）
 *
 * 与 `Shit::TypeInfo` 的对应关系是**一对一的**，没有额外概念：
 *
 *   {
 *     "name":          "Player",              // 裸名 = TypeRegistry 裸名索引键
 *     "qualifiedName": "MyGame.Player",       // C# 全名（TypeInfo::qualifiedName）
 *     "displayName":   "玩家",                // 检查器显示名（空 = 用 name）
 *     "category":      "",                    // Add Component 菜单分组
 *     "members": [                            // [Export] 成员，基类在前
 *       {
 *         "name":            "Speed",         // 成员名（序列化键）
 *         "kind":            6,               // FieldKind 数值（跨语言契约！）
 *         "elementKind":     0,               // 容器元素 kind（非容器时 0）
 *         "elementTypeName": "",              // 容器元素是聚合体时的裸名
 *         "refType":         "",              // ComponentRef<T> 的目标裸名
 *         "meta": {                           // FieldMeta::meta[0]（单条）
 *           "displayName":     "移动速度",
 *           "tooltip":         "",
 *           "min":             0.0,
 *           "max":             0.0,
 *           "step":            0.0,
 *           "category":        "",
 *           "readOnly":        false,
 *           "serializeAlways": false,
 *           "unit":            "px/s",
 *           "assetType":       0              // AssetType 数值（跨语言契约！）
 *         }
 *       }
 *     ]
 *   }
 *
 * 缺字段一律按默认值处理（引擎侧不因缺键报错）：热重载/版本漂移时
 * "旧描述符缺新字段"必须是降级而不是失败，与 `.scene` 的向后兼容同策略。
 *
 * 旧宿主曾额外输出 `"allowMultiple"` 键，引擎从未读取过它。按「每类型一组件」
 * 的硬约束（`GameObject.h` 类注释），这个键已从契约删除；引擎忽略未知键，
 * 因此新旧宿主混用不会失败。
 *
 * `kind` / `elementKind` / `assetType` 的数值是**跨语言二进制契约**，
 * 由 `Scripting/tests/.../CrossLanguageContractTests.cs` 逐个写死钉住。
 * C++ 侧加一个 `FieldKind` 而托管侧忘了改时那个测试会立刻红——
 * 这是唯一能拦住"静默串类型"的手段（串类型没有任何编译错误可依赖，
 * 症状是检查器显示错控件、序列化按错宽度读写）。
 * ══════════════════════════════════════════════════════════════════════════ */

/* ══════════════════════════════════════════════════════════════════════════
 * 字段值 JSON 契约（`Script_ReadField` 产出 / `Script_WriteField` 接受的形状）
 *
 * **逐 kind 必须与 `Shit::FieldCodec::ToJson` / `FromJson` 完全同形**，
 * 因为引擎侧就是把两边直接对接的。形状（按 `FieldKind` 数值）：
 *
 *   Bool(1)         true / false
 *   Int32(2)        整数
 *   Int64(3)        整数（超出 double 精确范围的 64 位整数**必须**原样输出，
 *                   不能被转成浮点——否则大 ID 会静默丢精度）
 *   UInt32(4)       整数
 *   UInt64(5)       整数（同上）
 *   Float(6)        数值
 *   Double(7)       数值
 *   String(8)       字符串
 *   Vector2(9)      [x, y]                  ← **数组，不是对象**
 *   Color(10)       [r, g, b, a]            ← 4 个 0..255 整数
 *   Rect(11)        [x, y, w, h]
 *   Enum(12)        整数（底层 int64，与 C++ `MakeEnum` 一致）
 *   ComponentRef(13) 整数（目标组件 UUID；0 = 空引用）
 *   AssetRef(14)    字符串（与 String 同形，只是语义标签）
 *   Container(15)   [ ...元素... ]          ← 元素各自按自己的 kind 编码
 *   Struct(16)      { "字段名": 值, ... }    ← 顺序 = 类型注册顺序
 *   Unknown(0)      不出现（不可编解码的成员不会出现在描述符里）
 *
 * 「Vector2 是数组不是对象」这条值得单独强调：`.scene` 里一直就是
 * `[x, y]`（`FieldCodec` 的既有约定），曾经在修 C ABI 往返测试时因为
 * 手写 `{"x":..,"y":..}` 而踩过一次"字段无法从 JSON 恢复"的坑。
 * 托管侧产出形状时必须按上表，**不要按直觉写对象形式**。
 * ══════════════════════════════════════════════════════════════════════════ */
