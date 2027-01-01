using System;
using System.Runtime.InteropServices;

namespace ShitEngine.Hosting
{
    /// <summary>
    /// 引擎 C ABI 的托管镜像 —— 与 <c>Engine/include/ShitEngine/CApi/ShitApi.h</c>
    /// 的 <c>ShitApiTable</c> **逐字段、逐类型**对应。
    /// </summary>
    /// <remarks>
    /// <para>
    /// <b>为什么手写这份结构体而不是用 <c>[DllImport]</c> 一个个导函数。</b>
    /// 引擎只导出**两个**符号（<c>Shit_GetApi</c> / <c>Shit_InitReflectionTypes</c>），
    /// 其余 85 个函数全在返回的函数表里。因此跨语言的方式必然是
    /// 「取表 → 把每个函数指针转成委托」。这份结构体就是那张表的内存布局。
    /// </para>
    /// <para>
    /// <b>字段顺序与类型必须与 C 头文件严格一致</b>，因为双方靠偏移对接。
    /// 任何一处错位都会让某个函数指针指向另一段代码——调用成功、行为全错，
    /// 这是最难查的一类问题（没有崩溃，只有"怪怪的"）。因此：
    /// <list type="bullet">
    /// <item>结构体用 <see cref="LayoutKind.Sequential"/>，字段顺序照抄头文件；</item>
    /// <item>所有函数指针字段声明为 <see cref="IntPtr"/>，**转换集中在一处**
    ///（<c>NativeApi</c>），而不是散落成 85 个字段各自的委托类型——
    /// 那样每个字段都可能写错签名，而错签名在 x64 上往往"能跑"。</item>
    /// <item>所有结构体参数按值传递（<c>ShitVector2</c> 等 8/4/16 字节小结构），
    /// 与 C 侧的按值传参一致。</item>
    /// </list>
    /// </para>
    /// <para>
    /// <b><c>structSize</c> / <c>abiVersion</c> 是前两个字段</b>：取到表之后
    /// 先验它们，再决定能安全触碰多少字段。旧引擎 + 新宿主时后面的字段可能不存在。
    /// </para>
    /// </remarks>
    [StructLayout(LayoutKind.Sequential)]
    internal struct ShitApiTableRaw
    {
        // ── 版本（必须是前两个）──
        public uint StructSize;
        public uint AbiVersion;

        // ── 日志 ──
        public IntPtr Log_Write;

        // ── 时间 ──
        public IntPtr Time_GetDeltaTime;
        public IntPtr Time_GetTotalTime;
        public IntPtr Time_GetTargetFps;
        public IntPtr Time_SetTargetFps;

        // ── 输入（键盘 / 鼠标 / 动作 / 轴）──
        public IntPtr Input_IsKeyDown;
        public IntPtr Input_IsKeyPressed;
        public IntPtr Input_IsKeyReleased;
        public IntPtr Input_IsMouseButtonDown;
        public IntPtr Input_IsMouseButtonPressed;
        public IntPtr Input_IsMouseButtonReleased;
        public IntPtr Input_GetMousePosition;
        public IntPtr Input_GetMouseScroll;
        public IntPtr Input_IsActionDown;
        public IntPtr Input_IsActionPressed;
        public IntPtr Input_IsActionReleased;
        public IntPtr Input_GetAxis;

        // ── 场景 ──
        public IntPtr Scene_GetName;
        public IntPtr Scene_GetGeneration;
        public IntPtr Scene_GetGameObjects;
        public IntPtr Scene_FindGameObject;
        public IntPtr Scene_CreateGameObject;
        public IntPtr Scene_LoadFromFile;
        public IntPtr Scene_GetSystemCount;
        public IntPtr Scene_GetSystemNameAt;
        public IntPtr Scene_RegisterSystem;
        public IntPtr Scene_UnregisterSystem;
        public IntPtr Scene_SetSystemPriority;

        // ── GameObject ──
        public IntPtr GameObject_IsAlive;
        public IntPtr GameObject_GetName;
        public IntPtr GameObject_SetName;
        public IntPtr GameObject_GetTag;
        public IntPtr GameObject_SetTag;
        public IntPtr GameObject_IsActive;
        public IntPtr GameObject_SetActive;
        public IntPtr GameObject_IsActiveInHierarchy;
        public IntPtr GameObject_Destroy;
        public IntPtr GameObject_GetParent;
        public IntPtr GameObject_SetParent;
        public IntPtr GameObject_GetChildren;

        // ── 组件 ──
        public IntPtr GameObject_GetComponent;
        public IntPtr GameObject_AddComponent;
        public IntPtr GameObject_RemoveComponent;
        public IntPtr GameObject_HasComponent;
        public IntPtr GameObject_GetComponents;
        public IntPtr Component_IsAlive;
        public IntPtr Component_GetTypeName;
        public IntPtr Component_GetTypeId;
        public IntPtr Component_GetOwner;

        // ── Transform ──
        public IntPtr Transform_GetPosition;
        public IntPtr Transform_SetPosition;
        public IntPtr Transform_GetScale;
        public IntPtr Transform_SetScale;
        public IntPtr Transform_GetRotation;
        public IntPtr Transform_SetRotation;

