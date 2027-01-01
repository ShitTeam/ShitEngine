/* ══════════════════════════════════════════════════════════════════════════
 * C ABI 冒烟测试（阶段 2.4）
 *
 * ┌─ 这个文件的唯一目的 ────────────────────────────────────────────────────┐
 * │ 证明 `ShitEngine/CApi/ShitApi.h` **真的是一个 C 头文件**。              │
 * │                                                                    │
 * │ 它由 **C 编译器**编译（`-std=c11` / MSVC 的 C 模式），不是 C++。       │
 * │ 因此它不能用 `namespace`、不能有类、不能有模板、不能 `#include` 任何   │
 * │ C++ 头——只要有人往 `ShitApi.h` 里塞了一个 `std::string` 或者忘了      │
 * │ `extern "C"` 守卫，**这个文件就编不过**。                            │
 * │                                                                    │
 * │ 这是"头文件确实是 C 的"唯一自动化保证。人眼审查会漏：C++ 头里那些     │
 * │ 看起来无害的东西（`struct Foo { Foo(); };`、`bool`、默认参数、        │
 * │ `enum class`）在 C 模式下全是硬错误，而写它们的人在 C++ 环境下       │
 * │ 完全看不出问题。                                                    │
 * └──────────────────────────────────────────────────────────────────────┘
 *
 * ┌─ 为什么还要跑起来，而不只是"能编译" ──────────────────────────────────┐
 * │ 能编译只证明**语法**兼容。ABI 兼容是另一回事：`ShitVector2` 的字段    │
 * │ 顺序、`ShitBool` 的宽度、`structSize` 的值——这些错了照样能编译，     │
 * │ 但运行时会读到垃圾。所以这里还断言：                                 │
 * │   - `sizeof` 与 C++ 侧逐字节一致（8 / 4 / 16）；                     │
 * │   - `structSize` 等于本文件自己算出的 `sizeof(ShitApiTable)`；       │
 * │   - 表里**没有空槽**（任何一个 NULL 都意味着"引擎少填了这个字段"）； │
 * │   - 端到端跑一遍：建对象 → 设 Transform → 读回来 → 打日志 → 销毁。   │
 * └──────────────────────────────────────────────────────────────────────┘
 *
 * 运行前提：需要一个**已加载引擎的进程**。两种形态：
 *   1. 作为独立可执行：链 `ShitEngine`，链接期即完成动态加载；
 *   2. 由 `ShitEngineTests`（doctest）调 `capi_smoke_entry()` 复用它的
 *      `main` 与已初始化的反射表——CI 走的是这条，因为 headless 环境里
 *      不需要第二份可执行。
 * 因此本文件只提供 `capi_smoke_entry()`，**不自带 main**。
 * ══════════════════════════════════════════════════════════════════════════ */

#include <ShitEngine/CApi/ShitApi.h>

#include <stdio.h>
#include <string.h>

/* ── 断言：C 侧自己实现，不用 C++ 的 doctest（那是 C++ 头） ─────────────── */
static int g_failures = 0;
static int g_checks = 0;

static void smoke_check(int condition, const char* what) {
    ++g_checks;
    if (!condition) {
        ++g_failures;
        printf("  [FAIL] %s\n", what);
    }
}

int capi_smoke_failures(void) { return g_failures; }
int capi_smoke_checks(void) { return g_checks; }

/* ── 编译期布局断言（C11 的 _Static_assert；C++ 里叫 static_assert） ──────
 * 这几条是**跨语言二进制契约**，且是完全免费的检查：
 * 布局一旦漂移，编译期就红，不需要任何人记得跑测试。 */
_Static_assert(sizeof(ShitVector2) == 8,  "ShitVector2 必须是 2 个 float（8 字节）——对齐 glm::vec2");
_Static_assert(sizeof(ShitColor)   == 4,  "ShitColor 必须是 4 个 uint8（4 字节）——不是 glm::vec4");
_Static_assert(sizeof(ShitRect)    == 16, "ShitRect 必须是 4 个 float（16 字节）");
_Static_assert(sizeof(ShitBool)    == 4,  "ShitBool 必须是 int32_t（4 字节）——1 字节的 bool 在 Windows x64 上传参有歧义");
_Static_assert(sizeof(ShitGameObject) == 8, "ShitGameObject 必须是不透明 64 位句柄");
_Static_assert(sizeof(ShitComponent)  == 8, "ShitComponent 必须是不透明 64 位句柄");

/* 枚举数值是二进制契约：C++ 侧改了而这里没改 = 静默串类型。
 * 只在 C 侧写死数字，与 `CrossLanguageContractTests`（C# 侧）形成三方钉死。 */
_Static_assert(SHIT_LOG_LEVEL_TRACE    == 0, "日志等级 0");
_Static_assert(SHIT_LOG_LEVEL_DEBUG    == 1, "日志等级 1");
_Static_assert(SHIT_LOG_LEVEL_INFO     == 2, "日志等级 2");
_Static_assert(SHIT_LOG_LEVEL_WARN     == 3, "日志等级 3");
_Static_assert(SHIT_LOG_LEVEL_ERROR    == 4, "日志等级 4");
_Static_assert(SHIT_LOG_LEVEL_CRITICAL == 5, "日志等级 5（与 spdlog / C# ScriptLogLevel 同序）");

_Static_assert(SHIT_BODY_TYPE_STATIC    == 0, "刚体类型 0");
_Static_assert(SHIT_BODY_TYPE_KINEMATIC == 1, "刚体类型 1");
_Static_assert(SHIT_BODY_TYPE_DYNAMIC   == 2, "刚体类型 2");

_Static_assert(SHIT_INVALID_HANDLE == 0, "无效句柄必须是 0");

/* ══════════════════════════════════════════════════════════════════════════
 * 两次字符串查询协议的正确用法（顺便当作文档里的示例代码）
 * ══════════════════════════════════════════════════════════════════════════ */

/* 栈缓冲区 + 截断容忍。真实宿主（C#）会用堆分配，但 C 侧这样写最省事，
 * 也恰好顺带验证"容量不足时截断到码点边界、不越界写"。 */
#define SMOKE_NAME_BUFFER 256

/* 两趟协议的标准用法：第一趟 buffer=NULL 只查长度，第二趟才取值。
 * 注意函数指针类型必须与实际签名完全一致——C 里没有隐式转换，
 * 传错一个 `const` 都会变成编译警告（MSVC 当错误）。 */
