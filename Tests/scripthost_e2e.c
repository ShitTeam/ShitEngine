/* ══════════════════════════════════════════════════════════════════════════
 * C# 脚本端到端验证（Phase 3.1 + 3.2 验收核心）
 *
 * 这是整个 C# 集成里**唯一能证明链路真的通**的测试。它按真实顺序跑一遍：
 *
 *   加载 ShitScriptHost.dll → boot CLR → Host_Reload(SampleScripts.dll)
 *   → Host_GetTypeCount / Host_GetTypeDescriptor（描述符 JSON 形状）
 *   → Host_CreateInstance（真建托管对象）
 *   → Script_Invoke（派发 OnStart/OnUpdate，验证钩子编号契约）
 *   → Script_ReadField / Script_WriteField（验证 FieldCodec JSON 形状逐种对齐）
 *   → Host_DestroyInstance（验证 GCHandle 释放）
 *
 * ── 为什么用 C 而不是 C# 写这个测试 ──────────────────────────────────────
 * 因为它验证的是**跨语言边界**。用 C# 写会绕开边界（直接在托管侧调
 * ScriptHostCore，那只能证明"托管逻辑对"，证明不了"原生能调到它"）。
 * 而且用 C 编译顺便再次确认 `ShitScriptHostApi.h` 是纯 C11。
 *
 * ── 允许 SKIP ────────────────────────────────────────────────────────────
 * 没有 .NET 运行时 / 没构建 SampleScripts 时返回 77（ctest SKIP）。
 * 那不是缺陷：引擎设计上允许脚本功能不可用（纯 C++ 项目、CI 无 .NET 的平台）。
 * ══════════════════════════════════════════════════════════════════════════ */

#include <ShitEngine/CApi/ShitScriptHostApi.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #include <Windows.h>
#endif

#define SKIP_CODE 77

static int g_failures = 0;
static int g_checks   = 0;

static void check(int condition, const char* what) {
    ++g_checks;
    if (!condition) {
        printf("  [FAIL] %s\n", what);
        ++g_failures;
    } else {
        printf("  [ok]   %s\n", what);
    }
}

/* 读取一个字符串输出（两趟协议），返回 malloc 的缓冲区（调用方 free） */
static char* read_string(int32_t (*fn)(ShitScriptInstance, const char*, char*, uint32_t),
                         ShitScriptInstance handle, const char* name) {
    const int32_t need = fn(handle, name, NULL, 0);
    if (need <= 0) return NULL;
    char* buf = (char*)malloc((size_t)need + 1);
    if (!buf) return NULL;
    if (fn(handle, name, buf, (uint32_t)(need + 1)) != need) {
        free(buf);
        return NULL;
    }
    return buf;
}

/* 描述符读取（无实例参数） */
static char* read_descriptor(const ShitScriptHostApi* api, int32_t index) {
    const int32_t need = api->Host_GetTypeDescriptor(index, NULL, 0);
    if (need <= 0) return NULL;
    char* buf = (char*)malloc((size_t)need + 1);
    if (!buf) return NULL;
    if (api->Host_GetTypeDescriptor(index, buf, (uint32_t)(need + 1)) != need) {
        free(buf);
        return NULL;
    }
    return buf;
}

/* 在描述符 JSON 里找一个成员名是否出现（够用的近似：查 "name":"X"） */
static int descriptor_has_member(const char* descriptor, const char* member) {
    char needle[256];
    snprintf(needle, sizeof(needle), "\"name\":\"%s\"", member);
    return strstr(descriptor, needle) != NULL;
}

/* 找某个脚本类型在宿主里的枚举下标（按 name 匹配描述符） */
static int32_t find_type_index(const ShitScriptHostApi* api, const char* typeName) {
    const int32_t count = api->Host_GetTypeCount();
    for (int32_t i = 0; i < count; ++i) {
        char* desc = read_descriptor(api, i);
        if (!desc) continue;
        char needle[256];
        snprintf(needle, sizeof(needle), "\"name\":\"%s\"", typeName);
        const int found = strstr(desc, needle) != NULL;
        free(desc);
        if (found) return i;
    }
    return -1;
}