        // ── Renderer ──
        public IntPtr Renderer_GetZIndex;
        public IntPtr Renderer_SetZIndex;
        public IntPtr Renderer_IsVisible;
        public IntPtr Renderer_SetVisible;

        // ── SpriteRenderer ──
        public IntPtr Sprite_GetTexturePath;
        public IntPtr Sprite_SetTexturePath;
        public IntPtr Sprite_IsFlipped;
        public IntPtr Sprite_SetFlipped;

        // ── AudioSource ──
        public IntPtr AudioSource_GetAudioPath;
        public IntPtr AudioSource_SetAudioPath;
        public IntPtr AudioSource_Play;
        public IntPtr AudioSource_Stop;
        public IntPtr AudioSource_Pause;
        public IntPtr AudioSource_GetVolume;
        public IntPtr AudioSource_SetVolume;
        public IntPtr AudioSource_IsLoop;
        public IntPtr AudioSource_SetLoop;

        // ── RigidBody2D ──
        public IntPtr RigidBody_HasValidBody;
        public IntPtr RigidBody_GetBodyType;
        public IntPtr RigidBody_SetBodyType;
        public IntPtr RigidBody_GetGravityScale;
        public IntPtr RigidBody_SetGravityScale;
        public IntPtr RigidBody_GetLinearDamping;
        public IntPtr RigidBody_SetLinearDamping;
        public IntPtr RigidBody_IsFixedRotation;
        public IntPtr RigidBody_SetFixedRotation;
        public IntPtr RigidBody_GetLinearVelocity;
        public IntPtr RigidBody_SetLinearVelocity;
        public IntPtr RigidBody_ApplyForce;
        public IntPtr RigidBody_ApplyForceToCenter;
        public IntPtr RigidBody_ApplyImpulse;
        public IntPtr RigidBody_SetTransform;

        // ── 资源 ──
        public IntPtr Resource_SetAssetRoot;
        public IntPtr Resource_GetAssetRoot;
        public IntPtr Resource_ResolvePath;

        // ── 反射字段 / 属性通用访问 ──
        public IntPtr Component_GetFieldJson;
        public IntPtr Component_SetFieldJson;
        public IntPtr Component_GetPropertyJson;
        public IntPtr Component_SetPropertyJson;

        // ── Prefab 实例化 ──
        public IntPtr Scene_InstantiatePrefab;

        // ── Animator / Animation / Camera ──
        public IntPtr Animator_SetFloat;
        public IntPtr Animator_SetBool;
        public IntPtr Animator_SetTrigger;
        public IntPtr Animator_GetStateCount;
        public IntPtr Animator_GetCurrentStateIndex;
        public IntPtr Animator_GetCurrentStateName;
        public IntPtr Animator_SetCurrentState;
        public IntPtr Animation_Play;
        public IntPtr Animation_Stop;
        public IntPtr Animation_Pause;
        public IntPtr Animation_Resume;
        public IntPtr Animation_IsPlaying;
        public IntPtr Animation_GetCurrentName;
        public IntPtr Camera_WorldToScreen;
        public IntPtr Camera_ScreenToWorld;
    }

    /// <summary>
    /// 二维向量 —— 与 C++ <c>Shit::Vector2</c>（<c>glm::vec2</c>）逐字节一致：两个 float，8 字节。
    /// </summary>
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeVector2
    {
        public float X;
        public float Y;
    }

    /// <summary>
    /// RGBA 颜色 —— 与 C++ <c>Shit::Color</c> 一致：4 个 <c>uint8</c>，共 4 字节。
    /// </summary>
    /// <remarks>
    /// <b>不是</b> <c>glm::vec4</c>（16 字节浮点）。这是本项目最容易搞错的一处，
    /// 按 16 字节封送会读到相邻字段。
    /// </remarks>
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeColor
    {
        public byte Red;
        public byte Green;
        public byte Blue;
        public byte Alpha;
    }

    /// <summary>
    /// 矩形 —— 与 C++ <c>Shit::Rect</c> 一致：x/y/w/h 四个 float，16 字节。
    /// </summary>
    [StructLayout(LayoutKind.Sequential)]
    internal struct NativeRect
    {
        public float X;
        public float Y;
        public float W;
        public float H;
    }

    /// <summary>
    /// 引擎 C ABI 的入口（两个导出符号）。
    /// </summary>
    internal static class NativeEngine
    {
        /// <summary>引擎 DLL 名（与 C++ 侧统一命名一致，Debug 不加 -d）。</summary>
        internal const string EngineDll = "ShitEngine.dll";

        /// <summary>取函数表。</summary>
        /// <param name="requestedAbiVersion">宿主编译时用的 ABI 版本。</param>
        /// <returns>指向进程级静态表的指针；不可用时 <see cref="IntPtr.Zero"/>。</returns>
        [DllImport(EngineDll, CallingConvention = CallingConvention.Cdecl,
            EntryPoint = "Shit_GetApi", ExactSpelling = true)]
        internal static extern IntPtr GetApi(uint requestedAbiVersion);

        /// <summary>初始化反射类型表（幂等）。</summary>
        [DllImport(EngineDll, CallingConvention = CallingConvention.Cdecl,
            EntryPoint = "Shit_InitReflectionTypes", ExactSpelling = true)]
        internal static extern void InitReflectionTypes();
    }
}