typedef int32_t (*GetNameFn)(uint64_t, char*, uint32_t);

static void read_name_into(GetNameFn get_name, uint64_t handle,
                           char* out, uint32_t out_capacity) {
    int32_t needed = get_name(handle, NULL, 0);
    smoke_check(needed >= 0, "长度查询必须返回 >= 0");
    get_name(handle, out, out_capacity);
    out[out_capacity - 1] = '\0';   /* 兜底：即使引擎违约也不让调用方越界读 */
}

/* ══════════════════════════════════════════════════════════════════════════
 * 入口
 *
 * @param expect_scene 调用方是否保证此刻**有**当前场景。
 *
 * 为什么要把这件事变成参数而不是"就地判断有没有场景"：
 *   自适应的写法（`if (有场景) 断言A else 断言B`）看起来更省事，但它把
 *   "两种形态都被验证过"变成了"取决于跑的时候恰好是哪种"。参数化之后，
 *   调用方必须明确声明自己的前提，于是**两种形态各被验证一次**是构建时
 *   就确定的事实，而不是执行顺序的副产品。
 *
 *   这也顺带挡住一类静默退化：如果将来某个改动让"有场景"的用例其实没装
 *   上场景，`expect_scene=1` 的断言会立刻红，而不是悄悄走 else 分支然后
 *   报绿。
 * ══════════════════════════════════════════════════════════════════════════ */