int main(void) {
    printf("== C# 脚本端到端验证 ==\n");

    /* ── ① 加载宿主 ── */
#ifdef _WIN32
    HMODULE mod = LoadLibraryW(L"ShitScriptHost.dll");
    if (!mod) {
        printf("  [skip] 未找到 ShitScriptHost.dll（本机无 .NET？）\n");
        return SKIP_CODE;
    }
    typedef const ShitScriptHostApi*(__cdecl* CreateFn)(uint32_t);
    CreateFn createApi = (CreateFn)(void*)GetProcAddress(mod, "Shit_CreateScriptHostApi");
#else
    void* mod = dlopen("./ShitScriptHost.so", RTLD_LAZY);
    if (!mod) { printf("  [skip] 未找到 ShitScriptHost.so\n"); return SKIP_CODE; }
    typedef const ShitScriptHostApi*(*CreateFn)(uint32_t);
    CreateFn createApi = (CreateFn)dlsym(mod, "Shit_CreateScriptHostApi");
#endif
    if (!createApi) {
        printf("  [FAIL] 缺少导出符号\n");
        return 1;
    }

    const ShitScriptHostApi* api = createApi(SHIT_SCRIPT_HOST_ABI_VERSION);
    if (!api) {
        printf("  [skip] 宿主未启动（无 .NET 运行时）——引擎按脚本不可用降级\n");
        return SKIP_CODE;
    }
    printf("  [ok]   宿主已启动\n");

    /* ── ② 加载示例脚本程序集 ── */
    /* 程序集在 bin/ 下（CMake 拷过来）。宿主 DLL 也在同一目录。 */
    const char* assembly = "SampleScripts.dll";
    FILE* probe = fopen(assembly, "rb");
    if (!probe) {
        printf("  [skip] 未找到 %s（示例脚本未构建）\n", assembly);
        return SKIP_CODE;
    }
    fclose(probe);

    check(api->Host_Reload(assembly) != 0, "Host_Reload(SampleScripts.dll) 成功");

    /* 失败时把宿主自己的诊断打出来 —— 否则只能看到"返回 0"，
     * 而真正的原因（相对路径？程序集被占用？缺依赖？）全在宿主的 error 里。 */
    if (api->Host_GetLastError) {
        const int32_t errLen = api->Host_GetLastError(NULL, 0);
        if (errLen > 0) {
            char* errBuf = (char*)malloc((size_t)errLen + 1);
            if (errBuf && api->Host_GetLastError(errBuf, (uint32_t)(errLen + 1)) > 0) {
                printf("  [info] 宿主错误：%s\n", errBuf);
            }
            free(errBuf);
        }
    }

    /* ── ③ 类型枚举 ── */
    const int32_t count = api->Host_GetTypeCount();
    printf("  [info] 注册类型数 = %d\n", (int)count);
    check(count >= 2, "至少注册了 2 个脚本类型（SamplePlayer / SampleSpinner）");

    const int32_t playerIdx = find_type_index(api, "SamplePlayer");
    const int32_t spinnerIdx = find_type_index(api, "SampleSpinner");
    check(playerIdx >= 0, "找到 SamplePlayer");
    check(spinnerIdx >= 0, "找到 SampleSpinner");
    check(playerIdx != spinnerIdx, "两个脚本类型下标不同（身份不塌陷）");
    if (playerIdx < 0 || spinnerIdx < 0) {
        printf("== 失败（%d/%d）==\n", g_failures, g_checks);
        return 1;
    }

    /* ── ④ 描述符 JSON 形状 ── */
    char* desc = read_descriptor(api, playerIdx);
    check(desc != NULL, "能读到 SamplePlayer 描述符");
    if (desc) {
        printf("  [info] 描述符：%.200s...\n", desc);
        check(strstr(desc, "\"qualifiedName\":\"SampleGame.SamplePlayer\"") != NULL,
              "qualifiedName 是 C# 全名");
        check(strstr(desc, "\"displayName\":\"示例玩家\"") != NULL, "displayName 来自 [ScriptComponent]");
        check(strstr(desc, "\"category\":\"测试\"") != NULL, "category 来自 [ScriptComponent]");

        /* 每个 [Export] 成员都必须在描述符里 */
        check(descriptor_has_member(desc, "Speed"), "描述符含 Speed");
        check(descriptor_has_member(desc, "Health"), "描述符含 Health");
        check(descriptor_has_member(desc, "Invincible"), "描述符含 Invincible");
        check(descriptor_has_member(desc, "Title"), "描述符含 Title");
        check(descriptor_has_member(desc, "AvatarPath"), "描述符含 AvatarPath");
        check(descriptor_has_member(desc, "SpawnPoint"), "描述符含 SpawnPoint");
        check(descriptor_has_member(desc, "Team"), "描述符含 Team");
        check(descriptor_has_member(desc, "Items"), "描述符含 Items");
        check(descriptor_has_member(desc, "Elapsed"), "描述符含 Elapsed（ReadOnly+SerializeAlways）");

        /* 非导出成员必须**不**出现 */
        check(!descriptor_has_member(desc, "NotExported"), "描述符不含 NotExported（opt-in 生效）");
        check(!descriptor_has_member(desc, "UpdateCount"), "描述符不含 UpdateCount");
        check(strstr(desc, "_privateCounter") == NULL, "描述符不含私有字段");

        /* 元数据形状 */
        check(strstr(desc, "\"unit\":\"px/s\"") != NULL, "unit 元数据透传");
        check(strstr(desc, "\"min\":0") != NULL, "min 元数据透传");
        check(strstr(desc, "\"assetType\":2") != NULL, "AvatarPath 的 assetType = Texture(2)");

        /* kind 数值契约（FieldKind 的跨语言二进制契约） */
        check(strstr(desc, "\"kind\":6") != NULL, "Float 的 kind = 6");
        free(desc);
    }

    /* ── ⑤ 创建实例 ── */
    /* componentUuid / ownerHandle 用假值：本测试不接引擎世界（引擎侧
     * ManagedComponent 会传真的）。托管侧的 Component.IsValid 会因查不到
     * owner 而为假，但**不影响**钩子派发与字段读写 —— 那两条不依赖世界。 */
    const ShitScriptInstance inst = api->Host_CreateInstance(playerIdx, 12345ULL, 67890ULL);
    check(inst != 0, "Host_CreateInstance 返回非零句柄");
    check(api->Script_IsAlive(inst) != 0, "新建实例存活");

    /* 句柄单调且不复用：再建一个，句柄必须不同 */
    const ShitScriptInstance inst2 = api->Host_CreateInstance(playerIdx, 11111ULL, 22222ULL);
    check(inst2 != 0 && inst2 != inst, "第二个实例拿到不同句柄（不复用）");

    /* ── ⑥ 钩子派发 ── */
    api->Script_Invoke(inst, SHIT_HOOK_START, 0.0f, 0, NULL);
    char* title = read_string(api->Script_ReadField, inst, "Title");
    /* 注意：读回来的是 **JSON 字面量**（带引号），因为 Script_ReadField 的
     * 契约就是"产出 FieldCodec 同形的 JSON"。中文按 UTF-8 原样输出，
     * 不转成 \uXXXX（否则 .scene 可读性全无）。 */
    check(title != NULL && strcmp(title, "\"\xE5\xB7\xB2\xE5\xBC\x80\xE5\xA7\x8B\"") == 0,
          "OnStart 执行了（Title 被脚本改成「已开始」）");
    free(title);

    api->Script_Invoke(inst, SHIT_HOOK_UPDATE, 0.0f, 0, NULL);
    api->Script_Invoke(inst, SHIT_HOOK_UPDATE, 0.0f, 0, NULL);
    char* elapsed = read_string(api->Script_ReadField, inst, "Elapsed");
    check(elapsed != NULL, "能读到 Elapsed");
    free(elapsed);

    /* 固定步：验证 fixedDt 参数真的传进去（传 0.5 两次 → Elapsed 增加 1.0） */
    api->Script_WriteField(inst, "Elapsed", "0");
    api->Script_Invoke(inst, SHIT_HOOK_FIXED_UPDATE, 0.25f, 0, NULL);
    api->Script_Invoke(inst, SHIT_HOOK_FIXED_UPDATE, 0.25f, 0, NULL);
    char* fixedElapsed = read_string(api->Script_ReadField, inst, "Elapsed");
    check(fixedElapsed != NULL && atof(fixedElapsed) > 0.49 && atof(fixedElapsed) < 0.51,
          "OnFixedUpdate 收到 fixedDt（0.25×2 ≈ 0.5）");
    free(fixedElapsed);

    /* ── ⑦ 字段读写：逐种 FieldKind 验证 JSON 形状 ── */
    /* Float */
    check(api->Script_WriteField(inst, "Speed", "123.5") != 0, "写 Float 成功");
    char* speed = read_string(api->Script_ReadField, inst, "Speed");
    check(speed != NULL && atof(speed) > 123.4 && atof(speed) < 123.6, "Float 往返一致");
    free(speed);

    /* Int32 */
    check(api->Script_WriteField(inst, "Health", "42") != 0, "写 Int32 成功");
    char* health = read_string(api->Script_ReadField, inst, "Health");
    check(health != NULL && strcmp(health, "42") == 0, "Int32 往返一致");
    free(health);

    /* Bool */
    check(api->Script_WriteField(inst, "Invincible", "true") != 0, "写 Bool 成功");
    char* inv = read_string(api->Script_ReadField, inst, "Invincible");
    check(inv != NULL && strcmp(inv, "true") == 0, "Bool 往返一致");
    free(inv);

    /* String（含中文：验证 UTF-8 不丢） */
    check(api->Script_WriteField(inst, "Title", "\"\xE5\x8B\x87\xE8\x80\x85\"") != 0,
          "写 String（中文）成功");
    char* t2 = read_string(api->Script_ReadField, inst, "Title");
    check(t2 != NULL && strcmp(t2, "\"勇者\"") == 0, "String 中文往返一致");
    free(t2);

    /* Vector2 —— **必须是数组 [x,y]，不是对象** */
    check(api->Script_WriteField(inst, "SpawnPoint", "[1.5,2.5]") != 0, "写 Vector2 成功");
    char* sp = read_string(api->Script_ReadField, inst, "SpawnPoint");
    check(sp != NULL && sp[0] == '[', "Vector2 读回来是**数组**（不是对象）");
    check(sp != NULL && strstr(sp, "1.5") != NULL && strstr(sp, "2.5") != NULL,
          "Vector2 分量往返一致");
    free(sp);

    /* Enum */
    check(api->Script_WriteField(inst, "Team", "2") != 0, "写 Enum 成功");
    char* team = read_string(api->Script_ReadField, inst, "Team");
    check(team != NULL && strcmp(team, "2") == 0, "Enum 往返一致（整数）");
    free(team);

    /* Container */
    check(api->Script_WriteField(inst, "Items", "[\"a\",\"b\",\"c\"]") != 0, "写 Container 成功");
    char* items = read_string(api->Script_ReadField, inst, "Items");
    check(items != NULL && items[0] == '[' && strstr(items, "\"a\"") != NULL,
          "Container 往返一致（数组）");
    free(items);

    /* 只读字段：写入必须被拒绝（ReadOnly 但 SerializeAlways —— 引擎可写、
     * 检查器不可编辑。Script_WriteField 是引擎通道，所以**允许**写）。
     * 这里验证"不存在的成员"被拒绝，那才是真正的边界。 */
    check(api->Script_WriteField(inst, "NoSuchMember", "1") == 0, "写不存在的成员被拒绝");
    check(api->Script_WriteField(inst, "Speed", "not-a-number") == 0, "写非法 JSON 被拒绝");

    /* 写失败后原值不变 */
    char* speedAfter = read_string(api->Script_ReadField, inst, "Speed");
    check(speedAfter != NULL && atof(speedAfter) > 123.4 && atof(speedAfter) < 123.6,
          "写失败后字段保持原值");
    free(speedAfter);

    /* ── ⑧ 销毁 ── */
    api->Host_DestroyInstance(inst);
    check(api->Script_IsAlive(inst) == 0, "销毁后句柄失效");
    check(api->Script_ReadField(inst, "Speed", NULL, 0) <= 0, "失效句柄读字段返回 0 长度");
    check(api->Script_WriteField(inst, "Speed", "1") == 0, "失效句柄写字段返回假");

    /* 重复销毁是静默 no-op */
    api->Host_DestroyInstance(inst);
    check(1, "重复销毁是静默 no-op（不崩溃）");

    api->Host_DestroyInstance(inst2);

    printf("== %s（%d/%d 项通过）==\n",
           g_failures == 0 ? "通过" : "失败", g_checks - g_failures, g_checks);
    return g_failures == 0 ? 0 : 1;
}