int capi_smoke_entry(int expect_scene) {
    g_failures = 0;
    g_checks = 0;

    const ShitApiTable* api = Shit_GetApi(SHIT_CAPI_ABI_VERSION);
    smoke_check(api != NULL, "Shit_GetApi 必须返回非空表");
    if (!api) {
        printf("  [FAIL] 引擎不可用，冒烟测试无法继续\n");
        return 1;
    }

    /* ── 版本与尺寸 ───────────────────────────────────────────────── */
    smoke_check(api->structSize == sizeof(ShitApiTable),
                "structSize 必须等于本文件算出的 sizeof(ShitApiTable)");
    smoke_check(api->abiVersion == SHIT_CAPI_ABI_VERSION,
                "abiVersion 必须等于编译时看到的 SHIT_CAPI_ABI_VERSION");

    /* ── 表里没有空槽 ─────────────────────────────────────────────
     * 逐字段判空。任何一个是 NULL 都意味着引擎初始化时少填了一个成员——
     * 这种情况编译器不会报错（指定初始化器允许省略成员），只能靠运行时抓。 */
    smoke_check(api->Log_Write                  != NULL, "Log_Write 非空");
    smoke_check(api->Time_GetDeltaTime          != NULL, "Time_GetDeltaTime 非空");
    smoke_check(api->Time_GetTotalTime          != NULL, "Time_GetTotalTime 非空");
    smoke_check(api->Time_GetTargetFps          != NULL, "Time_GetTargetFps 非空");
    smoke_check(api->Time_SetTargetFps          != NULL, "Time_SetTargetFps 非空");
    smoke_check(api->Input_IsKeyDown            != NULL, "Input_IsKeyDown 非空");
    smoke_check(api->Input_IsKeyPressed         != NULL, "Input_IsKeyPressed 非空");
    smoke_check(api->Input_IsKeyReleased        != NULL, "Input_IsKeyReleased 非空");
    smoke_check(api->Input_GetMousePosition     != NULL, "Input_GetMousePosition 非空");
    smoke_check(api->Input_GetMouseScroll       != NULL, "Input_GetMouseScroll 非空");
    smoke_check(api->Input_IsActionDown         != NULL, "Input_IsActionDown 非空");
    smoke_check(api->Input_IsActionPressed      != NULL, "Input_IsActionPressed 非空");
    smoke_check(api->Input_IsActionReleased     != NULL, "Input_IsActionReleased 非空");
    smoke_check(api->Input_GetAxis              != NULL, "Input_GetAxis 非空");
    smoke_check(api->Scene_GetName              != NULL, "Scene_GetName 非空");
    smoke_check(api->Scene_GetGeneration        != NULL, "Scene_GetGeneration 非空");
    smoke_check(api->Scene_GetGameObjects       != NULL, "Scene_GetGameObjects 非空");
    smoke_check(api->Scene_FindGameObject       != NULL, "Scene_FindGameObject 非空");
    smoke_check(api->Scene_CreateGameObject     != NULL, "Scene_CreateGameObject 非空");
    smoke_check(api->Scene_LoadFromFile         != NULL, "Scene_LoadFromFile 非空");
    smoke_check(api->Scene_GetSystemCount       != NULL, "Scene_GetSystemCount 非空");
    smoke_check(api->Scene_GetSystemNameAt      != NULL, "Scene_GetSystemNameAt 非空");
    smoke_check(api->Scene_RegisterSystem       != NULL, "Scene_RegisterSystem 非空");
    smoke_check(api->Scene_UnregisterSystem     != NULL, "Scene_UnregisterSystem 非空");
    smoke_check(api->Scene_SetSystemPriority    != NULL, "Scene_SetSystemPriority 非空");
    smoke_check(api->GameObject_IsAlive         != NULL, "GameObject_IsAlive 非空");
    smoke_check(api->GameObject_GetName         != NULL, "GameObject_GetName 非空");
    smoke_check(api->GameObject_SetName         != NULL, "GameObject_SetName 非空");
    smoke_check(api->GameObject_GetTag          != NULL, "GameObject_GetTag 非空");
    smoke_check(api->GameObject_SetTag          != NULL, "GameObject_SetTag 非空");
    smoke_check(api->GameObject_IsActive        != NULL, "GameObject_IsActive 非空");
    smoke_check(api->GameObject_SetActive       != NULL, "GameObject_SetActive 非空");
    smoke_check(api->GameObject_IsActiveInHierarchy != NULL, "GameObject_IsActiveInHierarchy 非空");
    smoke_check(api->GameObject_Destroy         != NULL, "GameObject_Destroy 非空");
    smoke_check(api->GameObject_GetParent       != NULL, "GameObject_GetParent 非空");
    smoke_check(api->GameObject_SetParent       != NULL, "GameObject_SetParent 非空");
    smoke_check(api->GameObject_GetChildren     != NULL, "GameObject_GetChildren 非空");
    smoke_check(api->GameObject_GetComponent    != NULL, "GameObject_GetComponent 非空");
    smoke_check(api->GameObject_AddComponent    != NULL, "GameObject_AddComponent 非空");
    smoke_check(api->GameObject_RemoveComponent != NULL, "GameObject_RemoveComponent 非空");
    smoke_check(api->GameObject_HasComponent    != NULL, "GameObject_HasComponent 非空");
    smoke_check(api->GameObject_GetComponents   != NULL, "GameObject_GetComponents 非空");
    smoke_check(api->Component_IsAlive          != NULL, "Component_IsAlive 非空");
    smoke_check(api->Component_GetTypeName      != NULL, "Component_GetTypeName 非空");
    smoke_check(api->Component_GetTypeId        != NULL, "Component_GetTypeId 非空");
    smoke_check(api->Component_GetOwner         != NULL, "Component_GetOwner 非空");
    smoke_check(api->Transform_GetPosition      != NULL, "Transform_GetPosition 非空");
    smoke_check(api->Transform_SetPosition      != NULL, "Transform_SetPosition 非空");
    smoke_check(api->Transform_GetScale         != NULL, "Transform_GetScale 非空");
    smoke_check(api->Transform_SetScale         != NULL, "Transform_SetScale 非空");
    smoke_check(api->Transform_GetRotation      != NULL, "Transform_GetRotation 非空");
    smoke_check(api->Transform_SetRotation      != NULL, "Transform_SetRotation 非空");
    smoke_check(api->Renderer_GetZIndex         != NULL, "Renderer_GetZIndex 非空");
    smoke_check(api->Renderer_SetZIndex         != NULL, "Renderer_SetZIndex 非空");
    smoke_check(api->Renderer_IsVisible         != NULL, "Renderer_IsVisible 非空");
    smoke_check(api->Renderer_SetVisible        != NULL, "Renderer_SetVisible 非空");
    smoke_check(api->Sprite_GetTexturePath      != NULL, "Sprite_GetTexturePath 非空");
    smoke_check(api->Sprite_SetTexturePath      != NULL, "Sprite_SetTexturePath 非空");
    smoke_check(api->Sprite_IsFlipped           != NULL, "Sprite_IsFlipped 非空");
    smoke_check(api->Sprite_SetFlipped          != NULL, "Sprite_SetFlipped 非空");
    smoke_check(api->AudioSource_GetAudioPath   != NULL, "AudioSource_GetAudioPath 非空");
    smoke_check(api->AudioSource_SetAudioPath   != NULL, "AudioSource_SetAudioPath 非空");
    smoke_check(api->AudioSource_Play           != NULL, "AudioSource_Play 非空");
    smoke_check(api->AudioSource_Stop           != NULL, "AudioSource_Stop 非空");
    smoke_check(api->AudioSource_Pause          != NULL, "AudioSource_Pause 非空");
    smoke_check(api->AudioSource_GetVolume      != NULL, "AudioSource_GetVolume 非空");
    smoke_check(api->AudioSource_SetVolume      != NULL, "AudioSource_SetVolume 非空");
    smoke_check(api->AudioSource_IsLoop         != NULL, "AudioSource_IsLoop 非空");
    smoke_check(api->AudioSource_SetLoop        != NULL, "AudioSource_SetLoop 非空");
    smoke_check(api->RigidBody_HasValidBody     != NULL, "RigidBody_HasValidBody 非空");
    smoke_check(api->RigidBody_GetBodyType      != NULL, "RigidBody_GetBodyType 非空");
    smoke_check(api->RigidBody_SetBodyType      != NULL, "RigidBody_SetBodyType 非空");
    smoke_check(api->RigidBody_GetGravityScale  != NULL, "RigidBody_GetGravityScale 非空");
    smoke_check(api->RigidBody_SetGravityScale  != NULL, "RigidBody_SetGravityScale 非空");
    smoke_check(api->RigidBody_GetLinearDamping != NULL, "RigidBody_GetLinearDamping 非空");
    smoke_check(api->RigidBody_SetLinearDamping != NULL, "RigidBody_SetLinearDamping 非空");
    smoke_check(api->RigidBody_IsFixedRotation  != NULL, "RigidBody_IsFixedRotation 非空");
    smoke_check(api->RigidBody_SetFixedRotation != NULL, "RigidBody_SetFixedRotation 非空");
    smoke_check(api->RigidBody_GetLinearVelocity != NULL, "RigidBody_GetLinearVelocity 非空");
    smoke_check(api->RigidBody_SetLinearVelocity != NULL, "RigidBody_SetLinearVelocity 非空");
    smoke_check(api->RigidBody_ApplyForce       != NULL, "RigidBody_ApplyForce 非空");
    smoke_check(api->RigidBody_ApplyForceToCenter != NULL, "RigidBody_ApplyForceToCenter 非空");
    smoke_check(api->RigidBody_ApplyImpulse     != NULL, "RigidBody_ApplyImpulse 非空");
    smoke_check(api->RigidBody_SetTransform     != NULL, "RigidBody_SetTransform 非空");
    smoke_check(api->Resource_SetAssetRoot      != NULL, "Resource_SetAssetRoot 非空");
    smoke_check(api->Resource_GetAssetRoot      != NULL, "Resource_GetAssetRoot 非空");
    smoke_check(api->Resource_ResolvePath       != NULL, "Resource_ResolvePath 非空");
    smoke_check(api->Component_GetFieldJson     != NULL, "Component_GetFieldJson 非空");
    smoke_check(api->Component_SetFieldJson     != NULL, "Component_SetFieldJson 非空");
    smoke_check(api->Component_GetPropertyJson  != NULL, "Component_GetPropertyJson 非空");
    smoke_check(api->Component_SetPropertyJson  != NULL, "Component_SetPropertyJson 非空");
    smoke_check(api->Scene_InstantiatePrefab    != NULL, "Scene_InstantiatePrefab 非空");
    smoke_check(api->Animator_SetFloat          != NULL, "Animator_SetFloat 非空");
    smoke_check(api->Animator_SetBool           != NULL, "Animator_SetBool 非空");
    smoke_check(api->Animator_SetTrigger        != NULL, "Animator_SetTrigger 非空");
    smoke_check(api->Animator_GetStateCount     != NULL, "Animator_GetStateCount 非空");
    smoke_check(api->Animator_GetCurrentStateIndex != NULL, "Animator_GetCurrentStateIndex 非空");
    smoke_check(api->Animator_GetCurrentStateName != NULL, "Animator_GetCurrentStateName 非空");
    smoke_check(api->Animator_SetCurrentState   != NULL, "Animator_SetCurrentState 非空");
    smoke_check(api->Animation_Play             != NULL, "Animation_Play 非空");
    smoke_check(api->Animation_Stop             != NULL, "Animation_Stop 非空");
    smoke_check(api->Animation_Pause            != NULL, "Animation_Pause 非空");
    smoke_check(api->Animation_Resume           != NULL, "Animation_Resume 非空");
    smoke_check(api->Animation_IsPlaying        != NULL, "Animation_IsPlaying 非空");
    smoke_check(api->Animation_GetCurrentName   != NULL, "Animation_GetCurrentName 非空");
    smoke_check(api->Camera_WorldToScreen       != NULL, "Camera_WorldToScreen 非空");
    smoke_check(api->Camera_ScreenToWorld       != NULL, "Camera_ScreenToWorld 非空");

    /* ── 日志：调用方 → 引擎（这一步在任何场景之前，验证"无场景也能打日志"） ── */
    api->Log_Write(SHIT_LOG_LEVEL_INFO, "[capi_smoke] C ABI 冒烟测试开始（由 C 编译器编译）");

    /* 含 spdlog/fmt 占位符的消息：验证引擎侧用 "{}" 把消息当**参数**而不是
     * 格式串。若实现写成 ST_INFO(msg)，这一行会在引擎内抛 fmt 异常，
     * 异常穿过 extern "C" 就是崩溃。 */
    api->Log_Write(SHIT_LOG_LEVEL_INFO, "[capi_smoke] 占位符安全测试：{0} {} %s %d");

    /* 越界等级：契约是"按 INFO 处理"，不能崩、不能丢日志。 */
    api->Log_Write(99, "[capi_smoke] 越界日志等级应按 INFO 处理");

    /* ── 时间 ───────────────────────────────────────────────────── */
    {
        float dt = api->Time_GetDeltaTime();
        double total = api->Time_GetTotalTime();
        smoke_check(dt >= 0.0f && dt <= 0.1f, "DeltaTime 必须在 [0, 0.1]（引擎钳制上限 100ms）");
        smoke_check(total >= 0.0, "TotalTime 必须非负");

        int32_t fps = api->Time_GetTargetFps();
        smoke_check(fps >= 0, "目标帧率必须非负（0 = 不限）");

        /* 负值必须钳到 0，而不是变成 unsigned 的巨大值。 */
        api->Time_SetTargetFps(-1);
        smoke_check(api->Time_GetTargetFps() == 0, "SetTargetFps(-1) 应钳到 0（= 不限）");

        api->Time_SetTargetFps(144);
        smoke_check(api->Time_GetTargetFps() == 144, "SetTargetFps(144) 应生效");
    }

    /* ── 输入：无 SDL_Init 的环境下也必须安全（全部返回假值，不崩） ── */
    {
        smoke_check(api->Input_IsKeyDown(4) == SHIT_FALSE, "未初始化输入：IsKeyDown 应为假");
        smoke_check(api->Input_IsKeyPressed(4) == SHIT_FALSE, "未初始化输入：IsKeyPressed 应为假");
        smoke_check(api->Input_IsKeyReleased(4) == SHIT_FALSE, "未初始化输入：IsKeyReleased 应为假");
        smoke_check(api->Input_IsMouseButtonDown(1) == SHIT_FALSE, "未初始化输入：鼠标按下应为假");
        /* 越界键码：不能越界读数组（引擎侧已有范围守卫）。 */
        smoke_check(api->Input_IsKeyDown(9999) == SHIT_FALSE, "越界键码必须返回假而不是越界读");
        smoke_check(api->Input_IsKeyDown(-1) == SHIT_FALSE, "负键码必须返回假");

        ShitVector2 mouse = api->Input_GetMousePosition();
        smoke_check(mouse.x == mouse.x && mouse.y == mouse.y, "鼠标坐标不能是 NaN");

        /* NULL 名字：不能崩。 */
        smoke_check(api->Input_IsActionDown(NULL) == SHIT_FALSE, "NULL 动作名必须返回假");
        smoke_check(api->Input_GetAxis(NULL) == 0.0f, "NULL 轴名必须返回 0");
        smoke_check(api->Input_IsActionPressed("Jump") == SHIT_FALSE, "未配置动作必须返回假");
    }

    /* ── 场景查询：区分"有场景"与"无场景"两种形态 ──────────────────
     * 这两个形态都要验证，但期望值相反——所以这里由 `expect_scene` 决定
     * 断言方向，而不是靠"跑到这里时恰好有没有场景"。
     *
     * 无场景是纯 C 宿主的**启动早期**形态（初始化代码、命令行解析阶段），
     * 那时所有东西都应该"回答没有"而不是崩。有场景是正常运行形态。 */
    {
        char buffer[SMOKE_NAME_BUFFER];
        if (!expect_scene) {
            smoke_check(api->Scene_GetName(NULL, 0) == 0, "无场景：Scene_GetName 长度查询应返回 0");
            smoke_check(api->Scene_GetName(buffer, sizeof(buffer)) == 0, "无场景：Scene_GetName 应返回空");
            smoke_check(buffer[0] == '\0', "无场景：Scene_GetName 应写入空串（不是留脏数据）");
            smoke_check(api->Scene_GetGeneration() == 0, "无场景：代数应为 0");
            smoke_check(api->Scene_GetGameObjects(NULL, 0) == 0, "无场景：对象数应为 0");
            smoke_check(api->Scene_FindGameObject("nope") == SHIT_INVALID_HANDLE, "无场景：查找应返回 0");
            smoke_check(api->Scene_CreateGameObject("nope") == SHIT_INVALID_HANDLE, "无场景：创建应返回 0");
            smoke_check(api->Scene_GetSystemCount() == 0, "无场景：系统数应为 0");
            smoke_check(api->Scene_RegisterSystem("RenderSystem") == SHIT_FALSE, "无场景：注册系统应失败");
        } else {
            /* 有场景：名字非空、代数非 0、系统已注册（Scene::init 保证三个内置系统） */
            int32_t nameLen = api->Scene_GetName(buffer, sizeof(buffer));
            smoke_check(nameLen > 0, "有场景：Scene_GetName 应返回非空名字");
            smoke_check((size_t)nameLen == strlen(buffer),
                        "有场景：Scene_GetName 返回长度必须等于实际写入长度");
            smoke_check(api->Scene_GetGeneration() > 0, "有场景：代数应大于 0");
            smoke_check(api->Scene_GetSystemCount() > 0, "有场景：至少有一个已注册系统");

            /* 内置三系统必须都在（Scene::init 注册 Behavior/Render/UI） */
            int32_t systemCount = api->Scene_GetSystemCount();
            char sysName[SMOKE_NAME_BUFFER];
            int foundRender = 0;
            int i;
            for (i = 0; i < systemCount; ++i) {
                sysName[0] = '\0';
                api->Scene_GetSystemNameAt(i, sysName, sizeof(sysName));
                if (strcmp(sysName, "RenderSystem") == 0) foundRender = 1;
            }
            smoke_check(foundRender, "有场景：系统列表里必须能找到 RenderSystem");

            /* 越界下标必须安全返回空串，不能越界读 */
            sysName[0] = 'X';
            smoke_check(api->Scene_GetSystemNameAt(systemCount + 10, sysName, sizeof(sysName)) == 0,
                        "越界系统下标应返回 0 长度");
            smoke_check(sysName[0] == '\0', "越界系统下标应写入空串");

            /* 找一个名字确定存在的对象做后续往返 */
            ShitGameObject target = api->Scene_FindGameObject("SmokeTarget");
            smoke_check(target != SHIT_INVALID_HANDLE, "有场景：应能找到 .scene 里的 SmokeTarget");

            if (target != SHIT_INVALID_HANDLE) {
                /* .scene 里给的是 (1.0, 2.0)，验证反序列化确实写进了 Transform */
                ShitVector2 loaded = api->Transform_GetPosition(target);
                smoke_check(loaded.x == 1.0f && loaded.y == 2.0f,
                            "有场景：.scene 里的位置必须被反序列化到 Transform");
            }

            /* 父子关系：SmokeChild 的父是 SmokeParent */
            ShitGameObject child = api->Scene_FindGameObject("SmokeChild");
            smoke_check(child != SHIT_INVALID_HANDLE, "有场景：应能找到 SmokeChild");
            if (child != SHIT_INVALID_HANDLE) {
                ShitGameObject parent = api->GameObject_GetParent(child);
                smoke_check(parent != SHIT_INVALID_HANDLE, "有场景：SmokeChild 必须有父对象");
                if (parent != SHIT_INVALID_HANDLE) {
                    read_name_into(api->GameObject_GetName, parent, buffer, sizeof(buffer));
                    smoke_check(strcmp(buffer, "SmokeParent") == 0,
                                "有场景：SmokeChild 的父必须是 SmokeParent");

                    /* 子物体枚举：SmokeParent 恰好有一个子 */
                    ShitGameObject children[8];
                    int32_t childCount = api->GameObject_GetChildren(parent, children, 8);
                    smoke_check(childCount == 1, "有场景：SmokeParent 应恰好有 1 个子物体");
                    if (childCount == 1) {
                        smoke_check(children[0] == child, "有场景：父的子物体必须就是 SmokeChild");
                    }

                    /* 解除父子关系后必须真的断开（0 = 解除） */
                    api->GameObject_SetParent(child, SHIT_INVALID_HANDLE);
                    smoke_check(api->GameObject_GetParent(child) == SHIT_INVALID_HANDLE,
                                "SetParent(0) 必须解除父子关系");
                    /* 恢复回去，保持后续断言的前提 */
                    api->GameObject_SetParent(child, parent);
                }
            }
        }
    }

    /* ── 失效句柄：每个操作都必须是 no-op / 中性值，绝不崩 ──────────────
     * 这一段的句柄是"从来不存在"的（0xDEADBEEF），而不是"曾经存在后被销毁"
     * 的——后者在下面的"销毁后再访问"段里单独验证。两类都要覆盖：
     * 前者防解析路径未判空，后者防延迟销毁窗口内的悬垂。 */
    {
        char buffer[SMOKE_NAME_BUFFER];
        uint64_t dead = 0xDEADBEEFULL;
        smoke_check(api->GameObject_IsAlive(dead) == SHIT_FALSE, "失效句柄：IsAlive 应为假");
        smoke_check(api->GameObject_GetName(dead, buffer, sizeof(buffer)) == 0, "失效句柄：GetName 应为空");
        smoke_check(buffer[0] == '\0', "失效句柄：GetName 应写空串");
        api->GameObject_SetName(dead, "x");            /* 不能崩 */
        api->GameObject_SetActive(dead, SHIT_TRUE);    /* 不能崩 */
        api->GameObject_Destroy(dead);                 /* 不能崩 */
        smoke_check(api->GameObject_GetParent(dead) == SHIT_INVALID_HANDLE, "失效句柄：父对象应为 0");
        smoke_check(api->GameObject_GetComponent(dead, "TransformComponent") == SHIT_INVALID_HANDLE,
                    "失效句柄：组件应为 0");
        smoke_check(api->GameObject_AddComponent(dead, "TransformComponent") == SHIT_INVALID_HANDLE,
                    "失效句柄：加组件应返回 0");
        smoke_check(api->Component_IsAlive(dead) == SHIT_FALSE, "失效组件句柄：IsAlive 应为假");
        smoke_check(api->Component_GetTypeName(dead, buffer, sizeof(buffer)) == 0,
                    "失效组件句柄：类型名应为空");

        ShitVector2 p = api->Transform_GetPosition(dead);
        smoke_check(p.x == 0.0f && p.y == 0.0f, "失效句柄：位置应为零向量");
        ShitVector2 s = api->Transform_GetScale(dead);
        smoke_check(s.x == 1.0f && s.y == 1.0f, "失效句柄：缩放应为单位向量（中性值）");
        smoke_check(api->Transform_GetRotation(dead) == 0.0f, "失效句柄：旋转应为 0");
    }

    /* ── 字符串截断：不越界、不切半个字符 ─────────────────────────
     * 用一个已知长度的中文串走两趟协议。缓冲区故意给得不够。 */
    {
        /* "玩家角色" = 4 个汉字 = 12 字节 UTF-8 */
        const char* sample = "\xE7\x8E\xA9\xE5\xAE\xB6\xE8\xA7\x92\xE8\x89\xB2";
        char tiny[4];
        memset(tiny, 0x7F, sizeof(tiny));

        /* 直接验证引擎的 CopyString 行为：借 Scene_GetName 无法注入自定义串，
         * 所以这里改为验证"写满也不越界"这条契约本身——用一个一定存在的
         * 源：Resource_ResolvePath 对任意输入都会返回一个串。 */
        int32_t needed = api->Resource_ResolvePath(sample, NULL, 0);
        smoke_check(needed > 0, "ResolvePath 长度查询应返回正数");

        int32_t written_small = api->Resource_ResolvePath(sample, tiny, (uint32_t)sizeof(tiny));
        smoke_check(written_small > 0, "小缓冲区应返回完整长度（而不是写入长度）");
        smoke_check(tiny[sizeof(tiny) - 1] == '\0' || strlen(tiny) < sizeof(tiny),
                    "小缓冲区必须留下结尾 NUL，绝不越界写");
    }

    /* ── 资源路径 ───────────────────────────────────────────────── */
    {
        char buffer[SMOKE_NAME_BUFFER];
        api->Resource_SetAssetRoot("");
        int32_t len = api->Resource_GetAssetRoot(buffer, sizeof(buffer));
        smoke_check(len == 0, "空资产根应返回长度 0");

        int32_t resolved = api->Resource_ResolvePath("some/relative.png", buffer, sizeof(buffer));
        smoke_check(resolved > 0, "相对路径解析应返回非空结果");
        smoke_check(strlen(buffer) == (size_t)resolved, "ResolvePath 返回长度必须等于实际写入长度");
    }

    /* ── 快照枚举 + 选中对象的完整往返 ──────────────────────────────
     * 只在有场景时跑（无场景形态下 "对象数 > 0" 这个前提本身就不成立，
     * 而它的降级行为已经在上一段断言过了）。
     *
     * 刻意用 `Scene_FindGameObject("SmokeTarget")` 而不是 `handles[0]`
     * 来选被测对象：快照顺序虽然契约上稳定，但"第 0 个是谁"取决于场景
     * 里还有什么（.scene 加载会注入兜底相机）。用一个**指定名字**的对象
     * 让断言不依赖场景的其余内容——这也是没有场景时这一段能被整体跳过的
     * 原因：跳过的是"内容断言"，不是"ABI 形状断言"。 */
    if (expect_scene) {
        char buffer[SMOKE_NAME_BUFFER];

        int32_t count = api->Scene_GetGameObjects(NULL, 0);
        smoke_check(count > 0, "有场景：对象数应大于 0");

        /* 两趟协议：先查总数，再用调用方缓冲区一次取回（快照语义） */
        ShitGameObject handles[64];
        uint32_t capacity = (count < 64) ? (uint32_t)count : 64u;
        int32_t total = api->Scene_GetGameObjects(handles, capacity);
        smoke_check(total == count, "缓冲区容量足够时返回总数应等于查询到的总数");

        /* 缓冲区容量不足时：只能写入 capacity 个，但**返回完整总数**
         * （调用方据此知道自己截了多少） */
        ShitGameObject one[1];
        int32_t capped = api->Scene_GetGameObjects(one, 1);
        smoke_check(capped == count, "容量不足时返回值必须是完整总数");
        smoke_check(one[0] == handles[0], "容量不足时应写入前 capacity 个（顺序不变）");

        /* 快照顺序必须稳定（按句柄升序 = 创建顺序） */
        {
            int i, ordered = 1;
            for (i = 1; i < total && i < 64; ++i) {
                if (handles[i - 1] >= handles[i]) { ordered = 0; break; }
            }
            smoke_check(ordered, "快照必须按句柄升序（= 创建顺序），且无重复");
        }

        /* ── 指定对象的完整往返 ── */
        ShitGameObject target = api->Scene_FindGameObject("SmokeTarget");
        smoke_check(target != SHIT_INVALID_HANDLE, "应能按名找到 SmokeTarget");
        smoke_check(api->GameObject_IsAlive(target) == SHIT_TRUE, "找到的对象必须存活");

        read_name_into(api->GameObject_GetName, target, buffer, sizeof(buffer));
        smoke_check(strcmp(buffer, "SmokeTarget") == 0, "按名找到的对象，名字必须一致");

        /* 名字往返（含中文，顺带验证 UTF-8 存储不被破坏） */
        api->GameObject_SetName(target, "玩家\xE4\xB8\x80\xE5\x8F\xB7");
        buffer[0] = '\0';
        int32_t nameLen = api->GameObject_GetName(target, buffer, sizeof(buffer));
        smoke_check(strcmp(buffer, "玩家\xE4\xB8\x80\xE5\x8F\xB7") == 0,
                    "中文对象名必须原样往返（UTF-8 不被截断/转换）");
        smoke_check((size_t)nameLen == strlen(buffer), "名字返回长度必须等于实际字节数");

        /* 标签往返 */
        api->GameObject_SetTag(target, "enemy");
        api->GameObject_GetTag(target, buffer, sizeof(buffer));
        smoke_check(strcmp(buffer, "enemy") == 0, "标签往返必须精确");

        /* 位置往返：float 是逐位拷贝的，必须**精确**相等（不是近似） */
        api->Transform_SetPosition(target, (ShitVector2){ 123.5f, -45.25f });
        ShitVector2 roundtrip = api->Transform_GetPosition(target);
        smoke_check(roundtrip.x == 123.5f, "位置往返：x 必须精确相等");
        smoke_check(roundtrip.y == -45.25f, "位置往返：y 必须精确相等");

        api->Transform_SetScale(target, (ShitVector2){ 2.0f, 3.0f });
        ShitVector2 scale = api->Transform_GetScale(target);
        smoke_check(scale.x == 2.0f && scale.y == 3.0f, "缩放往返必须精确");

        api->Transform_SetRotation(target, 90.0f);
        smoke_check(api->Transform_GetRotation(target) == 90.0f, "旋转往返必须精确（角度制）");

        /* 启用态：isActive 与 isActiveInHierarchy 在根对象上应一致 */
        api->GameObject_SetActive(target, SHIT_FALSE);
        smoke_check(api->GameObject_IsActive(target) == SHIT_FALSE, "SetActive(false) 必须生效");
        smoke_check(api->GameObject_IsActiveInHierarchy(target) == SHIT_FALSE,
                    "自身失活时层级状态必须为假");
        api->GameObject_SetActive(target, SHIT_TRUE);
        smoke_check(api->GameObject_IsActive(target) == SHIT_TRUE, "SetActive(true) 必须生效");

        /* ── 组件往返 ── */
        ShitComponent transform_comp = api->GameObject_GetComponent(target, "TransformComponent");
        smoke_check(transform_comp != SHIT_INVALID_HANDLE, "SmokeTarget 必须有 TransformComponent");
        if (transform_comp != SHIT_INVALID_HANDLE) {
            smoke_check(api->Component_IsAlive(transform_comp) == SHIT_TRUE, "查到的组件必须存活");
            smoke_check(api->Component_GetOwner(transform_comp) == target,
                        "Component_GetOwner 必须等于持有它的对象句柄");
            smoke_check(api->Component_GetTypeId(transform_comp) != 0, "已注册组件的 typeId 必须非 0");

            read_name_into(api->Component_GetTypeName, transform_comp, buffer, sizeof(buffer));
            smoke_check(strcmp(buffer, "TransformComponent") == 0,
                        "Transform 组件的类型名必须是 \"TransformComponent\"");
        }

        /* 用**全限定名**查同一组件：必须命中同一个句柄（限定名/裸名双路） */
        smoke_check(api->GameObject_GetComponent(target, "Shit::TransformComponent") == transform_comp,
                    "全限定名与裸名必须解析到同一个组件");

        /* 未注册的类型名：返回 0 而不是崩 */
        smoke_check(api->GameObject_GetComponent(target, "NoSuchComponent") == SHIT_INVALID_HANDLE,
                    "未注册类型名必须返回 0");
        smoke_check(api->GameObject_AddComponent(target, "NoSuchComponent") == SHIT_INVALID_HANDLE,
                    "未注册类型名加组件必须返回 0");

        /* 加/删组件往返：SpriteRenderer 是可实例化的具体组件 */
        smoke_check(api->GameObject_HasComponent(target, "SpriteRenderer") == SHIT_FALSE,
                    "初始不应有 SpriteRenderer");
        ShitComponent sprite = api->GameObject_AddComponent(target, "SpriteRenderer");
        smoke_check(sprite != SHIT_INVALID_HANDLE, "应能按类型名加 SpriteRenderer");
        smoke_check(api->GameObject_HasComponent(target, "SpriteRenderer") == SHIT_TRUE,
                    "加完之后 HasComponent 必须为真");
        /* 幂等：再加一次必须返回**同一个**句柄（每类型每对象唯一） */
        smoke_check(api->GameObject_AddComponent(target, "SpriteRenderer") == sprite,
                    "重复添加同类型必须返回已有实例的句柄");

        if (sprite != SHIT_INVALID_HANDLE) {
            /* RendererComponent 基类字段 */
            api->Renderer_SetZIndex(sprite, 7);
            smoke_check(api->Renderer_GetZIndex(sprite) == 7, "ZIndex 往返必须精确");
            api->Renderer_SetVisible(sprite, SHIT_FALSE);
            smoke_check(api->Renderer_IsVisible(sprite) == SHIT_FALSE, "可见性往返必须生效");

            /* SpriteRenderer 专有字段 */
            api->Sprite_SetFlipped(sprite, SHIT_TRUE);
            smoke_check(api->Sprite_IsFlipped(sprite) == SHIT_TRUE, "翻转标志往返必须生效");
            api->Sprite_SetTexturePath(sprite, "art/nonexistent.png");
            api->Sprite_GetTexturePath(sprite, buffer, sizeof(buffer));

            /* generic field/property JSON channel (ASCII comments for C smoke file) */
            {
                api->Component_SetPropertyJson(sprite, "flipped", "false");
                smoke_check(api->Sprite_IsFlipped(sprite) == SHIT_FALSE,
                            "Component_SetPropertyJson empty");
                char json[64];
                int32_t jlen = api->Component_GetPropertyJson(sprite, "flipped", json, sizeof(json));
                smoke_check(jlen == 5 && strcmp(json, "false") == 0,
                            "Component_GetPropertyJson");
                api->Component_SetFieldJson(sprite, "m_zIndex", "9");
                smoke_check(api->Renderer_GetZIndex(sprite) == 9,
                            "Component_SetFieldJson");
                jlen = api->Component_GetFieldJson(sprite, "m_zIndex", json, sizeof(json));
                smoke_check(jlen == 1 && strcmp(json, "9") == 0,
                            "Component_GetFieldJson");
                smoke_check(api->Component_SetFieldJson(sprite, "m_no_such", "1") == SHIT_FALSE,
                            "unknown field write must fail");
            }
            smoke_check(strcmp(buffer, "art/nonexistent.png") == 0,
                        "纹理路径必须被记住（加载失败也不丢路径，可后补文件重试）");

            /* 类型不符：把 SpriteRenderer 当刚体用。查询给中性值、写入 no-op + WARN，
             * 都绝不能崩。 */
            smoke_check(api->RigidBody_HasValidBody(sprite) == SHIT_FALSE,
                        "非刚体组件：HasValidBody 必须为假");
            smoke_check(api->RigidBody_GetLinearVelocity(sprite).x == 0.0f,
                        "非刚体组件：速度必须为零向量");
        }

        api->GameObject_RemoveComponent(target, "SpriteRenderer");
        smoke_check(api->GameObject_HasComponent(target, "SpriteRenderer") == SHIT_FALSE,
                    "移除后 HasComponent 必须为假");
        /* 移除后的旧组件句柄必须立刻失效（绝不悬垂） */
        smoke_check(api->Component_IsAlive(sprite) == SHIT_FALSE,
                    "已移除组件的句柄必须立刻判为失效");

        /* 组件枚举：两次调用顺序必须完全一致（按 typeId 升序，不是 hash 序） */
        {
            ShitComponent comps_a[32];
            ShitComponent comps_b[32];
            int32_t na = api->GameObject_GetComponents(target, comps_a, 32);
            int32_t nb = api->GameObject_GetComponents(target, comps_b, 32);
            smoke_check(na == nb, "组件枚举两次调用数量必须一致");
            smoke_check(na >= 1, "至少应有 TransformComponent");
            smoke_check(na <= 32, "组件数不应超过缓冲区容量");
            if (na > 0 && na == nb && na <= 32) {
                int i, same = 1;
                for (i = 0; i < na; ++i) {
                    if (comps_a[i] != comps_b[i]) { same = 0; break; }
                }
                smoke_check(same, "组件枚举顺序必须稳定（按 typeId 升序）");
            }
        }

        api->Log_Write(SHIT_LOG_LEVEL_INFO, "[capi_smoke] 场景端到端往返全部通过");
    } else {
        api->Log_Write(SHIT_LOG_LEVEL_DEBUG,
                       "[capi_smoke] 无场景形态：跳过内容往返段（ABI 结构检查已通过）");
    }

    /* ── 通过 ABI 建对象 → 加组件 → 用完 → 销毁 ─────────────────────
     * 只跑有场景形态（无场景时 createGameObject 本就返回 0，已断言过）。 */
    if (expect_scene) {
        ShitGameObject fresh = api->Scene_CreateGameObject("CapiSmokeFresh");
        smoke_check(fresh != SHIT_INVALID_HANDLE, "应能通过 ABI 创建对象");
        smoke_check(api->GameObject_IsAlive(fresh) == SHIT_TRUE,
                    "刚创建的对象必须立刻可解析（含运行态的延迟添加队列）");

        /* 刚创建的对象**没有** TransformComponent——`Scene::createGameObject`
         * 只造对象，挂 Transform 是 `SceneSerializer` / `Prefab` 的职责。
         * 因此对它的 Transform 调用必须是**安全的中性行为**（no-op + 中性值），
         * 而不是崩或写入垃圾。这条正是"句柄语义"要保证的：
         * 对象有效但缺某个组件时，按组件寻址的调用降级，不报错。 */
        smoke_check(api->GameObject_HasComponent(fresh, "TransformComponent") == SHIT_FALSE,
                    "createGameObject 不自动挂 TransformComponent（只有序列化路径才挂）");
        api->Transform_SetPosition(fresh, (ShitVector2){ 8.0f, 9.0f });   /* 不能崩 */
        {
            ShitVector2 noTransform = api->Transform_GetPosition(fresh);
            smoke_check(noTransform.x == 0.0f && noTransform.y == 0.0f,
                        "无 Transform 的对象：位置必须返回零向量（中性值）");
        }

        /* 通过 ABI 把 Transform 挂上，之后的往返就必须真的生效 */
        ShitComponent freshTransform = api->GameObject_AddComponent(fresh, "TransformComponent");
        smoke_check(freshTransform != SHIT_INVALID_HANDLE, "应能通过 ABI 挂 TransformComponent");
        smoke_check(api->GameObject_HasComponent(fresh, "TransformComponent") == SHIT_TRUE,
                    "挂完之后 HasComponent 必须为真");

        if (freshTransform != SHIT_INVALID_HANDLE) {
            api->Transform_SetPosition(fresh, (ShitVector2){ 8.0f, 9.0f });
            ShitVector2 freshPos = api->Transform_GetPosition(fresh);
            smoke_check(freshPos.x == 8.0f && freshPos.y == 9.0f,
                        "挂上 Transform 之后，位置往返必须精确");
        }

        /* 创建立刻可见于枚举 */
        ShitGameObject snapshot[128];
        int32_t after = api->Scene_GetGameObjects(snapshot, 128);
        smoke_check(after > 0, "创建后枚举应包含对象");
        {
            int i, found = 0;
            for (i = 0; i < after && i < 128; ++i) {
                if (snapshot[i] == fresh) { found = 1; break; }
            }
            smoke_check(found, "新创建的对象必须出现在枚举结果里");
        }

        /* 新句柄不能与任何已有句柄重复（永不复用） */
        {
            int i, dupes = 0;
            for (i = 0; i < after && i < 128; ++i) {
                int j;
                for (j = i + 1; j < after && j < 128; ++j) {
                    if (snapshot[i] == snapshot[j]) { ++dupes; }
                }
            }
            smoke_check(dupes == 0, "枚举中不得出现重复句柄（句柄永不复用）");
        }

        /* ── 销毁：`GameObject_Destroy` 只**标记**，不立即释放 ──────────
         * `Scene::update` 的搬移阶段才真正销毁（编辑态立即清理发生在
         * `Scene::removeGameObject`，而 ABI 刻意不走那个入口——它会释放
         * 内存，调用方若正在遍历就会拿到悬垂指针）。
         *
         * 因此这里**不断言**"销毁后立刻失效"：那是错的时序假设。要断言的是
         * "无论处于哪个阶段，后续调用都安全且答案自洽"。 */
        api->GameObject_Destroy(fresh);

        int aliveAfterDestroy = (api->GameObject_IsAlive(fresh) == SHIT_TRUE);
        char buffer[SMOKE_NAME_BUFFER];
        buffer[0] = '\0';
        int32_t lenAfterDestroy = api->GameObject_GetName(fresh, buffer, sizeof(buffer));

        if (aliveAfterDestroy) {
            /* 仍在延迟销毁窗口内：对象仍然有效，名字必须仍是原名。
             * 这条断言防的是"标记销毁时把名字清掉了"这类破坏性实现。 */
            smoke_check(strcmp(buffer, "CapiSmokeFresh") == 0,
                        "延迟销毁窗口内，对象名必须保持原值（标记销毁不得破坏对象内容）");
            smoke_check((size_t)lenAfterDestroy == strlen(buffer),
                        "延迟销毁窗口内，名字长度必须自洽");
        } else {
            /* 已被清理：所有读取必须降级为中性值 */
            smoke_check(buffer[0] == '\0', "已清理对象的 GetName 必须写空串");
            smoke_check(lenAfterDestroy == 0, "已清理对象的 GetName 必须返回 0 长度");
        }

        /* 无论处于哪个阶段，这些调用都不能崩 */
        api->GameObject_SetName(fresh, "ghost");
        api->GameObject_SetActive(fresh, SHIT_TRUE);
        (void)api->Transform_GetPosition(fresh);
        (void)api->GameObject_GetComponents(fresh, NULL, 0);
        if (!aliveAfterDestroy) {
            smoke_check(api->GameObject_GetComponent(fresh, "TransformComponent") == SHIT_INVALID_HANDLE,
                        "已清理对象上查组件必须返回 0");
        }
    }

    api->Log_Write(SHIT_LOG_LEVEL_INFO, "[capi_smoke] C ABI 冒烟测试结束");

    if (g_failures != 0) {
        printf("  [FAIL] C ABI 冒烟：%d / %d 项失败\n", g_failures, g_checks);
    }
    return g_failures;
}
